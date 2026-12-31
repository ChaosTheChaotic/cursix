#define _GNU_SOURCE
#include "private/cursix_internal.h"

#include <linux/major.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#define EVDEV_MINOR_BASE 64
#define CURSIX_JMP_MAX_DIVISOR 2
#define CURSIX_JMP_MAX_MIN 100
#define CURSIX_DEADZONE_DEFAULT_FRAC 0.015

static struct cursix_dev g_devs[CURSIX_MAX_DEVS];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

struct claim {
  char name[CURSIX_NAME_LEN];
  int fd;
};
static struct claim g_claims[CURSIX_MAX_DEVS];
static int g_nclaims;

void cursix_lock(void) { pthread_mutex_lock(&g_lock); }
void cursix_unlock(void) { pthread_mutex_unlock(&g_lock); }

int cursix_raw_ioctl(int fd, unsigned long req, void *arg) {
  return (int)syscall(SYS_ioctl, fd, req, arg);
}
_Bool cursix_is_evdev(int fd) {
  struct stat st;
  return fd >= 0 && fstat(fd, &st) == 0 && S_ISCHR(st.st_mode) &&
         major(st.st_rdev) == INPUT_MAJOR &&
         minor(st.st_rdev) >= EVDEV_MINOR_BASE;
}
const char *cursix_kind_name(enum cursix_kind k) {
  switch (k) {
  case CURSIX_KEYBOARD:
    return "keyboard";
  case CURSIX_MOUSE:
    return "mouse";
  case CURSIX_TOUCHPAD:
    return "touchpad";
  case CURSIX_TOUCHSCREEN:
    return "touchscreen";
  case CURSIX_TABLET:
    return "tablet";
  case CURSIX_OTHER:
    return "other";
  default:
    return "none";
  }
}

enum cursix_kind cursix_classify(const struct cursix_probe *p) {
  if (p->has_rel_xy)
    return CURSIX_MOUSE;
  if (p->has_mt) {
    // Input prop direct means a touchscreen, dont turn it into a mouse
    if (p->prop_direct)
      return CURSIX_TOUCHSCREEN;
    if (p->prop_pointer)
      return CURSIX_TOUCHPAD;
    if (p->has_tool_finger && p->has_tool_doubletap)
      return CURSIX_TOUCHPAD;
    return CURSIX_TOUCHSCREEN;
  }
  if (p->has_abs_xy)
    return CURSIX_TABLET;
  if (p->has_keys)
    return CURSIX_KEYBOARD;
  return CURSIX_OTHER;
}

static _Bool spec_match(const char *spec, const struct cursix_dev *d) {
  char buf[256];
  snprintf(buf, sizeof buf, "%s", spec);
  char *save = NULL;
  for (char *tok = strtok_r(buf, ",", &save); tok;
       tok = strtok_r(NULL, ",", &save)) {
    while (*tok == ' ')
      tok++;
    if (!*tok)
      continue;
    if (!strcasecmp(tok, "all"))
      return 1;
    if (!strcasecmp(tok, cursix_kind_name(d->kind)))
      return 1;
    if (!strncasecmp(tok, "name:", 5)) {
      if (strcasestr(d->name, tok + 5))
        return 1;
      continue;
    }
    if (!strncasecmp(tok, "path:", 5)) {
      if (!strcmp(d->path, tok + 5))
        return 1;
      continue;
    }
    if (!strncasecmp(tok, "event", 5) && tok[5]) {
      char want[CURSIX_PATH_LEN];
      snprintf(want, sizeof want, "/dev/input/event%s", tok + 5);
      if (!strcmp(d->path, want))
        return 1;
    }
  }
  return 0;
}

void cursix_dev_reset(struct cursix_dev *d) {
  memset(d, 0, sizeof *d);
  d->fd = -1;
  d->gain = 1.0;
}

