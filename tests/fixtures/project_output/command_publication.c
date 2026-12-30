#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fault_interpose.h"

static int ready_fd;
static int resume_fd;
static int contender_fd;
static _Atomic int contender_enabled = 1;
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "Command fault arming must be lock-free");

void edi_command_publication_set_contender_enabled(int enabled) {
    atomic_store_explicit(&contender_enabled, enabled, memory_order_relaxed);
}
static int edit_at_lock;

DECLARE_REAL(close);
DECLARE_REAL(flock);
DECLARE_REAL(mkdir);
DECLARE_REAL(realpath);
DECLARE_REAL(remove);
DECLARE_REAL(rename);
DECLARE_REAL(rmdir);
DECLARE_REAL(symlink);
static const char* setting_archive;
static const char* setting_archive_lost_reply;
static const char* setting_contender_fd;
static const char* setting_contender_lock;
static const char* setting_disappearing_parent;
static const char* setting_displaced;
static const char* setting_edit_at_lock;
static const char* setting_edit_input;
static const char* setting_first;
static const char* setting_first_save_parent;
static const char* setting_input_revision;
static const char* setting_live_target;
static const char* setting_observe_lock_file;
static const char* setting_observe_lock_from;
static const char* setting_observe_lock_to;
static const char* setting_output;
static const char* setting_pause_at;
static const char* setting_pause_from;
static const char* setting_pause_link_folder;
static const char* setting_prefix;
static const char* setting_ready_fd;
static const char* setting_read_only;
static const char* setting_receipt;
static const char* setting_refuse_recovery_from;
static const char* setting_repeat;
static const char* setting_replacement_file;
static const char* setting_restore;
static const char* setting_resume_fd;
static const char* setting_rival;
static const char* setting_rival_parent;
static const char* setting_second;
static const char* setting_trace;

__attribute__((constructor)) static void load_fixture(void) {
    LOAD_REAL(close);
    LOAD_REAL(flock);
    LOAD_REAL(mkdir);
    LOAD_REAL(realpath);
#ifdef __GLIBC__
    // On glibc with the historical realpath ABI, dlsym(RTLD_NEXT) can select
    // the entry point that rejects a null buffer. Forward to the current ABI.
    __typeof__(fault_real_realpath) allocating_realpath =
        dlvsym(RTLD_NEXT, "realpath", "GLIBC_2.3");
    if (allocating_realpath) fault_real_realpath = allocating_realpath;
#endif
    LOAD_REAL(remove);
    LOAD_REAL(rename);
    LOAD_REAL(rmdir);
    LOAD_REAL(symlink);
    setting_archive = fault_setting("EDI_COMMAND_PUBLICATION_ARCHIVE");
    setting_archive_lost_reply = fault_setting("EDI_COMMAND_PUBLICATION_ARCHIVE_LOST_REPLY");
    setting_contender_fd = fault_setting("EDI_COMMAND_PUBLICATION_CONTENDER_FD");
    setting_contender_lock = fault_setting("EDI_COMMAND_PUBLICATION_CONTENDER_LOCK");
    setting_disappearing_parent = fault_setting("EDI_COMMAND_PUBLICATION_DISAPPEARING_PARENT");
    setting_displaced = fault_setting("EDI_COMMAND_PUBLICATION_DISPLACED");
    setting_edit_at_lock = fault_setting("EDI_COMMAND_PUBLICATION_EDIT_AT_LOCK");
    setting_edit_input = fault_setting("EDI_COMMAND_PUBLICATION_EDIT_INPUT");
    setting_first = fault_setting("EDI_COMMAND_PUBLICATION_FIRST");
    setting_first_save_parent = fault_setting("EDI_COMMAND_PUBLICATION_FIRST_SAVE_PARENT");
    setting_input_revision = fault_setting("EDI_COMMAND_PUBLICATION_INPUT_REVISION");
    setting_live_target = fault_setting("EDI_COMMAND_PUBLICATION_LIVE_TARGET");
    setting_observe_lock_file = fault_setting("EDI_COMMAND_PUBLICATION_OBSERVE_LOCK_FILE");
    setting_observe_lock_from = fault_setting("EDI_COMMAND_PUBLICATION_OBSERVE_LOCK_FROM");
    setting_observe_lock_to = fault_setting("EDI_COMMAND_PUBLICATION_OBSERVE_LOCK_TO");
    setting_output = fault_setting("EDI_COMMAND_PUBLICATION_OUTPUT");
    setting_pause_at = fault_setting("EDI_COMMAND_PUBLICATION_PAUSE_AT");
    setting_pause_from = fault_setting("EDI_COMMAND_PUBLICATION_PAUSE_FROM");
    setting_pause_link_folder = fault_setting("EDI_COMMAND_PUBLICATION_PAUSE_LINK_FOLDER");
    setting_prefix = fault_setting("EDI_COMMAND_PUBLICATION_PREFIX");
    setting_ready_fd = fault_setting("EDI_COMMAND_PUBLICATION_READY_FD");
    setting_read_only = fault_setting("EDI_COMMAND_PUBLICATION_READ_ONLY");
    setting_receipt = fault_setting("EDI_COMMAND_PUBLICATION_RECEIPT");
    setting_refuse_recovery_from = fault_setting("EDI_COMMAND_PUBLICATION_REFUSE_RECOVERY_FROM");
    setting_repeat = fault_setting("EDI_COMMAND_PUBLICATION_REPEAT");
    setting_replacement_file = fault_setting("EDI_COMMAND_PUBLICATION_REPLACEMENT_FILE");
    setting_restore = fault_setting("EDI_COMMAND_PUBLICATION_RESTORE");
    setting_resume_fd = fault_setting("EDI_COMMAND_PUBLICATION_RESUME_FD");
    setting_rival = fault_setting("EDI_COMMAND_PUBLICATION_RIVAL");
    setting_rival_parent = fault_setting("EDI_COMMAND_PUBLICATION_RIVAL_PARENT");
    setting_second = fault_setting("EDI_COMMAND_PUBLICATION_SECOND");
    setting_trace = fault_setting("EDI_COMMAND_PUBLICATION_TRACE");
    ready_fd = setting_ready_fd ? atoi(setting_ready_fd) : -1;
    resume_fd = setting_resume_fd ? atoi(setting_resume_fd) : -1;
    contender_fd = setting_contender_fd ? atoi(setting_contender_fd) : -1;
    edit_at_lock = setting_edit_at_lock ? atoi(setting_edit_at_lock) : 2;
}

