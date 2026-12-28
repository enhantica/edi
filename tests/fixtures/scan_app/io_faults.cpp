#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <unistd.h>

#ifdef __APPLE__
#define SCAN_FAULT_NAME(name) scan_contract_fault_##name
#else
#define SCAN_FAULT_NAME(name) name
#endif

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

#include "../project_output/fault_interpose.h"

namespace {
DECLARE_REAL(open);
DECLARE_REAL(unlink);
DECLARE_REAL(unlinkat);
DECLARE_REAL(rename);
DECLARE_REAL(remove);
DECLARE_REAL(fopen);
#ifdef __linux__
DECLARE_REAL(open64);
DECLARE_REAL(fopen64);
#endif

__attribute__((constructor)) void load_fixture() {
    LOAD_REAL(open);
    LOAD_REAL(unlink);
    LOAD_REAL(unlinkat);
    LOAD_REAL(rename);
    LOAD_REAL(remove);
    LOAD_REAL(fopen);
#ifdef __linux__
    LOAD_REAL(open64);
    LOAD_REAL(fopen64);
#endif
}

struct Fault {
    const std::string prefix;
    const int first_file;
    std::atomic<bool> failed{false};
    std::atomic<int> failures{0};
};

static_assert(std::atomic<Fault*>::is_always_lock_free);
static_assert(std::atomic<bool>::is_always_lock_free);
static_assert(std::atomic<int>::is_always_lock_free);
std::atomic<Fault*> active{nullptr};

bool refuse(const char* path) {
    auto* fault = active.load(std::memory_order_acquire);
    if (!fault || !path ||
        std::strncmp(path, fault->prefix.c_str(), fault->prefix.size()) != 0) return false;
    const char* files[] = {"results.csv", "results-provenance.csv", "scan-run.json"};
    int file = -1;
    for (int i = 0; i < 3; ++i)
        if (std::strstr(path, files[i])) file = i;
    if (file < 0 || (!fault->failed && file != fault->first_file)) return false;
    fault->failed = true;
    ++fault->failures;
    errno = ENOSPC;
    return true;
}
}  // namespace

void scan_contract_arm_io(const std::string& root, int file) {
    // A replacement may have read the previous pointer, so retain it until process exit.
    active.store(new Fault{root + "/analysis/", file}, std::memory_order_release);
}
int scan_contract_disarm_io() {
    const auto* fault = active.exchange(nullptr, std::memory_order_acq_rel);
    return fault ? fault->failures.load() : 0;
}
extern "C" int SCAN_FAULT_NAME(open)(const char* path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        mode = va_arg(args, int);
        va_end(args);
    }
    if ((flags & (O_WRONLY | O_RDWR)) && refuse(path)) return -1;
    auto real = CACHED_REAL(open);
    return real(path, flags, mode);
}
#ifdef __linux__
extern "C" int open64(const char* path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        mode = va_arg(args, int);
        va_end(args);
    }
    if ((flags & (O_WRONLY | O_RDWR)) && refuse(path)) return -1;
    auto real = CACHED_REAL(open64);
    return real(path, flags, mode);
}
#endif
extern "C" int SCAN_FAULT_NAME(unlink)(const char* path) {
    if (refuse(path)) return -1;
    auto real = CACHED_REAL(unlink);
    return real(path);
}
extern "C" int SCAN_FAULT_NAME(unlinkat)(int fd, const char* path, int flags) {
    if (refuse(path)) return -1;
    auto real = CACHED_REAL(unlinkat);
    return real(fd, path, flags);
}
extern "C" int SCAN_FAULT_NAME(rename)(const char* from, const char* to) {
    if (refuse(from) || refuse(to)) return -1;
    auto real = CACHED_REAL(rename);
    return real(from, to);
}

extern "C" int SCAN_FAULT_NAME(remove)(const char* path) {
    if (refuse(path)) return -1;
    auto real = CACHED_REAL(remove);
    return real(path);
}
extern "C" FILE* SCAN_FAULT_NAME(fopen)(const char* path, const char* mode) {
    if ((mode[0] == 'w' || mode[0] == 'a' || std::strchr(mode, '+')) &&
        refuse(path))
        return nullptr;
    auto real = CACHED_REAL(fopen);
    return real(path, mode);
}
#ifdef __linux__
extern "C" FILE* fopen64(const char* path, const char* mode) {
    if ((mode[0] == 'w' || mode[0] == 'a' || std::strchr(mode, '+')) &&
        refuse(path))
        return nullptr;
    auto real = CACHED_REAL(fopen64);
    return real(path, mode);
}
#endif

#ifdef __APPLE__
// Darwin's two-level bindings in libc++/libSystem do not resolve to executable
// definitions by name. dyld reads these replacement/import pairs at launch.
#define SCAN_INTERPOSE(replacement, replacee)                                           \
    __attribute__((used, section("__DATA,__interpose"))) static const struct {           \
        void (*replacement_function)();                                                \
        void (*replacee_function)();                                                   \
    } scan_interpose_##replacee = {reinterpret_cast<void (*)()>(&replacement),          \
                                  reinterpret_cast<void (*)()>(&replacee)};

SCAN_INTERPOSE(scan_contract_fault_open, open)
SCAN_INTERPOSE(scan_contract_fault_unlink, unlink)
SCAN_INTERPOSE(scan_contract_fault_unlinkat, unlinkat)
SCAN_INTERPOSE(scan_contract_fault_rename, rename)
SCAN_INTERPOSE(scan_contract_fault_remove, remove)
SCAN_INTERPOSE(scan_contract_fault_fopen, fopen)
#undef SCAN_INTERPOSE
#endif
