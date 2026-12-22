#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "edi/model.hpp"
#include "scan_session.hpp"

namespace edi_app {

/// A recovery copy the app offers to open at start.
struct RecoveryOffer {
    Q_GADGET
    QML_VALUE_TYPE(recoveryOffer)
    Q_PROPERTY(QString id MEMBER id CONSTANT)
    Q_PROPERTY(QDateTime written MEMBER written CONSTANT)
    Q_PROPERTY(QString folder MEMBER folder CONSTANT)

public:
    QString id;
    QDateTime written;
    QString folder;  // where the project was, in the system's own separators
    bool operator==(const RecoveryOffer&) const = default;
};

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
    /// newer one replaces it. `record`: the scan's run record that goes with it, none to carry the project's own.
    void write(edi::Project copy, std::optional<ScanSession::Run> record = std::nullopt);
    /// Waits until nothing is written.
    void join();
    /// Nothing is being written or waits to be.
    bool idle();
    /// Deletes the entry: from now on no write puts a copy in place. Waits at most for a copy being put in place (two
    /// renames) and for the small file `<id>.closed` beside the lock, which tells every later start the entry is
    /// deleted whatever a stop leaves of it. The folder, the mark, then the lock go on the entry's own thread; a folder
    /// that cannot go is tried again when the entry is let go. False when the mark could not be written: a later
    /// start may still offer the copy until its folder is gone. A later call tries the mark again.
    bool close();
    bool closed() const;
    /// Closed, and its folder gone: letting go of it waits for nothing.
    bool removed() const;

    /// Tests only: run on the writer before it decides to put a copy in place (`before_put_for_test`), between the two
    /// renames that put it there (`during_put_for_test`), once it is in place (`after_put_for_test`), and as the
    /// deletion starts (`before_remove_for_test`).
    std::function<void()> before_put_for_test, during_put_for_test, after_put_for_test, before_remove_for_test;

private:
    struct Lock;
    RecoveryEntry(QString id, std::unique_ptr<Lock> lock);
    void run();
    void removeFolder();

    QString id_;
    std::unique_ptr<Lock> lock_;
    std::mutex put_;  // putting a copy in place, and closing
    std::atomic<bool> closed_{false}, marked_{false};
    std::mutex remove_;  // removing the folder, on the entry's thread or as it is let go
    std::atomic<bool> removed_{false};
    std::mutex queue_;
    std::condition_variable wake_, idle_;
    std::optional<edi::Project> waiting_;
    std::optional<ScanSession::Run> waiting_run_;
    bool writing_ = false, stop_ = false, removal_ = false;
    int writes_ = 0;
    std::thread writer_;
};

}  // namespace edi_app
