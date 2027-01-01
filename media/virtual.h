#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>
#ifdef __cplusplus
extern "C" {
#endif
struct rx_server;
bool rx_internal_window(const char *app, const char *process);
struct rx_window {
  uint64_t id;
  int width, height;
  const char *app, *title, *process;
};
struct rx_server *rx_create(struct wl_display *, int width, int height);
void rx_select_output(struct rx_server *, bool);
void rx_destroy(struct rx_server *);
void rx_windows(struct rx_server *, void (*visit)(void *, struct rx_window),
                void *data);
bool rx_lookup(struct rx_server *, uint64_t id, struct rx_window *);
bool rx_render(struct rx_server *, uint64_t id, uint8_t *pixels, bool icon);
bool rx_copy(struct rx_server *, const char **types, size_t count, int *fds);
void rx_paste(struct rx_server *, const char **types, size_t count, void *owner,
              void (*send)(void *, const char *, int), void (*release)(void *));
void rx_release(struct rx_server *);
bool rx_pointer(struct rx_server *, uint64_t id, int x, int y, int button,
                int axis);
bool rx_key(struct rx_server *, uint64_t id, int vk, bool down, int codepoint);
bool rx_resize(struct rx_server *, uint64_t id, int width, int height);
bool rx_close(struct rx_server *, uint64_t id);
#ifdef __cplusplus
}
#endif