static int ends_with(const char* path, const char* suffix) {
    const size_t length = strlen(path), tail = strlen(suffix);
    return length >= tail && strcmp(path + length - tail, suffix) == 0;
}

static void record_parts(const struct iovec* parts, int count) {
    const int fd = setting_receipt ? open(setting_receipt, O_WRONLY | O_CREAT | O_APPEND, 0666) : -1;
    if (fd >= 0) {
        (void)writev(fd, parts, count);
        CACHED_REAL(close)(fd);
    }
}

static void record(const char* phase) {
    const struct iovec text = fault_text(phase);
    record_parts(&text, 1);
}

static int save_scan_prefix(const char* path) {
    const int in = open(path, O_RDONLY);
    const int out = setting_prefix ? open(setting_prefix, O_WRONLY | O_CREAT | O_TRUNC, 0666) : -1;
    int good = in >= 0 && out >= 0;
    while (good) {
        char buffer[4096];
        const ssize_t count = read(in, buffer, sizeof(buffer));
        if (count == 0) break;
        good = count > 0 && write(out, buffer, (size_t)count) == count;
    }
    if (in >= 0) CACHED_REAL(close)(in);
    if (out >= 0 && CACHED_REAL(close)(out) != 0) good = 0;
    return good;
}

static int scan_saved;

static void collide_after_row(const char* path) {
    static int fired = 0;
    const char* output = setting_output;
    if (fired || !output || !ends_with(path, "/analysis/results.csv")) return;
    fired = 1;
    if (!save_scan_prefix(path)) return;
    const char* read_only = setting_read_only;
    if (read_only) {
        scan_saved = 1;
        record("first scan row committed\n");
        return;
    }
    int (*move)(const char*, const char*) = CACHED_REAL(rename);
    struct stat state;
    if (lstat(output, &state) == 0) {
        record("public project visible during scan\n");
        if (move(output, setting_displaced) != 0)
            record("could not move the early project aside\n");
    } else if (errno == ENOENT) {
        record("public project absent during scan\n");
    }
    if (move(setting_rival, output) == 0)
        record("rival arrived after first committed row\n");
}

