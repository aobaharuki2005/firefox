/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/* libwvgap.dylib: re-exports libSystem and defines the libSystem symbols the
 * Widevine CDM imports that macOS 10.9-10.14 lacks. LegacyWidevine.cpp points
 * the CDM's libSystem load command at this library. Built by CI with
 *   clang -arch x86_64 -mmacosx-version-min=10.7 -dynamiclib \
 *     -install_name @loader_path/libwvgap.dylib \
 *     -compatibility_version 1.0.0 -current_version 1.0.0 \
 *     -Wl,-reexport-lSystem -o libwvgap.dylib libwvgap.c
 */

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <mach-o/dyld.h>
#include <pthread.h>
#include <string.h>
#include <mach/mach_time.h>
#include <mach-o/loader.h>
#include <mach-o/swap.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define EXPORT __attribute__((visibility("default")))

EXPORT void *aligned_alloc(size_t alignment, size_t size) {
  void *p = 0;
  if (alignment < sizeof(void *)) alignment = sizeof(void *);
  if (posix_memalign(&p, alignment, size)) return 0;
  return p;
}

EXPORT char _os_log_default[16];
EXPORT void *os_log_create(const char *subsystem, const char *category) { (void)subsystem; (void)category; return _os_log_default; }
EXPORT int os_log_type_enabled(void *log, uint8_t type) { (void)log; (void)type; return 0; }
EXPORT void _os_log_impl(void *dso, void *log, uint8_t type, const char *fmt, uint8_t *buf, uint32_t size) { (void)dso; (void)log; (void)type; (void)fmt; (void)buf; (void)size; }
EXPORT int os_signpost_enabled(void *log) { (void)log; return 0; }
EXPORT void _os_signpost_emit_with_name_impl(void *a, void *b, int c, uint64_t d, const char *e, const char *f, uint8_t *g, uint32_t h) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; }

extern void dispatch_release(void *);
EXPORT void os_release(void *object) { dispatch_release(object); }

EXPORT int pthread_set_qos_class_self_np(unsigned qos, int relative) { (void)qos; (void)relative; return 0; }

EXPORT int getentropy(void *buf, size_t len) {
  if (len > 256) return -1;
  int fd = open("/dev/urandom", O_RDONLY);
  if (fd < 0) return -1;
  size_t got = 0;
  while (got < len) {
    ssize_t n = read(fd, (char *)buf + got, len - got);
    if (n <= 0) { close(fd); return -1; }
    got += (size_t)n;
  }
  close(fd);
  return 0;
}

static void ns_to_ts(uint64_t ns, struct timespec *ts) { ts->tv_sec = (time_t)(ns / 1000000000ull); ts->tv_nsec = (long)(ns % 1000000000ull); }
static uint64_t mach_ns(void) {
  static mach_timebase_info_data_t tb;
  if (!tb.denom) mach_timebase_info(&tb);
  return mach_absolute_time() * tb.numer / tb.denom;
}

int wv_clock_gettime(int clk, struct timespec *ts) __asm__("_clock_gettime");
EXPORT int wv_clock_gettime(int clk, struct timespec *ts) {
  switch (clk) {
    case 0: { struct timeval tv; gettimeofday(&tv, 0); ts->tv_sec = tv.tv_sec; ts->tv_nsec = tv.tv_usec * 1000; return 0; }
    case 4: case 6: case 8: ns_to_ts(mach_ns(), ts); return 0;
    case 12: case 16: { struct rusage ru; getrusage(RUSAGE_SELF, &ru); ts->tv_sec = ru.ru_utime.tv_sec + ru.ru_stime.tv_sec; ts->tv_nsec = (ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) * 1000; return 0; }
  }
  return -1;
}

