#pragma once
#include "core.hpp"
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#include <system_error>
#include <memory>
#else
#include <cerrno>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#else
extern char **environ;
#endif
#endif

namespace riox {
#ifdef _WIN32
struct NetworkExited : LocalUnavailable {
  DWORD code;
  explicit NetworkExited(DWORD value) : code(value) {}
};
struct CloseProcess {
  void operator()(HANDLE h) const { CloseHandle(h); }
};
using StartupHandle = std::unique_ptr<void, CloseProcess>;
#else
struct StartupHandle {};
#endif
// Called only by the GUI's background device refresh. The shared service
// belongs to the user session, not to the window sharing subprocesses.
inline bool startNetwork(const std::filesystem::path &directory,
                         StartupHandle &process) {
  if (!directory.is_absolute())
    return false;
#ifdef _WIN32
  auto program = directory / L"srvxd.exe";
  auto command = L"\"" + program.wstring() + L"\" --prefer-pair-port";
  PROCESS_INFORMATION pi{};
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE,
                      CREATE_NO_WINDOW, nullptr, directory.c_str(), &si, &pi))
    throw std::system_error(int(GetLastError()), std::system_category());
  CloseHandle(pi.hThread);
  process.reset(pi.hProcess);
#else
  auto program = directory / "srvxd";
  posix_spawn_file_actions_t io;
  if (posix_spawn_file_actions_init(&io))
    return false;
  int error = 0;
  for (int fd = 0; fd <= 2 && !error; ++fd)
    error = posix_spawn_file_actions_addopen(&io, fd, "/dev/null",
                                             fd ? O_WRONLY : O_RDONLY, 0);
#if defined(__linux__) && defined(__GLIBC__)
#if __GLIBC_PREREQ(2, 34)
  if (!error)
    error = posix_spawn_file_actions_addclosefrom_np(&io, 3);
#endif
#endif
  posix_spawnattr_t attr;
  if (posix_spawnattr_init(&attr)) {
    posix_spawn_file_actions_destroy(&io);
    return false;
  }
  short flags = POSIX_SPAWN_SETPGROUP;
#ifdef __APPLE__
  flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;
  auto env = *_NSGetEnviron();
#else
  auto env = environ;
#endif
  if (!error)
    error = posix_spawnattr_setflags(&attr, flags);
  if (!error)
    error = posix_spawnattr_setpgroup(&attr, 0);
  pid_t pid;
  char prefer[] = "--prefer-pair-port";
  char *args[] = {const_cast<char *>(program.c_str()), prefer, nullptr};
  if (!error)
    error = posix_spawn(&pid, program.c_str(), &io, &attr, args, env);
  posix_spawnattr_destroy(&attr);
  posix_spawn_file_actions_destroy(&io);
  if (error)
    return false;
  std::thread([pid] {
    while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {
    }
  }).detach();
#endif
  return true;
}

inline Items networkDevices(const std::filesystem::path &directory,
                            std::set<std::string> *online) {
  using namespace std::chrono_literals;
  static std::mutex gate;
  std::lock_guard guard(gate);
  try {
    return devices(online);
  } catch (const LocalUnavailable &) {
    // A caller explicitly selecting a workspace owns its lifecycle.
    auto endpoint = std::getenv("SRVX_ENDPOINT");
    if (endpoint && *endpoint)
      throw;
  }
  // A second application can win the daemon's instance lock. Always
  // reconnect to the endpoint, regardless of which process started it.
  StartupHandle process;
  if (!startNetwork(directory, process))
    throw LocalUnavailable();
#ifdef _WIN32
  constexpr int attempts = 86;
#else
  constexpr int attempts = 42;
#endif
  for (int i = 0; i < attempts; ++i) {
    std::this_thread::sleep_for(i < 6 ? 30ms : 125ms);
    try {
      return devices(online);
    } catch (const LocalUnavailable &) {
#ifdef _WIN32
      DWORD code = 0;
      if (WaitForSingleObject(process.get(), 0) == WAIT_OBJECT_0 &&
          GetExitCodeProcess(process.get(), &code)) {
        // Another instance may still be publishing its local endpoint.
        if (code != 20 || i + 1 == attempts)
          throw NetworkExited(code);
      }
#endif
    }
  }
  throw LocalUnavailable();
}
} // namespace riox
