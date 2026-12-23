#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fault_interpose.h"

static int ends_with(const char* path, const char* suffix) {
    const size_t length = strlen(path), tail = strlen(suffix);
    return length >= tail && strcmp(path + length - tail, suffix) == 0;
}

static void record(const char* phase) {
    const char* path = getenv("EDI_COMMAND_PUBLICATION_RECEIPT");
    FILE* out = fopen(path, "a");
    if (out) {
        fputs(phase, out);
        fclose(out);
    }
}

// These observations run in the command's thread at the filesystem boundary.
static int result_table_path(const char* path) {
    const char* table = getenv("EDI_COMMAND_FIT_TABLE");
    return table && strcmp(path, table) == 0;
}

static int saved_fit_is_not_physical(void) {
    const char* analysis = getenv("EDI_COMMAND_FIT_ANALYSIS");
    FILE* in = analysis ? fopen(analysis, "r") : NULL;
    if (!in) return 0;
    char line[512], tag[64], value[64];
    int signed_fit = 0;
    while (fgets(line, sizeof line, in)) {
        if (sscanf(line, "%63s %63s", tag, value) == 2 &&
            strcmp(tag, "_fit_result.exit_reason") == 0 &&
            strcmp(value, "not_physical") == 0) {
            signed_fit = 1;
            break;
        }
    }
    fclose(in);
    return signed_fit;
}

static void observe_saved_fit_table(void) {
    const char* table = getenv("EDI_COMMAND_FIT_TABLE");
    const char* earlier = getenv("EDI_COMMAND_FIT_EARLIER");
    if (!table || !earlier || !saved_fit_is_not_physical()) return;
    FILE* current_file = fopen(table, "rb");
    FILE* earlier_file = fopen(earlier, "rb");
    if (!earlier_file) {
        if (current_file) fclose(current_file);
        record("could not read the earlier table witness\n");
        return;
    }
    int equal = current_file != NULL;
    if (current_file) {
        int byte;
        do {
            byte = fgetc(current_file);
            equal = byte == fgetc(earlier_file);
        } while (equal && byte != EOF);
        fclose(current_file);
    }
    fclose(earlier_file);
    record(equal ? "saved failure visible with earlier success\n"
                 : "saved failure visible without earlier success\n");
}

static int table_returned_from_preflight;

static int refuse_table_removal(const char* path) {
    const char* phase = getenv("EDI_COMMAND_FIT_FAILURE");
    if (!phase || !result_table_path(path)) return 0;
    if (strcmp(phase, "early") == 0) {
        record("earlier table removal refused\n");
    } else if (strcmp(phase, "late") == 0 && table_returned_from_preflight) {
        const char notice[] = "fixture: earlier table removal refused after preflight\n";
        // All three commands flush each progress line. Put the marker on their
        // channel too, so the test can prove the solve reached an iteration first.
        (void)write(STDOUT_FILENO, notice, sizeof notice - 1);
        record("earlier table removal refused after preflight\n");
    } else {
        return 0;
    }
    errno = EACCES;
    return 1;
}

static int save_scan_prefix(const char* path) {
    FILE* in = fopen(path, "r");
    FILE* out = fopen(getenv("EDI_COMMAND_PUBLICATION_PREFIX"), "w");
    if (!in || !out) {
        if (in) fclose(in);
        if (out) fclose(out);
        return 0;
    }
    int byte;
    while ((byte = fgetc(in)) != EOF) fputc(byte, out);
    const int good = !ferror(in) && !ferror(out);
    fclose(in);
    return fclose(out) == 0 && good;
}

static int scan_saved;

static void collide_after_row(const char* path) {
    static int fired = 0;
    const char* output = getenv("EDI_COMMAND_PUBLICATION_OUTPUT");
    if (fired || !output || !ends_with(path, "/analysis/results.csv")) return;
    fired = 1;
    if (!save_scan_prefix(path)) return;
    const char* read_only = getenv("EDI_COMMAND_PUBLICATION_READ_ONLY");
    if (read_only) {
        scan_saved = 1;
        record("first scan row committed\n");
        return;
    }
    int (*move)(const char*, const char*) = REAL(rename);
    struct stat state;
    if (lstat(output, &state) == 0) {
        record("public project visible during scan\n");
        if (move(output, getenv("EDI_COMMAND_PUBLICATION_DISPLACED")) != 0)
            record("could not move the early project aside\n");
    } else if (errno == ENOENT) {
        record("public project absent during scan\n");
    }
    if (move(getenv("EDI_COMMAND_PUBLICATION_RIVAL"), output) == 0)
        record("rival arrived after first committed row\n");
}

