#include "fusion.hpp"
#include <dlfcn.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>
#include <unistd.h>
#include <filesystem>
#include <cstring>
#include <iostream>
#include "x11_session.hpp"
#include <algorithm>
namespace riox {
// Load only from the installed daemon directory. Keep modules resident for
// the lifetime of their vtables, event callbacks and clipboard hooks.
template <typename Factory>
static Factory loadBackend(const char *file, const char *symbol,
                           const char *feature) {
  auto path =
      std::filesystem::read_symlink("/proc/self/exe").parent_path() / file;
  auto handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
  auto entry = handle ? dlsym(handle, symbol) : nullptr;
  if (!entry) {
    const char *error = dlerror();
    throw std::runtime_error(std::string(feature) +
                             "不可用，请检查模块及运行库 " +
                             (error ? error : file));
  }
  return reinterpret_cast<Factory>(entry);
}
#ifdef RIOX_VIRTUAL
std::unique_ptr<Desktop> virtualDesktop(std::string socket, int width,
                                        int height, bool full) {
  static auto create = loadBackend<Desktop *(*)(const char *, int, int, bool)>(
      "riox-virtual.so", "riox_virtual_v1", "独立虚拟会话");
  return std::unique_ptr<Desktop>(create(socket.c_str(), width, height, full));
}
#endif
namespace {
KeySym symbol(int k) {
  if (k >= 'A' && k <= 'Z')
    return k + 32;
  if (k >= '0' && k <= '9')
    return k;
  if (k >= 112 && k < 124)
    return XK_F1 + k - 112;
  static const std::map<int, KeySym> keys = {
      {8, XK_BackSpace},  {9, XK_Tab},        {13, XK_Return},
      {16, XK_Shift_L},   {17, XK_Control_L}, {18, XK_Alt_L},
      {27, XK_Escape},    {32, XK_space},     {33, XK_Page_Up},
      {34, XK_Page_Down}, {35, XK_End},       {36, XK_Home},
      {37, XK_Left},      {38, XK_Up},        {39, XK_Right},
      {40, XK_Down},      {45, XK_Insert},    {46, XK_Delete},
      {91, XK_Super_L},   {186, ';'},         {187, '='},
      {188, ','},         {189, '-'},         {190, '.'},
      {191, '/'},         {192, '`'},         {219, '['},
      {220, 92},          {221, ']'},         {222, 39}};
  auto it = keys.find(k);
  return it == keys.end() ? 0 : it->second;
}
thread_local bool xerror = false;
class XDesktop : public Desktop {
  Display *d = XOpenDisplay(nullptr);
  ::Window root;
  std::set<unsigned> held, buttons;
  std::set<::Window> redirects;
  bool xtest;
  bool offer = false, output = false;
  Window screen() const {
    return {Id(getpid()) << 32 | uint32_t(root),
            "X11",
            "X11 虚拟屏",
            unsigned(DisplayWidth(d, DefaultScreen(d))),
            unsigned(DisplayHeight(d, DefaultScreen(d))),
            "Xvfb"};
  }
  Atom atom(const char *name) { return XInternAtom(d, name, False); }
  std::vector<unsigned long> prop(::Window id, const char *key) {
    Atom type;
    int fmt;
    unsigned long n, after;
    unsigned char *ptr = nullptr;
    std::vector<unsigned long> out;
    if (XGetWindowProperty(
            d, id, atom(key), 0, !strcmp(key, "_NET_WM_ICON") ? 262144 : 8192,
            False, AnyPropertyType, &type, &fmt, &n, &after, &ptr) == Success &&
        ptr && fmt == 32)
      out.assign((unsigned long *)ptr, (unsigned long *)ptr + n);
    if (ptr)
      XFree(ptr);
    return out;
  }
  Window inspect(::Window id) {
    XWindowAttributes a{};
    if (!XGetWindowAttributes(d, id, &a) || a.map_state != IsViewable ||
        a.override_redirect || a.c_class != InputOutput)
      return {};
    auto types = prop(id, "_NET_WM_WINDOW_TYPE");
    if (!types.empty() && types.front() != atom("_NET_WM_WINDOW_TYPE_NORMAL") &&
        types.front() != atom("_NET_WM_WINDOW_TYPE_DIALOG"))
      return {};
    auto pid = prop(id, "_NET_WM_PID");
    if (pid.empty() || !pid[0] || pid[0] == unsigned(getpid()))
      return {};
    XClassHint hint{};
    if (!XGetClassHint(d, id, &hint))
      return {};
    std::string app = hint.res_class ? hint.res_class : "";
    bool internal = hint.res_name && internalApp(hint.res_name);
    if (hint.res_class)
      XFree(hint.res_class);
    if (hint.res_name)
      XFree(hint.res_name);
    if (app.empty() || internal || internalApp(app))
      return {};
    std::error_code ec;
    auto exe = std::filesystem::read_symlink(
                   "/proc/" + std::to_string(pid.front()) + "/exe", ec)
                   .filename()
                   .string();
    if (ec || internalApp(exe))
      return {};
    std::string title;
    XTextProperty t{};
    if (XGetTextProperty(d, id, &t, atom("_NET_WM_NAME")) && t.value) {
      title.assign((char *)t.value, t.nitems);
      XFree(t.value);
    } else {
      char *s = nullptr;
      if (XFetchName(d, id, &s) && s) {
        title = s;
        XFree(s);
      }
    }
    return {Id(pid[0]) << 32 | uint32_t(id),
            app,
            title,
            unsigned(a.width),
            unsigned(a.height),
            exe};
  }
  // A root image cannot exclude individual windows. Suspend that surface
  // while a visible managed client fails the normal identity checks.
  bool safeOutput() {
    auto ids = prop(root, "_NET_CLIENT_LIST_STACKING");
    if (ids.empty())
      ids = prop(root, "_NET_CLIENT_LIST");
    for (auto id : ids) {
      XWindowAttributes a{};
      if (!XGetWindowAttributes(d, id, &a) || a.map_state != IsViewable)
        continue;
      auto w = inspect(id);
      if (!w.id || mappedApp(w.app, w.title))
        return false;
    }
    return true;
  }
  bool same(const Window &w) {
    if (output)
      return w.id == screen().id && safeOutput();
    auto t = inspect(uint32_t(w.id));
    return t.id == w.id && t.app == w.app && w.title == t.title &&
           w.width == t.width && w.height == t.height && w.process == t.process;
  }

public:
  bool offersOutput() const override { return offer; }
  void selectOutput(bool enable) override { output = enable && offer; }
  explicit XDesktop(bool full = false) : offer(full) {
    if (!d)
      throw std::runtime_error("X11 display unavailable");
    root = DefaultRootWindow(d);
    XSetErrorHandler([](Display *, XErrorEvent *) {
      xerror = true;
      return 0;
    });
    int a, b, c, e;
    if (!XCompositeQueryExtension(d, &a, &b))
      throw std::runtime_error("XComposite unavailable");
    xtest = XTestQueryExtension(d, &a, &b, &c, &e);
  }
  ~XDesktop() {
    reset();
    XCloseDisplay(d);
  }
  std::vector<Window> list() override {
    std::vector<Window> result;
    if (output) {
      if (safeOutput())
        result.push_back(screen());
      return result;
    }
    auto ids = prop(root, "_NET_CLIENT_LIST_STACKING");
    if (ids.empty())
      ids = prop(root, "_NET_CLIENT_LIST");
    for (auto id : ids) {
      auto w = inspect(id);
      if (w.id)
        result.push_back(w);
    }
    for (auto it = redirects.begin(); it != redirects.end();)
      if (std::find(ids.begin(), ids.end(), *it) == ids.end())
        it = redirects.erase(it);
      else
        ++it;
    return result;
  }
  Bytes icon(const Window &w) override {
    if (output)
      return {};
    auto data = prop(uint32_t(w.id), "_NET_WM_ICON");
    size_t best = 0;
    unsigned distance = ~0u;
    for (size_t i = 0; i + 2 <= data.size();) {
      auto x = data[i], y = data[i + 1];
      if (!x || !y || x > 2048 || y > 2048 || x * y > data.size() - i - 2)
        break;
      unsigned score = abs(int(x) - iconSide) + abs(int(y) - iconSide);
      if (score < distance) {
        best = i + 2;
        distance = score;
      }
      i += 2 + x * y;
    }
    if (!best)
      return desktopIcon(w.app);
    auto width = data[best - 2], height = data[best - 1];
    Bytes out(iconBytes);
    for (int y = 0; y < iconSide; y++)
      for (int x = 0; x < iconSide; x++) {
        uint32_t argb =
            data[best + (y * height / iconSide) * width + x * width / iconSide];
        auto dst = &out[(y * iconSide + x) * 4];
        dst[3] = argb >> 24;
        for (int k = 0; k < 3; k++)
          dst[k] = ((argb >> (8 * k)) & 255) * dst[3] / 255;
      }
    return out;
  }
  Image capture(const Window &w) override {
    if (!same(w))
      return {};
    ::Window id = uint32_t(w.id);
    if (!output && redirects.insert(id).second)
      XCompositeRedirectWindow(d, id, CompositeRedirectAutomatic);
    XSync(d, False);
    xerror = false;
    Pixmap p = output ? root : XCompositeNameWindowPixmap(d, id);
    XSync(d, False);
    if (xerror || !p)
      return {};
    XImage *im = XGetImage(d, p, 0, 0, w.width, w.height, AllPlanes, ZPixmap);
    if (!output)
      XFreePixmap(d, p);
    if (!im)
      return {};
    Image out{w.width, w.height, Bytes(w.width * w.height * 4)};
    for (unsigned y = 0; y < w.height; y++) {
      auto row = &out.bgra[y * w.width * 4];
      if (im->bits_per_pixel == 32 && im->byte_order == LSBFirst)
        memcpy(row, im->data + y * im->bytes_per_line, w.width * 4);
      else
        for (unsigned x = 0; x < w.width; x++) {
          auto px = XGetPixel(im, x, y);
          row[4 * x] = px;
          row[4 * x + 1] = px >> 8;
          row[4 * x + 2] = px >> 16;
        }
      for (unsigned x = 0; x < w.width; x++)
        row[x * 4 + 3] = 255;
    }
    XDestroyImage(im);
    return same(w) ? out : Image{};
  }
  bool canControl() const override { return xtest; }
  void discard(Id id) override {
    if (redirects.erase(uint32_t(id)))
      XCompositeUnredirectWindow(d, uint32_t(id), CompositeRedirectAutomatic);
  }
  void reset() override {
    for (auto k : held)
      XTestFakeKeyEvent(d, k, False, 0);
    for (auto b : buttons)
      XTestFakeButtonEvent(d, b, False, 0);
    held.clear();
    buttons.clear();
    XFlush(d);
  }
  bool input(const Window &w, const Input &e) override {
    if (!xtest || !same(w))
      return false;
    ::Window id = uint32_t(w.id);
    if (output && (e.action == Resize || e.action == Close))
      return false;
    if (e.action == Resize)
      XResizeWindow(d, id, e.x, e.y);
    else if (e.action == Close) {
      auto protocols = prop(id, "WM_PROTOCOLS");
      auto close = atom("WM_DELETE_WINDOW");
      if (std::find(protocols.begin(), protocols.end(), close) ==
          protocols.end())
        return false;
      XEvent msg{};
      msg.xclient.type = ClientMessage;
      msg.xclient.window = id;
      msg.xclient.message_type = atom("WM_PROTOCOLS");
      msg.xclient.format = 32;
      msg.xclient.data.l[0] = close;
      msg.xclient.data.l[1] = CurrentTime;
      XSendEvent(d, id, False, 0, &msg);
    } else {
      auto focus = prop(root, "_NET_ACTIVE_WINDOW");
      if (!output && (focus.empty() || focus[0] != id)) {
        if (e.action != Down)
          return false;
        XRaiseWindow(d, id);
        XSetInputFocus(d, id, RevertToParent, CurrentTime);
        XSync(d, False);
      }
      ::Window actual;
      int revert;
      XGetInputFocus(d, &actual, &revert);
      auto originalFocus = actual;
      for (int depth = 0; !output && actual != id && depth < 16; ++depth) {
        ::Window parent, r, *children = nullptr;
        unsigned count;
        if (actual == root || actual <= 1 ||
            !XQueryTree(d, actual, &r, &parent, &children, &count))
          return false;
        if (children)
          XFree(children);
        actual = parent;
      }
      if (!output && actual != id)
        return false;
      if (e.action == Commit) {
        // X11 has no commit-string event. Borrow an unassigned code briefly,
        // without using the clipboard or replacing an existing binding.
        int lo, hi, n = 0;
        XDisplayKeycodes(d, &lo, &hi);
        auto map = XGetKeyboardMapping(d, lo, hi - lo + 1, &n);
        if (!map)
          return false;
        if (!n) {
          XFree(map);
          return false;
        }
        int code = hi;
        for (; code >= lo; --code) {
          auto row = map + (code - lo) * n;
          if (std::all_of(row, row + n, [](auto x) { return x == NoSymbol; }))
            break;
        }
        XFree(map);
        if (code < lo)
          return false;
        KeySym sym = e.value <= 255 ? e.value : 0x1000000 | e.value;
        XChangeKeyboardMapping(d, code, 1, &sym, 1);
        XSync(d, False);
        usleep(10000);
        ::Window now;
        XGetInputFocus(d, &now, &revert);
        bool ok = now == originalFocus && same(w);
        if (ok) {
          XTestFakeKeyEvent(d, code, True, 0);
          XTestFakeKeyEvent(d, code, False, 0);
          XSync(d, False);
          usleep(20000);
        }
        auto row = XGetKeyboardMapping(d, code, 1, &n);
        if (row && row[0] == sym) {
          KeySym empty = NoSymbol;
          XChangeKeyboardMapping(d, code, 1, &empty, 1);
          XSync(d, False);
        }
        if (row)
          XFree(row);
        return ok;
      }
      if (e.action == KeyDown || e.action == KeyUp) {
        auto sym = symbol(e.value);
        if (!sym)
          return false;
        auto k = XKeysymToKeycode(d, sym);
        if (!k)
          return false;
        bool press = e.action == KeyDown;
        if (press)
          held.insert(k);
        else if (!held.erase(k))
          return false;
        XTestFakeKeyEvent(d, k, press, 0);
      } else {
        int x = pixel(e.x, w.width), y = pixel(e.y, w.height), rx, ry, tmp;
        ::Window child;
        if (!XTranslateCoordinates(d, id, root, x, y, &rx, &ry, &child))
          return false;
        ::Window top = id;
        for (int i = 0; !output && i < 16; i++) {
          ::Window r, parent, *kids = nullptr;
          unsigned count;
          if (!XQueryTree(d, top, &r, &parent, &kids, &count))
            return false;
          if (kids)
            XFree(kids);
          if (parent == root)
            break;
          top = parent;
        }
        if (!output && (!XTranslateCoordinates(d, root, root, rx, ry, &tmp,
                                               &tmp, &child) ||
                        child != top))
          return false;
        XTestFakeMotionEvent(d, -1, rx, ry, 0);
        if (e.action == Scroll) {
          unsigned b = e.value > 0 ? 4 : 5;
          XTestFakeButtonEvent(d, b, True, 0);
          XTestFakeButtonEvent(d, b, False, 0);
        } else if (e.action == Down || e.action == Up) {
          bool press = e.action == Down;
          if (press)
            buttons.insert(e.value);
          else if (!buttons.erase(e.value))
            return false;
          XTestFakeButtonEvent(d, e.value, press, 0);
        }
      }
    }
    XFlush(d);
    return true;
  }
};
} // namespace
std::unique_ptr<Desktop> virtualX11(int width, int height, bool full) {
  XSession session;
  session.start(width, height);
  return std::make_unique<XDesktop>(full);
}
std::unique_ptr<Desktop> desktop(const Options &o) {
  if (waylandDisplay()) {
    static auto create = loadBackend<Desktop *(*)(const Options &)>(
        "riox-portal.so", "riox_portal_v1", "Wayland 桌面共享");
    return std::unique_ptr<Desktop>(create(o));
  }
  return std::make_unique<XDesktop>();
}
} // namespace riox
