#include "appdirs.hpp"
#include <algorithm>
#include <memory>
#ifdef _WIN32
#include <windows.h>
#endif
namespace riox {
namespace {
struct Entry {
  fs::path root, path;
  bool folder;
};
struct Session {
  // IDs only refer to entries returned to this device. Paths never come from
  // the wire.
  std::map<std::string, Entry> entries;
  uint64_t sequence = 0;
};
bool permittedPath(const Entry &e) {
  auto dir = e.path;
  for (;;) {
    std::error_code ec;
    if (fs::is_symlink(dir, ec) || ec)
      return false;
#ifdef _WIN32
    auto attr = GetFileAttributesW(dir.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES ||
        (attr & FILE_ATTRIBUTE_REPARSE_POINT))
      return false;
#endif
    if (dir == e.root)
      return true;
    if (dir.empty() || dir == dir.parent_path())
      return false;
    dir = dir.parent_path();
  }
}
bool program(const fs::path &p, const Policy &policy) {
  std::error_code ec;
#ifdef __APPLE__
  if (p.extension() != ".app" || !fs::is_directory(p, ec))
    return false;
#else
  if (!fs::is_regular_file(p, ec))
    return false;
#ifdef _WIN32
  if (_wcsicmp(p.extension().c_str(), L".exe"))
    return false;
#endif
#endif
  auto alias = appIdentity(p);
  if (alias.empty() || internalApp(alias) || internalApp(p.filename().u8string()) ||
      mappedApp(alias, p.filename().u8string()))
    return false;
  auto matches = [&](const std::set<std::string> &ids) {
    if (ids.count(alias) || ids.count(p.u8string()) ||
        ids.count(p.filename().u8string()))
      return true;
    for (const auto &v : ids) {
      auto path = fs::u8path(v);
      if (path.is_absolute() && fs::equivalent(path, p, ec))
        return true;
    }
    return false;
  };
  return !matches(policy.denied) &&
         (!policy.onlySelected || matches(policy.selected));
}
Roots systemRoots() {
#ifdef _WIN32
  Roots roots;
  auto mask = GetLogicalDrives();
  for (int i = 0; i < 26; i++)
    if (mask & (1u << i)) {
      std::wstring drive = L"A:\\";
      drive[0] += i;
      auto type = GetDriveTypeW(drive.c_str());
      if (type == DRIVE_FIXED || type == DRIVE_REMOVABLE)
        roots.emplace_back(drive);
    }
  return roots;
#else
  return {"/"};
#endif
}
} // namespace
Browser programBrowser(const Policy &policy, Roots roots) {
  if (roots.empty())
    roots = systemRoots();
  for (auto &dir : roots) {
    if (!dir.is_absolute())
      throw std::invalid_argument("expected absolute application directory");
    dir = fs::canonical(dir);
    if (!fs::is_directory(dir))
      throw std::invalid_argument("not a directory");
  }
  return [roots, policy, sessions = std::map<std::string, Session>{}](
             const std::string &peer, const std::string &id,
             bool run) mutable -> Items {
    if (!policy.trusted.count(peer))
      throw std::runtime_error("permission denied");
    auto &s = sessions[peer];
    Items rows;
    auto add = [&](Entry item, std::string name) {
      if (name.empty() || name.size() > 2048 ||
          std::any_of(name.begin(), name.end(),
                      [](unsigned char c) { return c < 32 || c == 127; }))
        return;
      if (rows.size() >= 4096)
        throw std::runtime_error("too many entries");
      auto token =
          std::string(item.folder ? "d" : "a") + std::to_string(++s.sequence);
      rows[token] = name;
      s.entries.emplace(token, std::move(item));
    };
    if (id.empty() && !run) {
      s.entries.clear();
      for (auto &dir : roots)
        add({dir, dir, true}, dir.u8string());
      return rows;
    }
    auto found = s.entries.find(id);
    if (found == s.entries.end() || run == found->second.folder)
      throw std::runtime_error("refresh directory");
    auto entry = found->second;
    if (!permittedPath(entry))
      throw std::runtime_error("unavailable");
    if (run) {
      if (!program(entry.path, policy))
        throw std::runtime_error("not published");
      openProgram(entry.path);
      return rows;
    }
    // Keep only ancestors and this listing, even after extensive browsing.
    for (auto it = s.entries.begin(); it != s.entries.end();) {
      auto rel = entry.path.lexically_relative(it->second.path);
      if (!it->second.folder || rel.empty() || *rel.begin() == "..")
        it = s.entries.erase(it);
      else
        ++it;
    }
    for (auto &file : fs::directory_iterator(entry.path)) {
      auto &p = file.path();
      Entry item{entry.root, p, false};
      std::error_code ec;
      if (!permittedPath(item))
        continue;
      item.folder = file.is_directory(ec);
#ifdef __APPLE__
      if (p.extension() == ".app")
        item.folder = false;
#endif
      if (item.folder || program(p, policy))
        add(item, p.filename().u8string());
    }
    return rows;
  };
}
void serveApps(const Policy &policy, const Roots &roots) {
  Artwork icons;
  extern Items localIcons(const Policy &);
  icons = localIcons;
  serve(policy, localApps, startLocal, programBrowser(policy, roots), icons);
}
} // namespace riox
