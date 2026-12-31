#define _GNU_SOURCE
#include "../src/private/cursix_internal.h"
#include <cmocka.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

static struct cursix_dev d;
static struct input_event ev[64];
static size_t n;

static void mk(enum cursix_kind kind) {
  cursix_config_defaults();
  cursix_cfg.fake_caps = CURSIX_FAKE_CAPS_ON;
  cursix_dev_reset(&d);
  d.fd = 9;
  d.used = 1;
  d.kind = kind;
  d.thread_ok = 1;
  d.has_mt = kind == CURSIX_TOUCHPAD || kind == CURSIX_TOUCHSCREEN;
  d.x_min = d.y_min = 0;
  d.x_max = 10000;
  d.y_max = 6000;
  d.x_res = d.y_res = 100; /* 100 units per mm */
  snprintf(d.name, sizeof d.name, "unit pad");
  cursix_dev_finalize(&d);
  n = 0;
  memset(ev, 0, sizeof ev);
}
static int setup(void **st) {
  (void)st;
  mk(CURSIX_TOUCHPAD);
  return 0;
}

static void add(int type, int code, int value) {
  ev[n].type = (unsigned short)type;
  ev[n].code = (unsigned short)code;
  ev[n].value = value;
  n++;
}
static void syn(void) { add(EV_SYN, SYN_REPORT, 0); }
static size_t run(size_t max_n) {
  size_t bytes = cursix_process(&d, ev, n, max_n);
  n = 0;
  return bytes / sizeof(struct input_event);
}
static int sum_rel(size_t count, int code) {
  int s = 0;
  for (size_t i = 0; i < count; i++)
    if (ev[i].type == EV_REL && ev[i].code == code)
      s += ev[i].value;
  return s;
}
static int has_type(size_t count, int type) {
  for (size_t i = 0; i < count; i++)
    if (ev[i].type == type)
      return 1;
  return 0;
}
static void touchdown(int x, int y) {
  add(EV_ABS, ABS_MT_TRACKING_ID, 11);
  add(EV_ABS, ABS_MT_POSITION_X, x);
  add(EV_ABS, ABS_MT_POSITION_Y, y);
  add(EV_KEY, BTN_TOUCH, 1);
  add(EV_KEY, BTN_TOOL_FINGER, 1);
  syn();
}

static void one_finger_becomes_relative(void **st) {
  (void)st;
  touchdown(1000, 1000);
  size_t c = run(64);
  assert_false(has_type(c, EV_ABS)); /* stripped to match fake caps */
  add(EV_ABS, ABS_MT_POSITION_X, 1040);
  add(EV_ABS, ABS_MT_POSITION_Y, 1015);
  syn();
  c = run(64);
  assert_int_equal(sum_rel(c, REL_X), 40);
  assert_int_equal(sum_rel(c, REL_Y), 15);
}

static void two_fingers_scroll_one_does_not(void **st) {
  (void)st;
  touchdown(1000, 1000);
  run(64);
  add(EV_ABS, ABS_MT_SLOT, 1);
  add(EV_ABS, ABS_MT_TRACKING_ID, 12);
  add(EV_ABS, ABS_MT_POSITION_X, 1000);
  add(EV_ABS, ABS_MT_POSITION_Y, 1100);
  add(EV_KEY, BTN_TOOL_DOUBLETAP, 1);
  syn();
  run(64); /* contact count change: rebaseline */
  add(EV_ABS, ABS_MT_SLOT, 0);
  add(EV_ABS, ABS_MT_POSITION_Y, 1100);
  add(EV_ABS, ABS_MT_SLOT, 1);
  add(EV_ABS, ABS_MT_POSITION_Y, 1200);
  syn();
  size_t c = run(64);
  assert_int_equal(sum_rel(c, REL_WHEEL), 1); /* avg +100, threshold 60 */
  assert_int_equal(sum_rel(c, REL_X), 0);     /* no cursor motion on 2F */
}

static void native_wheel_needs_two_fingers(void **st) {
  (void)st;
  cursix_cfg.tp_scroll_mode = CURSIX_SCROLL_SYNTH;
  cursix_dev_finalize(&d);
  touchdown(1000, 1000);
  run(64);
  add(EV_REL, REL_WHEEL, 1); /* driver scroll on one finger */
  syn();
  size_t c = run(64);
  assert_int_equal(sum_rel(c, REL_WHEEL), 0);
}

static void clickpad_roll_is_not_a_drag(void **st) {
  (void)st;
  touchdown(1000, 1000);
  run(64);
  add(EV_KEY, BTN_LEFT, 1);
  syn();
  size_t c = run(64);
  assert_int_equal(sum_rel(c, REL_X), 0);
  add(EV_ABS, ABS_MT_POSITION_X, 1050); /* 0.5 mm roll: inside 2 mm zone */
  syn();
  c = run(64);
  assert_int_equal(sum_rel(c, REL_X), 0);
  add(EV_ABS, ABS_MT_POSITION_X, 1400); /* real drag */
  syn();
  c = run(64);
  assert_int_equal(sum_rel(c, REL_X), 350);
  add(EV_KEY, BTN_LEFT, 0);
  syn();
  c = run(64);
  int released = 0;
  for (size_t i = 0; i < c; i++)
    if (ev[i].type == EV_KEY && ev[i].code == BTN_LEFT && ev[i].value == 0)
      released = 1;
  assert_true(released);
}

