// SPDX-License-Identifier: BSD-3-Clause
// Keeps the stack of a test program that a signal ends. Linked into every Qt test program; it does nothing until then.
//
// The stack goes to stderr, and to a file in $EDI_CRASH_STACKS where that is set: tools/ci/outcomes.py puts it into the
// failed test's outcome and into the log.
// Each frame is a module and an offset, then the function's name, which addr2line (atos on macOS) reads from the
// module: the program is too broken by then to do more itself. Qt Test's own handler writes its line first and then
// hands the signal on to this one.
#if (defined(__linux__) || defined(__APPLE__)) && !defined(__EMSCRIPTEN__)

#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/ucontext.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__linux__)
#include <elf.h>
#endif

#include <algorithm>
#include <array>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern char** environ;

namespace {

constexpr std::array kSignals{SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};
constexpr int kFrames = 64;
constexpr std::size_t kStackBytes = std::size_t{128} * 1024;

using TestName = const char* (*)();
TestName g_function = nullptr;
TestName g_data_row = nullptr;
std::array<char, 1024> g_folder{};
alignas(16) std::array<char, kStackBytes> g_stack;  // a stack overflow leaves none to run on

void say(int out, const char* text) {
    if (write(out, text, std::strlen(text)) < 0) return;
}

// Where the signal came from, or null where this processor is not known.
void* fault_address(const void* context) {
    const auto* state = static_cast<const ucontext_t*>(context);
#if defined(__APPLE__) && defined(__aarch64__)
    return reinterpret_cast<void*>(__darwin_arm_thread_state64_get_pc(state->uc_mcontext->__ss));
#elif defined(__APPLE__) && defined(__x86_64__)
    return reinterpret_cast<void*>(state->uc_mcontext->__ss.__rip);
#elif defined(__linux__) && defined(__x86_64__)
    return reinterpret_cast<void*>(state->uc_mcontext.gregs[REG_RIP]);
#elif defined(__linux__) && defined(__aarch64__)
    return reinterpret_cast<void*>(state->uc_mcontext.pc);
#else
    static_cast<void>(state);
    return nullptr;
#endif
}

// The function's name, written to stdout by the system's own tool, or the exported name before `address` where there is
// none. stdout is `out` by now: the file actions of posix_spawn take memory, and a damaged heap may hold its lock.
void name_frame(int out, const char* module, std::uintptr_t base, std::uintptr_t address, const char* exported) {
    std::array<char, 32> where{};
#if defined(__APPLE__)
    std::array<char, 32> load{};
    std::snprintf(load.data(), load.size(), "0x%zx", static_cast<std::size_t>(base));
    std::snprintf(where.data(), where.size(), "0x%zx", static_cast<std::size_t>(address));
    const std::array<const char*, 7> command{"atos", "-o", module, "-l", load.data(), where.data(), nullptr};
#else
    const bool fixed = reinterpret_cast<const Elf64_Ehdr*>(base)->e_type == ET_EXEC;
    std::snprintf(where.data(), where.size(), "0x%zx", static_cast<std::size_t>(fixed ? address : address - base));
    const std::array<const char*, 6> command{"addr2line", "-fCpse", module, where.data(), nullptr, nullptr};
#endif
    pid_t child = 0;
    const int failed =
        posix_spawnp(&child, command[0], nullptr, nullptr, const_cast<char* const*>(command.data()), environ);
    int status = 0;
    if (failed == 0) waitpid(child, &status, 0);
    if (failed != 0 || status != 0) {
        say(out, exported != nullptr ? exported : "?");
        say(out, "\n");
    }
}

void write_stack(int out, int signal, const siginfo_t* info, const void* context) {
    std::array<char, 256> line{};
    const char* function = g_function != nullptr ? g_function() : nullptr;
    const char* row = g_data_row != nullptr ? g_data_row() : nullptr;
    std::snprintf(line.data(), line.size(), "\nReceived signal %d, code %d, accessing address %p, in %s(%s)\n", signal,
                  info->si_code, info->si_addr, function != nullptr ? function : "no test", row != nullptr ? row : "");
    say(out, line.data());
    std::array<void*, kFrames> frames{};
    const int count = backtrace(frames.data(), kFrames);
    void* fault = fault_address(context);
    const auto found = std::find(frames.begin(), frames.begin() + count, fault);
    // This handler's own frames come before the one that failed. macOS leaves that one out: it takes the signal frame's
    // place, after the handler.
    int first = static_cast<int>(found - frames.begin());
    if (first == count) {
        first = fault != nullptr && count > 2 ? 1 : 0;
        if (first == 1) frames[1] = fault;
    }
    // Every address first, which needs no other program, then the names.
    for (const bool named : {false, true}) {
        if (named) {
            say(out, "Named:\n");
            dup2(out, STDOUT_FILENO);
        }
        for (int i = first; i < count; ++i) {
            auto address = reinterpret_cast<std::uintptr_t>(frames[static_cast<std::size_t>(i)]);
            if (i > first) --address;  // the call, not the line it returns to
            Dl_info module{};
            if (dladdr(reinterpret_cast<void*>(address), &module) == 0 || module.dli_fname == nullptr) {
                std::snprintf(line.data(), line.size(), "#%d 0x%zx, in no module\n", i - first,
                              static_cast<std::size_t>(address));
                say(out, line.data());
                continue;
            }
            const auto base = reinterpret_cast<std::uintptr_t>(module.dli_fbase);
            const char* slash = std::strrchr(module.dli_fname, '/');
            std::snprintf(line.data(), line.size(), "#%d %s+0x%zx%s", i - first,
                          slash != nullptr ? slash + 1 : module.dli_fname, static_cast<std::size_t>(address - base),
                          named ? " " : "\n");
            say(out, line.data());
            if (named) name_frame(out, module.dli_fname, base, address, module.dli_sname);
        }
    }
    say(out, "End of the stack\n");
}

void on_signal(int signal, siginfo_t* info, void* context) {
    alarm(60);  // ends the program if anything below waits, for a lock the broken program holds for instance
    // A second signal, in here or in another thread, ends the program as without this handler, and the first stack stays.
    for (const int each : kSignals) std::signal(each, SIG_DFL);
    std::array<char, 1100> name{};
    std::snprintf(name.data(), name.size(), "%s/crash-%ld.txt", g_folder.data(), static_cast<long>(getpid()));
    const int file = g_folder[0] != '\0' ? open(name.data(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644) : -1;
    write_stack(file >= 0 ? file : STDERR_FILENO, signal, info, context);
    if (file >= 0) {
        lseek(file, 0, SEEK_SET);
        std::array<char, 4096> text{};
        for (ssize_t got = 0; (got = read(file, text.data(), text.size())) > 0;) {
            if (write(STDERR_FILENO, text.data(), static_cast<std::size_t>(got)) < 0) break;
        }
        close(file);
    }
    raise(signal);  // blocked until this returns, and then the program ends by the signal it received
}

struct Install {
    Install() {
        if (const char* folder = std::getenv("EDI_CRASH_STACKS"); folder != nullptr && *folder != '\0') {
            mkdir(folder, 0755);
            std::snprintf(g_folder.data(), g_folder.size(), "%s", folder);
        }
        // Qt Test's own names of the running test; a program without Qt Test has none.
        g_function = reinterpret_cast<TestName>(dlsym(RTLD_DEFAULT, "_ZN5QTest19currentTestFunctionEv"));
        g_data_row = reinterpret_cast<TestName>(dlsym(RTLD_DEFAULT, "_ZN5QTest14currentDataTagEv"));
        std::array<void*, 1> warm{};
        backtrace(warm.data(), 1);  // loads the unwinder before a signal needs it
        stack_t stack{};
        stack.ss_sp = g_stack.data();
        stack.ss_size = g_stack.size();
        sigaltstack(&stack, nullptr);
        struct sigaction action {};
        action.sa_sigaction = on_signal;
        action.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&action.sa_mask);
        for (const int signal : kSignals) sigaction(signal, &action, nullptr);
    }
};
const Install g_install;

}  // namespace

#endif
