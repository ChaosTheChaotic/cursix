#define _GNU_SOURCE
#include "../src/private/cursix_internal.h"
#include <cmocka.h>
#include <stdarg.h>
#include <stddef.h>

static struct cursix_dev d;

static int setup(void **st) {
  (void)st;
  cursix_config_defaults();
  cursix_cfg.fake_caps = CURSIX_FAKE_CAPS_ON;
  cursix_dev_reset(&d);
  d.kind = CURSIX_MOUSE;
  d.thread_ok = 1;
  cursix_dev_finalize(&d);
  return 0;
}
static void rel(int code, int v, struct input_event *e) {
  e->type = EV_REL;
  e->code = (unsigned short)code;
  e->value = v;
}

static void unity_is_bit_exact(void **st) {
  (void)st;
  struct input_event e[3] = {0};
  rel(REL_X, 7, &e[0]);
  rel(REL_Y, -9, &e[1]);
  rel(REL_WHEEL, 1, &e[2]);
  cursix_speed_apply(&d, e, 3);
  assert_int_equal(e[0].value, 7);
  assert_int_equal(e[1].value, -9);
  assert_int_equal(e[2].value, 1);
}

static void mouse_gain_applies(void **st) {
  (void)st;
  cursix_cfg.mouse_speed = -0.5;
  cursix_dev_finalize(&d);
  struct input_event e[3] = {0};
  rel(REL_X, 1, &e[0]);
  rel(REL_X, 1, &e[1]);
  rel(REL_X, 1, &e[2]);
  cursix_speed_apply(&d, e, 3);
  /* fractional residue is carried, so slow motion is not lost */
  assert_int_equal(e[0].value + e[1].value + e[2].value, 1);
}

static void wheel_is_never_scaled(void **st) {
  (void)st;
  cursix_cfg.mouse_speed = -0.9;
  cursix_dev_finalize(&d);
  struct input_event e[2] = {0};
  rel(REL_WHEEL, 3, &e[0]);
  rel(REL_HWHEEL, -2, &e[1]);
  cursix_speed_apply(&d, e, 2);
  assert_int_equal(e[0].value, 3);
  assert_int_equal(e[1].value, -2);
}

static void classes_are_independent(void **st) {
  (void)st;
  cursix_cfg.mouse_speed = -0.9;
  cursix_cfg.touchpad_speed = 0.0;
  assert_float_equal(cursix_speed_factor(CURSIX_MOUSE), 0.1, 1e-9);
  assert_float_equal(cursix_speed_factor(CURSIX_TOUCHPAD), 1.0, 1e-9);
  d.kind = CURSIX_TOUCHPAD;
  cursix_dev_finalize(&d);
  struct input_event e[1] = {0};
  rel(REL_X, 40, &e[0]);
  cursix_speed_apply(&d, e, 1);
  assert_int_equal(e[0].value, 40);
}

static void abs_is_never_rewritten(void **st) {
  (void)st;
  cursix_cfg.mouse_speed = -0.5;
  cursix_dev_finalize(&d);
  struct input_event e[1] = {0};
  e[0].type = EV_ABS;
  e[0].code = ABS_MT_POSITION_X;
  e[0].value = 1234;
  cursix_speed_apply(&d, e, 1);
  assert_int_equal(e[0].value, 1234);
}

int main(void) {
  const struct CMUnitTest t[] = {
      cmocka_unit_test_setup(unity_is_bit_exact, setup),
      cmocka_unit_test_setup(mouse_gain_applies, setup),
      cmocka_unit_test_setup(wheel_is_never_scaled, setup),
      cmocka_unit_test_setup(classes_are_independent, setup),
      cmocka_unit_test_setup(abs_is_never_rewritten, setup),
  };
  return cmocka_run_group_tests(t, NULL, NULL);
}
