/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/* libwvgap.dylib: re-exports libSystem and defines the libSystem symbols the
 * Widevine CDM imports that macOS 10.7-10.14 lacks, and re-exports libobjc and
 * Foundation for 10.7, whose libobjc has no NSObject and whose Foundation has
 * no object subscripting. LegacyWidevine.cpp points the CDM's libSystem load
 * command at this library. Built by CI with
 *   clang -arch x86_64 -mmacosx-version-min=10.7 -dynamiclib \
 *     -install_name @loader_path/libwvgap.dylib \
 *     -compatibility_version 1.0.0 -current_version 1.0.0 \
 *     -Wl,-reexport-lSystem -Wl,-reexport-lobjc \
 *     -Wl,-reexport_framework,Foundation -o libwvgap.dylib libwvgap.c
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
#include <objc/message.h>
#include <objc/runtime.h>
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

#include <mach/mach.h>

/* Present from 10.8 or 10.9 on. The system's own version is used when there
 * is one. */
static void *system_symbol(const char *name, void *self) {
  void *found = dlsym(RTLD_DEFAULT, name);
  return found == self ? NULL : found;
}

void wv_atomic_load(size_t size, void *src, void *dest, int order) __asm__("___atomic_load");
EXPORT void wv_atomic_load(size_t size, void *src, void *dest, int order) {
  static void (*real)(size_t, void *, void *, int);
  static int resolved;
  if (!resolved) {
    real = system_symbol("__atomic_load", (void *)wv_atomic_load);
    resolved = 1;
  }
  if (real) return real(size, src, dest, order);
  __sync_synchronize();
  memcpy(dest, src, size);
  __sync_synchronize();
}

typedef struct {
  uint32_t flags;
  mach_port_msgcount_t qlimit;
  uint64_t reserved[2];
} wv_port_options;

kern_return_t wv_mach_port_construct(ipc_space_t task, wv_port_options *options, uint64_t context, mach_port_name_t *name) __asm__("_mach_port_construct");
EXPORT kern_return_t wv_mach_port_construct(ipc_space_t task, wv_port_options *options, uint64_t context, mach_port_name_t *name) {
  static kern_return_t (*real)(ipc_space_t, wv_port_options *, uint64_t, mach_port_name_t *);
  static int resolved;
  if (!resolved) {
    real = system_symbol("mach_port_construct", (void *)wv_mach_port_construct);
    resolved = 1;
  }
  if (real) return real(task, options, context, name);
  /* MPO_CONTEXT_AS_GUARD 0x1, MPO_QLIMIT 0x2, MPO_INSERT_SEND_RIGHT 0x10.
   * The guard is approximated by the port's context. Other flags only tune
   * scheduling and are ignored. */
  kern_return_t kr = mach_port_allocate(task, MACH_PORT_RIGHT_RECEIVE, name);
  if (kr != KERN_SUCCESS) return kr;
  uint32_t flags = options ? options->flags : 0;
  if (flags & 0x2) {
    mach_port_limits_t limits;
    limits.mpl_qlimit = options->qlimit;
    mach_port_set_attributes(task, *name, MACH_PORT_LIMITS_INFO, (mach_port_info_t)&limits, MACH_PORT_LIMITS_INFO_COUNT);
  }
  if (flags & 0x10) mach_port_insert_right(task, *name, *name, MACH_MSG_TYPE_MAKE_SEND);
  if (context) mach_port_set_context(task, *name, context);
  return KERN_SUCCESS;
}

kern_return_t wv_mach_port_peek(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h) __asm__("_mach_port_peek");
EXPORT kern_return_t wv_mach_port_peek(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h) {
  static kern_return_t (*real)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
  static int resolved;
  if (!resolved) {
    real = system_symbol("mach_port_peek", (void *)wv_mach_port_peek);
    resolved = 1;
  }
  return real ? real(a, b, c, d, e, f, g, h) : KERN_NOT_SUPPORTED;
}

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
/* Looks the symbol up in the libSystem sub-libraries, which hold it in
 * different places across versions: 10.7 has proc_pidpath in libsystem_c. */
static void *system_function(const char *symbol) {
  static const char prefix[] = "/usr/lib/system/";
  for (uint32_t i = 0; i < _dyld_image_count(); ++i) {
    const char *name = _dyld_get_image_name(i);
    if (!name || strncmp(name, prefix, sizeof(prefix) - 1)) continue;
    NSSymbol found = NSLookupSymbolInImage(_dyld_get_image_header(i), symbol, NSLOOKUPSYMBOLINIMAGE_OPTION_RETURN_ON_ERROR);
    if (found) return NSAddressOfSymbol(found);
  }
  return NULL;
}
#pragma clang diagnostic pop

static void resolve_system_functions(void) {
  system_dladdr = (int (*)(const void *, Dl_info *))system_function("_dladdr");
  system_proc_pidpath = (int (*)(int, void *, uint32_t))system_function("_proc_pidpath");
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

/* Object subscripting, which the CDM uses and which Foundation only has since
 * 10.8. Added the way libarclite adds it for binaries built for 10.7. */

static id wv_object_for_keyed_subscript(id self, SEL cmd, id key) {
  (void)cmd;
  return ((id (*)(id, SEL, id))objc_msgSend)(self, sel_registerName("objectForKey:"), key);
}

static void wv_set_object_for_keyed_subscript(id self, SEL cmd, id object, id key) {
  (void)cmd;
  ((void (*)(id, SEL, id, id))objc_msgSend)(self, sel_registerName("setObject:forKey:"), object, key);
}

static id wv_object_at_indexed_subscript(id self, SEL cmd, unsigned long index) {
  (void)cmd;
  return ((id (*)(id, SEL, unsigned long))objc_msgSend)(self, sel_registerName("objectAtIndex:"), index);
}

static void wv_set_object_at_indexed_subscript(id self, SEL cmd, id object, unsigned long index) {
  (void)cmd;
  unsigned long count = ((unsigned long (*)(id, SEL))objc_msgSend)(self, sel_registerName("count"));
  if (index == count)
    ((void (*)(id, SEL, id))objc_msgSend)(self, sel_registerName("addObject:"), object);
  else
    ((void (*)(id, SEL, unsigned long, id))objc_msgSend)(self, sel_registerName("replaceObjectAtIndex:withObject:"), index, object);
}

static void add_method(const char *class_name, const char *selector, IMP imp, const char *types) {
  Class cls = objc_getClass(class_name);
  SEL sel = sel_registerName(selector);
  if (cls && !class_respondsToSelector(cls, sel)) class_addMethod(cls, sel, imp, types);
}

__attribute__((constructor)) static void add_subscripting(void) {
  add_method("NSDictionary", "objectForKeyedSubscript:", (IMP)wv_object_for_keyed_subscript, "@@:@");
  add_method("NSMutableDictionary", "setObject:forKeyedSubscript:", (IMP)wv_set_object_for_keyed_subscript, "v@:@@");
  add_method("NSArray", "objectAtIndexedSubscript:", (IMP)wv_object_at_indexed_subscript, "@@:Q");
  add_method("NSMutableArray", "setObject:atIndexedSubscript:", (IMP)wv_set_object_at_indexed_subscript, "v@:@Q");
}
