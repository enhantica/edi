// SPDX-License-Identifier: BSD-3-Clause
// The end of the program while a magnetic search may still run.
#pragma once
#include <QtConcurrent/QtConcurrentRun>
#include <chrono>
#include <memory>
#include <utility>

class QThreadPool;

namespace edi_app {

// The magnetic searches' own worker, so the global pool's long-running work never holds them back.
QThreadPool* search_pool();
// Counts as one search until its last copy is gone.
std::shared_ptr<void> search_token();

// Runs `job` on the search pool, and lets end_program() know of it.
template <typename Job>
auto run_search(Job&& job) {
    return QtConcurrent::run(search_pool(), [token = search_token(), job = std::forward<Job>(job)]() mutable {
        return job();
    });
}

// The last call of main(), after everything the program holds is saved and closed. A search reads tables that the exit
// destroys, and it cannot be stopped: searches that wait are dropped, and a running one gets `wait` to finish. If it
// still runs then, `clean_up` is called and the program ends here, without destroying the tables; else `code` is
// returned and the program ends as usual.
int end_program(int code, void (*clean_up)(), std::chrono::milliseconds wait = std::chrono::seconds(2));

}  // namespace edi_app
