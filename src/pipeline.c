#define _GNU_SOURCE
#include "private/cursix_internal.h"
#include <string.h>

static size_t process_locked(struct cursix_dev *d, struct input_event *ev,
                             size_t n, size_t max_n) {
  const size_t sz = sizeof(struct input_event);

  // We dont touch devices that we dont need to touch
  if (!d->fake && !d->strip && !d->swallow) {
    cursix_speed_apply(d, ev, n);
    return n * sz;
  }

  for (size_t i = 0; i < n; i++) {
    const struct input_event *e = &ev[i];
    if (e->type == EV_SYN && e->code == SYN_REPORT) {
      cursix_touchpad_flush(d, e);
    } else if (e->type == EV_SYN && e->code == SYN_DROPPED) {
      cursix_touchpad_resync(d);
      cursix_q_push_ev(d, e);
    } else {
      cursix_touchpad_update(d, e);
      if (d->pend_n >= CURSIX_FRAME_BUF)
        cursix_touchpad_flush(d, NULL);
      d->pend[d->pend_n++] = *e;
    }
  }

  size_t k = d->outq_n < max_n ? d->outq_n : max_n;
  cursix_speed_apply(d, d->outq, k);
  if (k)
    memcpy(ev, d->outq, k * sz);
  if (d->outq_n > k)
    memmove(d->outq, d->outq + k, (d->outq_n - k) * sz);
  d->outq_n -= k;

  // read() == 0 is EOF to caller, we answer with empty frame
  if (k == 0 && max_n >= 1) {
    memset(&ev[0], 0, sz);
    ev[0].time = d->stamp;
    ev[0].type = EV_SYN;
    ev[0].code = SYN_REPORT;
    k = 1;
  }
  return k * sz;
}

size_t cursix_process(struct cursix_dev *d, struct input_event *ev, size_t n,
                      size_t max_n) {
  cursix_lock();
  size_t r = process_locked(d, ev, n, max_n);
  cursix_unlock();
  return r;
}

size_t cursix_handle_read(int fd, struct input_event *ev, size_t n,
                          size_t max_n) {
  cursix_lock();

  // VT switching must be inspected on ALL evdev reads, even if the device isnt
  // tracked in our table
  cursix_vt_inspect(ev, n);

  struct cursix_dev *d = cursix_dev_get_locked(fd);
  if (!d) {
    cursix_unlock();
    return n * sizeof(struct input_event);
  }
  size_t r = process_locked(d, ev, n, max_n);
  cursix_unlock();
  return r;
}
