#define _GNU_SOURCE
#include "private/cursix_internal.h"

#include <stdlib.h>
#include <string.h>

#define CURSIX_FINGERS_MOTION 1
#define CURSIX_FINGERS_SCROLL 2
#define CURSIX_DRIVER_SCROLL_MIN_MOTION 2
#define CURSIX_TRACKING_ID_NONE -1

static _Bool is_wheel(int c) {
  return c == REL_WHEEL || c == REL_HWHEEL || c == REL_WHEEL_HI_RES ||
         c == REL_HWHEEL_HI_RES;
}
static _Bool is_touch_key(int c) {
  switch (c) {
  case BTN_TOUCH:
  case BTN_TOOL_FINGER:
  case BTN_TOOL_DOUBLETAP:
  case BTN_TOOL_TRIPLETAP:
  case BTN_TOOL_QUADTAP:
  case BTN_TOOL_QUINTTAP:
    return 1;
  default:
    return 0;
  }
}

void cursix_q_push(struct cursix_dev *d, unsigned short t, unsigned short c,
                   int v) {
  if (d->outq_n >= CURSIX_OUTQ_CAP) {
    // Never lose a button release, sacrifice motion instead
    size_t i = 0;
    while (i < d->outq_n && d->outq[i].type != EV_REL &&
           d->outq[i].type != EV_ABS)
      i++;
    if (i >= d->outq_n)
      i = 0;
    memmove(&d->outq[i], &d->outq[i + 1],
            (d->outq_n - i - 1) * sizeof d->outq[0]);
    d->outq_n--;
    if (!d->overflow_warned) {
      d->overflow_warned = 1;
      cursix_log("fd %d: output queue overflow, dropping motion", d->fd);
    }
  }
  struct input_event *e = &d->outq[d->outq_n++];
  memset(e, 0, sizeof *e);
  e->time = d->stamp;
  e->type = t;
  e->code = (unsigned short)c;
  e->value = v;
}
void cursix_q_push_ev(struct cursix_dev *d, const struct input_event *e) {
  cursix_q_push(d, e->type, e->code, e->value);
}

void cursix_touchpad_resync(struct cursix_dev *d) {
  memset(d->slots, 0, sizeof d->slots);
  d->cur_slot = d->mt_fingers = 0;
  d->bt_finger = d->bt_touch = d->bt_double = d->bt_triple = d->bt_quad = 0;
  d->prev_cnt = d->has_last = 0;
  d->scroll_accum = d->synth_res[0] = d->synth_res[1] = 0;
  d->btn_mask = d->dz_active = 0;
  d->pend_n = 0;
}

void cursix_touchpad_update(struct cursix_dev *d, const struct input_event *e) {
  d->stamp = e->time;
  if (e->type == EV_ABS) {
    int s = d->cur_slot;
    if (e->code == ABS_MT_SLOT) {
      d->cur_slot = e->value;
    } else if (s >= 0 && s < CURSIX_MAX_SLOTS) {
      if (e->code == ABS_MT_TRACKING_ID) {
        d->slots[s].active = e->value != CURSIX_TRACKING_ID_NONE;
        d->mt_fingers = 0;
        for (int i = 0; i < CURSIX_MAX_SLOTS; i++)
          if (d->slots[i].active)
            d->mt_fingers++;
      } else if (e->code == ABS_MT_POSITION_X) {
        d->slots[s].x = e->value;
      } else if (e->code == ABS_MT_POSITION_Y) {
        d->slots[s].y = e->value;
      }
    }
  } else if (e->type == EV_KEY) {
    switch (e->code) {
    case BTN_TOOL_FINGER:
      d->bt_finger = e->value;
      break;
    case BTN_TOOL_DOUBLETAP:
      d->bt_double = e->value;
      break;
    case BTN_TOOL_TRIPLETAP:
      d->bt_triple = e->value;
      break;
    case BTN_TOOL_QUADTAP:
      d->bt_quad = e->value;
      break;
    case BTN_TOUCH:
      d->bt_touch = e->value;
      break;
    default:
      break;
    }
  }
}

