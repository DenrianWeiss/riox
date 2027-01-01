#include "../media/portal_identity.hpp"
#include <iostream>
#include "../media/portal_restore.hpp"
#include <filesystem>

using namespace riox::wayland;
int main() {
  char state[] = "/tmp/riox-portal-XXXXXX";
  if (!mkdtemp(state) || !g_setenv("XDG_STATE_HOME", state, TRUE)) return 1;
  riox::PortalRestore original({"first"});
  original.save("selection");
  auto path = std::string(state) + "/cirnobox/riox/restore";
  struct stat st{};
  if (stat(path.c_str(), &st) || (st.st_mode & 0777) != 0600 ||
      original.take() != "selection" || !original.take().empty()) return 1;
  original.save("selection");
  if (!riox::PortalRestore({"first", "second"}).take().empty()) return 1;
  original.save("selection");
  if (chmod(path.c_str(), 0644) || !original.take().empty()) return 1;
  std::filesystem::remove_all(state);
  GVariantBuilder props;
  g_variant_builder_init(&props, G_VARIANT_TYPE_VARDICT);
  g_variant_builder_add(&props, "{sv}", "id", g_variant_new_string("org.fake.Shell"));
  g_variant_builder_add(&props, "{sv}", "mapping_id", g_variant_new_string("org.fake.Other"));
  g_variant_builder_add(&props, "{sv}", "pipewire-serial", g_variant_new_uint64(9999999999ULL));
  auto value = g_variant_ref_sink(g_variant_builder_end(&props));
  StreamIdentity blocked;
  blocked.streamName("kwin-screencast-org.cirnobox.Riox.Remote.s123.a456.desktop");
  blocked.streamName("kwin-screencast-editor");
  if (!blocked.internal || !blocked.conflict || !blocked.app().empty()) return 11;
  StreamIdentity stream;
  stream.fromPortal(value);
  g_variant_unref(value);
  stream.streamName("meta-screen-cast-src");
  if (stream.internal || !stream.app().empty() || stream.anonymous(10) == stream.anonymous(11) ||
      stream.matches("10") || stream.matches(nullptr) || !stream.matches("9999999999"))
    return 1;
  stream.streamName("kwin-screencast-/usr/share/applications/org.kde.kate.desktop");
  if (stream.app() != "org.kde.kate") return 2;
  stream.streamName("kwin-screencast-org.kde.kate");
  if (stream.app() != "org.kde.kate") return 3;
  stream.streamName("kwin-screencast-org.kde.konsole");
  if (!stream.app().empty()) return 4;
  for (auto bad : {"", ".desktop", "wrong/dir.desktop", "foo\n", "x.png/../foo",
                   "/home/user/window-title", "../a.desktop", ".hidden", "a\\b"})
    if (!desktopId(bad).empty()) return 5;
  g_variant_builder_init(&props, G_VARIANT_TYPE_VARDICT);
  g_variant_builder_add(&props, "{sv}", "app_id", g_variant_new_string("org.gnome.TextEditor"));
  g_variant_builder_add(&props, "{sv}", "app-id", g_variant_new_uint32(2));
  value = g_variant_ref_sink(g_variant_builder_end(&props));
  StreamIdentity backend;
  backend.fromPortal(value);
  g_variant_unref(value);
  if (backend.app() != "org.gnome.TextEditor" || !backend.matches(nullptr)) return 6;
  backend.streamName("kwin-screencast-different");
  if (!backend.app().empty()) return 7;
  std::cout << "Wayland identities, serial matching and anonymous grouping OK\n";
}
