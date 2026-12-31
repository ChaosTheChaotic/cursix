#define _GNU_SOURCE
#include "../src/private/cursix_internal.h"
#include <cmocka.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdlib.h>

static int setup(void **st) {
  (void)st;
  return 0;
}

static void clear_env(void) {
  static const char *vars[] = {"CURSIX_SPEED",
                               "CURSIX_MOUSE_SPEED",
                               "CURSIX_TOUCHPAD_SPEED",
                               "CURSIX_DEBUG",
                               "CURSIX_VERBOSE",
                               "CURSIX_DISABLE",
                               "CURSIX_SCROLL_MODE",
                               "CURSIX_SCROLL_THRESHOLD",
                               "FBBROWSER_POINTER_SPEED",
                               "FBBROWSER_SCROLL_DEBUG",
                               "QT_QPA_EGLFS_DEBUG",
                               "FBBROWSER_SCROLL_MODE",
                               "FBBROWSER_CLICK_DEADZONE_MM"};
  for (size_t i = 0; i < sizeof vars / sizeof vars[0]; i++)
    unsetenv(vars[i]);
}

static void defaults_leave_mouse_alone(void **st) {
  (void)st;
  clear_env();
  cursix_config_load();
  assert_float_equal(cursix_speed_factor(CURSIX_MOUSE), 1.0, 1e-9);
  assert_float_equal(cursix_speed_factor(CURSIX_TOUCHPAD), 1.0, 1e-9);
  assert_int_equal(cursix_cfg.tp_enable, 1);
  assert_int_equal(cursix_cfg.vt_enable, CURSIX_VT_DEFAULT);
}

// The old single knob must not slow the mouse down
static void legacy_speed_is_touchpad_only(void **st) {
  (void)st;
  clear_env();
  setenv("FBBROWSER_POINTER_SPEED", "-0.8", 1);
  cursix_config_load();
  assert_float_equal(cursix_speed_factor(CURSIX_MOUSE), 1.0, 1e-9);
  assert_float_equal(cursix_speed_factor(CURSIX_TOUCHPAD), 0.2, 1e-9);
}

static void global_speed_then_override(void **st) {
  (void)st;
  clear_env();
  setenv("CURSIX_SPEED", "-0.5", 1);
  cursix_config_load();
  assert_float_equal(cursix_speed_factor(CURSIX_MOUSE), 0.5, 1e-9);
  assert_float_equal(cursix_speed_factor(CURSIX_TOUCHPAD), 0.5, 1e-9);
  setenv("CURSIX_MOUSE_SPEED", "0", 1);
  cursix_config_load();
  assert_float_equal(cursix_speed_factor(CURSIX_MOUSE), 1.0, 1e-9);
  assert_float_equal(cursix_speed_factor(CURSIX_TOUCHPAD), 0.5, 1e-9);
}

static void invalid_values_are_ignored(void **st) {
  (void)st;
  clear_env();
  setenv("CURSIX_MOUSE_SPEED", "banana", 1);
  cursix_config_load();
  assert_float_equal(cursix_speed_factor(CURSIX_MOUSE), 1.0, 1e-9);
  setenv("CURSIX_MOUSE_SPEED", "-9", 1);
  cursix_config_load();
  assert_true(cursix_speed_factor(CURSIX_MOUSE) >= 0.01);
}

static void legacy_scroll_aliases(void **st) {
  (void)st;
  clear_env();
  setenv("FBBROWSER_SCROLL_MODE", "off", 1);
  setenv("FBBROWSER_CLICK_DEADZONE_MM", "0", 1);
  cursix_config_load();
  assert_int_equal(cursix_cfg.tp_scroll_mode, CURSIX_SCROLL_OFF);
  assert_float_equal(cursix_cfg.tp_deadzone_mm, 0.0, 1e-9);
}

int main(void) {
  const struct CMUnitTest t[] = {
      cmocka_unit_test_setup(defaults_leave_mouse_alone, setup),
      cmocka_unit_test_setup(legacy_speed_is_touchpad_only, setup),
      cmocka_unit_test_setup(global_speed_then_override, setup),
      cmocka_unit_test_setup(invalid_values_are_ignored, setup),
      cmocka_unit_test_setup(legacy_scroll_aliases, setup),
  };
  return cmocka_run_group_tests(t, NULL, NULL);
}
