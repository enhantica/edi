#define _GNU_SOURCE

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include <stdatomic.h>
#include "../../fixtures/project_output/fault_interpose.h"

/* : Darwin's two-level/shared-cache bindings need dyld interpose tuples;
 * exporting libc names plus DYLD_FORCE_FLAT_NAMESPACE missed real scan reads.
 * The same wrappers serve the scan and earlier whole-fit I/O gates. Darwin calls
 * the original SDK symbol from this image (dyld excludes the interposer itself).
 * Contract: apple-oss-distributions/dyld/include/mach-o/dyld-interposing.h. */
#if defined(__APPLE__)
#define OBSERVER_NAME(name) observer_##name
/* Darwin's uint16_t mode_t is promoted to int in variadic calls. */
#define OBSERVER_MODE(arguments) ((mode_t)va_arg(arguments, int))
/* stdio.h selects one spelling according to feature macros. Observe both:
 * libc++ clients can use the unlimited-streams $DARWIN_EXTSN entry point.
 * fcntl.h supplies the variadic open/openat prototypes and their SDK aliases. */
extern FILE *observer_libc_fopen(const char *, const char *) __asm("_fopen");
extern FILE *observer_libc_fopen_extsn(const char *, const char *)
    __asm("_fopen$DARWIN_EXTSN");
#else
#define OBSERVER_NAME(name) name
#define OBSERVER_MODE(arguments) va_arg(arguments, mode_t)
#endif

DECLARE_REAL(open);
DECLARE_REAL(openat);
DECLARE_REAL(freopen);
DECLARE_REAL(execve);
DECLARE_REAL(posix_spawn);
DECLARE_REAL(posix_spawnp);
DECLARE_REAL(system);
DECLARE_REAL(popen);
#ifdef __linux__
DECLARE_REAL(open64);
DECLARE_REAL(openat64);
DECLARE_REAL(fopen);
#endif

static int observer_fd = -1;
static _Atomic int active;
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "Native observer state must be lock-free");

void edi_native_observer_set_active(int state) {
    atomic_store_explicit(&active, state, memory_order_relaxed);
}

static int observer_active(void) {
    return atomic_load_explicit(&active, memory_order_relaxed);
}

static void record_event(const char *operation, const char *path) {
    if (!observer_active() || observer_fd < 0) return;
    if (!path) path = "";
    if (strlen(operation) + strlen(path) + 2 >= 4096) {
        const char failure[] = "unresolved\tpath exceeds observer record capacity\n";
        (void)write(observer_fd, failure, sizeof(failure) - 1);
        return;
    }
    const struct iovec parts[] = {
        fault_text(operation), fault_text("\t"), fault_text(path), fault_text("\n")
    };
    (void)writev(observer_fd, parts, 4);
}

static void record_file(const char *operation, int directory_fd, const char *path) {
    if (!observer_active() || observer_fd < 0 || !path) return;
    const int saved_errno = errno;
    char resolved[4096];
#ifdef __linux__
    const int flags = O_PATH | O_CLOEXEC;
#else
    const int flags = O_EVTONLY | O_NONBLOCK | O_CLOEXEC;
#endif
    const int fd = CACHED_REAL(openat)(directory_fd, path, flags);
    const int found = fd >= 0 && fault_descriptor_path(fd, resolved, sizeof(resolved));
    if (fd >= 0) close(fd);
    if (found) {
        record_event(operation, resolved);
    } else if (*path == '/') {
        record_event(operation, path);
    } else {
        const int cwd = directory_fd == AT_FDCWD
            ? CACHED_REAL(openat)(AT_FDCWD, ".", flags | O_DIRECTORY) : -1;
        const int located = fault_descriptor_path(cwd >= 0 ? cwd : directory_fd, resolved,
                                                  sizeof(resolved));
        if (cwd >= 0) close(cwd);
        const size_t base = located ? strlen(resolved) : 0;
        if (located && base + 1 + strlen(path) < sizeof(resolved)) {
            resolved[base] = '/';
            strcpy(resolved + base + 1, path);
            record_event(operation, resolved);
        } else {
            record_event("unresolved", path);
        }
    }
    errno = saved_errno;
}

