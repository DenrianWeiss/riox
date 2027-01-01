#pragma once
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string>
#include <set>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
namespace riox {
// A portal restore token is single-use. Store it separately from preferences,
// scoped to this desktop, endpoint and the exact set of authorized viewers.
class PortalRestore {
  std::string path, scope;
public:
  explicit PortalRestore(const std::set<std::string> &peers) {
    if (peers.empty()) return;
    std::string key;
    for (auto env : {"XDG_CURRENT_DESKTOP","SRVX_ENDPOINT"}) {
      if (auto value=g_getenv(env)) key += value;
      key += '\0';
    }
    for (auto &peer : peers) key += peer + '\0';
    auto hash = g_compute_checksum_for_data(G_CHECKSUM_SHA256,
        reinterpret_cast<const guchar *>(key.data()), key.size());
    scope = std::string(hash) + "\n";
    g_free(hash);
    auto dir = std::string(g_get_user_state_dir()) + "/cirnobox/riox";
    struct stat st{};
    if (g_mkdir_with_parents(dir.c_str(),0700) == 0 && !lstat(dir.c_str(),&st)
        && S_ISDIR(st.st_mode) && st.st_uid==geteuid() && !(st.st_mode & 0077))
      path = dir + "/restore";
  }
  std::string take() const {
    if (path.empty()) return {};
    int fd = open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if (fd<0) return {};
    struct stat st{};
    std::string data;
    if (!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_uid==geteuid() &&
        !(st.st_mode&0077) && st.st_size>0 && st.st_size<=8192 && !unlink(path.c_str())) {
      data.resize(st.st_size);
      if (read(fd,data.data(),data.size())!=st.st_size) data.clear();
    }
    close(fd);
    if (data.rfind(scope,0)!=0 || !g_utf8_validate(data.data(),data.size(),nullptr))
      return {};
    return data.substr(scope.size());
  }
  void save(const char *token) const {
    if (path.empty() || !token || !*token || strlen(token)>8000) return;
    auto data = scope + token;
    g_file_set_contents_full(path.c_str(),data.data(),data.size(),
                             G_FILE_SET_CONTENTS_CONSISTENT,0600,nullptr);
  }
};
}
