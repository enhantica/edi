// SPDX-License-Identifier: BSD-3-Clause
// The end of the program while a magnetic search or a linked scan's download may still run.
#pragma once
#include <QtConcurrent/QtConcurrentRun>
#include <chrono>
#include <memory>
#include <utility>

class QThreadPool;

namespace edi_app {

// The magnetic searches' own worker, so the global pool's long-running work never holds them back.
QThreadPool* search_pool();
// Counts as work the end waits for until its last copy is gone: held by a thread that nothing joins.
std::shared_ptr<void> work_token();

// Runs `job` on the search pool, and lets end_program() know of it.
template <typename Job>
auto run_search(Job&& job) {
    return QtConcurrent::run(search_pool(), [token = work_token(), job = std::forward<Job>(job)]() mutable {
        return job();
    });
}

// The last call of main(), after everything the program holds is saved and closed. A search and a scan file's copy use
// tables that the exit destroys, and neither can be stopped halfway: searches that wait are dropped, and work that runs
// gets `wait` to finish. If any still runs then, `clean_up` is called and the program ends here, without destroying the
// tables; else `code` is returned and the program ends as usual.
int end_program(int code, void (*clean_up)(), std::chrono::milliseconds wait = std::chrono::seconds(2));

}  // namespace edi_app