static void park_writer(int reached) {
    static int paused = 0;
    if (paused || !reached) return;
    paused = 1;
    const int ready = atoi(getenv("EDI_COMMAND_PUBLICATION_READY_FD"));
    const int resume = atoi(getenv("EDI_COMMAND_PUBLICATION_RESUME_FD"));
    char token = 'w';
    if (write(ready, &token, 1) == 1) (void)read(resume, &token, 1);
}

int FAULT(symlink)(const char* target, const char* link) {
    int (*original)(const char*, const char*) = REAL(symlink);
    const char* folder = getenv("EDI_COMMAND_PUBLICATION_PAUSE_LINK_FOLDER");
    park_writer(folder && strncmp(link, folder, strlen(folder)) == 0 &&
                link[strlen(folder)] == '/');
    return original(target, link);
}

static void record_move_lock(const char* from, const char* to) {
    const char* from_path = getenv("EDI_COMMAND_PUBLICATION_OBSERVE_LOCK_FROM");
    const char* to_path = getenv("EDI_COMMAND_PUBLICATION_OBSERVE_LOCK_TO");
    const char* lock = getenv("EDI_COMMAND_PUBLICATION_OBSERVE_LOCK_FILE");
    if (!lock || !((from_path && strcmp(from, from_path) == 0) ||
                   (to_path && strcmp(to, to_path) == 0))) return;
    int (*lock_file)(int, int) = REAL(flock);
    const int fd = open(lock, O_RDONLY);
    if (fd < 0) {
        record("result move has no project lock file\n");
        return;
    }
    const int locked = lock_file(fd, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK;
    close(fd);
    record(locked ? "result move holds the project lock\n" : "result move lacks the project lock\n");
}

int FAULT(rename)(const char* from, const char* to) {
    int (*original)(const char*, const char*) = REAL(rename);
    static int fired = 0, restore_failed = 0;
    if (refuse_table_removal(from)) return -1;
    const char* save_parent = getenv("EDI_COMMAND_PUBLICATION_FIRST_SAVE_PARENT");
    const char* archive = getenv("EDI_COMMAND_PUBLICATION_ARCHIVE");
    const char* trace = getenv("EDI_COMMAND_PUBLICATION_TRACE");
    if (trace && (strncmp(from, trace, strlen(trace)) == 0 ||
                  strncmp(to, trace, strlen(trace)) == 0)) {
        FILE* out = fopen(getenv("EDI_COMMAND_PUBLICATION_RECEIPT"), "a");
        if (out) {
            fprintf(out, "%s\t%s\n", from, to);
            fclose(out);
        }
    }
    if ((archive && strcmp(to, archive) == 0) ||
        (save_parent && strncmp(to, save_parent, strlen(save_parent)) == 0)) {
        record("project publication refused\n");
        errno = EACCES;
        return -1;
    }
    const char* recovery = getenv("EDI_COMMAND_PUBLICATION_REFUSE_RECOVERY_FROM");
    if (recovery && strcmp(from, recovery) == 0) {
        record("result restoration refused\n");
        errno = EBUSY;
        return -1;
    }
    const char* live = getenv("EDI_COMMAND_PUBLICATION_LIVE_TARGET");
    if (live && strcmp(to, live) == 0) {
        static int live_refused = 0;
        if (!live_refused) {
            live_refused = 1;
            record("live replacement refused\n");
            errno = EACCES;
            return -1;
        }
    }
    const char* match = getenv("EDI_COMMAND_PUBLICATION_REPEAT");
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
    const char* second = getenv("EDI_COMMAND_PUBLICATION_SECOND");
    if (!fired && second && ends_with(to, second)) {
        fired = 1;
        record("second experiment replacement refused\n");
        errno = EACCES;
        return -1;
    }
    const char* restore = getenv("EDI_COMMAND_PUBLICATION_RESTORE");
    if (fired && !restore_failed && restore && ends_with(to, restore)) {
        restore_failed = 1;
        record("earlier experiment restoration refused\n");
        errno = EBUSY;
        return -1;
    }
    const char* pause = getenv("EDI_COMMAND_PUBLICATION_PAUSE_AT");
    const char* pause_from = getenv("EDI_COMMAND_PUBLICATION_PAUSE_FROM");
    park_writer((pause && strcmp(to, pause) == 0) ||
                (pause_from && strcmp(from, pause_from) == 0));
    record_move_lock(from, to);
    const int result = original(from, to);
    const int saved_errno = errno;
    if (result == 0) {
        if (result_table_path(to) && !saved_fit_is_not_physical()) {
            table_returned_from_preflight = 1;
        }
        observe_saved_fit_table();
    }
    const char* first = getenv("EDI_COMMAND_PUBLICATION_FIRST");
    if (result == 0 && !fired && first && ends_with(to, first))
        record("first experiment replaced\n");
    const char* read_only = getenv("EDI_COMMAND_PUBLICATION_READ_ONLY");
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
    int (*original)(const char*, mode_t) = REAL(mkdir);
    const char* other_parent = getenv("EDI_COMMAND_PUBLICATION_RIVAL_PARENT");
    if (other_parent && strcmp(path, other_parent) == 0 && original(path, mode) == 0) {
        record("rival created the empty parent\n");
        errno = EEXIST;
        return -1;
    }
    return original(path, mode);
}

static void replace_parent(const char* path) {
    const char* replacement = getenv("EDI_COMMAND_PUBLICATION_REPLACEMENT_FILE");
    int (*remove_directory)(const char*) = REAL(rmdir);
    if (!replacement || strcmp(path, replacement) != 0 || remove_directory(path) != 0) return;
    FILE* other = fopen(path, "wx");
    if (other) {
        fputs("Other writer saved here\n", other);
        if (fclose(other) == 0) record("rival replaced the empty parent with a file\n");
    }
}

int FAULT(remove)(const char* path) {
    int (*original)(const char*) = REAL(remove);
    if (refuse_table_removal(path)) return -1;
    replace_parent(path);
    return original(path);
}

int FAULT(unlink)(const char* path) {
    int (*original)(const char*) = REAL(unlink);
    if (refuse_table_removal(path)) return -1;
    return original(path);
}

int FAULT(rmdir)(const char* path) {
    int (*original)(const char*) = REAL(rmdir);
    replace_parent(path);
    return original(path);
}

char* FAULT(realpath)(const char* path, char* resolved) {
    char* (*original)(const char*, char*) = REAL(realpath);
    static int fired = 0;
    const char* parent = getenv("EDI_COMMAND_PUBLICATION_DISAPPEARING_PARENT");
    if (!fired && parent && strcmp(path, parent) == 0 && rmdir(path) == 0) {
        fired = 1;
        record("previous writer removed its empty parent\n");
    }
    if (resolved) return original(path, resolved);
    // The historical libc realpath symbol requires a caller-owned buffer.
    char result[PATH_MAX];
    return original(path, result) ? strdup(result) : NULL;
}

int FAULT(close)(int fd) {
    int (*original)(int) = REAL(close);
    char path[PATH_MAX] = {0};
    const int flags = fcntl(fd, F_GETFL);
    if (getenv("EDI_COMMAND_PUBLICATION_OUTPUT") && flags >= 0 &&
        (flags & O_ACCMODE) != O_RDONLY) {
#ifdef __APPLE__
        if (fcntl(fd, F_GETPATH, path) != 0) path[0] = 0;
#else
        char link[64];
        snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
        if (readlink(link, path, sizeof path - 1) < 0) path[0] = 0;
#endif
    }
    const int result = original(fd);
    const int saved_errno = errno;
    if (result == 0 && path[0]) collide_after_row(path);
    errno = saved_errno;
    return result;
}

int FAULT(flock)(int fd, int operation) {
    int (*original)(int, int) = REAL(flock);
    const char* lock_file = getenv("EDI_COMMAND_PUBLICATION_CONTENDER_LOCK");
    struct stat target, handle;
    if (lock_file && (operation & LOCK_EX) && stat(lock_file, &target) == 0 &&
        fstat(fd, &handle) == 0 && target.st_dev == handle.st_dev && target.st_ino == handle.st_ino) {
        static unsigned lock_attempts = 0;
        ++lock_attempts;
        const char* ready = getenv("EDI_COMMAND_PUBLICATION_CONTENDER_FD");
        if (ready && lock_attempts == 1) (void)write(atoi(ready), "c", 1);
        const char* input = getenv("EDI_COMMAND_PUBLICATION_EDIT_INPUT");
        const char* revision = getenv("EDI_COMMAND_PUBLICATION_INPUT_REVISION");
        // The source is acquired twice for an in-place calc and again for a fresh copy.
        const char* edit_at = getenv("EDI_COMMAND_PUBLICATION_EDIT_AT_LOCK");
        const unsigned publication = edit_at ? (unsigned)atoi(edit_at) : 2;
        if (input && revision && lock_attempts == publication) {
            int (*move)(const char*, const char*) = REAL(rename);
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
INTERPOSE(unlink)
INTERPOSE(rmdir)
