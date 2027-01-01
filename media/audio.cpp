#include "audio_routes.hpp"
#include <algorithm>
#include <opus.h>
#include <FLAC/stream_encoder.h>
#include <FLAC/stream_decoder.h>
namespace riox::side {
void Capture::push(const int16_t *p, size_t n) {
  std::lock_guard g(mutex);
  samples.insert(samples.end(), p, p + n);
  while (samples.size() > 1920 * 5)
    samples.pop_front();
}
bool Capture::read(Samples &v) {
  std::lock_guard g(mutex);
  if (samples.size() < v.size())
    return false;
  std::copy_n(samples.begin(), v.size(), v.begin());
  samples.erase(samples.begin(), samples.begin() + v.size());
  return true;
}
SoundCodec::~SoundCodec() {
  if (enc)
    opus_encoder_destroy((OpusEncoder *)enc);
  if (dec)
    opus_decoder_destroy((OpusDecoder *)dec);
}
Bytes SoundCodec::encode(const Samples &v, int mode) {
  Bytes b;
  if (mode == 1) {
    b.resize(sizeof(v));
    memcpy(b.data(), v.data(), b.size());
    return b;
  }
  if (mode == 3) {
    if (!enc) {
      int e;
      enc = opus_encoder_create(48000, 2, OPUS_APPLICATION_AUDIO, &e);
      demand(enc);
      opus_encoder_ctl((OpusEncoder *)enc, OPUS_SET_BITRATE(128000));
    }
    b.resize(4000);
    int n = opus_encode((OpusEncoder *)enc, v.data(), 960, b.data(), b.size());
    demand(n > 0);
    b.resize(n);
    return b;
  }
  demand(mode == 2);
  std::unique_ptr<FLAC__StreamEncoder, decltype(&FLAC__stream_encoder_delete)>
      handle(FLAC__stream_encoder_new(), FLAC__stream_encoder_delete);
  auto f = handle.get();
  demand(f);
  FLAC__stream_encoder_set_channels(f, 2);
  FLAC__stream_encoder_set_sample_rate(f, 48000);
  FLAC__stream_encoder_set_bits_per_sample(f, 16);
  FLAC__stream_encoder_set_compression_level(f, 1);
  FLAC__stream_encoder_set_blocksize(f, 960);
  demand(FLAC__stream_encoder_init_stream(
             f,
             [](auto *, const FLAC__byte *p, size_t n, unsigned, unsigned,
                void *u) {
               auto &v = *(Bytes *)u;
               v.insert(v.end(), p, p + n);
               return FLAC__STREAM_ENCODER_WRITE_STATUS_OK;
             },
             nullptr, nullptr, nullptr,
             &b) == FLAC__STREAM_ENCODER_INIT_STATUS_OK);
  std::array<int32_t, 1920> buf;
  std::copy(v.begin(), v.end(), buf.begin());
  demand(FLAC__stream_encoder_process_interleaved(f, buf.data(), 960) &&
         FLAC__stream_encoder_finish(f));
  return b;
}
Samples SoundCodec::decode(const Bytes &b, int mode) {
  Samples v{};
  demand(!b.empty() && b.size() < 8192);
  if (mode == 1) {
    demand(b.size() == sizeof(v));
    memcpy(v.data(), b.data(), b.size());
    return v;
  }
  if (mode == 3) {
    if (!dec) {
      int e;
      dec = opus_decoder_create(48000, 2, &e);
      demand(dec);
    }
    demand(opus_decode((OpusDecoder *)dec, b.data(), b.size(), v.data(), 960,
                       0) == 960);
    return v;
  }
  demand(mode == 2);
  struct State {
    const Bytes &b;
    Samples &v;
    size_t pos = 0;
    bool done = false, error = false;
  } state{b, v};
  std::unique_ptr<FLAC__StreamDecoder, decltype(&FLAC__stream_decoder_delete)>
      handle(FLAC__stream_decoder_new(), FLAC__stream_decoder_delete);
  auto f = handle.get();
  demand(f);
  demand(FLAC__stream_decoder_init_stream(
             f,
             [](auto *, FLAC__byte *buf, size_t *n, void *u) {
               auto &s = *(State *)u;
               *n = std::min(*n, s.b.size() - s.pos);
               memcpy(buf, s.b.data() + s.pos, *n);
               s.pos += *n;
               return *n ? FLAC__STREAM_DECODER_READ_STATUS_CONTINUE
                         : FLAC__STREAM_DECODER_READ_STATUS_END_OF_STREAM;
             },
             nullptr, nullptr, nullptr, nullptr,
             [](auto *, const FLAC__Frame *frame,
                const FLAC__int32 *const *data, void *u) {
               auto &s = *(State *)u;
               auto &h = frame->header;
               if (s.done || h.channels != 2 || h.blocksize != 960 ||
                   h.sample_rate != 48000 || h.bits_per_sample != 16)
                 return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
               for (int i = 0; i < 1920; i++)
                 s.v[i] = data[i % 2][i / 2];
               s.done = true;
               return FLAC__STREAM_DECODER_WRITE_STATUS_CONTINUE;
             },
             nullptr,
             [](auto *, FLAC__StreamDecoderErrorStatus, void *u) {
               ((State *)u)->error = true;
             },
             &state) == FLAC__STREAM_DECODER_INIT_STATUS_OK);
  demand(FLAC__stream_decoder_process_until_end_of_stream(f) && state.done &&
         !state.error);
  return v;
}
static void transmit(Pipe &p) {
  auto &s = p.s;
  auto &cfg = *s.settings;
  AudioRoutes routes;
  std::map<uint32_t, SoundCodec> codecs;
  std::map<uint32_t, Samples> frames;
  while (s.ok()) {
    auto bytes = p.recv(32);
    Reader r{bytes};
    auto mode = r.get();
    auto mute = r.get();
    r.end();
    demand(mode <= 3 && mute <= 1);
    std::map<uint32_t, std::string> apps;
    {
      std::lock_guard g(cfg.mutex);
      if (mode)
        apps = cfg.apps;
    }
    auto scope = routes.tick(
        apps, mute, cfg.allowSystemAudio, Clock::now(), activeOutputs,
        openAudio,
        [&] {
          return s.ok() &&
                 confirm("Riox 整机声音",
                         "正在播放的应用持续无法单独采集。允许设备 " + s.peer +
                             " 收听整台电脑的声音（包括通知和通话）？应用声音恢"
                             "复后会自动切回。"
                             "启用源端静音时可能同时静音本机输出。",
                         true);
        },
        frames);
    Writer w;
    w.id(micros());
    w.put(scope);
    for (auto it = codecs.begin(); it != codecs.end();) {
      if (it->first ? !apps.count(it->first) : scope != 2)
        it = codecs.erase(it);
      else
        ++it;
    }
    for (auto &[pid, v] : frames) {
      auto b = codecs[pid].encode(v, mode);
      w.put(pid);
      w.put(b.size());
      w.data.insert(w.data.end(), b.begin(), b.end());
    }
    p.send(w);
  }
}
void audioLoop(Pipe &p) {
  if (p.s.host)
    return transmit(p);
  auto &cfg = *p.s.settings;
  std::unique_ptr<Player> output;
  std::map<uint32_t, SoundCodec> codecs;
  double delay = 8;
  uint64_t last = 0;
  // Source clocks need not match. Compare receive minus source timestamp for
  // both tracks, then queue a bounded number of 20 ms blocks on the faster
  // path.
  std::deque<Samples> pending;
  int64_t lead = 0;
  while (p.s.ok()) {
    auto tick = Clock::now();
    int mode = cfg.codec;
    if (!mode)
      mode = delay < 5 ? 1 : delay < 14 ? 2 : 3;
    if (!cfg.audio)
      mode = 0;
    Writer req;
    req.put(mode);
    req.put(cfg.muteSource.load());
    p.send(req);
    auto bytes = p.recv(160 * 1024);
    Reader r{bytes};
    auto now = r.id();
    auto scope = r.get();
    demand(scope <= 2 && now >= last);
    last = now;
    // Do not play queued whole-device samples after per-app capture returns.
    if (scope != cfg.scope.load()) {
      pending.clear();
      output.reset();
      cfg.peak = 0;
    }
    cfg.scope = scope;
    cfg.playing = scope ? mode : 0;
    delay = .92 * delay +
            .08 * std::min(100., std::chrono::duration<double, std::milli>(
                                     Clock::now() - tick)
                                     .count());
    std::array<int32_t, 1920> mix{};
    bool sound = false;
    while (r.left()) {
      auto pid = r.get();
      auto n = r.get();
      demand(n <= r.left() && n < 8192 && mode);
      if (codecs.size() > 64)
        codecs.clear();
      auto v = codecs[pid].decode(
          Bytes(bytes.begin() + r.pos, bytes.begin() + r.pos + n), mode);
      r.pos += n;
      int gain = 100;
      {
        std::lock_guard g(cfg.mutex);
        if (cfg.gains.count(pid))
          gain = cfg.gains[pid];
      }
      for (size_t i = 0; i < mix.size(); i++)
        mix[i] += v[i] * gain / 100;
      sound = true;
    }
    if (!mode || !scope) {
      cfg.peak = 0;
      output.reset();
      pending.clear();
    }
    if (sound && cfg.audio) {
      int peak = 0;
      for (auto x : mix)
        peak = std::max(peak, std::abs(x));
      cfg.peak = peak;
      if (!output && cfg.volume)
        output = player();
      Samples out;
      int volume = cfg.volume;
      for (size_t i = 0; i < out.size(); i++)
        out[i] = int16_t(std::clamp(mix[i] * volume / 100, -32768, 32767));
      auto offset = cfg.videoOffset.load();
      auto delta = offset ? offset - (int64_t(micros()) - int64_t(now)) : 0;
      lead = (lead * 7 + std::clamp<int64_t>(delta, 0, 80000)) / 8;
      if (output && volume) {
        pending.push_back(out);
        auto blocks = size_t((lead + 10000) / 20000);
        while (pending.size() > blocks + 1)
          pending.pop_front();
        if (pending.size() > blocks) {
          output->write(pending.front());
          pending.pop_front();
        }
      } else
        pending.clear();
    }
    std::this_thread::sleep_until(tick + (mode ? 20ms : 200ms));
  }
}
} // namespace riox::side
