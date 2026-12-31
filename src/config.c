#define _GNU_SOURCE
#include "private/cursix_internal.h"

#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/syscall.h>
#include <unistd.h>

struct cursix_config cursix_cfg;

const char *cursix_version(void) { return CURSIX_VERSION; }

void cursix_log(const char *fmt, ...) {
  if (!cursix_cfg.debug)
    return;
  va_list ap;
  va_start(ap, fmt);
  fputs("cursix: ", stderr);
  vfprintf(stderr, fmt, ap);
  fputc('\n', stderr);
  va_end(ap);
}

void cursix_vlog(const char *fmt, ...) {
  if (!cursix_cfg.verbose)
    return;
  va_list ap;
  va_start(ap, fmt);
  fputs("cursix: ", stderr);
  vfprintf(stderr, fmt, ap);
  fputc('\n', stderr);
  va_end(ap);
}

void cursix_config_defaults(void) {
  memset(&cursix_cfg, 0, sizeof cursix_cfg);

  cursix_cfg.enabled = 1;
  cursix_cfg.mouse_speed = 0.0;
  cursix_cfg.touchpad_speed = 0.0;
  cursix_cfg.other_speed = 0.0;

  cursix_cfg.tp_enable = 1;
  cursix_cfg.tp_scroll_mode = CURSIX_SCROLL_AUTO;
  cursix_cfg.tp_natural = 1;
  cursix_cfg.tp_strip = 1;
  cursix_cfg.tp_claim = 1;
  cursix_cfg.tp_threshold = 20.0;
  cursix_cfg.tp_threshold_frac = 0.01;
  cursix_cfg.tp_deadzone_mm = 2.0;
  cursix_cfg.tp_gain = 1.0;
  cursix_cfg.tp_normalize = 0;
  cursix_cfg.tp_units_per_mm = 12.0;

  cursix_cfg.fake_caps = CURSIX_FAKE_CAPS_ON;

  cursix_cfg.threads_any = 0;
  cursix_cfg.vt_enable = CURSIX_VT_DEFAULT;
  cursix_cfg.child_disable = 1;
  snprintf(cursix_cfg.child_pattern, sizeof cursix_cfg.child_pattern, "%s",
           "--type=");
}

static const char *envv(const char *suffix, const char *legacy) {
  char buf[128];
  snprintf(buf, sizeof buf, "CURSIX_%s", suffix);
  const char *v = getenv(buf);
  if (v && *v)
    return v;
  if (legacy) {
    v = getenv(legacy);
    if (v && *v)
      return v;
  }
  return NULL;
}

static _Bool env_bool(const char *s, const char *legacy, _Bool dflt) {
  const char *v = envv(s, legacy);
  if (!v)
    return dflt;
  if (!strcasecmp(v, "0") || !strcasecmp(v, "false") || !strcasecmp(v, "no") ||
      !strcasecmp(v, "off"))
    return 0;
  return 1;
}

static double env_num(const char *s, const char *legacy, double dflt, double lo,
                      double hi) {
  const char *v = envv(s, legacy);
  if (!v)
    return dflt;
  char *end;
  double d = strtod(v, &end);
  if (end == v || *end != '\0') {
    cursix_log("ignoring invalid %s='%s'", s, v);
    return dflt;
  }
  if (d < lo)
    d = lo;
  if (d > hi)
    d = hi;
  return d;
}

static void env_str(const char *s, const char *legacy, char *dst, size_t cap) {
  const char *v = envv(s, legacy);
  if (v)
    snprintf(dst, cap, "%s", v);
}

// Raw syscalls here to avoid stdio recursing into our read() interposer
static _Bool cmdline_has(const char *needle) {
  char buf[8192];
  long fd =
      syscall(SYS_openat, AT_FDCWD, "/proc/self/cmdline", 0 /*O_RDONLY*/, 0);
  if (fd < 0)
    return 0;
  long n = syscall(SYS_read, fd, buf, sizeof buf - 1);
  syscall(SYS_close, fd);
  if (n <= 0)
    return 0;
  buf[n] = '\0';
  size_t nl = strlen(needle);
  if (!nl)
    return 0;
  for (long i = 0; i < n; i += (long)strlen(buf + i) + 1)
    if (!strncmp(buf + i, needle, nl))
      return 1;
  return 0;
}

