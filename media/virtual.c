// All Wayland objects, including the virtual seat, live on one event loop.
#define _GNU_SOURCE
#include <fcntl.h>
#define WLR_USE_UNSTABLE
#include "virtual.h"
#include <wlr/backend/headless.h>
#include <wlr/render/pixman.h>
#include <wlr/interfaces/wlr_keyboard.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_toplevel_icon_v1.h>
#include <wlr/types/wlr_text_input_v3.h>
#include <wlr/types/wlr_buffer.h>
#include <linux/input-event-codes.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <time.h>

struct view {
  struct wl_list link;
  struct rx_server *server;
  struct wlr_xdg_toplevel *top;
  struct wl_listener commit, unmap, destroy, maximize, fullscreen;
  uint64_t id;
  int x, y;
  char process[256];
  uint32_t icon[128 * 128];
  bool has_icon;
};
struct rx_server {
  struct wlr_renderer *renderer;
  struct wlr_backend *backend;
  struct wlr_output *output;
  struct wlr_seat *seat;
  struct wlr_keyboard kb;
  struct xkb_context *context;
  struct xkb_keymap *us;
  struct wlr_text_input_manager_v3 *text;
  struct wl_list views;
  struct wl_listener toplevel, popup, icon, selection;
  bool changed;
  struct wl_display *display;
  struct wlr_xdg_decoration_manager_v1 *decorations;
  struct wl_event_source *timer;
  struct view *focus;
  uint64_t serial;
  int width, height;
  unsigned buttons;
  bool full;
};
static void selection_request(struct wl_listener *l, void *data) {
  struct rx_server *s = wl_container_of(l, s, selection);
  struct wlr_seat_request_set_selection_event *e = data;
  wlr_seat_set_selection(s->seat, e->source, e->serial);
  s->changed = true;
}
struct paste_source {
  struct wlr_data_source base;
  void *owner;
  void (*send)(void *, const char *, int);
  void (*release)(void *);
};
static void source_send(struct wlr_data_source *base, const char *type,
                        int fd) {
  struct paste_source *p = (struct paste_source *)base;
  p->send(p->owner, type, fd);
}
static void source_destroy(struct wlr_data_source *base) {
  struct paste_source *p = (struct paste_source *)base;
  p->release(p->owner);
  free(p);
}
void rx_paste(struct rx_server *s, const char **types, size_t count,
              void *owner, void (*send)(void *, const char *, int),
              void (*release)(void *)) {
  static const struct wlr_data_source_impl impl = {.send = source_send,
                                                   .destroy = source_destroy};
  struct paste_source *p = calloc(1, sizeof(*p));
  if (!p) {
    release(owner);
    return;
  }
  p->owner = owner;
  p->send = send;
  p->release = release;
  wlr_data_source_init(&p->base, &impl);
  for (size_t i = 0; i < count; i++) {
    char **slot = wl_array_add(&p->base.mime_types, sizeof(char *));
    if (slot)
      *slot = strdup(types[i]);
  }
  wlr_seat_set_selection(s->seat, &p->base, wl_display_next_serial(s->display));
  s->changed = false;
}
bool rx_copy(struct rx_server *s, const char **types, size_t count, int *fds) {
  if (!s->changed)
    return false;
  s->changed = false;
  struct wlr_data_source *src = s->seat->selection_source;
  if (!src)
    return true;
  char **mime;
  wl_array_for_each(
      mime,
      &src->mime_types) if (!strcmp(*mime,
                                    "x-kde-passwordManagerHint")) return true;
  for (size_t i = 0; i < count; i++) {
    wl_array_for_each(mime, &src->mime_types) {
      if (strcmp(*mime, types[i]))
        continue;
      int pair[2];
      if (!pipe2(pair, O_CLOEXEC)) {
        fds[i] = pair[0];
        wlr_data_source_send(src, types[i], pair[1]);
      }
      break;
    }
  }
  return true;
}
static uint32_t now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000);
}
static void listen_to(struct wl_signal *signal, struct wl_listener *listener,
                      wl_notify_func_t fn) {
  listener->notify = fn;
  wl_signal_add(signal, listener);
}
// Full output is composed here, before the publisher sees individual apps.
static bool shareable(struct view *v) {
  return v->top->base->surface->mapped &&
         !rx_internal_window(v->top->app_id, v->process);
}
static struct view *lookup(struct rx_server *s, uint64_t id) {
  struct view *v;
  wl_list_for_each(v, &s->views,
                   link) if (v->id == id && shareable(v)) return v;
  return NULL;
}
static struct rx_window describe(struct view *v) {
  struct wlr_box g = v->top->base->geometry;
  return (struct rx_window){v->id,
                            g.width,
                            g.height,
                            v->top->app_id && *v->top->app_id ? v->top->app_id
                                                              : v->process,
                            v->top->title ? v->top->title : "",
                            v->process};
}
bool rx_lookup(struct rx_server *s, uint64_t id, struct rx_window *out) {
  if (s->full) {
    if (id != 1)
      return false;
    *out = (struct rx_window){
        1, s->width, s->height, "org.cirnobox.VirtualDisplay", "Riox Virtual Display", "virtual-output"};
    return true;
  }
  struct view *v = lookup(s, id);
  if (!v)
    return false;
  *out = describe(v);
  return true;
}
void rx_windows(struct rx_server *s, void (*visit)(void *, struct rx_window),
                void *data) {
  if (s->full) {
    struct rx_window w;
    rx_lookup(s, 1, &w);
    visit(data, w);
    return;
  }
  struct view *v;
  wl_list_for_each(v, &s->views, link) if (shareable(v))
      visit(data, describe(v));
}
static void frame_done(struct wlr_surface *surface, int x, int y, void *data) {
  wlr_surface_send_frame_done(surface, data);
}
static int frame(void *data) {
  struct rx_server *s = data;
  struct view *v;
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  wl_list_for_each(v, &s->views, link) if (v->top->base->surface->mapped)
      wlr_xdg_surface_for_each_surface(v->top->base, frame_done, &now);
  wl_event_source_timer_update(s->timer, 16);
  return 0;
}
static void configure(struct wl_listener *l, void *data) {
  struct view *v = wl_container_of(l, v, commit);
  struct wlr_xdg_surface *base = v->top->base;
  if (base->initial_commit) {
    struct wlr_xdg_toplevel_decoration_v1 *d;
    wl_list_for_each(d, &v->server->decorations->decorations, link) {
      if (d->toplevel == v->top)
        wlr_xdg_toplevel_decoration_v1_set_mode(
            d, WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
    }
    wlr_xdg_toplevel_set_bounds(v->top, v->server->width, v->server->height);
    wlr_xdg_toplevel_set_size(v->top, 0, 0);
  }
  if (base->surface->mapped)
    wlr_surface_send_enter(base->surface, v->server->output);
}
static void maximize(struct wl_listener *l, void *data) {
  struct view *v = wl_container_of(l, v, maximize);
  if (v->top->base->initialized) {
    bool on = v->top->requested.maximized;
    wlr_xdg_toplevel_set_maximized(v->top, on);
    wlr_xdg_toplevel_set_size(v->top, on ? v->server->width : 0,
                              on ? v->server->height : 0);
  }
}
static void fullscreen(struct wl_listener *l, void *data) {
  struct view *v = wl_container_of(l, v, fullscreen);
  if (v->top->base->initialized) {
    bool on = v->top->requested.fullscreen;
    wlr_xdg_toplevel_set_fullscreen(v->top, on);
    wlr_xdg_toplevel_set_size(v->top, on ? v->server->width : 0,
                              on ? v->server->height : 0);
  }
}
static void unmap(struct wl_listener *l, void *data) {
  struct view *v = wl_container_of(l, v, unmap);
  if (v->server->focus == v)
    rx_release(v->server);
  v->id = (v->id & 0xffffffff00000000ULL) | (++v->server->serial & 0xffffffff);
}
static void destroy_view(struct wl_listener *l, void *data) {
  struct view *v = wl_container_of(l, v, destroy);
  if (v->server->focus == v)
    rx_release(v->server);
  wl_list_remove(&v->link);
  wl_list_remove(&v->commit.link);
  wl_list_remove(&v->destroy.link);
  wl_list_remove(&v->unmap.link);
  wl_list_remove(&v->maximize.link);
  wl_list_remove(&v->fullscreen.link);
  free(v);
}
static void new_top(struct wl_listener *l, void *data) {
  struct rx_server *s = wl_container_of(l, s, toplevel);
  struct wlr_xdg_toplevel *top = data;
  struct view *v = calloc(1, sizeof(*v));
  if (!v) {
    wl_resource_post_no_memory(top->resource);
    return;
  }
  v->server = s;
  v->top = top;
  v->id = ++s->serial;
  v->x = v->y = (v->id % 9) * 28;
  pid_t pid;
  wl_client_get_credentials(wl_resource_get_client(top->resource), &pid, NULL,
                            NULL);
  v->id |= (uint64_t)(uint32_t)pid << 32;
  char path[64], exe[4096];
  snprintf(path, sizeof(path), "/proc/%d/exe", pid);
  ssize_t n = readlink(path, exe, sizeof(exe) - 1);
  if (n > 0) {
    exe[n] = 0;
    char *name = strrchr(exe, '/');
    snprintf(v->process, sizeof(v->process), "%.255s", name ? name + 1 : exe);
  }
  wl_list_insert(s->views.prev, &v->link);
  listen_to(&top->base->surface->events.commit, &v->commit, configure);
  listen_to(&top->base->surface->events.unmap, &v->unmap, unmap);
  listen_to(&top->events.destroy, &v->destroy, destroy_view);
  listen_to(&top->events.request_maximize, &v->maximize, maximize);
  listen_to(&top->events.request_fullscreen, &v->fullscreen, fullscreen);
}
struct popup_watch {
  struct wl_listener commit, destroy;
  struct wlr_xdg_popup *popup;
};
static void popup_commit(struct wl_listener *l, void *data) {
  struct popup_watch *w = wl_container_of(l, w, commit);
  if (w->popup->base->initial_commit)
    wlr_xdg_surface_schedule_configure(w->popup->base);
}
static void popup_destroy(struct wl_listener *l, void *data) {
  struct popup_watch *w = wl_container_of(l, w, destroy);
  wl_list_remove(&w->commit.link);
  wl_list_remove(&w->destroy.link);
  free(w);
}
static void new_popup(struct wl_listener *l, void *data) {
  struct wlr_xdg_popup *popup = data;
  struct popup_watch *w = calloc(1, sizeof(*w));
  if (!w)
    return;
  w->popup = popup;
  listen_to(&popup->base->surface->events.commit, &w->commit, popup_commit);
  listen_to(&popup->events.destroy, &w->destroy, popup_destroy);
}
static void icon(struct wl_listener *l, void *data) {
  struct rx_server *s = wl_container_of(l, s, icon);
  struct wlr_xdg_toplevel_icon_manager_v1_set_icon_event *ev = data;
  struct view *v;
  wl_list_for_each(v, &s->views, link) if (v->top == ev->toplevel) {
    v->has_icon = false;
    if (!ev->icon)
      return;
    struct wlr_xdg_toplevel_icon_v1_buffer *b;
    wl_list_for_each(b, &ev->icon->buffers, link) {
      struct wlr_texture *t = wlr_texture_from_buffer(s->renderer, b->buffer);
      if (!t)
        continue;
      pixman_image_t *src = wlr_pixman_texture_get_image(t);
      pixman_image_t *dst =
          pixman_image_create_bits(PIXMAN_a8r8g8b8, 128, 128, v->icon, 128 * 4);
      if (dst) {
        pixman_transform_t scale;
        pixman_transform_init_scale(&scale,
                                    pixman_double_to_fixed(t->width / 128.),
                                    pixman_double_to_fixed(t->height / 128.));
        pixman_image_set_transform(src, &scale);
        pixman_image_composite32(PIXMAN_OP_SRC, src, NULL, dst, 0, 0, 0, 0, 0,
                                 0, 128, 128);
        pixman_image_set_transform(src, NULL);
        pixman_image_unref(dst);
        v->has_icon = true;
      }
      wlr_texture_destroy(t);
      return;
    }
    return;
  }
}
struct paint {
  pixman_image_t *dst;
  int x, y;
};
static void draw(struct wlr_surface *surface, int x, int y, void *data) {
  struct paint *p = data;
  struct wlr_texture *texture = wlr_surface_get_texture(surface);
  if (!texture)
    return;
  int width = surface->current.width, height = surface->current.height;
  if (width <= 0 || height <= 0)
    return;
  pixman_image_t *src = wlr_pixman_texture_get_image(texture);
  pixman_transform_t scale;
  pixman_transform_init_scale(
      &scale, pixman_double_to_fixed((double)texture->width / width),
      pixman_double_to_fixed((double)texture->height / height));
  pixman_image_set_transform(src, &scale);
  pixman_image_composite32(PIXMAN_OP_OVER, src, NULL, p->dst, 0, 0, 0, 0,
                           x + p->x, y + p->y, width, height);
  pixman_image_set_transform(src, NULL);
}
bool rx_render(struct rx_server *s, uint64_t id, uint8_t *pixels,
               bool want_icon) {
  struct rx_window win;
  if (!rx_lookup(s, id, &win))
    return false;
  if (want_icon) {
    struct view *v = lookup(s, id);
    if (s->full || !v || !v->has_icon)
      return false;
    memcpy(pixels, v->icon, sizeof(v->icon));
    return true;
  }
  struct paint p = {
      .dst = pixman_image_create_bits(PIXMAN_a8r8g8b8, win.width, win.height,
                                      (uint32_t *)pixels, win.width * 4)};
  if (!p.dst)
    return false;
  struct view *v;
  wl_list_for_each(v, &s->views, link) {
    if ((!s->full && v->id != id) || !shareable(v))
      continue;
    p.x = (s->full ? v->x : 0) - v->top->base->geometry.x;
    p.y = (s->full ? v->y : 0) - v->top->base->geometry.y;
    wlr_xdg_surface_for_each_surface(v->top->base, draw, &p);
  }
  pixman_image_unref(p.dst);
  return true;
}
static void send_key(struct rx_server *s, uint32_t key, bool down) {
  struct wlr_keyboard_key_event e = {.time_msec = now_ms(),
                                     .keycode = key,
                                     .update_state = true,
                                     .state =
                                         down ? WL_KEYBOARD_KEY_STATE_PRESSED
                                              : WL_KEYBOARD_KEY_STATE_RELEASED};
  wlr_keyboard_notify_key(&s->kb, &e);
  wlr_seat_keyboard_notify_key(s->seat, e.time_msec, key, e.state);
  wlr_seat_keyboard_notify_modifiers(s->seat, &s->kb.modifiers);
}
static const unsigned codes[] = {0, BTN_LEFT, BTN_RIGHT, BTN_MIDDLE};
void rx_release(struct rx_server *s) {
  while (s->kb.num_keycodes)
    send_key(s, s->kb.keycodes[0], false);
  for (int i = 1; i <= 3; i++)
    if (s->buttons & (1u << i))
      wlr_seat_pointer_notify_button(s->seat, now_ms(), codes[i],
                                     WL_POINTER_BUTTON_STATE_RELEASED);
  s->buttons = 0;
  wlr_seat_pointer_notify_frame(s->seat);
  wlr_seat_pointer_clear_focus(s->seat);
  wlr_seat_keyboard_clear_focus(s->seat);
  struct wlr_text_input_v3 *ti;
  wl_list_for_each(ti, &s->text->text_inputs, link) if (ti->focused_surface)
      wlr_text_input_v3_send_leave(ti);
  if (s->focus && s->focus->top->base->initialized)
    wlr_xdg_toplevel_set_activated(s->focus->top, false);
  s->focus = NULL;
}
static void activate(struct rx_server *s, struct view *v) {
  if (s->focus == v)
    return;
  rx_release(s);
  s->focus = v;
  wl_list_remove(&v->link);
  wl_list_insert(s->views.prev, &v->link);
  wlr_xdg_toplevel_set_activated(v->top, true);
  struct wlr_surface *surface = v->top->base->surface;
  wlr_seat_keyboard_notify_enter(s->seat, surface, s->kb.keycodes,
                                 s->kb.num_keycodes, &s->kb.modifiers);
  struct wlr_text_input_v3 *ti;
  wl_list_for_each(ti, &s->text->text_inputs,
                   link) if (wl_resource_get_client(ti->resource) ==
                             wl_resource_get_client(surface->resource))
      wlr_text_input_v3_send_enter(ti, surface);
}
bool rx_pointer(struct rx_server *s, uint64_t id, int x, int y, int button,
                int axis) {
  struct view *v;
  struct wlr_surface *surface = NULL;
  double sx, sy;
  wl_list_for_each_reverse(v, &s->views, link) {
    if ((!s->full && v->id != id) || !shareable(v))
      continue;
    double tx = x + v->top->base->geometry.x - (s->full ? v->x : 0);
    double ty = y + v->top->base->geometry.y - (s->full ? v->y : 0);
    surface = wlr_xdg_surface_surface_at(v->top->base, tx, ty, &sx, &sy);
    if (surface)
      break;
  }
  if (!surface)
    return false;
  if (button > 0)
    activate(s, v);
  wlr_seat_pointer_notify_enter(s->seat, surface, sx, sy);
  wlr_seat_pointer_notify_motion(s->seat, now_ms(), sx, sy);
  if (button) {
    int n = abs(button);
    if (n > 3)
      return false;
    if (button > 0)
      s->buttons |= 1u << n;
    else
      s->buttons &= ~(1u << n);
    wlr_seat_pointer_notify_button(s->seat, now_ms(), codes[n],
                                   button > 0
                                       ? WL_POINTER_BUTTON_STATE_PRESSED
                                       : WL_POINTER_BUTTON_STATE_RELEASED);
  }
  if (axis)
    wlr_seat_pointer_notify_axis(s->seat, now_ms(),
                                 WL_POINTER_AXIS_VERTICAL_SCROLL, -axis / 12.,
                                 -axis, WL_POINTER_AXIS_SOURCE_WHEEL,
                                 WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL);
  wlr_seat_pointer_notify_frame(s->seat);
  return true;
}
static int evdev(int vk) {
  static const int letters[] = {KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G,
                                KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M, KEY_N,
                                KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U,
                                KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z};
  static const int keys[256] = {
      [8] = KEY_BACKSPACE,   [9] = KEY_TAB,         [13] = KEY_ENTER,
      [16] = KEY_LEFTSHIFT,  [17] = KEY_LEFTCTRL,   [18] = KEY_LEFTALT,
      [20] = KEY_CAPSLOCK,   [27] = KEY_ESC,        [32] = KEY_SPACE,
      [33] = KEY_PAGEUP,     [34] = KEY_PAGEDOWN,   [35] = KEY_END,
      [36] = KEY_HOME,       [37] = KEY_LEFT,       [38] = KEY_UP,
      [39] = KEY_RIGHT,      [40] = KEY_DOWN,       [45] = KEY_INSERT,
      [46] = KEY_DELETE,     [48] = KEY_0,          [91] = KEY_LEFTMETA,
      [122] = KEY_F11,       [123] = KEY_F12,       [186] = KEY_SEMICOLON,
      [187] = KEY_EQUAL,     [188] = KEY_COMMA,     [189] = KEY_MINUS,
      [190] = KEY_DOT,       [191] = KEY_SLASH,     [192] = KEY_GRAVE,
      [219] = KEY_LEFTBRACE, [220] = KEY_BACKSLASH, [221] = KEY_RIGHTBRACE,
      [222] = KEY_APOSTROPHE};
  if (vk >= 65 && vk <= 90)
    return letters[vk - 65];
  if (vk >= 49 && vk <= 57)
    return KEY_1 + vk - 49;
  if (vk >= 112 && vk <= 121)
    return KEY_F1 + vk - 112;
  return vk > 0 && vk < 256 ? keys[vk] : 0;
}
static bool commit_text(struct rx_server *s, int cp) {
  struct wlr_text_input_v3 *ti;
  wl_list_for_each(ti, &s->text->text_inputs, link) {
    if (ti->current_enabled &&
        ti->focused_surface == s->focus->top->base->surface) {
      char utf8[8] = {0};
      if (xkb_keysym_to_utf8(xkb_utf32_to_keysym(cp), utf8, sizeof(utf8)) <= 0)
        return false;
      wlr_text_input_v3_send_commit_string(ti, utf8);
      wlr_text_input_v3_send_done(ti);
      return true;
    }
  }
  // Clients without text-input-v3 can still receive a Unicode keysym on
  // this private seat. Never change a physical keyboard or host keymap.
  if (s->kb.num_keycodes)
    return false;
  char map[512];
  snprintf(map, sizeof(map),
           "xkb_keymap { xkb_keycodes { include \"evdev+aliases(qwerty)\" }; "
           "xkb_types { include \"complete\" }; xkb_compatibility { include "
           "\"complete\" }; xkb_symbols { include \"pc+us\" replace key <FK24> "
           "{ [ U%04X ] }; }; };",
           cp);
  struct xkb_keymap *km =
      xkb_keymap_new_from_string(s->context, map, XKB_KEYMAP_FORMAT_TEXT_V1, 0);
  if (!km)
    return false;
  bool ok = wlr_keyboard_set_keymap(&s->kb, km);
  if (ok) {
    send_key(s, KEY_F24, true);
    send_key(s, KEY_F24, false);
    wlr_keyboard_set_keymap(&s->kb, s->us);
  }
  xkb_keymap_unref(km);
  return ok;
}
bool rx_key(struct rx_server *s, uint64_t id, int vk, bool down, int cp) {
  struct view *v = s->full ? s->focus : lookup(s, id);
  if (!v || !shareable(v))
    return false;
  activate(s, v);
  if (cp)
    return commit_text(s, cp);
  int key = evdev(vk);
  if (!key)
    return false;
  send_key(s, key, down);
  return true;
}
bool rx_resize(struct rx_server *s, uint64_t id, int width, int height) {
  struct view *v = lookup(s, id);
  if (s->full || !v)
    return false;
  wlr_xdg_toplevel_set_size(v->top, width, height);
  return true;
}
bool rx_close(struct rx_server *s, uint64_t id) {
  struct view *v = lookup(s, id);
  if (s->full || !v)
    return false;
  wlr_xdg_toplevel_send_close(v->top);
  return true;
}
void rx_select_output(struct rx_server *s, bool full) { s->full = full; }
struct rx_server *rx_create(struct wl_display *display, int width, int height) {
  struct rx_server *s = calloc(1, sizeof(*s));
  if (!s)
    return NULL;
  s->width = width;
  s->height = height;
  s->serial = 1; // ID 1 is reserved for the complete virtual output.
  wl_list_init(&s->views);
  struct wl_event_loop *loop = wl_display_get_event_loop(display);
  s->backend = wlr_headless_backend_create(loop);
  s->renderer = wlr_pixman_renderer_create();
  if (!s->backend || !s->renderer ||
      !wlr_renderer_init_wl_display(s->renderer, display))
    goto fail;
  if (!wlr_compositor_create(display, 6, s->renderer) ||
      !wlr_subcompositor_create(display) ||
      !wlr_data_device_manager_create(display))
    goto fail;
  s->output = wlr_headless_add_output(s->backend, width, height);
  if (!s->output || !wlr_backend_start(s->backend))
    goto fail;
  wlr_output_create_global(s->output, display);
  struct wlr_xdg_shell *shell = wlr_xdg_shell_create(display, 6);
  struct wlr_xdg_decoration_manager_v1 *deco =
      wlr_xdg_decoration_manager_v1_create(display);
  struct wlr_xdg_toplevel_icon_manager_v1 *icons =
      wlr_xdg_toplevel_icon_manager_v1_create(display, 1);
  s->text = wlr_text_input_manager_v3_create(display);
  s->seat = wlr_seat_create(display, "riox");
  if (!shell || !deco || !icons || !s->seat || !s->text)
    goto fail;
  s->display = display;
  listen_to(&s->seat->events.request_set_selection, &s->selection,
            selection_request);
  listen_to(&shell->events.new_toplevel, &s->toplevel, new_top);
  listen_to(&shell->events.new_popup, &s->popup, new_popup);
  s->decorations = deco;
  int size = 128;
  wlr_xdg_toplevel_icon_manager_v1_set_sizes(icons, &size, 1);
  listen_to(&icons->events.set_icon, &s->icon, icon);
  s->context = xkb_context_new(0);
  if (!s->context)
    goto fail;
  s->us = xkb_keymap_new_from_names(
      s->context, &(struct xkb_rule_names){.layout = "us"}, 0);
  if (!s->us)
    goto fail;
  static const struct wlr_keyboard_impl impl = {.name = "Riox"};
  wlr_keyboard_init(&s->kb, &impl, "Riox");
  if (!wlr_keyboard_set_keymap(&s->kb, s->us))
    goto fail;
  wlr_keyboard_set_repeat_info(&s->kb, 25, 500);
  wlr_seat_set_keyboard(s->seat, &s->kb);
  wlr_seat_set_capabilities(s->seat, WL_SEAT_CAPABILITY_POINTER |
                                         WL_SEAT_CAPABILITY_KEYBOARD);
  s->timer = wl_event_loop_add_timer(loop, frame, s);
  if (!s->timer)
    goto fail;
  wl_event_source_timer_update(s->timer, 16);
  return s;
fail:
  rx_destroy(s);
  return NULL;
}
void rx_destroy(struct rx_server *s) {
  if (s->selection.notify)
    wl_list_remove(&s->selection.link);
  if (s->toplevel.notify)
    wl_list_remove(&s->toplevel.link);
  if (s->popup.notify)
    wl_list_remove(&s->popup.link);
  if (s->icon.notify)
    wl_list_remove(&s->icon.link);
  if (s->timer)
    wl_event_source_remove(s->timer);
  if (s->us) {
    wlr_keyboard_finish(&s->kb);
    xkb_keymap_unref(s->us);
  }
  xkb_context_unref(s->context);
  if (s->backend)
    wlr_backend_destroy(s->backend);
  if (s->renderer)
    wlr_renderer_destroy(s->renderer);
  free(s);
}
