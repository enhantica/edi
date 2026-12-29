// SPDX-License-Identifier: BSD-3-Clause
#include "scan_downloader.hpp"

#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>
#include <utility>

#include "edi/scan_demand.hpp"
#include "online_fetch.hpp"

namespace edi_app {

struct ScanDownloader::State {
    std::mutex lock;
    std::condition_variable wake;
    bool stopping = false;
    int running = 2;  // its threads, one per slot
    std::shared_ptr<edi::ScanDemand> demand;
    std::vector<std::vector<std::string>> datasets;
    std::unordered_map<std::string, int> dataset_of;
    std::vector<int> local_files;  // per dataset
    int local_datasets = 0;
    std::deque<std::string> wanted;  // asked for by a view: the asked slot's
    std::deque<std::string> first;   // read ahead before the rest (the scan's template file)
    std::set<std::string> fetching;  // in either slot now
    std::set<std::string> failed;  // tried and failed: not again until the shown or fit dataset moves
    int shown = 0;
    int fit_at = -1;
    std::atomic<bool> pending{false};
    QPointer<ScanDownloader> owner;  // dereferenced on the GUI thread only

    bool due(const std::string& name) const {
        return !failed.contains(name) && !fetching.contains(name) && !demand->local(name);
    }
    static std::string take(std::deque<std::string>& queue, const State& state) {
        while (!queue.empty()) {
            std::string name = std::move(queue.front());
            queue.pop_front();
            if (state.due(name)) return name;
        }
        return {};
    }
    // Under lock: the next file for `slot` to fetch, or empty when it has none.
    std::string next(edi::ScanDemand::Slot slot) {
        if (slot == edi::ScanDemand::Slot::asked) return take(wanted, *this);
        if (std::string name = take(first, *this); !name.empty()) return name;
        const int count = static_cast<int>(datasets.size());
        for (const int from : {fit_at, shown}) {
            if (from < 0) continue;
            for (int d = from; d < count && d <= from + kAhead; ++d)
                for (const std::string& file : datasets[static_cast<std::size_t>(d)])
                    if (due(file)) return file;
        }
        return {};
    }

    void local(const std::string& name) {
        {
            const std::lock_guard held(lock);
            if (stopping) return;
            const auto at = dataset_of.find(name);
            if (at == dataset_of.end()) return;
            const auto d = static_cast<std::size_t>(at->second);
            if (++local_files[d] == static_cast<int>(datasets[d].size())) ++local_datasets;
        }
        tell();
    }

    // One batch at a time reaches the GUI thread, however many files arrive meanwhile.
    void tell() {
        if (pending.exchange(true)) return;
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [owner = owner] {
                if (owner) owner->batch_.start();
            },
            Qt::QueuedConnection);
    }

    static void serve(const std::shared_ptr<State>& state, edi::ScanDemand::Slot slot) {
        run(state, slot);
        const std::lock_guard held(state->lock);
        --state->running;
        state->wake.notify_all();
    }
    // One thread per slot, so a file slow to come in one holds up nothing in the other.
    static void run(const std::shared_ptr<State>& state, edi::ScanDemand::Slot slot) {
        for (;;) {
            std::string file;
            {
                std::unique_lock held(state->lock);
                state->wake.wait(held, [&] { return state->stopping || !(file = state->next(slot)).empty(); });
                if (state->stopping) return;
                state->fetching.insert(file);
            }
            bool fetched = true;
            try {
                state->demand->ensure(file, slot);  // counted by the observer, as a file any other reader fetched is
            } catch (const std::exception&) {
                fetched = false;
            }
            {
                // Unreachable or refused: tried again once the shown or fit dataset moves; a view
                // that waits for it says why.
                const std::lock_guard held(state->lock);
                state->fetching.erase(file);
                if (!fetched) state->failed.insert(file);
            }
            if (!fetched) state->tell();
            state->wake.notify_all();
        }
    }
};

ScanDownloader::ScanDownloader(QObject* parent) : QObject(parent) {
    // Arrivals are told at most four times a second, however fast files come.
    batch_.setSingleShot(true);
    batch_.setInterval(250);
    connect(&batch_, &QTimer::timeout, this, [this] {
        if (state_) state_->pending.store(false);
        emit countsChanged();
        emit arrived();
    });
}

ScanDownloader::~ScanDownloader() { stop(); }

void ScanDownloader::stop() {
    if (!state_) return;
    {
        const std::lock_guard held(state_->lock);
        state_->stopping = true;
    }
    state_->wake.notify_all();
    state_->demand->set_observer({});
    state_->demand->set_wanted({});
    if (worker_reads_stopped()) {  // the app ends: a file on its way into the cache is finished first
        std::unique_lock held(state_->lock);
        state_->wake.wait_for(held, std::chrono::seconds(5), [this] { return state_->running == 0; });
    }
    state_.reset();
}

void ScanDownloader::setScan(const std::shared_ptr<edi::ScanDemand>& demand,
                             std::vector<std::vector<std::string>> datasets) {
    stop();
    if (demand && !datasets.empty()) {
        auto state = std::make_shared<State>();
        state->owner = this;
        state->demand = demand;
        state->datasets = std::move(datasets);
        state->local_files.assign(state->datasets.size(), 0);
        for (std::size_t d = 0; d < state->datasets.size(); ++d) {
            for (const std::string& file : state->datasets[d]) {
                state->dataset_of[file] = static_cast<int>(d);
                if (demand->local(file)) ++state->local_files[d];
            }
            if (state->local_files[d] == static_cast<int>(state->datasets[d].size())) ++state->local_datasets;
        }
        // Told on whichever thread fetched the file: a view's reader, the fit, or this downloader.
        const std::weak_ptr<State> weak = state;
        demand->set_observer([weak](const std::string& name) {
            if (const auto held = weak.lock()) held->local(name);
        });
        demand->set_wanted([weak](const std::string& name) {
            if (const auto held = weak.lock()) {
                {
                    const std::lock_guard lock(held->lock);
                    held->failed.erase(name);
                    held->wanted.push_back(name);
                }
                held->wake.notify_all();
            }
        });
        state_ = state;
        std::thread([state] { State::serve(state, edi::ScanDemand::Slot::ahead); }).detach();
        std::thread([state] { State::serve(state, edi::ScanDemand::Slot::asked); }).detach();
    }
    emit countsChanged();
}

void ScanDownloader::readFirst(const std::string& file) {
    if (!state_) return;
    {
        const std::lock_guard held(state_->lock);
        state_->first.push_back(file);
    }
    state_->wake.notify_all();
}

void ScanDownloader::setShown(int dataset) {
    if (!state_) return;
    {
        const std::lock_guard held(state_->lock);
        if (dataset == state_->shown) return;
        state_->shown = dataset;
        state_->failed.clear();
    }
    state_->wake.notify_all();
}

void ScanDownloader::setFitAt(int dataset) {
    if (!state_) return;
    {
        const std::lock_guard held(state_->lock);
        if (dataset == state_->fit_at) return;
        state_->fit_at = dataset;
        state_->failed.clear();
    }
    state_->wake.notify_all();
}

int ScanDownloader::localCount() const {
    if (!state_) return 0;
    const std::lock_guard held(state_->lock);
    return state_->local_datasets;
}

int ScanDownloader::total() const { return state_ ? static_cast<int>(state_->datasets.size()) : 0; }

std::shared_ptr<edi::ScanDemand> ScanDownloader::demand() const { return state_ ? state_->demand : nullptr; }

}  // namespace edi_app