static void park_writer(int reached) {
    static int paused = 0;
    if (paused || !reached) return;
    paused = 1;
    char token = 'w';
    if (write(ready_fd, &token, 1) == 1) (void)read(resume_fd, &token, 1);
}

int FAULT(symlink)(const char* target, const char* link) {
    int (*original)(const char*, const char*) = CACHED_REAL(symlink);
    const char* folder = setting_pause_link_folder;
    park_writer(folder && strncmp(link, folder, strlen(folder)) == 0 &&
                link[strlen(folder)] == '/');
    return original(target, link);
}

static void record_move_lock(const char* from, const char* to) {
    const char* from_path = setting_observe_lock_from;
    const char* to_path = setting_observe_lock_to;
    const char* lock = setting_observe_lock_file;
    if (!lock || !((from_path && strcmp(from, from_path) == 0) ||
                   (to_path && strcmp(to, to_path) == 0))) return;
    int (*lock_file)(int, int) = CACHED_REAL(flock);
    const int fd = open(lock, O_RDONLY);
    if (fd < 0) {
        record("result move has no project lock file\n");
        return;
    }
    const int locked = lock_file(fd, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK;
    CACHED_REAL(close)(fd);
    record(locked ? "result move holds the project lock\n" : "result move lacks the project lock\n");
}

int FAULT(rename)(const char* from, const char* to) {
    int (*original)(const char*, const char*) = CACHED_REAL(rename);
    static int fired = 0, restore_failed = 0;
    const char* save_parent = setting_first_save_parent;
    const char* archive = setting_archive;
    const char* trace = setting_trace;
    if (trace && (strncmp(from, trace, strlen(trace)) == 0 ||
                  strncmp(to, trace, strlen(trace)) == 0)) {
        const struct iovec parts[] = {
            fault_text(from), fault_text("\t"), fault_text(to), fault_text("\n")
        };
        record_parts(parts, 4);
    }
    if (setting_archive_lost_reply && strcmp(to, setting_archive_lost_reply) == 0) {
        struct stat before;
        if (lstat(to, &before) == 0 && S_ISREG(before.st_mode) && before.st_size > 0 && original(from, to) == 0) {
            record("project exchanged before the failure reply\n");
            errno = EIO;
            return -1;
        }
        record("the exchange did not start over a complete destination\n");
        errno = EACCES;
        return -1;
    }
    if ((archive && strcmp(to, archive) == 0) ||
        (save_parent && strncmp(to, save_parent, strlen(save_parent)) == 0)) {
        record("project publication refused\n");
        errno = EACCES;
        return -1;
    }
    const char* recovery = setting_refuse_recovery_from;
    if (recovery && strcmp(from, recovery) == 0) {
        record("result restoration refused\n");
        errno = EBUSY;
        return -1;
    }
    const char* live = setting_live_target;
    if (live && strcmp(to, live) == 0) {
        static int live_refused = 0;
        if (!live_refused) {
            live_refused = 1;
            record("live replacement refused\n");
            errno = EACCES;
            return -1;
        }
    }
    const char* match = setting_repeat;
    if (match && ends_with(to, match)) {
        static unsigned replacements = 0;
        if (++replacements == 2) {
            record("adopting replacement refused\n");
            errno = EACCES;
            return -1;
        }
        const int result = original(from, to);
        const int saved_errno = errno;
        if (result == 0 && replacements == 1) record("initial replacement published\n");
        errno = saved_errno;
        return result;
    }
    const char* second = setting_second;
    if (!fired && second && ends_with(to, second)) {
        fired = 1;
        record("second experiment replacement refused\n");
        errno = EACCES;
        return -1;
    }
    const char* restore = setting_restore;
    if (fired && !restore_failed && restore && ends_with(to, restore)) {
        restore_failed = 1;
        record("earlier experiment restoration refused\n");
        errno = EBUSY;
        return -1;
    }
    const char* pause = setting_pause_at;
    const char* pause_from = setting_pause_from;
    park_writer((pause && strcmp(to, pause) == 0) ||
                (pause_from && strcmp(from, pause_from) == 0));
    record_move_lock(from, to);
    const int result = original(from, to);
    const int saved_errno = errno;
    const char* first = setting_first;
    if (result == 0 && !fired && first && ends_with(to, first))
        record("first experiment replaced\n");
    const char* read_only = setting_read_only;
    if (result == 0 && scan_saved && read_only &&
        strncmp(to, read_only, strlen(read_only)) == 0 &&
        strncmp(to + strlen(read_only), "/.fit.", 6) == 0 &&
        !strchr(to + strlen(read_only) + 1, '/') && !ends_with(to, ".edi-save-previous")) {
        scan_saved = 0;
        if (chmod(read_only, 0555) == 0)
            record("results parent became read-only after stage save\n");
    }
    errno = saved_errno;
    return result;
}

int FAULT(mkdir)(const char* path, mode_t mode) {
    int (*original)(const char*, mode_t) = CACHED_REAL(mkdir);
    const char* other_parent = setting_rival_parent;
    if (other_parent && strcmp(path, other_parent) == 0 && original(path, mode) == 0) {
        record("rival created the empty parent\n");
        errno = EEXIST;
        return -1;
    }
    return original(path, mode);
}

static void replace_parent(const char* path) {
    const char* replacement = setting_replacement_file;
    int (*remove_directory)(const char*) = CACHED_REAL(rmdir);
    if (!replacement || strcmp(path, replacement) != 0 || remove_directory(path) != 0) return;
    const int other = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (other >= 0) {
        const char text[] = "Other writer saved here\n";
        (void)write(other, text, sizeof(text) - 1);
        if (CACHED_REAL(close)(other) == 0)
            record("rival replaced the empty parent with a file\n");
    }
}

int FAULT(remove)(const char* path) {
    int (*original)(const char*) = CACHED_REAL(remove);
    replace_parent(path);
    return original(path);
}

int FAULT(rmdir)(const char* path) {
    int (*original)(const char*) = CACHED_REAL(rmdir);
    replace_parent(path);
    return original(path);
}

char* FAULT(realpath)(const char* path, char* resolved) {
    char* (*original)(const char*, char*) = CACHED_REAL(realpath);
    static int fired = 0;
    const char* parent = setting_disappearing_parent;
    if (!fired && parent && strcmp(path, parent) == 0 && rmdir(path) == 0) {
        fired = 1;
        record("previous writer removed its empty parent\n");
    }
    return original(path, resolved);
}

int FAULT(close)(int fd) {
    int (*original)(int) = CACHED_REAL(close);
    char path[PATH_MAX] = {0};
    const int flags = fcntl(fd, F_GETFL);
    if (setting_output && flags >= 0 &&
        (flags & O_ACCMODE) != O_RDONLY) {
        if (!fault_descriptor_path(fd, path, sizeof(path))) path[0] = 0;
    }
    const int result = original(fd);
    const int saved_errno = errno;
    if (result == 0 && path[0]) collide_after_row(path);
    errno = saved_errno;
    return result;
}

int FAULT(flock)(int fd, int operation) {
    int (*original)(int, int) = CACHED_REAL(flock);
    const char* lock_file = atomic_load_explicit(&contender_enabled, memory_order_relaxed)
        ? setting_contender_lock : NULL;
    struct stat target, handle;
    if (lock_file && (operation & LOCK_EX) && stat(lock_file, &target) == 0 &&
        fstat(fd, &handle) == 0 && target.st_dev == handle.st_dev && target.st_ino == handle.st_ino) {
        static unsigned lock_attempts = 0;
        ++lock_attempts;
        if (contender_fd >= 0 && lock_attempts == 1) (void)write(contender_fd, "c", 1);
        const char* input = setting_edit_input;
        const char* revision = setting_input_revision;
        // The source is acquired twice for an in-place calc and again for a fresh copy.
        if (input && revision && lock_attempts == (unsigned)edit_at_lock) {
            int (*move)(const char*, const char*) = CACHED_REAL(rename);
            if (move(revision, input) == 0) record("input replaced at publication lock\n");
        }
    }
    return original(fd, operation);
}

INTERPOSE(flock)
INTERPOSE(symlink)
INTERPOSE(rename)
INTERPOSE(close)
INTERPOSE(mkdir)
INTERPOSE(realpath)
INTERPOSE(remove)
INTERPOSE(rmdir)
