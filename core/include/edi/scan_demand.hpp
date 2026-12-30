// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_SCAN_DEMAND_HPP
#define EDI_SCAN_DEMAND_HPP

#include <condition_variable>
#include <cstddef>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include "edi/online_link.hpp"

namespace edi {

/// A linked scan whose files are fetched when a view or the fit needs one, never all at once (the owner, 2026-12-09):
/// one file at a time read ahead, and one more at a time that a view or the fit asked for, so a slow file in one slot
/// holds up nothing in the other. It knows the checked file list from the start; `folder` holds the files made local
/// so far.
class ScanDemand : public std::enable_shared_from_this<ScanDemand> {
   public:
    /// Which of the two fetch slots a read takes.
    enum class Slot : unsigned char { ahead, asked };
    /// `members` must already be the link's checked list (online::check_member_list); `folder` is its demand view.
    ScanDemand(online::DataLink link, std::vector<online::ListedFile> members, online::MemberFetch fetch,
               std::string folder);
    ScanDemand(const ScanDemand&) = delete;
    ScanDemand& operator=(const ScanDemand&) = delete;
    ScanDemand(ScanDemand&&) = delete;
    ScanDemand& operator=(ScanDemand&&) = delete;
    ~ScanDemand() = default;

    const std::string& folder() const { return folder_; }
    /// Every file of the scan, in the list's order.
    std::vector<std::string> names() const;
    std::size_t size() const { return members_.size(); }
    std::size_t local_count() const;
    bool local(const std::string& name) const;
    /// Make `name` local, on this thread, or wait while another thread fetches it or while `slot` is busy. Throws
    /// std::invalid_argument for a name not in the list or a file that does not match its digest, online::Unreachable
    /// when it cannot be reached.
    void ensure(const std::string& name, Slot slot = Slot::asked);
    /// Told, on the thread that fetched it, each time a file has become local, with its name.
    void set_observer(std::function<void(const std::string& name)> observer);
    /// Told when a reader that may not wait (the GUI thread) asked for a file that is not local, so it can be fetched
    /// in the background first.
    void set_wanted(std::function<void(const std::string& name)> wanted);
    void want(const std::string& name);
    /// Throws, once, why the last fetch of a file asked for with want() failed; the next want() tries it again.
    void rethrow_refusal(const std::string& name);
    /// Whether this demand reads exactly `members` (names, digests and sizes) for `link`: a preparation that checked
    /// the same list carries this demand on instead of starting a second one beside it.
    bool reads(const online::DataLink& link, const std::vector<online::ListedFile>& members) const;
    /// No more files: every wait ends and every later ensure throws ScanClosed. The project that prepared the scan
    /// closes it when it closes, so nothing waits on a window that is going away.
    void close();
    /// Closes, then returns once no request of its slots is still out: a demand replacing this one starts only then,
    /// so the two slots stay the limit across a new preparation.
    void close_and_settle();
    bool closed() const;

   private:
    enum class State : unsigned char { absent, fetching, local };
    std::size_t index(const std::string& name) const;

    online::DataLink link_;
    std::vector<online::ListedFile> members_;
    online::MemberFetch fetch_;
    std::string folder_;
    mutable std::mutex lock_;
    std::condition_variable changed_;
    std::vector<State> state_;
    std::size_t local_ = 0;
    std::function<void(const std::string&)> observer_;
    std::function<void(const std::string&)> wanted_;
    std::map<std::string, std::exception_ptr> asked_;  // by want(), each with its fetch's refusal once there is one
    bool closed_ = false;
    bool busy_[2] = {false, false};  // per Slot
};

/// An ensure that ended without the file: its scan was closed, or the wait was cancelled (ScanWaitCancel).
struct ScanClosed : std::runtime_error {
    explicit ScanClosed(const std::string& name) : std::runtime_error(name + ": the download was stopped") {}
};

/// While it lives, waits for scan files on this thread end once `cancelled` answers true (a fit's Stop).
class ScanWaitCancel {
   public:
    explicit ScanWaitCancel(std::function<bool()> cancelled);
    ScanWaitCancel(const ScanWaitCancel&) = delete;
    ScanWaitCancel& operator=(const ScanWaitCancel&) = delete;
    ScanWaitCancel(ScanWaitCancel&&) = delete;
    ScanWaitCancel& operator=(ScanWaitCancel&&) = delete;
    ~ScanWaitCancel();

   private:
    std::function<bool()> before_;
};
/// The program ends: every wait for a scan file, on any thread, is cancelled now and from now on, since the GUI thread
/// gives no more answers.
void end_scan_waits();
/// Between two blocks of a scan file on its way into the cache: throws ScanClosed once the program ends. Nothing on a
/// thread that fetches no scan file, so a save still finishes.
void scan_copy_point();
/// Whether the program ends (end_scan_waits).
bool scan_waits_ended();
/// For tests: called at each scan_copy_point of a copy, to hold it there. Set before any copy starts.
void set_scan_copy_hook(std::function<void()> hook);
/// Whether this thread's wait for a scan file was cancelled.
bool scan_wait_cancelled();
/// For a fetcher that stops waiting for a request it already sent (a Stop, a close, its own time limit): what to call
/// once that request's reply comes, so the slot it holds is freed only then. Empty when no slot waits for it; taken
/// at most once per request.
std::function<void()> defer_scan_request();

/// A scan file a reader that may not wait asked for before it was local: it is being fetched.
struct ScanFileNotLocal : std::invalid_argument {
    explicit ScanFileNotLocal(const std::string& name) : std::invalid_argument(name + " is still downloading") {}
};

/// The scans read on demand, by their folder: prepare_scan registers each, for as long as it keeps the returned
/// handle; a reader of a file in that folder makes it local first (read_scan_dataset).
[[nodiscard]] std::shared_ptr<const void> register_scan_demand(const std::shared_ptr<ScanDemand>& demand);
std::shared_ptr<ScanDemand> scan_demand_for(const std::string& folder);
/// Make `file` of `directory` local if it is a file of a scan read on demand: waiting for it on a thread that may
/// wait, else asking for it and throwing ScanFileNotLocal. Nothing for any other folder.
void ensure_scan_file(const std::string& directory, const std::string& file);
/// Whether reads on this thread may wait for a download; the app turns it off on its GUI thread.
void set_scan_reads_wait(bool wait);

/// Whether prepare_scan prepares a linked scan on demand: the desktop app turns it on, every other interface prepares
/// the whole folder first.
void set_linked_scans_on_demand(bool on);
bool linked_scans_on_demand();

}  // namespace edi

#endif  // EDI_SCAN_DEMAND_HPP
