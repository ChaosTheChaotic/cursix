// This is the only file that interposes libc
// One library, one read() hook, fixed pipeline order to avoid LD_PRELOAD
// ordering issues
#define _GNU_SOURCE
#include "private/cursix_internal.h"

#include <dlfcn.h>
#include <errno.h>
#include <stdarg.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

static _Bool g_ready;
static ssize_t (*real_read)(int, void *, size_t);
static ssize_t (*real_read_chk)(int, void *, size_t, size_t);
static int (*real_ioctl)(int, unsigned long, ...);
static int (*real_close)(int);

// C forbids object->function pointer casts, so we copy the bits instead
#define LOAD_SYM(dst, name)                                                    \
  do {                                                                         \
    void *p_ = dlsym(RTLD_NEXT, name);                                         \
    if (p_)                                                                    \
      memcpy(&(dst), &p_, sizeof p_);                                          \
  } while (0)

__attribute__((constructor)) static void cursix_init(void) {
  cursix_config_load();

  LOAD_SYM(real_read, "read");
  LOAD_SYM(real_read_chk, "__read_chk");
  LOAD_SYM(real_ioctl, "ioctl");
  LOAD_SYM(real_close, "close");
  g_ready = 1;
}

static ssize_t after_read(int fd, void *buf, ssize_t r, size_t count) {
  const size_t sz = sizeof(struct input_event);
  if (!g_ready || !cursix_cfg.enabled || r <= 0)
    return r;
  if ((size_t)r % sz != 0 || count < sz)
    return r;
  int saved = errno;
  r = (ssize_t)cursix_handle_read(fd, buf, (size_t)r / sz, count / sz);
  errno = saved;
  return r;
}

ssize_t read(int fd, void *buf, size_t count) {
  if (!real_read) {
    LOAD_SYM(real_read, "read");
    if (!real_read)
      return (ssize_t)syscall(SYS_read, fd, buf, count);
  }
  return after_read(fd, buf, real_read(fd, buf, count), count);
}
ssize_t __read_chk(int fd, void *buf, size_t count, size_t buflen) {
  if (!real_read_chk) {
    LOAD_SYM(real_read_chk, "__read_chk");
    if (!real_read_chk)
      return read(fd, buf, count);
  }
  return after_read(fd, buf, real_read_chk(fd, buf, count, buflen), count);
}

int ioctl(int fd, unsigned long req, ...) {
  va_list ap;
  va_start(ap, req);
  void *arg = va_arg(ap, void *);
  va_end(ap);
  if (!real_ioctl) {
    LOAD_SYM(real_ioctl, "ioctl");
    if (!real_ioctl)
      return cursix_raw_ioctl(fd, req, arg);
  }
  int ret = real_ioctl(fd, req, arg);
  if (ret < 0 || !g_ready || !cursix_cfg.enabled || !cursix_caps_is_getbit(req))
    return ret;
  int saved = errno;
  cursix_lock();
  struct cursix_dev *d = cursix_dev_get_locked(fd);
  if (d && cursix_caps_should_filter(d))
    cursix_caps_rewrite(d, req, arg, _IOC_SIZE(req));
  cursix_unlock();
  errno = saved;
  return ret;
}

int close(int fd) {
  if (!real_close) {
    LOAD_SYM(real_close, "close");
    if (!real_close)
      return (int)syscall(SYS_close, fd);
  }
  if (g_ready && fd >= 0)
    cursix_dev_forget(fd);
  return real_close(fd);
}
