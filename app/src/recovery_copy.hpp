#pragma once

#include <QDateTime>
#include <QString>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "edi/model.hpp"

namespace edi_app {

/// The recovery copy of an untitled project on the desktop (edi ADR-0052, "The recovery copy"): a normal project
/// folder `<app data>/recovery/<id>/project`, owned by the one app that holds the lock `<app data>/recovery/<id>.lock`.
/// The operating system holds the lock, so an app that is killed lets go of it.
class RecoveryEntry {
public:
    /// `<app data>/recovery`; empty in the browser or where the app has no data folder.
    static QString root();
    /// A new entry, its lock held; null when the lock cannot be taken. Nothing but the lock is on disk until a write.
    static std::shared_ptr<RecoveryEntry> create();
    /// What a start offers: every entry no other app holds and with a copy in it, each claimed (its lock held),
    /// newest first. What a stop left is removed on the way: `.gone` folders and entries with no copy.
    static std::vector<std::shared_ptr<RecoveryEntry>> claimLeft();

    RecoveryEntry(const RecoveryEntry&) = delete;
    RecoveryEntry& operator=(const RecoveryEntry&) = delete;
    /// Waits for the writer and lets go of the lock. The copy stays, to be offered at the next start.
    ~RecoveryEntry();

    QString id() const { return id_; }
    /// The copy's project folder.
    QString project() const;
    /// When the copy was last written.
    QDateTime written() const;
    /// Writes `copy` on the entry's own thread, one write at a time; a copy given while one is written waits, and a
    /// newer one replaces it.
    void write(edi::Project copy);
    /// Waits until nothing is written.
    void join();
    /// Nothing is being written or waits to be.
    bool idle();
    /// Deletes the entry: from now on no write puts a copy in place, and a copy being put in place goes again before
    /// the lock does. Waits only for the small file `<id>.closed` beside the lock, which tells every later start the
    /// entry is deleted whatever a stop leaves of it. The folder, the mark, then the lock go on the entry's own thread.
    /// A folder that cannot go is tried again when the entry is let go.
    void close();
    bool closed() const;
    /// Closed, and its folder gone: letting go of it waits for nothing.
    bool removed() const;

    /// Tests only: run on the writer before a copy is put in place and before it decides to (`before_put_for_test`),
    /// once it has decided (`after_check_for_test`), once it is in place (`after_put_for_test`), and as the
    /// deletion starts (`before_remove_for_test`).
    std::function<void()> before_put_for_test, after_check_for_test, after_put_for_test, before_remove_for_test;

private:
    struct Lock;
    RecoveryEntry(QString id, std::unique_ptr<Lock> lock);
    void run();
    void removeFolder();

    QString id_;
    std::unique_ptr<Lock> lock_;
    std::atomic<bool> closed_{false};
    std::mutex remove_;  // removing the folder, on the entry's thread or as it is let go
    std::atomic<bool> removed_{false};
    std::mutex queue_;
    std::condition_variable wake_, idle_;
    std::optional<edi::Project> waiting_;
    bool writing_ = false, stop_ = false, removal_ = false;
    int writes_ = 0;
    std::thread writer_;
};

}  // namespace edi_app