void cursix_dev_finalize(struct cursix_dev *d) {
  const struct cursix_config *c = &cursix_cfg;
  int yspan = (d->y_max > d->y_min) ? d->y_max - d->y_min : 1000;
  int xspan = (d->x_max > d->x_min) ? d->x_max - d->x_min : 1000;

  d->threshold =
      c->tp_threshold_frac > 0 ? yspan * c->tp_threshold_frac : c->tp_threshold;
  if (d->threshold < 1.0)
    d->threshold = 1.0;
  d->jmp_max = yspan / CURSIX_JMP_MAX_DIVISOR;
  if (d->jmp_max < CURSIX_JMP_MAX_MIN)
    d->jmp_max = CURSIX_JMP_MAX_MIN;

  d->dz_x = d->dz_y = 0;
  if (c->tp_deadzone_mm > 0 && d->kind == CURSIX_TOUCHPAD) {
    d->dz_x = d->x_res > 0 ? (int)(c->tp_deadzone_mm * d->x_res + 0.5)
                           : (int)(xspan * CURSIX_DEADZONE_DEFAULT_FRAC);
    d->dz_y = d->y_res > 0 ? (int)(c->tp_deadzone_mm * d->y_res + 0.5)
                           : (int)(yspan * CURSIX_DEADZONE_DEFAULT_FRAC);
  }
  d->can_count = d->has_mt || d->has_legacy;
  if (d->can_count && !d->has_wheel) {
    d->driver_scroll_known = 1;
    d->driver_scroll = 0;
  }

  d->gain = cursix_speed_factor(d->kind);
  d->ignored = c->ignore[0] && spec_match(c->ignore, d);
  d->matched = !c->devices[0] || spec_match(c->devices, d);
  if (d->ignored)
    d->gain = 1.0;

  d->fake = d->kind == CURSIX_TOUCHPAD && c->enabled &&
            c->fake_caps == CURSIX_FAKE_CAPS_ON && c->tp_enable && d->matched &&
            !d->ignored && d->thread_ok &&
            (c->force_fd == 0 || c->force_fd == d->fd);
  d->synth_active = d->fake;
  d->swallow = 0;
  d->strip = d->fake && c->tp_strip;
}

static int probe(int fd, struct cursix_dev *d) {
  unsigned long evb[8] = {0};
  unsigned long relb[CURSIX_BITARR(REL_MAX)] = {0};
  unsigned long absb[CURSIX_BITARR(ABS_MAX)] = {0};
  unsigned long keyb[CURSIX_BITARR(KEY_MAX)] = {0};
  unsigned long prb[CURSIX_BITARR(INPUT_PROP_MAX)] = {0};
  struct cursix_probe p;
  memset(&p, 0, sizeof p);

  if (cursix_raw_ioctl(fd, EVIOCGBIT(0, sizeof evb), evb) < 0)
    return 0;
  _Bool has_rel = cursix_bit(EV_REL, evb, sizeof evb);
  _Bool has_abs = cursix_bit(EV_ABS, evb, sizeof evb);
  _Bool has_key = cursix_bit(EV_KEY, evb, sizeof evb);

  if (has_rel &&
      cursix_raw_ioctl(fd, EVIOCGBIT(EV_REL, sizeof relb), relb) >= 0) {
    p.has_rel_xy = cursix_bit(REL_X, relb, sizeof relb) &&
                   cursix_bit(REL_Y, relb, sizeof relb);
    p.has_wheel = cursix_bit(REL_WHEEL, relb, sizeof relb);
    p.has_hwheel = cursix_bit(REL_HWHEEL, relb, sizeof relb);
  }
  if (has_abs &&
      cursix_raw_ioctl(fd, EVIOCGBIT(EV_ABS, sizeof absb), absb) >= 0) {
    p.has_abs_xy = cursix_bit(ABS_X, absb, sizeof absb) &&
                   cursix_bit(ABS_Y, absb, sizeof absb);
    p.has_mt = cursix_bit(ABS_MT_POSITION_X, absb, sizeof absb) &&
               cursix_bit(ABS_MT_POSITION_Y, absb, sizeof absb);
  }
  if (has_key &&
      cursix_raw_ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keyb), keyb) >= 0) {
    p.has_tool_finger = cursix_bit(BTN_TOOL_FINGER, keyb, sizeof keyb);
    p.has_tool_doubletap = cursix_bit(BTN_TOOL_DOUBLETAP, keyb, sizeof keyb);
    p.has_btn_left = cursix_bit(BTN_LEFT, keyb, sizeof keyb);
    p.has_keys = cursix_bit(KEY_A, keyb, sizeof keyb) ||
                 cursix_bit(KEY_SPACE, keyb, sizeof keyb);
  }
  if (cursix_raw_ioctl(fd, EVIOCGPROP(sizeof prb), prb) >= 0) {
    p.prop_pointer = cursix_bit(INPUT_PROP_POINTER, prb, sizeof prb);
    p.prop_direct = cursix_bit(INPUT_PROP_DIRECT, prb, sizeof prb);
    p.prop_buttonpad = cursix_bit(INPUT_PROP_BUTTONPAD, prb, sizeof prb);
  }

  d->kind = cursix_classify(&p);
  d->has_mt = p.has_mt;
  d->has_legacy = p.has_tool_finger && p.has_tool_doubletap;
  d->has_wheel = p.has_wheel;

  struct input_absinfo ai;
  int xcode = p.has_mt ? ABS_MT_POSITION_X : ABS_X;
  int ycode = p.has_mt ? ABS_MT_POSITION_Y : ABS_Y;
  if (cursix_raw_ioctl(fd, EVIOCGABS(xcode), &ai) >= 0) {
    d->x_min = ai.minimum;
    d->x_max = ai.maximum;
    d->x_res = ai.resolution;
  }
  if (cursix_raw_ioctl(fd, EVIOCGABS(ycode), &ai) >= 0) {
    d->y_min = ai.minimum;
    d->y_max = ai.maximum;
    d->y_res = ai.resolution;
  }
  if (cursix_raw_ioctl(fd, EVIOCGNAME(sizeof d->name), d->name) < 0)
    d->name[0] = '\0';
  d->name[CURSIX_NAME_LEN - 1] = '\0';

  char link[64];
  snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
  ssize_t n = readlink(link, d->path, sizeof d->path - 1);
  d->path[n > 0 ? n : 0] = '\0';

  struct stat st;
  if (fstat(fd, &st) == 0)
    d->rdev = st.st_rdev;
  d->thread_ok =
      cursix_cfg.threads_any || (pid_t)syscall(SYS_gettid) == getpid();
  return 1;
}