static int fingers_now(const struct cursix_dev *d) {
  int lf = 0;
  if (d->bt_finger)
    lf = 1;
  if (d->bt_touch && lf == 0)
    lf = 1;
  if (d->bt_double)
    lf = 2;
  if (d->bt_triple)
    lf = 3;
  if (d->bt_quad)
    lf = 4;
  return lf > d->mt_fingers ? lf : d->mt_fingers;
}
static void avg_xy(const struct cursix_dev *d, int *x, int *y, int *cnt) {
  long sx = 0, sy = 0;
  int c = 0;
  for (int i = 0; i < CURSIX_MAX_SLOTS; i++)
    if (d->slots[i].active) {
      sx += d->slots[i].x;
      sy += d->slots[i].y;
      c++;
    }
  *cnt = c;
  *x = c ? (int)(sx / c) : 0;
  *y = c ? (int)(sy / c) : 0;
}
static _Bool wants_synth(const struct cursix_dev *d) {
  if (cursix_cfg.tp_scroll_mode == CURSIX_SCROLL_SYNTH)
    return 1;
  if (cursix_cfg.tp_scroll_mode == CURSIX_SCROLL_OFF)
    return 0;
  return d->can_count && d->driver_scroll_known && !d->driver_scroll;
}
// Scrolling needs 2 fingers, a driver emitting wheel on one finger is supresed
// and we create our own from 2
static _Bool drop_wheel(const struct cursix_dev *d, int fingers) {
  if (cursix_cfg.tp_scroll_mode == CURSIX_SCROLL_OFF)
    return 0;
  if (!d->can_count)
    return 0;
  if (fingers < CURSIX_FINGERS_SCROLL)
    return 1;
  if (cursix_cfg.tp_scroll_mode == CURSIX_SCROLL_SYNTH)
    return 1;
  return d->driver_scroll_known && !d->driver_scroll;
}

static void emit_motion(struct cursix_dev *d, int dx, int dy) {
  double gx = dx, gy = dy;
  if (cursix_cfg.tp_normalize && d->x_res > 0 && d->y_res > 0) {
    gx = (double)dx / d->x_res * cursix_cfg.tp_units_per_mm;
    gy = (double)dy / d->y_res * cursix_cfg.tp_units_per_mm;
  }
  gx *= cursix_cfg.tp_gain;
  gy *= cursix_cfg.tp_gain;
  d->synth_res[0] += gx;
  d->synth_res[1] += gy;
  int ix = (int)d->synth_res[0], iy = (int)d->synth_res[1];
  d->synth_res[0] -= ix;
  d->synth_res[1] -= iy;
  if (ix)
    cursix_q_push(d, EV_REL, REL_X, ix);
  if (iy)
    cursix_q_push(d, EV_REL, REL_Y, iy);
  if (ix || iy) {
    d->n_motion++;
    cursix_vlog("fd %d: 1F dx=%d dy=%d", d->fd, ix, iy);
  }
}

