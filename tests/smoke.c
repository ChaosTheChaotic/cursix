/* No cmocka needed, so `ctest` always has at least one real test. */
#include "../src/private/cursix_internal.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  cursix_config_defaults();
  cursix_cfg.fake_caps = CURSIX_FAKE_CAPS_ON;
  assert(cursix_speed_factor(CURSIX_MOUSE) == 1.0);

  struct cursix_dev d;
  cursix_dev_reset(&d);
  d.fd = 7;
  d.used = 1;
  d.kind = CURSIX_TOUCHPAD;
  d.has_mt = 1;
  d.x_max = 10000;
  d.y_max = 6000;
  d.x_res = d.y_res = 100;
  snprintf(d.name, sizeof d.name, "smoke pad");
  d.thread_ok = 1;
  cursix_dev_finalize(&d);
  assert(d.fake && d.synth_active && d.strip);

  struct input_event ev[16];
  memset(ev, 0, sizeof ev);
  int n = 0;
  ev[n++] = (struct input_event){
      .type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = 1};
  ev[n++] = (struct input_event){
      .type = EV_ABS, .code = ABS_MT_POSITION_X, .value = 1000};
  ev[n++] = (struct input_event){
      .type = EV_ABS, .code = ABS_MT_POSITION_Y, .value = 1000};
  ev[n++] = (struct input_event){.type = EV_SYN, .code = SYN_REPORT};
  size_t bytes = cursix_process(&d, ev, (size_t)n, 16);
  assert(bytes % sizeof(struct input_event) == 0);

  memset(ev, 0, sizeof ev);
  n = 0;
  ev[n++] = (struct input_event){
      .type = EV_ABS, .code = ABS_MT_POSITION_X, .value = 1030};
  ev[n++] = (struct input_event){
      .type = EV_ABS, .code = ABS_MT_POSITION_Y, .value = 1010};
  ev[n++] = (struct input_event){.type = EV_SYN, .code = SYN_REPORT};
  bytes = cursix_process(&d, ev, (size_t)n, 16);
  int dx = 0, dy = 0;
  for (size_t i = 0; i < bytes / sizeof ev[0]; i++) {
    assert(ev[i].type != EV_ABS);
    if (ev[i].type == EV_REL && ev[i].code == REL_X)
      dx += ev[i].value;
    if (ev[i].type == EV_REL && ev[i].code == REL_Y)
      dy += ev[i].value;
  }
  assert(dx == 30 && dy == 10);
  puts("smoke ok");
  return 0;
}
