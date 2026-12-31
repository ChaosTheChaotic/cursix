#define _GNU_SOURCE
#include "private/cursix_internal.h"
#include <string.h>
#include <sys/ioctl.h>

#define CURSIX_EVIOCGBIT_NR_BASE 0x20
#define CURSIX_EVIOCGBIT_NR_MAX (CURSIX_EVIOCGBIT_NR_BASE + EV_MAX)

_Bool cursix_caps_is_getbit(unsigned long req) {
  return _IOC_TYPE(req) == 'E' && _IOC_DIR(req) == _IOC_READ &&
         _IOC_NR(req) >= CURSIX_EVIOCGBIT_NR_BASE &&
         _IOC_NR(req) <= CURSIX_EVIOCGBIT_NR_MAX && _IOC_SIZE(req) > 0;
}
_Bool cursix_caps_should_filter(const struct cursix_dev *d) {
  return cursix_cfg.enabled && cursix_cfg.fake_caps == CURSIX_FAKE_CAPS_ON &&
         d->fake;
}

// Advertise exactly what we emit so programs classify the node as a relative
// mouse instead of a touchscreen
void cursix_caps_rewrite(const struct cursix_dev *d, unsigned long req,
                         void *bits, size_t bytes) {
  unsigned long *b = bits;
  size_t nbits = bytes * 8;
  int type = (int)_IOC_NR(req) - CURSIX_EVIOCGBIT_NR_BASE;

  if (type == EV_SYN) {
    cursix_setbit(EV_REL, b, bytes);
    cursix_clrbit(EV_ABS, b, bytes);
  } else if (type == EV_REL) {
    cursix_setbit(REL_X, b, bytes);
    cursix_setbit(REL_Y, b, bytes);
    if (cursix_cfg.tp_scroll_mode != CURSIX_SCROLL_OFF)
      cursix_setbit(REL_WHEEL, b, bytes);
  } else if (type == EV_ABS) {
    memset(b, 0, bytes);
  } else if (type == EV_KEY) {
    static const int hide[] = {BTN_TOUCH,          BTN_TOOL_FINGER,
                               BTN_TOOL_DOUBLETAP, BTN_TOOL_TRIPLETAP,
                               BTN_TOOL_QUADTAP,   BTN_TOOL_QUINTTAP};
    for (size_t i = 0; i < sizeof hide / sizeof hide[0]; i++)
      cursix_clrbit(hide[i], b, bytes);
    if (BTN_LEFT < (int)nbits)
      cursix_setbit(BTN_LEFT, b, bytes);
  }
}
