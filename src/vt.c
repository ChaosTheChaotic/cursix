// Ctrl+Alt+F1..F12 switches VT whilst app owns keyboard
// Never modifies or drops an event, only asks kernel to switch
// VT_ACTIVATE is permitted because the app was started from that VTs login, so
// it owns the controlling terminal
// We assume that the app owns the VT and is not given a pty or something
// similar
#define _GNU_SOURCE
#include "private/cursix_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/vt.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

enum cursix_key_value {
  CURSIX_KEY_RELEASE = 0,
  CURSIX_KEY_PRESS = 1,
  CURSIX_KEY_AUTOREPEAT = 2,
};

enum { M_LCTRL = 1, M_RCTRL = 2, M_LALT = 4, M_RALT = 8 };
static atomic_uint mods;
static atomic_int tty_fd = -1;
static atomic_flag warned = ATOMIC_FLAG_INIT;

static void warn_once(const char *what) {
  if (!atomic_flag_test_and_set(&warned))
    fprintf(stderr, "cursix: VT: %s: %s\n", what, strerror(errno));
}
static _Bool is_vt(int fd) {
  struct vt_stat st;
  return cursix_raw_ioctl(fd, VT_GETSTATE, &st) == 0;
}
static int find_vt_fd(void) {
  for (int fd = 0; fd <= 2; fd++)
    if (is_vt(fd))
      return fcntl(fd, F_DUPFD_CLOEXEC, 10);
  static const char *const paths[] = {"/dev/tty", "/dev/tty0"};
  for (unsigned i = 0; i < sizeof paths / sizeof *paths; i++) {
    int fd = open(paths[i], O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (fd < 0)
      continue;
    if (is_vt(fd))
      return fd;
    close(fd);
  }
  return -1;
}
static void default_backend(int vt) {
  int fd = atomic_load(&tty_fd);
  if (fd < 0) {
    fd = find_vt_fd();
    if (fd < 0) {
      if (!atomic_flag_test_and_set(&warned))
        fprintf(stderr,
                "cursix: VT: no kernel VT among stdin/out/err, "
                "/dev/tty, /dev/tty0. Start the app from a getty login on a "
                "VT (not tmux/screen/ssh/sudo/kmscon).\n");
      return;
    }
    int none = -1;
    if (!atomic_compare_exchange_strong(&tty_fd, &none, fd)) {
      close(fd);
      fd = none;
    }
  }
  if (cursix_raw_ioctl(fd, VT_ACTIVATE, (void *)(long)vt) < 0)
    warn_once("VT_ACTIVATE failed (EPERM: not the controlling terminal)");
}
static void (*backend)(int) = default_backend;
void cursix_vt_set_backend(void (*fn)(int)) {
  backend = fn ? fn : default_backend;
}
void cursix_vt_reset(void) {
  atomic_store(&mods, 0);
  backend = default_backend;
}

static unsigned mod_bit(unsigned c) {
  switch (c) {
  case KEY_LEFTCTRL:
    return M_LCTRL;
  case KEY_RIGHTCTRL:
    return M_RCTRL;
  case KEY_LEFTALT:
    return M_LALT;
  case KEY_RIGHTALT:
    return M_RALT;
  default:
    return 0;
  }
}
static int fkey_vt(unsigned c) {
  if (c >= KEY_F1 && c <= KEY_F10)
    return (int)(c - KEY_F1) + 1;
  if (c == KEY_F11)
    return 11;
  if (c == KEY_F12)
    return 12;
  return 0;
}
void cursix_vt_inspect(const struct input_event *ev, size_t n) {
  if (!cursix_cfg.vt_enable || !cursix_cfg.enabled)
    return;
  for (size_t i = 0; i < n; i++) {
    if (ev[i].type != EV_KEY || ev[i].value == CURSIX_KEY_AUTOREPEAT)
      continue; // autorepeat
    unsigned bit = mod_bit(ev[i].code);
    if (bit) {
      if (ev[i].value == CURSIX_KEY_PRESS)
        atomic_fetch_or(&mods, bit);
      else
        atomic_fetch_and(&mods, ~bit);
      continue;
    }
    if (ev[i].value != CURSIX_KEY_PRESS)
      continue;
    unsigned m = atomic_load(&mods);
    if ((m & (M_LCTRL | M_RCTRL)) && (m & (M_LALT | M_RALT))) {
      int vt = fkey_vt(ev[i].code);
      if (vt)
        backend(vt);
    }
  }
}