void cursix_touchpad_flush(struct cursix_dev *d,
                           const struct input_event *syn) {
  d->frames++;
  if (d->swallow) {
    d->pend_n = 0;
    return;
  }

  if (!d->strip && !d->synth_active) {
    for (size_t j = 0; j < d->pend_n; j++)
      cursix_q_push_ev(d, &d->pend[j]);
    if (syn)
      cursix_q_push_ev(d, syn);
    d->pend_n = 0;
    return;
  }

  int x, y, cnt;
  avg_xy(d, &x, &y, &cnt);
  if (cnt != d->prev_cnt) {
    cursix_vlog("fd %d: contacts %d -> %d, resetting baselines", d->fd,
                d->prev_cnt, cnt);
    d->has_last = 0;
    d->scroll_accum = d->synth_res[0] = d->synth_res[1] = 0;
  }
  d->prev_cnt = cnt;
  int fingers = fingers_now(d);

  // On duplicate evdev nodes for one physical pad, the first one touched wins
  if (d->synth_active && !d->claim_checked && fingers >= 1) {
    if (!cursix_claim_locked(d->name, d->fd)) {
      cursix_log("fd %d: '%s' already claimed, deactivating", d->fd, d->name);
      d->synth_active = 0;
      d->swallow = 1; // caps were already faked, stay silent
      d->pend_n = 0;
      return;
    }
    d->claim_checked = 1;
  }

  _Bool drop = drop_wheel(d, fingers);
  _Bool synth_scroll = wants_synth(d);
  int wheels = 0;
  int motion2 =
      (cnt == CURSIX_FINGERS_SCROLL && d->has_last) ? abs(y - d->last_y) : 0;
  for (size_t j = 0; j < d->pend_n; j++)
    if (d->pend[j].type == EV_REL && is_wheel(d->pend[j].code) && !drop)
      wheels++;
  if (!d->driver_scroll_known && fingers == CURSIX_FINGERS_SCROLL &&
      motion2 > CURSIX_DRIVER_SCROLL_MIN_MOTION && wheels > 0) {
    d->driver_scroll_known = d->driver_scroll = 1;
    cursix_log("fd %d: driver scroll detected, not synthesizing", d->fd);
  }

  // While a physical button is held, small motion is a click
  for (size_t j = 0; j < d->pend_n; j++) {
    const struct input_event *e = &d->pend[j];
    if (e->type != EV_KEY || e->code < BTN_LEFT || e->code > BTN_MIDDLE)
      continue;
    int bit = 1 << (e->code - BTN_LEFT);
    if (e->value) {
      if (!d->btn_mask) {
        d->dz_active = 1;
        // arm the zone at the position before this frames motion
        d->press_x = d->has_last ? d->last_x : x;
        d->press_y = d->has_last ? d->last_y : y;
      }
      d->btn_mask |= bit;
    } else {
      d->btn_mask &= ~bit;
      if (!d->btn_mask)
        d->dz_active = 0;
    }
  }

  for (size_t j = 0; j < d->pend_n; j++) {
    const struct input_event *e = &d->pend[j];
    if (d->strip &&
        (e->type == EV_ABS || (e->type == EV_KEY && is_touch_key(e->code))))
      continue;
    if (drop && e->type == EV_REL && is_wheel(e->code))
      continue;
    cursix_q_push_ev(d, e);
  }

  if (d->synth_active && fingers == CURSIX_FINGERS_MOTION &&
      cnt == CURSIX_FINGERS_MOTION && d->has_last) {
    int dx = x - d->last_x, dy = y - d->last_y;
    if (d->jmp_max > 0 && (abs(dx) > d->jmp_max || abs(dy) > d->jmp_max)) {
      cursix_vlog("fd %d: implausible jump dx=%d dy=%d dropped", d->fd, dx, dy);
      dx = dy = 0;
    }
    if ((dx || dy) && d->dz_active && (d->dz_x || d->dz_y)) {
      if (abs(x - d->press_x) <= d->dz_x && abs(y - d->press_y) <= d->dz_y) {
        dx = dy = 0;
      } else {
        d->dz_active = 0; // a real drag from here on
      }
    }
    if (dx || dy)
      emit_motion(d, dx, dy);
  }

  if (synth_scroll && d->synth_active && fingers == CURSIX_FINGERS_SCROLL) {
    if (cnt == CURSIX_FINGERS_SCROLL && d->has_last)
      d->scroll_accum +=
          (double)(y - d->last_y) * (cursix_cfg.tp_natural ? 1.0 : -1.0);
    int steps = (int)(d->scroll_accum / d->threshold);
    if (steps) {
      cursix_q_push(d, EV_REL, REL_WHEEL, steps);
      d->scroll_accum -= steps * d->threshold;
      d->n_wheel++;
      cursix_vlog("fd %d: wheel %+d acc=%.1f", d->fd, steps, d->scroll_accum);
    }
  }

  if (syn)
    cursix_q_push_ev(d, syn);
  else
    cursix_q_push(d, EV_SYN, SYN_REPORT, 0);

  if (cnt >= 1) {
    d->last_x = x;
    d->last_y = y;
    d->has_last = 1;
  } else {
    d->has_last = 0;
    d->scroll_accum = 0;
  }
  d->pend_n = 0;
}
