#pragma once
#include <atomic>
#include <memory>
#include <map>
#include <string>
#include <mutex>
#include <vector>
namespace riox {
struct Sync {
  std::atomic<bool> enabled{false}, clipboard{true}, audio{true},
      muteSource{true}, focused{false}, available{false};
  std::atomic<bool> allowSystemAudio{true};
  std::atomic<int64_t> videoOffset{0};
  std::atomic<uint64_t> exchange{0};
  std::atomic<uint64_t> offered{0}, applied{0}, ack{0};
  std::atomic<bool> fetch{false}, cancel{false}, remoteFetch{false};
  std::atomic<int> peak{0};
  std::atomic<int> volume{100}, codec{0}, playing{0}, scope{0}, progress{-1};
  std::atomic<uint64_t> pending{0}, threshold{1024ull * 1024 * 1024};
  std::mutex mutex;
  std::map<uint32_t, std::string> apps;
  std::map<uint32_t, int> gains;
  std::string status;
  void message(std::string s) {
    std::lock_guard l(mutex);
    status = std::move(s);
  }
  void focus(bool);
  static std::atomic<bool> global;
  static std::atomic<unsigned> historyCount, historyMiB;
  static std::vector<std::string> history();
  static void restore(unsigned);
};
} // namespace riox