void cursix_config_load(void) {
  cursix_config_defaults();
  struct cursix_config *c = &cursix_cfg;

  c->debug = env_bool("DEBUG", "QT_QPA_EGLFS_DEBUG", 0);
  c->verbose = env_bool("VERBOSE", "FBBROWSER_SCROLL_DEBUG", 0);
  if (c->verbose)
    c->debug = 1;
  c->enabled = !env_bool("DISABLE", NULL, 0);

  double base = env_num("SPEED", NULL, 0.0, -1.0, 1.0);
  c->mouse_speed = c->touchpad_speed = c->other_speed = base;

  // Legacy single knob only affects touchpad, mice factor is 1.0 unless
  // MOUSE_SPEED/SPEED is set
  c->touchpad_speed = env_num("TOUCHPAD_SPEED", "FBBROWSER_POINTER_SPEED",
                              c->touchpad_speed, -1.0, 1.0);
  c->mouse_speed = env_num("MOUSE_SPEED", NULL, c->mouse_speed, -1.0, 1.0);
  c->other_speed = env_num("OTHER_SPEED", NULL, c->other_speed, -1.0, 1.0);

  c->tp_enable = env_bool("TOUCHPAD", NULL, c->tp_enable);
  c->tp_natural =
      env_bool("SCROLL_NATURAL", "FBBROWSER_SCROLL_NATURAL", c->tp_natural);
  c->tp_strip = env_bool("STRIP", "FBBROWSER_SCROLL_STRIP", c->tp_strip);
  c->tp_claim = env_bool("CLAIM", "FBBROWSER_SCROLL_CLAIM", c->tp_claim);

  const char *m = envv("SCROLL_MODE", "FBBROWSER_SCROLL_MODE");
  if (m) {
    if (!strcasecmp(m, "synth"))
      c->tp_scroll_mode = CURSIX_SCROLL_SYNTH;
    else if (!strcasecmp(m, "off"))
      c->tp_scroll_mode = CURSIX_SCROLL_OFF;
    else if (!strcasecmp(m, "auto"))
      c->tp_scroll_mode = CURSIX_SCROLL_AUTO;
    else
      cursix_log("ignoring invalid SCROLL_MODE='%s'", m);
  }

  const char *th = envv("SCROLL_THRESHOLD", "FBBROWSER_SCROLL_THRESHOLD");
  if (th) {
    char *e;
    double v = strtod(th, &e);
    if (e != th && *e == '\0' && v > 0) {
      c->tp_threshold = v;
      c->tp_threshold_frac = 0;
    }
  }

  c->tp_threshold_frac =
      env_num("SCROLL_THRESHOLD_FRAC", NULL, c->tp_threshold_frac, 0.0, 1.0);
  c->tp_deadzone_mm =
      env_num("CLICK_DEADZONE_MM", "FBBROWSER_CLICK_DEADZONE_MM",
              c->tp_deadzone_mm, 0.0, 50.0);
  c->tp_gain = env_num("TOUCHPAD_GAIN", NULL, c->tp_gain, 0.01, 20.0);
  c->tp_normalize = env_bool("TOUCHPAD_NORMALIZE", NULL, c->tp_normalize);
  c->tp_units_per_mm =
      env_num("TOUCHPAD_UNITS_PER_MM", NULL, c->tp_units_per_mm, 0.1, 200.0);

  const char *fc = envv("FAKE_CAPS", NULL);
  if (fc) {
    if (!strcasecmp(fc, "auto"))
      c->fake_caps = CURSIX_FAKE_CAPS_AUTO;
    else if (!strcasecmp(fc, "on") || !strcasecmp(fc, "1") ||
             !strcasecmp(fc, "true"))
      c->fake_caps = CURSIX_FAKE_CAPS_ON;
    else if (!strcasecmp(fc, "off") || !strcasecmp(fc, "0") ||
             !strcasecmp(fc, "false"))
      c->fake_caps = CURSIX_FAKE_CAPS_OFF;
    else
      cursix_log("ignoring invalid FAKE_CAPS='%s'", fc);
  }

  const char *thr = envv("THREADS", NULL);
  if (thr)
    c->threads_any = !strcasecmp(thr, "any");

  c->vt_enable = env_bool("VT", NULL, c->vt_enable);
  c->child_disable = !env_bool("CHILDREN", NULL, 0);

  env_str("CHILD_PATTERN", NULL, c->child_pattern, sizeof c->child_pattern);
  env_str("DEVICES", NULL, c->devices, sizeof c->devices);
  env_str("IGNORE", NULL, c->ignore, sizeof c->ignore);

  const char *ff = envv("PRIMARY_FD", "FBBROWSER_SCROLL_PRIMARY_FD");
  if (ff)
    c->force_fd = atoi(ff);

  if (c->child_disable && cmdline_has(c->child_pattern)) {
    c->enabled = 0;
    cursix_log("child process ('%s'), standing down", c->child_pattern);
  }

  const char *fake_caps_str = (c->fake_caps == CURSIX_FAKE_CAPS_AUTO) ? "auto"
                              : (c->fake_caps == CURSIX_FAKE_CAPS_ON) ? "on"
                                                                      : "off";

  cursix_log("v%s enabled=%d mouse=%.3f touchpad=%.3f fake_caps=%s vt=%d",
             CURSIX_VERSION, c->enabled, 1.0 + c->mouse_speed,
             1.0 + c->touchpad_speed, fake_caps_str, c->vt_enable);
}
