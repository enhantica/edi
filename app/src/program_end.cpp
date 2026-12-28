// SPDX-License-Identifier: BSD-3-Clause
#include "program_end.hpp"

#include <QThreadPool>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <mutex>

namespace edi_app {
namespace {
struct Searches {
    std::mutex mutex;
    std::condition_variable none_left;
    int count = 0;
};
// Never destroyed: a search may outlive every static object.
Searches& searches() {
    static auto* const all = new Searches;
    return *all;
}
}  // namespace

QThreadPool* search_pool() {
    static QThreadPool* const pool = [] {
        auto* made = new QThreadPool;
        made->setMaxThreadCount(1);
        return made;
    }();
    return pool;
}

std::shared_ptr<void> search_token() {
    Searches& all = searches();
    {
        const std::scoped_lock lock(all.mutex);
        ++all.count;
    }
    return {&all, [](Searches* counted) {
                const std::scoped_lock lock(counted->mutex);
                if (--counted->count == 0) counted->none_left.notify_all();
            }};
}

int end_program(int code, void (*clean_up)(), std::chrono::milliseconds wait) {
    search_pool()->clear();
    Searches& all = searches();
    {
        // Not the pool's own wait: a search nobody waits for has lent its place, and the pool no longer counts it.
        std::unique_lock lock(all.mutex);
        if (!all.none_left.wait_for(lock, wait, [&all] { return all.count == 0; })) {
            lock.unlock();
            if (clean_up != nullptr) clean_up();
            std::cout.flush();
            std::fflush(nullptr);
            std::_Exit(code);
        }
    }
    search_pool()->waitForDone();
    return code;
}

}  // namespace edi_app
