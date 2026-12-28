// SPDX-License-Identifier: BSD-3-Clause
#include "edi/scan_demand.hpp"

#include "edi/online_fetch.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <utility>

namespace edi {

namespace {
std::atomic<bool>& on_demand() {
    static std::atomic<bool> on{false};
    return on;
}
thread_local bool reads_wait = true;
std::atomic<bool> waits_stopped{false};
thread_local std::function<bool()> wait_cancelled;
std::mutex& registry_lock() {
    static std::mutex lock;
    return lock;
}
// Each registered scan under the handle that keeps it listed.
std::vector<std::pair<const void*, std::shared_ptr<ScanDemand>>>& registry() {
    static std::vector<std::pair<const void*, std::shared_ptr<ScanDemand>>> demands;
    return demands;
}
}  // namespace

void set_scan_reads_wait(bool wait) { reads_wait = wait; }

std::shared_ptr<const void> register_scan_demand(const std::shared_ptr<ScanDemand>& demand) {
    auto handle = std::make_shared<char>();
    const void* key = handle.get();
    {
        const std::lock_guard held(registry_lock());
        registry().emplace_back(key, demand);
    }
    // The demand is released outside the lock: its last owner may be this entry.
    return {handle.get(), [handle, key](const void*) mutable {
                std::shared_ptr<ScanDemand> released;
                {
                    const std::lock_guard held(registry_lock());
                    auto& demands = registry();
                    for (auto it = demands.begin(); it != demands.end(); ++it)
                        if (it->first == key) {
                            released = std::move(it->second);
                            demands.erase(it);
                            break;
                        }
                }
                handle.reset();
            }};
}

std::shared_ptr<ScanDemand> scan_demand_for(const std::string& folder) {
    const std::lock_guard held(registry_lock());
    // The newest registration: a scan prepared again, or opened again, reads through its own.
    const auto& demands = registry();
    for (auto it = demands.rbegin(); it != demands.rend(); ++it)
        if (it->second->folder() == folder && !it->second->closed()) return it->second;
    return nullptr;
}

ScanWaitCancel::ScanWaitCancel(std::function<bool()> cancelled) : before_(std::move(wait_cancelled)) {
    wait_cancelled = [this, asked = std::move(cancelled)] { return asked() || (before_ && before_()); };
}

ScanWaitCancel::~ScanWaitCancel() { wait_cancelled = std::move(before_); }

bool scan_wait_cancelled() { return waits_stopped || (wait_cancelled && wait_cancelled()); }
void stop_scan_waits() { waits_stopped = true; }

namespace {
// The request this thread's ensure has out, while its fetch runs: a fetcher that gives up on it takes `settled`.
struct OutRequest {
    std::function<void()> settled;
    bool deferred = false;
};
thread_local OutRequest* out_request = nullptr;
}  // namespace

std::function<void()> defer_scan_request() {
    if (out_request == nullptr || out_request->deferred || !out_request->settled) return {};
    out_request->deferred = true;
    return out_request->settled;
}

void ensure_scan_file(const std::string& directory, const std::string& file) {
    std::shared_ptr<ScanDemand> demand = scan_demand_for(directory);
    while (demand && reads_wait && !demand->local(file)) {
        // Another open project's scan may answer for the folder. When that project closes, this one reads on through
        // a scan still open.
        const auto next = [&] {
            return demand->closed() && !scan_wait_cancelled() ? scan_demand_for(directory) : nullptr;
        };
        try {
            demand->ensure(file);
            return;
        } catch (const ScanClosed&) {
            if (auto open = next()) demand = std::move(open);
            else throw;
        } catch (const online::Unreachable&) {
            if (auto open = next()) demand = std::move(open);
            else throw;
        }
    }
    if (!demand || demand->local(file)) return;
    demand->rethrow_refusal(file);
    demand->want(file);
    throw ScanFileNotLocal(file);
}

void set_linked_scans_on_demand(bool on) { on_demand().store(on); }
bool linked_scans_on_demand() { return on_demand().load(); }

ScanDemand::ScanDemand(online::DataLink link, std::vector<online::ListedFile> members, online::MemberFetch fetch,
                       std::string folder)
    : link_(std::move(link)),
      members_(std::move(members)),
      fetch_(std::move(fetch)),
      folder_(std::move(folder)),
      state_(members_.size(), State::absent) {
    // A file this process already made local, in an earlier opening of the same scan, is local now.
    std::error_code ec;
    for (std::size_t i = 0; i < members_.size(); ++i) {
        if (std::filesystem::is_regular_file(std::filesystem::path(folder_) / members_[i].name, ec)) {
            state_[i] = State::local;
            ++local_;
        }
    }
}

std::size_t ScanDemand::index(const std::string& name) const {
    // The list is sorted bytewise (online::sort_file_list).
    const auto at = std::lower_bound(members_.begin(), members_.end(), name,
                                     [](const online::ListedFile& member, const std::string& n) { return member.name < n; });
    if (at == members_.end() || at->name != name)
        throw std::invalid_argument("'" + name + "' is not one of the linked scan's files");
    return static_cast<std::size_t>(at - members_.begin());
}

std::vector<std::string> ScanDemand::names() const {
    std::vector<std::string> out;
    out.reserve(members_.size());
    for (const online::ListedFile& member : members_) out.push_back(member.name);
    return out;
}

std::size_t ScanDemand::local_count() const {
    const std::lock_guard held(lock_);
    return local_;
}

bool ScanDemand::local(const std::string& name) const {
    const std::size_t i = index(name);
    const std::lock_guard held(lock_);
    return state_[i] == State::local;
}

void ScanDemand::set_observer(std::function<void(const std::string& name)> observer) {
    const std::lock_guard held(lock_);
    observer_ = std::move(observer);
}

void ScanDemand::set_wanted(std::function<void(const std::string& name)> wanted) {
    const std::lock_guard held(lock_);
    wanted_ = std::move(wanted);
}

void ScanDemand::want(const std::string& name) {
    std::function<void(const std::string&)> wanted;
    {
        const std::lock_guard held(lock_);
        wanted = wanted_;
        asked_.try_emplace(name);
    }
    if (wanted) wanted(name);
}

void ScanDemand::rethrow_refusal(const std::string& name) {
    std::exception_ptr refusal;
    {
        const std::lock_guard held(lock_);
        const auto asked = asked_.find(name);
        if (asked == asked_.end() || !asked->second) return;
        refusal = asked->second;
        asked_.erase(asked);
    }
    std::rethrow_exception(refusal);
}

bool ScanDemand::reads(const online::DataLink& link, const std::vector<online::ListedFile>& members) const {
    if (link.digest != link_.digest || members.size() != members_.size()) return false;
    for (std::size_t i = 0; i < members.size(); ++i)
        if (members[i].name != members_[i].name || members[i].sha256 != members_[i].sha256 ||
            members[i].bytes != members_[i].bytes)
            return false;
    return true;
}

void ScanDemand::close_and_settle() {
    close();
    std::unique_lock held(lock_);
    while ((busy_[0] || busy_[1]) && !scan_wait_cancelled()) changed_.wait_for(held, std::chrono::milliseconds(100));
}

void ScanDemand::close() {
    {
        const std::lock_guard held(lock_);
        closed_ = true;
    }
    changed_.notify_all();
}

bool ScanDemand::closed() const {
    const std::lock_guard held(lock_);
    return closed_;
}

void ScanDemand::ensure(const std::string& name, Slot slot) {
    const std::size_t i = index(name);
    bool& busy = busy_[static_cast<std::size_t>(slot)];
    {
        std::unique_lock held(lock_);
        // Woken by another fetch, a close, or every 100 ms to see whether this wait was cancelled.
        while (!closed_ && !scan_wait_cancelled() &&
               (state_[i] == State::fetching || (state_[i] == State::absent && busy)))
            changed_.wait_for(held, std::chrono::milliseconds(100));
        if (state_[i] == State::local) return;
        if (closed_ || scan_wait_cancelled()) throw ScanClosed(name);
        state_[i] = State::fetching;
        busy = true;
    }
    // A request given up on while still out keeps its member fetching and its slot busy until its reply comes, so
    // neither a second request for the member nor a third download starts meanwhile.
    // The hook keeps the demand until the reply comes, which a fetcher's own time limit bounds.
    const std::shared_ptr<ScanDemand> self = shared_from_this();
    const auto slot_index = static_cast<std::size_t>(slot);
    OutRequest out;
    out.settled = [self, i, slot_index] {
        {
            const std::lock_guard held(self->lock_);
            if (self->state_[i] == State::fetching) self->state_[i] = State::absent;
            self->busy_[slot_index] = false;
        }
        self->changed_.notify_all();
    };
    OutRequest* const outer = std::exchange(out_request, &out);
    const auto restore = [&] { out_request = outer; };
    try {
        online::demand_member(link_, members_[i], fetch_);
    } catch (...) {
        restore();
        {
            const std::lock_guard held(lock_);
            if (const auto asked = asked_.find(name); asked != asked_.end() && !closed_ && !scan_wait_cancelled())
                asked->second = std::current_exception();
        }
        if (!out.deferred) {
            {
                const std::lock_guard held(lock_);
                state_[i] = State::absent;
                busy = false;
            }
            changed_.notify_all();
        }
        throw;
    }
    restore();
    std::function<void(const std::string&)> observer;
    {
        const std::lock_guard held(lock_);
        busy = false;
        state_[i] = State::local;
        ++local_;
        asked_.erase(name);
        observer = observer_;
    }
    changed_.notify_all();
    if (observer) observer(name);
}

}  // namespace edi