__attribute__((constructor)) static void initialise_observer(void) {
    LOAD_REAL(open);
    LOAD_REAL(openat);
    LOAD_REAL(freopen);
    LOAD_REAL(execve);
    LOAD_REAL(posix_spawn);
    LOAD_REAL(posix_spawnp);
    LOAD_REAL(system);
    LOAD_REAL(popen);
#ifdef __linux__
    LOAD_REAL(open64);
    LOAD_REAL(openat64);
    LOAD_REAL(fopen);
#endif
    const char *value = getenv("EDI_C08_NATIVE_OBSERVER_ACTIVE");
    edi_native_observer_set_active(value && !strcmp(value, "1"));
    const char *path = getenv("EDI_C08_NATIVE_OBSERVER_LOG");
    if (path) observer_fd = CACHED_REAL(open)(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
}

int OBSERVER_NAME(open)(const char *path, int flags, ...) {
    __typeof__(&open) real_open = CACHED_REAL(open);
    mode_t mode = 0;
    if ((flags & O_CREAT) != 0) {
        va_list arguments;
        va_start(arguments, flags);
        mode = OBSERVER_MODE(arguments);
        va_end(arguments);
    }
    record_file("open", AT_FDCWD, path);
    return (flags & O_CREAT) != 0 ? real_open(path, flags, mode) : real_open(path, flags);
}

int OBSERVER_NAME(openat)(int directory_fd, const char *path, int flags, ...) {
    __typeof__(&openat) real_openat = CACHED_REAL(openat);
    mode_t mode = 0;
    if ((flags & O_CREAT) != 0) {
        va_list arguments;
        va_start(arguments, flags);
        mode = OBSERVER_MODE(arguments);
        va_end(arguments);
    }
    record_file("openat", directory_fd, path);
    return (flags & O_CREAT) != 0 ? real_openat(directory_fd, path, flags, mode)
                                  : real_openat(directory_fd, path, flags);
}

#if defined(__linux__)
int open64(const char *path, int flags, ...) {
    __typeof__(&open64) real_open64 = CACHED_REAL(open64);
    mode_t mode = 0;
    if ((flags & O_CREAT) != 0) {
        va_list arguments;
        va_start(arguments, flags);
        mode = va_arg(arguments, mode_t);
        va_end(arguments);
    }
    record_file("open64", AT_FDCWD, path);
    return (flags & O_CREAT) != 0 ? real_open64(path, flags, mode) : real_open64(path, flags);
}

int openat64(int directory_fd, const char *path, int flags, ...) {
    __typeof__(&openat64) real_openat64 = CACHED_REAL(openat64);
    mode_t mode = 0;
    if ((flags & O_CREAT) != 0) {
        va_list arguments;
        va_start(arguments, flags);
        mode = va_arg(arguments, mode_t);
        va_end(arguments);
    }
    record_file("openat64", directory_fd, path);
    return (flags & O_CREAT) != 0 ? real_openat64(directory_fd, path, flags, mode)
                                  : real_openat64(directory_fd, path, flags);
}
#endif

FILE *OBSERVER_NAME(fopen)(const char *path, const char *mode) {
#if defined(__APPLE__)
    __typeof__(&observer_libc_fopen) real_fopen = observer_libc_fopen;
#else
    __typeof__(&fopen) real_fopen = CACHED_REAL(fopen);
#endif
    record_file("fopen", AT_FDCWD, path);
    return real_fopen(path, mode);
}

#if defined(__APPLE__)
static FILE *observer_fopen_extsn(const char *path, const char *mode) {
    record_file("fopen", AT_FDCWD, path);
    return observer_libc_fopen_extsn(path, mode);
}
#endif

FILE *OBSERVER_NAME(freopen)(const char *path, const char *mode, FILE *stream) {
    __typeof__(&freopen) real_freopen = CACHED_REAL(freopen);
    record_file("freopen", AT_FDCWD, path);
    return real_freopen(path, mode, stream);
}

int OBSERVER_NAME(execve)(const char *path, char *const argv[], char *const envp[]) {
    __typeof__(&execve) real_execve = CACHED_REAL(execve);
    record_event("execve", path);
    return real_execve(path, argv, envp);
}

int OBSERVER_NAME(posix_spawn)(pid_t *pid, const char *path, const posix_spawn_file_actions_t *actions,
                const posix_spawnattr_t *attributes, char *const argv[], char *const envp[]) {
    __typeof__(&posix_spawn) real_posix_spawn = CACHED_REAL(posix_spawn);
    record_event("posix_spawn", path);
    return real_posix_spawn(pid, path, actions, attributes, argv, envp);
}

int OBSERVER_NAME(posix_spawnp)(pid_t *pid, const char *path, const posix_spawn_file_actions_t *actions,
                 const posix_spawnattr_t *attributes, char *const argv[], char *const envp[]) {
    __typeof__(&posix_spawnp) real_posix_spawnp = CACHED_REAL(posix_spawnp);
    record_event("posix_spawnp", path);
    return real_posix_spawnp(pid, path, actions, attributes, argv, envp);
}

int OBSERVER_NAME(system)(const char *command) {
    __typeof__(&system) real_system = CACHED_REAL(system);
    record_event("system", command);
    return real_system(command);
}

FILE *OBSERVER_NAME(popen)(const char *command, const char *type) {
    __typeof__(&popen) real_popen = CACHED_REAL(popen);
    record_event("popen", command);
    return real_popen(command, type);
}

#if defined(__APPLE__)
DYLD_INTERPOSE(observer_open, open)
DYLD_INTERPOSE(observer_openat, openat)
DYLD_INTERPOSE(observer_fopen, observer_libc_fopen)
DYLD_INTERPOSE(observer_fopen_extsn, observer_libc_fopen_extsn)
DYLD_INTERPOSE(observer_freopen, freopen)
DYLD_INTERPOSE(observer_execve, execve)
DYLD_INTERPOSE(observer_posix_spawn, posix_spawn)
DYLD_INTERPOSE(observer_posix_spawnp, posix_spawnp)
DYLD_INTERPOSE(observer_system, system)
DYLD_INTERPOSE(observer_popen, popen)
#endif
