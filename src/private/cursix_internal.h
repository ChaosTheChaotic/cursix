#ifndef CURSIX_INTERNAL_H
#define CURSIX_INTERNAL_H

#include <linux/input.h>
#include <stddef.h>
#include <sys/types.h>

#ifndef CURSIX_VERSION
#define CURSIX_VERSION "0.1.0"
#endif
#ifndef REL_WHEEL_HI_RES
#define REL_WHEEL_HI_RES 0x0b
#endif
#ifndef REL_HWHEEL_HI_RES
#define REL_HWHEEL_HI_RES 0x0c
#endif
#ifndef INPUT_PROP_POINTER
#define INPUT_PROP_POINTER 0x00
#endif
#ifndef INPUT_PROP_DIRECT
#define INPUT_PROP_DIRECT 0x01
#endif
#ifndef INPUT_PROP_BUTTONPAD
#define INPUT_PROP_BUTTONPAD 0x02
#endif
#ifndef INPUT_PROP_MAX
#define INPUT_PROP_MAX 0x1f
#endif

#define CURSIX_MAX_SLOTS 32
#define CURSIX_MAX_DEVS 16
#define CURSIX_FRAME_BUF 128
#define CURSIX_OUTQ_CAP 512
#define CURSIX_NAME_LEN 256
#define CURSIX_PATH_LEN 128

#define CURSIX_WORD (8 * sizeof(unsigned long))
#define CURSIX_BITARR(max) (((max) / CURSIX_WORD) + 2)

#define CURSIX_VT_DEFAULT 0

enum cursix_kind {
  CURSIX_NONE = 0,
  CURSIX_KEYBOARD,
  CURSIX_MOUSE,
  CURSIX_TOUCHPAD,
  CURSIX_TOUCHSCREEN,
  CURSIX_TABLET,
  CURSIX_OTHER
};

enum cursix_scroll_mode {
  CURSIX_SCROLL_AUTO = 0,
  CURSIX_SCROLL_SYNTH = 1,
  CURSIX_SCROLL_OFF = 2,
};

enum cursix_fake_caps {
  CURSIX_FAKE_CAPS_AUTO = -1,
  CURSIX_FAKE_CAPS_OFF = 0,
  CURSIX_FAKE_CAPS_ON = 1,
};

struct cursix_config {
  _Bool enabled, debug, verbose;
  double mouse_speed, touchpad_speed, other_speed; // -1..1, factor = 1 + v
  _Bool tp_enable;                                 // synthesize MT -> REL
  enum cursix_scroll_mode tp_scroll_mode;          // auto, force synth, off
  _Bool tp_natural, tp_strip, tp_claim;
  double tp_threshold, tp_threshold_frac, tp_deadzone_mm;
  double tp_gain;     // extra multiplier on synthesized deltas
  _Bool tp_normalize; // convert device units -> mm -> units
  double tp_units_per_mm;
  enum cursix_fake_caps fake_caps;
  _Bool threads_any, vt_enable, child_disable;
  char child_pattern[64];
  char devices[256], ignore[256];
  int force_fd;
};
extern struct cursix_config cursix_cfg;

void cursix_config_defaults(void);
void cursix_config_load(void); // env only, no syscalls beyond cmdline
void cursix_log(const char *fmt, ...);
void cursix_vlog(const char *fmt, ...);

// filled by probe(), consumed by pure classify()
struct cursix_probe {
  _Bool has_rel_xy, has_abs_xy, has_mt, has_keys;
  _Bool has_tool_finger, has_tool_doubletap, has_btn_left;
  _Bool has_wheel, has_hwheel;
  _Bool prop_pointer, prop_direct, prop_buttonpad;
};

struct cursix_slot {
  _Bool active;
  int x, y;
};

struct cursix_dev {
  int fd;
  _Bool used;
  dev_t rdev;
  enum cursix_kind kind;
  char name[CURSIX_NAME_LEN], path[CURSIX_PATH_LEN];

