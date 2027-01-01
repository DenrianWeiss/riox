// Manual integration probe. Only the test child is eligible for capture.
// No system fallback, volume changes, recorded files or second playback.
#include "audio_routes.hpp"
#include <cmath>
#include <iostream>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#include <sys/wait.h>
#include <spawn.h>
extern char **environ;
#endif
using namespace riox::side;
static bool toneChild(char *exePath, char *file = nullptr,
                      std::function<void()> callback = {}) {
#ifdef _WIN32
  wchar_t name[32768]{};
  GetModuleFileNameW(nullptr, name, 32768);
  std::wstring command = L"\"" + std::wstring(name) + L"\" tone";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(name, command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                      nullptr, &si, &pi))
    return false;
  CloseHandle(pi.hThread);
#else
  pid_t child;
  char arg[] = "tone";
  char *cmd[] = {exePath, arg, nullptr};
  if (file) {
    char exe[] = "/usr/bin/afplay";
    char *play[] = {exe, file, nullptr};
    if (posix_spawn(&child, exe, nullptr, nullptr, play, environ))
      return false;
  } else if (posix_spawn(&child, exePath, nullptr, nullptr, cmd, environ))
    return false;
#endif
  if (callback)
    callback();
#ifdef _WIN32
  WaitForSingleObject(pi.hProcess, 4000);
  CloseHandle(pi.hProcess);
#else
  waitpid(child, nullptr, 0);
#endif
  return true;
}
namespace riox {
srvx_client *openMediaClient();
}
static int remote(const std::string &prefix, bool host, uint32_t root,
                  char *exe) {
  std::string peer;
  for (auto &[id, name] : riox::devices())
    if (prefix.size() >= 8 && id.find(prefix) == 0) {
      if (!peer.empty())
        return 7;
      peer = id;
    }
  if (peer.empty())
    return 8;
  std::unique_ptr<srvx_client, decltype(&srvx_client_close)> client(
      riox::openMediaClient(), srvx_client_close);
  auto type = "riox.test.audio.live";
  srvx_channel *raw = nullptr;
  if (host) {
    uint32_t num = 1;
    if (srvx_service_register(client.get(), type, "test", num, &num) ||
        srvx_service_allow(client.get(), type, num, peer.c_str(), 1))
      return 9;
    std::cout << "ready" << std::endl;
    for (int i = 0; i < 60 && !raw; i++) {
      if (!srvx_channel_accept(client.get(), type, num, 500, &raw))
        break;
      if (std::string(srvx_error_code()) != "TIMEOUT") {
        std::cerr << srvx_error_code() << " " << srvx_error_message()
                  << std::endl;
        return 10;
      }
    }
    if (!raw)
      return 10;
  } else {
    for (int i = 0; i < 20 && !raw; ++i) {
      if (!srvx_channel_open(client.get(), peer.c_str(), type, 1, "stream",
                             &raw))
        break;
      std::this_thread::sleep_for(500ms);
    }
    if (!raw) {
      std::cerr << srvx_error_code() << " " << srvx_error_message()
                << std::endl;
      return 11;
    }
  }
  std::unique_ptr<srvx_channel, decltype(&srvx_channel_close)> channel(
      raw, srvx_channel_close);
  if (peer != srvx_channel_peer(raw))
    return 12;
  auto cfg = std::make_shared<riox::Sync>();
  cfg->apps = {{root, "test"}};
  cfg->allowSystemAudio = false;
  cfg->muteSource = false;
  cfg->codec = 3;
  cfg->volume = 0;
  cfg->enabled = true;
  Session session{cfg, peer, host};
  session.active = true;
  Pipe pipe{raw, session};
  std::cout << srvx_channel_transport(raw) << std::endl;
  std::thread worker([&] {
    try {
      audioLoop(pipe);
    } catch (const std::exception &e) {
      if (!host && session.ok())
        std::cerr << e.what() << std::endl;
    }
    session.live = false;
  });
  if (host) {
    std::this_thread::sleep_for(4600ms);
    for (int i = 0; i < 2 && session.ok(); i++) {
      if (!toneChild(exe))
        break;
      std::this_thread::sleep_for(1800ms);
    }
  }
  int rounds = 0, stops = 0, peak = 0;
  bool playing = false, unexpected = false;
  auto start = Clock::now();
  while (!host && session.ok() && Clock::now() - start < 17s) {
    if (cfg->scope == 2 || (cfg->scope && Clock::now() - start < 4s))
      unexpected = true;
    if (cfg->scope == 1 && cfg->peak > 12) {
      peak = std::max(peak, cfg->peak.load());
      if (!playing) {
        ++rounds;
        playing = true;
      }
    } else if (!cfg->scope && playing) {
      playing = false;
      ++stops;
    }
    if (stops == 2)
      break;
    std::this_thread::sleep_for(20ms);
  }
  cfg->enabled = false;
  worker.join();
  if (host) {
    srvx_service_release(client.get(), type, "test");
    return 0;
  }
  std::cout << "rounds=" << rounds << " stops=" << stops << " peak=" << peak
            << " unexpectedScope=" << unexpected << std::endl;
  return !unexpected && rounds == 2 && stops == 2 ? 0 : 13;
}

