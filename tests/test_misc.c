#define _GNU_SOURCE
#include "../src/private/cursix_internal.h"
#include <cmocka.h>
#include <stdarg.h>
#include <stddef.h>
#include <string.h>
#include <sys/ioctl.h>

static int last_vt;
static void record_vt(int vt) { last_vt = vt; }

static int setup(void **st) {
  (void)st;
  cursix_config_defaults();
  cursix_cfg.vt_enable = 1;
  cursix_cfg.fake_caps = CURSIX_FAKE_CAPS_ON;
  last_vt = 0;
  cursix_vt_reset();
  cursix_vt_set_backend(record_vt);
  return 0;
}
static void key(int code, int value, struct input_event *e) {
  memset(e, 0, sizeof *e);
  e->type = EV_KEY;
  e->code = (unsigned short)code;
  e->value = value;
}

static void classify_by_props(void **st) {
  (void)st;
  struct cursix_probe p;
  memset(&p, 0, sizeof p);
  p.has_rel_xy = 1;
  assert_int_equal(cursix_classify(&p), CURSIX_MOUSE);
  memset(&p, 0, sizeof p);
  p.has_mt = 1;
  p.prop_pointer = 1;
  assert_int_equal(cursix_classify(&p), CURSIX_TOUCHPAD);
  p.prop_direct = 1;
  assert_int_equal(cursix_classify(&p), CURSIX_TOUCHSCREEN);
  memset(&p, 0, sizeof p);
  p.has_mt = 1;
  p.has_tool_finger = 1;
  p.has_tool_doubletap = 1;
  assert_int_equal(cursix_classify(&p), CURSIX_TOUCHPAD);
  memset(&p, 0, sizeof p);
  p.has_abs_xy = 1;
  assert_int_equal(cursix_classify(&p), CURSIX_TABLET);
  memset(&p, 0, sizeof p);
  p.has_keys = 1;
  assert_int_equal(cursix_classify(&p), CURSIX_KEYBOARD);
}

static void duplicate_names_are_claimed_once(void **st) {
  (void)st;
  cursix_dev_forget(101);
  cursix_dev_forget(102);
  assert_true(cursix_claim("dup pad", 101));
  assert_false(cursix_claim("dup pad", 102));
  cursix_dev_forget(101);
  assert_true(cursix_claim("dup pad", 102));
  cursix_dev_forget(102);
}

static void caps_match_what_we_emit(void **st) {
  (void)st;
  struct cursix_dev d;
  cursix_dev_reset(&d);
  d.kind = CURSIX_TOUCHPAD;
  d.has_mt = 1;
  d.thread_ok = 1;
  d.y_max = 6000;
  cursix_dev_finalize(&d);
  assert_true(cursix_caps_should_filter(&d));

  unsigned long evb[8] = {0};
  cursix_setbit(EV_ABS, evb, sizeof evb);
  cursix_caps_rewrite(&d, EVIOCGBIT(0, sizeof evb), evb, sizeof evb);
  assert_true(cursix_bit(EV_REL, evb, sizeof evb));
  assert_false(cursix_bit(EV_ABS, evb, sizeof evb));

  unsigned long relb[CURSIX_BITARR(REL_MAX)] = {0};
  cursix_caps_rewrite(&d, EVIOCGBIT(EV_REL, sizeof relb), relb, sizeof relb);
  assert_true(cursix_bit(REL_X, relb, sizeof relb));
  assert_true(cursix_bit(REL_Y, relb, sizeof relb));
  assert_true(cursix_bit(REL_WHEEL, relb, sizeof relb));

  unsigned long keyb[CURSIX_BITARR(KEY_MAX)] = {0};
  cursix_setbit(BTN_TOUCH, keyb, sizeof keyb);
  cursix_setbit(BTN_TOOL_FINGER, keyb, sizeof keyb);
  cursix_caps_rewrite(&d, EVIOCGBIT(EV_KEY, sizeof keyb), keyb, sizeof keyb);
  assert_false(cursix_bit(BTN_TOUCH, keyb, sizeof keyb));
  assert_false(cursix_bit(BTN_TOOL_FINGER, keyb, sizeof keyb));
  assert_true(cursix_bit(BTN_LEFT, keyb, sizeof keyb));

  unsigned long absb[CURSIX_BITARR(ABS_MAX)] = {0};
  cursix_setbit(ABS_MT_POSITION_X, absb, sizeof absb);
  cursix_caps_rewrite(&d, EVIOCGBIT(EV_ABS, sizeof absb), absb, sizeof absb);
  assert_false(cursix_bit(ABS_MT_POSITION_X, absb, sizeof absb));
}

static void vt_chord_switches(void **st) {
  (void)st;
  struct input_event e[4];
  key(KEY_LEFTCTRL, 1, &e[0]);
  key(KEY_LEFTALT, 1, &e[1]);
  key(KEY_F2, 1, &e[2]);
  cursix_vt_inspect(e, 3);
  assert_int_equal(last_vt, 2);
  key(KEY_F2, 2, &e[3]); /* autorepeat must not re-fire */
  last_vt = 0;
  cursix_vt_inspect(&e[3], 1);
  assert_int_equal(last_vt, 0);
  key(KEY_LEFTALT, 0, &e[0]);
  key(KEY_F5, 1, &e[1]);
  cursix_vt_inspect(e, 2);
  assert_int_equal(last_vt, 0); /* no Alt, no switch */
  key(KEY_RIGHTALT, 1, &e[0]);
  key(KEY_F12, 1, &e[1]);
  cursix_vt_inspect(e, 2);
  assert_int_equal(last_vt, 12);
}

static void vt_can_be_disabled(void **st) {
  (void)st;
  cursix_cfg.vt_enable = 0;
  struct input_event e[3];
  key(KEY_LEFTCTRL, 1, &e[0]);
  key(KEY_LEFTALT, 1, &e[1]);
  key(KEY_F3, 1, &e[2]);
  cursix_vt_inspect(e, 3);
  assert_int_equal(last_vt, 0);
}

int main(void) {
  const struct CMUnitTest t[] = {
      cmocka_unit_test_setup(classify_by_props, setup),
      cmocka_unit_test_setup(duplicate_names_are_claimed_once, setup),
      cmocka_unit_test_setup(caps_match_what_we_emit, setup),
      cmocka_unit_test_setup(vt_chord_switches, setup),
      cmocka_unit_test_setup(vt_can_be_disabled, setup),
  };
  return cmocka_run_group_tests(t, NULL, NULL);
}