  _Bool has_mt, has_legacy, can_count, has_wheel;
  _Bool fake, synth_active, swallow, strip;
  _Bool claim_checked, thread_ok, matched, ignored;
  double gain, residual[2], synth_res[2];

  int x_min, x_max, y_min, y_max, x_res, y_res;
  double threshold, scroll_accum;
  int dz_x, dz_y, jmp_max;

  int cur_slot, mt_fingers;
  struct cursix_slot slots[CURSIX_MAX_SLOTS];
  _Bool bt_finger, bt_touch, bt_double, bt_triple, bt_quad;
  int prev_cnt, last_x, last_y;
  _Bool has_last;
  int btn_mask;
  _Bool dz_active;
  int press_x, press_y;
  _Bool driver_scroll_known, driver_scroll;

  struct input_event pend[CURSIX_FRAME_BUF];
  size_t pend_n;
  struct input_event outq[CURSIX_OUTQ_CAP];
  size_t outq_n;
  _Bool overflow_warned;
  struct timeval stamp;
  unsigned long frames, n_motion, n_wheel;
};

// device.c
int cursix_raw_ioctl(int fd, unsigned long req, void *arg);
_Bool cursix_is_evdev(int fd);
enum cursix_kind cursix_classify(const struct cursix_probe *p);
void cursix_dev_reset(struct cursix_dev *d);
void cursix_dev_finalize(struct cursix_dev *d);
struct cursix_dev *cursix_dev_get_locked(int fd);
void cursix_dev_forget(int fd);
_Bool cursix_claim(const char *name, int fd);
_Bool cursix_claim_locked(const char *name, int fd);
void cursix_lock(void);
void cursix_unlock(void);
const char *cursix_kind_name(enum cursix_kind k);

// speed.c
double cursix_speed_factor(enum cursix_kind k);
void cursix_speed_apply(struct cursix_dev *d, struct input_event *ev, size_t n);

// touchpad.c
void cursix_touchpad_update(struct cursix_dev *d, const struct input_event *e);
void cursix_touchpad_flush(struct cursix_dev *d, const struct input_event *syn);
void cursix_touchpad_resync(struct cursix_dev *d);
void cursix_q_push(struct cursix_dev *d, unsigned short t, unsigned short c,
                   int v);
void cursix_q_push_ev(struct cursix_dev *d, const struct input_event *e);

// pipeline.c - both return a byte count
size_t cursix_process(struct cursix_dev *d, struct input_event *ev, size_t n,
                      size_t max_n);
size_t cursix_handle_read(int fd, struct input_event *ev, size_t n,
                          size_t max_n);

// caps.c
_Bool cursix_caps_is_getbit(unsigned long req);
_Bool cursix_caps_should_filter(const struct cursix_dev *d);
void cursix_caps_rewrite(const struct cursix_dev *d, unsigned long req,
                         void *bits, size_t bytes);

// vt.c
void cursix_vt_inspect(const struct input_event *ev, size_t n);
void cursix_vt_set_backend(void (*fn)(int vt));
void cursix_vt_reset(void);

// bits
static inline int cursix_bit(int nr, const unsigned long *a, size_t bytes) {
  size_t w = (size_t)nr / CURSIX_WORD;
  if (nr < 0 || w * sizeof(unsigned long) >= bytes)
    return 0;
  return (int)((a[w] >> ((size_t)nr % CURSIX_WORD)) & 1UL);
}
static inline void cursix_setbit(int nr, unsigned long *a, size_t bytes) {
  size_t w = (size_t)nr / CURSIX_WORD;
  if (nr >= 0 && w * sizeof(unsigned long) < bytes)
    a[w] |= 1UL << ((size_t)nr % CURSIX_WORD);
}
static inline void cursix_clrbit(int nr, unsigned long *a, size_t bytes) {
  size_t w = (size_t)nr / CURSIX_WORD;
  if (nr >= 0 && w * sizeof(unsigned long) < bytes)
    a[w] &= ~(1UL << ((size_t)nr % CURSIX_WORD));
}
#endif