int main(int argc, char **argv) {
  if (argc == 2 && std::string(argv[1]) == "tone") {
    Samples block;
    for (int i = 0; i < 960; ++i)
      block[2 * i] = block[2 * i + 1] =
          int16_t(640 * sin(i * 6.283185307179586 / 96));
    auto output = player();
    if (!output)
      return 3;
    auto start = Clock::now();
    for (int i = 0; i < 140; i++) {
      output->write(block);
      std::this_thread::sleep_until(start + (i + 1) * 20ms);
    }
    return 0;
  }
#ifdef _WIN32
  const auto root = GetCurrentProcessId();
#else
  const auto root = getpid();
#endif
  if (argc == 3 &&
      (std::string(argv[1]) == "send" || std::string(argv[1]) == "receive"))
    return remote(argv[2], std::string(argv[1]) == "send", root, argv[0]);
  AudioRoutes routes;
  AudioApps apps{{uint32_t(root), "Riox test"}};
  int prompts = 0, starts = 0;
  auto check = [&](int ms) {
    auto until = Clock::now() + std::chrono::milliseconds(ms);
    int blocks = 0, total = 0, peak = 0;
    std::map<uint32_t, Samples> frames;
    SoundCodec codec;
    while (Clock::now() < until) {
      int scope = routes.tick(
          apps, false, true, Clock::now(), activeOutputs,
          [&](AudioSource target, bool mute) {
            if (!target.first || mute)
              throw std::runtime_error("unexpected scope");
            auto input = openAudio(target, mute);
            ++starts;
            std::cout << "track owner=" << root << " pid=" << target.first
                      << " stream=" << target.second << " open=" << bool(input)
                      << std::endl;
            return input;
          },
          [&] {
            ++prompts;
            return false;
          },
          frames);
      if (scope == 2)
        return -1;
      for (auto &[id, v] : frames) {
        if (id != root)
          return -2;
        ++total;
        peak = std::max(peak, int(*std::max_element(v.begin(), v.end())));
        auto decoded = codec.decode(codec.encode(v, 3), 3);
        if (*std::max_element(decoded.begin(), decoded.end()) > 12)
          ++blocks;
      }
      std::this_thread::sleep_for(20ms);
    }
    std::cout << " frames=" << total << " peak=" << peak << std::endl;
    return blocks;
  };
  if (check(4600) || prompts || starts)
    return 4;
  std::cout << "idle OK" << std::endl;
  bool passed = true;
  for (int round = 0; round < 2; ++round) {
    int blocks = 0;
    if (!toneChild(argv[0], argc == 2 ? argv[1] : nullptr,
                   [&] { blocks = check(3500); }))
      return 5;
    bool idle = activeOutputs(apps).empty() && check(700) == 0;
    std::cout << "round=" << round + 1 << " nonzero Opus blocks=" << blocks
              << " stopped=" << idle << " prompts=" << prompts << std::endl;
    if (blocks < 5 || !idle || prompts)
      passed = false;
  }
  return passed ? 0 : 6;
}
