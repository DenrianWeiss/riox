#include "publisher.hpp"
#include "core.hpp"
#include "appdirs.hpp"
#include <iostream>
#ifdef __APPLE__
#include <thread>
#include <cstdlib>
#include <unistd.h>
#endif

static int run(int argc, char **argv) try {
  using namespace riox;
#ifdef __APPLE__
  if (std::getenv("RIOX_WATCH_STDIN")) {
    unsetenv("RIOX_WATCH_STDIN");
    std::thread([] {
      char b;
      while (read(STDIN_FILENO, &b, 1) > 0) {
      }
      std::_Exit(0);
    }).detach();
  }
#endif
  auto print = [](const Items &items) {
    for (auto &[id, name] : items)
      std::cout << id << "\t" << name << "\n";
  };
  std::string cmd = argc > 1 ? argv[1] : "";
  if (cmd == "share" || cmd == "windows"
#ifdef __linux__
      || cmd == "virtual"
#endif
  )
    runPublisher(argc, argv);
  else if (cmd == "devices" && argc == 2)
    print(devices());
  else if (cmd == "local" && argc == 2)
    print(localApps());
  else if (cmd == "list" && argc == 3)
    print(remoteApps(argv[2]));
  else if (cmd == "browse" && (argc == 3 || argc == 4))
    print(browse(argv[2], argc == 4 ? argv[3] : ""));
  else if (cmd == "open-entry" && argc == 4)
    openEntry(argv[2], argv[3]);
  else if (cmd == "launch" && argc == 4)
    launch(argv[2], argv[3]);
  else if (cmd == "serve") {
    Policy policy;
    Roots roots;
    for (int i = 2; i < argc; i++) {
      std::string option = argv[i];
      if (option == "--only") {
        policy.onlySelected = true;
        continue;
      }
      if (++i >= argc)
        throw std::invalid_argument("missing ID");
      if (option == "--app-dir")
        roots.push_back(fs::u8path(argv[i]));
      else if (option == "--trust")
        policy.trusted.insert(argv[i]);
      else if (option == "--deny")
        policy.denied.insert(argv[i]);
      else if (option == "--publish") {
        policy.onlySelected = true;
        policy.selected.insert(argv[i]);
      } else
        throw std::invalid_argument("unknown option");
    }
    serveApps(policy, roots);
  } else {
#ifdef __linux__
    std::cerr
        << "rioxd virtual --trust DEVICE [--backend auto|x11|wayland] [--socket NAME] [--size WIDTHxHEIGHT] "
           "[--full-output] [--allow-launch] [--app-dir DIR]\n";
#endif
    std::cerr << "rioxd windows | share --trust DEVICE [--trust-view-only "
                 "DEVICE] [--view-only] [--codec "
                 "auto|zstd|h264|pyrowave] [--deny-title TEXT] [--deny-process "
                 "NAME] [--deny-window ID] | devices | local | list DEVICE | "
                 "launch DEVICE APP | "
                 "serve --trust DEVICE [--app-dir DIR] [--deny APP] [--only] "
                 "[--publish APP]\n";
    return 2;
  }
  return 0;
} catch (const std::exception &err) {
  std::cerr << "rioxd: " << err.what() << "\n";
  return 1;
}

#ifdef _WIN32
#include <windows.h>
int wmain(int argc, wchar_t **wide) {
  std::vector<std::string> args(argc);
  std::vector<char *> argv(argc);
  for (int i = 0; i < argc; ++i) {
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide[i], -1,
                                nullptr, 0, nullptr, nullptr);
    if (n <= 0)
      return 2;
    args[i].resize(n);
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide[i], -1,
                             args[i].data(), n, nullptr, nullptr))
      return 2;
    argv[i] = args[i].data();
  }
  return run(argc, argv.data());
}
#else
int main(int argc, char **argv) { return run(argc, argv); }
#endif
