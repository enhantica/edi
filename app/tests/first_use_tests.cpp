// SPDX-License-Identifier: BSD-3-Clause
// The first use of crysta by two threads at once. Opening a project starts two such threads, which once filled crysta's
// table of peak shapes together and crashed the app, in about one of eight of the processes started here.
#if defined(__linux__) || defined(__APPLE__)

#include "crysta/model.hpp"
#include "edi/symmetry.hpp"

#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <exception>
#include <functional>
#include <thread>

namespace {

constexpr int kProcesses = 150;

void first_use(std::atomic<int>& ready) {
    ++ready;
    while (ready < 2) {
    }
    try {
        static_cast<void>(crysta::experiment_from_edi_text("data_x\n\n_peak_profile.function none\n"));
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) - no such peak shape
    }
}

// Each process is a copy of this one, which has used crysta no more than edi does when it loads.
int in_a_fresh_process() {
    const pid_t child = fork();
    if (child == 0) {
        alarm(20);  // a damaged table can also make a thread search without end
        std::atomic<int> ready{0};
        std::thread one(first_use, std::ref(ready));
        std::thread two(first_use, std::ref(ready));
        one.join();
        two.join();
        _exit(0);
    }
    int status = -1;
    if (child < 0 || waitpid(child, &status, 0) != child) return -1;
    return status;
}

}  // namespace

int main() {
    static_cast<void>(edi::magnetic_setting_transforms(edi::Structure{}));  // links edi's adapter, which prepares crysta
    int failed = 0;
    for (int i = 0; i < kProcesses; ++i) failed += in_a_fresh_process() == 0 ? 0 : 1;
    std::printf("first use of crysta by two threads: %d of %d processes failed\n", failed, kProcesses);
    return failed == 0 ? 0 : 1;
}

#endif