/* A read() can split a frame; a button release must survive the split. */
static void split_reads_keep_buttons(void **st) {
  (void)st;
  touchdown(1000, 1000);
  run(64);
  add(EV_KEY, BTN_LEFT, 1);
  size_t c = run(64); /* no SYN yet */
  assert_int_equal(c, 1);
  assert_int_equal(ev[0].type, EV_SYN);
  syn();
  c = run(64);
  int down = 0;
  for (size_t i = 0; i < c; i++)
    if (ev[i].type == EV_KEY && ev[i].code == BTN_LEFT && ev[i].value == 1)
      down = 1;
  assert_true(down);
  add(EV_KEY, BTN_LEFT, 0);
  run(64);
  syn();
  c = run(64);
  int up = 0;
  for (size_t i = 0; i < c; i++)
    if (ev[i].type == EV_KEY && ev[i].code == BTN_LEFT && ev[i].value == 0)
      up = 1;
  assert_true(up);
}

static void small_buffers_never_lose_events(void **st) {
  (void)st;
  /* This test is about draining outq across small read() buffers, not about
   * the clickpad dead zone. With the default 2 mm zone, a frame carrying
   * BTN_LEFT *and* motion is a click by design and its motion is suppressed. */
  cursix_cfg.tp_deadzone_mm = 0.0;
  cursix_dev_finalize(&d);
  touchdown(1000, 1000);
  run(64);
  add(EV_ABS, ABS_MT_POSITION_X, 1100);
  add(EV_ABS, ABS_MT_POSITION_Y, 1100);
  add(EV_KEY, BTN_LEFT, 1);
  syn();
  int dx = 0, dy = 0, keys = 0;
  size_t c;
  int guard = 0;
  do {
    c = run(2); /* deliver 2 events at a time */
    dx += sum_rel(c, REL_X);
    dy += sum_rel(c, REL_Y);
    for (size_t i = 0; i < c; i++) {
      if (ev[i].type == EV_KEY)
        keys++;
    }
    n = 0;
  } while (d.outq_n && ++guard < 32);
  assert_int_equal(dx, 100);
  assert_int_equal(dy, 100);
  assert_int_equal(keys, 1);
}

static void mouse_is_passed_through(void **st) {
  (void)st;
  mk(CURSIX_MOUSE);
  add(EV_REL, REL_X, 5);
  add(EV_REL, REL_Y, -3);
  syn();
  size_t c = run(64);
  assert_int_equal(c, 3);
  assert_int_equal(ev[0].value, 5);
  assert_int_equal(ev[1].value, -3);
}

static void touchscreen_is_left_alone(void **st) {
  (void)st;
  mk(CURSIX_TOUCHSCREEN);
  add(EV_ABS, ABS_MT_TRACKING_ID, 3);
  add(EV_ABS, ABS_MT_POSITION_X, 500);
  add(EV_ABS, ABS_MT_POSITION_Y, 500);
  syn();
  size_t c = run(64);
  assert_true(has_type(c, EV_ABS));
  assert_int_equal(sum_rel(c, REL_X), 0);
}

static void implausible_jump_is_dropped(void **st) {
  (void)st;
  touchdown(1000, 1000);
  run(64);
  add(EV_ABS, ABS_MT_POSITION_X, 9000); /* > jmp_max (3000) */
  syn();
  size_t c = run(64);
  assert_int_equal(sum_rel(c, REL_X), 0);
}

static void press_frame_drag_is_delivered(void **st) {
  (void)st;
  touchdown(1000, 1000);
  run(64);
  add(EV_ABS, ABS_MT_POSITION_X, 1600); /* 6 mm: well outside the 2 mm zone */
  add(EV_KEY, BTN_LEFT, 1);
  syn();
  size_t c = run(64);
  assert_int_equal(sum_rel(c, REL_X), 600);
}

int main(void) {
  const struct CMUnitTest t[] = {
      cmocka_unit_test_setup(one_finger_becomes_relative, setup),
      cmocka_unit_test_setup(two_fingers_scroll_one_does_not, setup),
      cmocka_unit_test_setup(native_wheel_needs_two_fingers, setup),
      cmocka_unit_test_setup(clickpad_roll_is_not_a_drag, setup),
      cmocka_unit_test_setup(split_reads_keep_buttons, setup),
      cmocka_unit_test_setup(small_buffers_never_lose_events, setup),
      cmocka_unit_test_setup(mouse_is_passed_through, setup),
      cmocka_unit_test_setup(touchscreen_is_left_alone, setup),
      cmocka_unit_test_setup(implausible_jump_is_dropped, setup),
      cmocka_unit_test_setup(press_frame_drag_is_delivered, setup),
  };
  return cmocka_run_group_tests(t, NULL, NULL);
}
