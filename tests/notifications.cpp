#include "../apps/notifications/sync.hpp"
#include <iostream>
#include <atomic>
#undef NDEBUG
#include <cassert>
namespace notices {
std::atomic<int> shown{0}, removed{0}, dismissed{0};
S last;
int historyCalls = 0;
fs::path folder() { return fs::path(std::getenv("RIOX_NOTICE_TEST_HOME")); }
S protect(const S &data, bool) {
  ++historyCalls;
  return data;
} // Only synthetic fixtures, not platform storage.
void display(const S &tag, const S &, const Note &note) {
  if (note.title == "测试标题") {
    last = tag;
    shown++;
  }
}
void withdraw(const S &) { removed++; }
void dismissLocal(const Note &) { dismissed++; }
void activate(const S &, const Note &) {}
} // namespace notices
int main(int argc, char **argv) {
  using namespace notices;
  if (!getenv("RIOX_NOTICE_TEST_HOME"))
    return 2;
  auto &a = engine();
  Snapshot sample = {{"1", {"", "Calendar", "测试标题", "Meeting at 9"}}};
  if (argc == 2) {
    a.prefs.days = 0;
    a.prefs.send = S(argv[1]) == "a";
    auto members = riox::devices();
    if (members.size() != 1)
      return 3;
    a.prefs.paired.insert(members.begin()->first);
    if (a.prefs.send) {
      for (int i = 0; i < 12; i++)
        sample["bulk" + std::to_string(i)] = {"", "Calendar", "bulk",
                                              S(7100, 'x')};
      a.collect(sample);
    }
    a.start();
    for (int i = 0; i < 240; i++) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      if (a.prefs.send && dismissed) {
        a.collect({});
        std::this_thread::sleep_for(std::chrono::seconds(5));
        return 0;
      }
      if (!a.prefs.send && shown == 1) {
        if (removed)
          return 0;
        a.closed(last);
      }
    }
    return 4;
  }
  auto config = a.prefs;
  config.send = true;
  config.paired = {"b"};
  a.configure(config);
  Engine b;
  b.online.insert("a");
  b.prefs.paired = {"a"};
  a.peers["b"] = "B";
  b.peers["a"] = "A";
  a.collect(sample);
  assert(a.answer("unknown", pack(S{})).empty());
  auto sync = [&] {
    auto req = b.request("a");
    b.update("a", a.answer("b", req));
  };
  sync();
  sync();
  assert(shown == 1);
  int opened = 0;
  a.openLocal = [&](const S &peer, const S &source) {
    assert(peer == "b" && source == "1");
    ++opened;
  };
  b.clicked(last);
  sync();
  sync();
  assert(opened == 1 && !dismissed);
  a.answer("b", pack(S{}) + pack("!" + randomID()));
  assert(opened == 1);
  b.online.clear();
  b.clicked(last);
  sync();
  assert(opened == 1);
  b.online.insert("a");
  assert(a.appChoices() == IDs{"Calendar"});
  assert(b.appChoices().empty()); // Remote sources are never suggested.
  assert(b.history("测试").size() == 2 && b.history("meeting").size() == 2);
  b.erase({b.history()[0].key});
  assert(b.history().size() == 1 && !dismissed);
  b.erase({}, true);
  assert(b.history().empty() && !dismissed);
  const auto beforeClear = historyCalls;
  b.prefs.clear = false;
  b.closed(last);
  sync();
  assert(!dismissed);
  b.prefs.clear = true;
  b.online.clear();
  b.closed(last);
  sync();
  assert(!dismissed);
  b.online.insert("a");
  b.closed(last);
  sync();
  assert(dismissed == 1);
  b.closed(last);
  sync();
  assert(dismissed == 1);
  assert(historyCalls == beforeClear && shown == 1);
  auto stale = last;
  sample["1"].title = "replacement";
  a.collect(sample);
  b.closed(stale);
  sync();
  assert(dismissed == 1 && removed == 1);
  b.prefs.muted.insert("a");
  assert(b.request("a").empty());
  a.collect({});
  assert(a.local.empty());
  Engine c;
  c.setup();
  assert(c.prefs.setup && c.prefs.send && c.prefs.paired == IDs{"b"});
  auto count = c.history().size();
  c.membership({});
  assert(c.prefs.paired.empty() && c.history().size() == count);
  bool invalid = false;
  try {
    b.update("a", "9999999:abc");
  } catch (const std::invalid_argument &) {
    invalid = true;
  }
  assert(invalid);
  assert(appName("  日历  ") == "日历" && appName("a\nb").empty());
  assert(appName(S(513, 'a')).empty());
  IDs oldNames{"Calendar", "旧应用"};
  assert(a.saveBlocked(oldNames));
  a.collect(sample);
  assert(a.local.empty());
  Engine restored;
  restored.setup();
  assert(restored.appChoices() == oldNames && restored.prefs.send);
  assert(!restored.saveBlocked({S(65536, 'x')}));
  assert(restored.prefs.blocked == oldNames);
  assert(restored.saveBlocked({"旧应用"}));
  restored.collect(sample);
  assert(restored.local.size() == 1 && restored.appChoices() == oldNames);
  Engine grants;
  grants.prefs.paired.insert("previous");
  grants.prefs.receive = false;
  grants.pair("new", true);
  grants.pair("restricted", false);
  grants.configure(grants.prefs);
  Engine reload;
  reload.setup();
  assert(reload.prefs.send && reload.prefs.listens("new"));
  assert(!reload.prefs.listens("previous") && !reload.prefs.listens("restricted"));
  reload.peers = {{"new","A"},{"previous","B"},{"restricted","C"}};
  reload.collect(sample);
  for (S id : {"previous","restricted"})
    assert(reload.answer(id,pack(S{})) == pack(reload.version));
  assert(reload.answer("new",pack(S{})).size() > pack(reload.version).size());
  reload.prefs.send = false;
  reload.pair("new", true);
  assert(!reload.prefs.send);
  std::cout << "scope, search, clear, replacement, malformed frames and "
               "settings passed\n";
}
