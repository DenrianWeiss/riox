#pragma once
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace riox {
using Items = std::map<std::string, std::string>;
// Built-in exclusions apply before user publication rules and manual launch.
bool internalApp(const std::string &id);
bool systemTool(const std::string &id, const std::string &name);
bool maintenanceApp(const std::string &id, const std::string &name);
bool mappedApp(const std::string &id, const std::string &name);
struct Policy {
  std::set<std::string> trusted, denied, selected;
  bool onlySelected = false;
  bool publishes(const std::string &id) const;
};
Items localApps();
void startLocal(const std::string &id);
using Result = std::vector<std::string>;
using Catalog = std::function<Items()>;
using Start = std::function<void(const std::string &)>;
Result dispatch(const Policy &, const std::string &peer,
                const std::string &request, const Catalog &, const Start &);
struct LocalUnavailable : std::runtime_error {
  LocalUnavailable() : std::runtime_error("暂时无法连接本机网络，请稍后刷新") {}
};
Items devices();
Items devices(std::set<std::string> *online);
// Each icon is a fixed-size premultiplied BGRA tile, keyed by published ID.
using Artwork = std::function<Items(const Policy &)>;
constexpr int artworkSide = 128, artworkBytes = artworkSide * artworkSide * 4;
using IconSet = std::shared_ptr<const Items>;
IconSet cachedIcons(const std::string &peer, const Items &apps);
Items remoteIcons(const std::string &peer);
Items remoteApps(const std::string &peer);
void launch(const std::string &peer, const std::string &id);
using Browser =
    std::function<Items(const std::string &, const std::string &, bool)>;
Items browse(const std::string &peer, const std::string &token = {});
void openEntry(const std::string &peer, const std::string &token);
void serve(const Policy &, const Catalog &, const Start &,
           const Browser &browser = {}, const Artwork &artwork = {});
} // namespace riox
