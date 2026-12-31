#define _GNU_SOURCE
#include "private/cursix_internal.h"

// Per class gain, real mice are already correct, only the touchpad needs to be
// mutated as its synthesized deltas are in raw dev units
double cursix_speed_factor(enum cursix_kind k) {
  double v = k == CURSIX_MOUSE      ? cursix_cfg.mouse_speed
             : k == CURSIX_TOUCHPAD ? cursix_cfg.touchpad_speed
                                    : cursix_cfg.other_speed;
  if (v < -1.0)
    v = -1.0;
  if (v > 1.0)
    v = 1.0;
  double f = 1.0 + v;
  return f < 0.01 ? 0.01 : f;
}

// REL motion only, wheel steps are never scaled and ABS is never rewritten
void cursix_speed_apply(struct cursix_dev *d, struct input_event *ev,
                        size_t n) {
  if (d->gain == 1.0)
    return;
  for (size_t i = 0; i < n; i++) {
    if (ev[i].type != EV_REL)
      continue;
    int axis;
    if (ev[i].code == REL_X)
      axis = 0;
    else if (ev[i].code == REL_Y)
      axis = 1;
    else
      continue;
    double x = d->residual[axis] + (double)ev[i].value * d->gain;
    int out = (int)x; // trunc toward zero, symmetric
    d->residual[axis] = x - out;
    ev[i].value = out;
  }
}