uint64_t wv_clock_gettime_nsec_np(int clk) __asm__("_clock_gettime_nsec_np");
EXPORT uint64_t wv_clock_gettime_nsec_np(int clk) {
  struct timespec ts;
  if (wv_clock_gettime(clk, &ts)) return 0;
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

EXPORT void swap_linkedit_data_command(struct linkedit_data_command *ld, enum NXByteOrder o) {
  (void)o;
  ld->cmd = OSSwapInt32(ld->cmd);
  ld->cmdsize = OSSwapInt32(ld->cmdsize);
  ld->dataoff = OSSwapInt32(ld->dataoff);
  ld->datasize = OSSwapInt32(ld->datasize);
}

/* Host verification. The CDM asks dladdr and proc_pidpath where it and its host
 * live, and compares the answers with the signed files it was given. Only the
 * CDM binds to these two functions. */

static int (*system_dladdr)(const void *, Dl_info *);
static int (*system_proc_pidpath)(int, void *, uint32_t);
static pthread_once_t system_once = PTHREAD_ONCE_INIT;
static char *cdm_path;
static char *host_path;
static void *cdm_base;
static void *host_base;

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static void *system_function(const char *image, const char *symbol) {
  for (uint32_t i = 0; i < _dyld_image_count(); ++i) {
    const char *name = _dyld_get_image_name(i);
    if (!name || strcmp(name, image)) continue;
    NSSymbol found = NSLookupSymbolInImage(_dyld_get_image_header(i), symbol, NSLOOKUPSYMBOLINIMAGE_OPTION_RETURN_ON_ERROR);
    return found ? NSAddressOfSymbol(found) : NULL;
  }
  return NULL;
}
#pragma clang diagnostic pop

static void resolve_system_functions(void) {
  system_dladdr = (int (*)(const void *, Dl_info *))system_function("/usr/lib/system/libdyld.dylib", "_dladdr");
  system_proc_pidpath = (int (*)(int, void *, uint32_t))system_function("/usr/lib/system/libsystem_kernel.dylib", "_proc_pidpath");
}

/* original: path of the unmodified CDM. helper: path of the signed host
 * executable. cdm and host: addresses inside the loaded CDM and inside the
 * host's own code. Returns 1 on success. Must be called once, before
 * VerifyCdmHost_0. */
EXPORT int WidevineSetHostPaths(const char *original, const char *helper, const void *cdm, const void *host);
EXPORT int WidevineSetHostPaths(const char *original, const char *helper, const void *cdm, const void *host) {
  pthread_once(&system_once, resolve_system_functions);
  Dl_info cdm_info, host_info;
  if (cdm_path || !system_dladdr || !system_proc_pidpath || !system_dladdr(cdm, &cdm_info) || !system_dladdr(host, &host_info))
    return 0;
  char *original_copy = strdup(original);
  char *helper_copy = strdup(helper);
  if (!original_copy || !helper_copy) {
    free(original_copy);
    free(helper_copy);
    return 0;
  }
  cdm_base = cdm_info.dli_fbase;
  host_base = host_info.dli_fbase;
  cdm_path = original_copy;
  host_path = helper_copy;
  return 1;
}

EXPORT int dladdr(const void *address, Dl_info *info) {
  pthread_once(&system_once, resolve_system_functions);
  int result = system_dladdr ? system_dladdr(address, info) : 0;
  if (!result || !info->dli_fname || !cdm_path) return result;
  if (info->dli_fbase == cdm_base)
    info->dli_fname = cdm_path;
  else if (info->dli_fbase == host_base || info->dli_fbase == (void *)_dyld_get_image_header(0))
    info->dli_fname = host_path;
  return result;
}

EXPORT int proc_pidpath(int pid, void *buffer, uint32_t size) {
  pthread_once(&system_once, resolve_system_functions);
  int result = system_proc_pidpath ? system_proc_pidpath(pid, buffer, size) : 0;
  if (!result || pid != getpid() || !host_path) return result;
  size_t length = strlen(host_path);
  if (size <= length) {
    errno = ENOSPC;
    return 0;
  }
  memcpy(buffer, host_path, length + 1);
  return (int)length;
}
