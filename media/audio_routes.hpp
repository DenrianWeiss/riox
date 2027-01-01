#pragma once
#include "side.hpp"
#include <algorithm>

namespace riox::side {
using AudioApps = std::map<uint32_t, std::string>;
// A stream belongs to the window PID for gain and transport, even if a
// browser's audio service is the process actually writing samples.
using AudioSource = std::pair<uint32_t, uint32_t>; // PID, native stream ID
using Outputs = std::map<AudioSource, uint32_t>;

template <class Parent>
uint32_t audioOwner(uint32_t pid, const AudioApps &apps, Parent parent) {
  for (int depth = 0; pid > 1 && depth < 32; ++depth) {
    if (apps.count(pid))
      return pid;
    auto next = parent(pid);
    if (next == pid)
      break;
    pid = next;
  }
  return 0;
}
#ifdef __ANDROID__
inline Outputs activeOutputs(const AudioApps &apps) {
  Outputs result;
  for (auto &[pid, name] : apps)
    if (pid)
      result[{pid, 0}] = pid;
  return result;
}
#else
Outputs activeOutputs(const AudioApps &apps);
#endif
#if defined(__linux__) && !defined(__ANDROID__)
std::unique_ptr<Capture> openAudio(AudioSource, bool);
#else
inline std::unique_ptr<Capture> openAudio(AudioSource key, bool mute) {
  return capture(key.first, mute);
}
#endif

class AudioRoutes {
  struct Track {
    uint32_t owner = 0;
    std::unique_ptr<Capture> input;
    Clock::time_point since, lastData, retry;
    bool ready = false;
  };
  std::map<AudioSource, Track> tracks;
  std::unique_ptr<Capture> system;
  AudioApps previous;
  bool muted = false;
  int permission = 0;
  Clock::time_point check{}, systemRetry{};

public:
  // A failed query or an idle application is not evidence for widening scope.
  // Keep probing per-app capture even during an approved system fallback.
  template <class Probe, class Open, class Ask>
  int tick(const AudioApps &apps, bool mute, bool allow, Clock::time_point now,
           Probe probe, Open open, Ask ask,
           std::map<uint32_t, Samples> &frames) {
    frames.clear();
    if (!allow || apps != previous || muted != mute)
      system.reset();
    if (muted != mute)
      tracks.clear();
    if (apps != previous || muted != mute || now >= check) {
      previous = apps;
      muted = mute;
      check = now + 500ms;
      Outputs live = apps.empty() ? Outputs{} : probe(apps);
      for (auto it = tracks.begin(); it != tracks.end();) {
        auto found = live.find(it->first);
        if (found == live.end() || found->second != it->second.owner ||
            !apps.count(it->second.owner))
          it = tracks.erase(it);
        else
          ++it;
      }
      for (auto &[key, owner] : live) {
        if (tracks.size() >= 16)
          break;
        if (!owner || !key.first || !apps.count(owner))
          continue;
        auto [it, added] = tracks.try_emplace(key);
        if (added) {
          it->second.owner = owner;
          it->second.since = now;
        }
      }
    }
    bool healthy = false, failed = false;
    for (auto &[key, t] : tracks) {
      if (!t.input && now >= t.retry) {
        t.input = open(key, mute);
        t.retry = now + 1s;
        t.lastData = now;
      }
      Samples samples;
      if (t.input && t.input->read(samples)) {
        t.ready = true;
        t.lastData = t.since = now;
        auto &out = frames[t.owner];
        for (size_t i = 0; i < out.size(); ++i)
          out[i] = int16_t(std::clamp(int(out[i]) + samples[i], -32768, 32767));
      } else if (t.input && now - t.lastData >= 1500ms) {
        t.input.reset();
        t.ready = false;
      }
      healthy |= t.ready;
      failed |= now - t.since >= 4s;
    }
    if (healthy || !failed || !allow) {
      system.reset();
      return healthy ? 1 : 0;
    }
    if (!permission) {
      permission = ask() ? 1 : -1;
      // The consent dialog may have blocked for minutes. Re-check current
      // membership and playback before opening any wider source.
      check = {};
      return 0;
    }
    if (permission > 0) {
      if (!system && now >= systemRetry) {
        system = open(AudioSource{}, mute);
        systemRetry = now + 2s;
      }
      if (system) {
        Samples v;
        if (system->read(v))
          frames.emplace(0, v);
        return 2;
      }
    }
    return 0;
  }
};
} // namespace riox::side