_Bool cursix_claim_locked(const char *name, int fd) {
  if (!cursix_cfg.tp_claim || !name[0])
    return 1;
  for (int i = 0; i < g_nclaims; i++)
    if (!strcmp(g_claims[i].name, name))
      return g_claims[i].fd == fd;
  if (g_nclaims < CURSIX_MAX_DEVS) {
    snprintf(g_claims[g_nclaims].name, CURSIX_NAME_LEN, "%s", name);
    g_claims[g_nclaims].fd = fd;
    g_nclaims++;
  }
  return 1;
}
_Bool cursix_claim(const char *name, int fd) {
  cursix_lock();
  _Bool r = cursix_claim_locked(name, fd);
  cursix_unlock();
  return r;
}

struct cursix_dev *cursix_dev_get_locked(int fd) {
  for (int i = 0; i < CURSIX_MAX_DEVS; i++)
    if (g_devs[i].used && g_devs[i].fd == fd)
      return &g_devs[i];
  if (!cursix_is_evdev(fd))
    return NULL;
  for (int i = 0; i < CURSIX_MAX_DEVS; i++) {
    if (g_devs[i].used)
      continue;
    struct cursix_dev *d = &g_devs[i];
    cursix_dev_reset(d);
    d->fd = fd;
    if (!probe(fd, d)) {
      cursix_dev_reset(d);
      return NULL;
    }
    d->used = 1;
    cursix_dev_finalize(d);
    cursix_log("fd %d %s '%s' kind=%s gain=%.3f fake=%d strip=%d "
               "range=[%d..%d]x[%d..%d] res=%d/%d thr=%.1f dz=%d/%d",
               fd, d->path, d->name, cursix_kind_name(d->kind), d->gain,
               d->fake, d->strip, d->x_min, d->x_max, d->y_min, d->y_max,
               d->x_res, d->y_res, d->threshold, d->dz_x, d->dz_y);
    return d;
  }
  cursix_log("device table full, fd %d unfiltered", fd);
  return NULL;
}

// fd nums get reused, stale state would cause issues with new devices
void cursix_dev_forget(int fd) {
  cursix_lock();
  for (int i = 0; i < CURSIX_MAX_DEVS; i++)
    if (g_devs[i].used && g_devs[i].fd == fd)
      cursix_dev_reset(&g_devs[i]);
  for (int i = 0; i < g_nclaims; i++)
    if (g_claims[i].fd == fd)
      g_claims[i] = g_claims[--g_nclaims];
  cursix_unlock();
}
