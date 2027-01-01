// SPDX-License-Identifier: BSD-3-Clause
#include "recovery_copy.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <filesystem>

#include "edi/io.hpp"
#include "engine_setup.hpp"
#include "run_log.hpp"

#if defined(_WIN32)
#include "../../core/src/windows_sdk.hpp"
#elif !defined(Q_OS_WASM)
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace edi_app {

namespace {
fs::path path_of(const QString& path) { return QFileInfo(path).filesystemAbsoluteFilePath(); }
}  // namespace

// Taken at once or not at all; the operating system lets go of it when the app ends however it ends.
// A browser has no such lock, so none is ever taken there.
struct RecoveryEntry::Lock {
    fs::path path;
#if defined(_WIN32)
    HANDLE handle = INVALID_HANDLE_VALUE;
#elif !defined(Q_OS_WASM)
    int fd = -1;
#endif

    static std::unique_ptr<Lock> take(const fs::path& path) {
        auto lock = std::make_unique<Lock>();
        lock->path = path;
#if defined(_WIN32)
        lock->handle = CreateFileW(path.wstring().c_str(), GENERIC_READ | GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
        if (lock->handle == INVALID_HANDLE_VALUE) return nullptr;
        OVERLAPPED at{};
        if (!LockFileEx(lock->handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &at)) return nullptr;
#elif defined(Q_OS_WASM)
        return nullptr;
#else
        lock->fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (lock->fd < 0) return nullptr;
        if (::flock(lock->fd, LOCK_EX | LOCK_NB) != 0) return nullptr;
#endif
        return lock;
    }

    // Removing the file first, while it is held, so no other app takes a lock on a file about to go.
    void release([[maybe_unused]] bool remove) {
        std::error_code ignored;
#if defined(_WIN32)
        if (handle == INVALID_HANDLE_VALUE) return;
        if (remove) fs::remove(path, ignored);
        CloseHandle(std::exchange(handle, INVALID_HANDLE_VALUE));
#elif !defined(Q_OS_WASM)
        if (fd < 0) return;
        if (remove) fs::remove(path, ignored);
        ::close(std::exchange(fd, -1));
#endif
    }

    ~Lock() { release(false); }
};

QString RecoveryEntry::root() {
#if defined(Q_OS_WASM)
    return {};
#else
    QString data = qEnvironmentVariable("EDI_APP_DATA_DIR");
    if (data.isEmpty()) data = fresh_settings_dir();
    if (data.isEmpty()) data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return data.isEmpty() ? QString() : QDir(data).filePath(QStringLiteral("recovery"));
#endif
}

RecoveryEntry::RecoveryEntry(QString id, std::unique_ptr<Lock> lock) : id_(std::move(id)), lock_(std::move(lock)) {}

std::shared_ptr<RecoveryEntry> RecoveryEntry::create() {
    const QString folder = root();
    if (folder.isEmpty() || !QDir().mkpath(folder)) return nullptr;
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto lock = Lock::take(path_of(QDir(folder).filePath(id + QStringLiteral(".lock"))));
    if (!lock) return nullptr;
    return std::shared_ptr<RecoveryEntry>(new RecoveryEntry(id, std::move(lock)));
}

namespace {

// What a start finds in the recovery folder: the locks of its entries, and the deletions a stop left part way.
void list_left(const fs::path& base, std::vector<fs::path>& locks, std::vector<fs::path>& gone) {
    std::error_code ec;
    for (const auto& item : fs::directory_iterator(base, ec)) {
        const fs::path& path = item.path();
        if (path.extension() == ".gone") gone.push_back(path);  // a deletion a stop left part way
        else if (path.extension() == ".lock") locks.push_back(path);
    }
}

// Deleted by the app that wrote it, which stopped before the folder went: whatever it holds goes now. True once the
// mark is gone too, so the lock file can go.
bool remove_closed(const fs::path& base, const fs::path& path, const fs::path& entry, const fs::path& mark,
                   std::vector<fs::path>& gone) {
    std::error_code ec;
    const fs::path away = base / (path.stem().string() + ".gone");
    if (fs::exists(entry, ec)) {
        fs::rename(entry, away, ec);
        if (ec) return false;  // the mark stays, so it is never offered; tried again at the next start
        gone.push_back(away);
    }
    return fs::remove(mark, ec);
}

// A write stopped between its two renames leaves the earlier copy beside the folder: it comes back. False when it
// cannot.
bool put_earlier_back(const fs::path& entry, const fs::path& project) {
    std::error_code ec;
    if (const fs::path earlier = entry / ".earlier"; !fs::exists(project, ec) && fs::exists(earlier, ec)) {
        fs::rename(earlier, project, ec);
        if (ec) {
            qCWarning(lcApp, "recovery copy in %s kept, not offered: %s", entry.string().c_str(),
                      ec.message().c_str());
            return false;
        }
    }
    return true;
}

// Deleted only when all it holds is what writes left before they put a copy in place. `ec` is that of the search for
// its copy. True once nothing is left at its place, so the lock file can go.
bool remove_without_copy(const fs::path& base, const fs::path& path, const fs::path& entry, std::error_code& ec,
                         std::vector<fs::path>& gone) {
    bool parts = !ec;
    for (fs::directory_iterator item(entry, ec), end; parts && !ec && item != end; item.increment(ec))
        parts = item->path().filename().string().rfind(".part-", 0) == 0;
    if (fs::exists(entry) && (!parts || ec)) {
        qCWarning(lcApp, "recovery entry %s kept: it holds no copy, but more than unfinished writes",
                  entry.string().c_str());
        return false;
    }
    const fs::path away = base / (path.stem().string() + ".gone");
    if (fs::exists(entry, ec)) fs::rename(entry, away, ec);
    if (ec) return false;
    if (fs::exists(away)) gone.push_back(away);
    return true;
}

// What unfinished writes left goes on the same thread as deleted folders: the start waits for one rename each.
void set_parts_aside(const fs::path& base, const fs::path& path, const fs::path& entry, std::vector<fs::path>& gone) {
    std::error_code ec;
    int n = 0;
    std::vector<fs::path> parts;
    for (fs::directory_iterator item(entry, ec), end; !ec && item != end; item.increment(ec))
        if (item->path().filename().string().rfind(".part-", 0) == 0) parts.push_back(item->path());
    for (const fs::path& part : parts) {
        const fs::path away = base / (path.stem().string() + ".part" + std::to_string(++n) + ".gone");
        std::error_code moved;
        fs::rename(part, away, moved);
        if (!moved) gone.push_back(away);
    }
}

}  // namespace

std::vector<std::shared_ptr<RecoveryEntry>> RecoveryEntry::claimLeft() {
    std::vector<std::shared_ptr<RecoveryEntry>> left;
    const QString folder = root();
    if (folder.isEmpty()) return left;
    const fs::path base = path_of(folder);
    std::error_code ec;
    if (!fs::is_directory(base, ec)) return left;
    std::vector<fs::path> locks, gone;
    list_left(base, locks, gone);
    // Deleted folders may be large: they go on a thread of their own, and the start waits for none of them.
    const auto removeGone = qScopeGuard([&gone] {
        if (!gone.empty()) std::thread([gone] {
            std::error_code ignored;
            for (const fs::path& path : gone) fs::remove_all(path, ignored);
        }).detach();
    });
    for (const fs::path& path : locks) {
        auto lock = Lock::take(path);
        if (!lock) continue;  // another app has it
        const QString id = QString::fromStdString(path.stem().string());
        const fs::path entry = base / path.stem(), project = entry / "project";
        const fs::path mark = base / (path.stem().string() + ".closed");
        if (fs::exists(mark, ec)) {
            if (remove_closed(base, path, entry, mark, gone)) lock->release(true);
            continue;
        }
        if (!put_earlier_back(entry, project)) continue;
        if (!fs::exists(project, ec)) {
            if (remove_without_copy(base, path, entry, ec, gone)) lock->release(true);
            continue;
        }
        set_parts_aside(base, path, entry, gone);
        left.push_back(std::shared_ptr<RecoveryEntry>(new RecoveryEntry(id, std::move(lock))));
    }
    std::stable_sort(left.begin(), left.end(), [](const auto& a, const auto& b) { return a->written() > b->written(); });
    return left;
}

RecoveryEntry::~RecoveryEntry() {
    {
        const std::lock_guard guard(queue_);
        stop_ = true;
    }
    wake_.notify_all();
    if (writer_.joinable()) writer_.join();
    if (closed_ && !removed_) removeFolder();
}

QString RecoveryEntry::project() const {
    return QDir(QDir(root()).filePath(id_)).filePath(QStringLiteral("project"));
}

QDateTime RecoveryEntry::written() const {
    return QFileInfo(QDir(project()).filePath(QStringLiteral("project.edi"))).lastModified();
}

bool RecoveryEntry::closed() const { return closed_; }

bool RecoveryEntry::removed() const { return removed_; }

void RecoveryEntry::write(edi::Project copy) {
    if (closed()) return;
    {
        const std::lock_guard guard(queue_);
        if (stop_) return;
        waiting_ = std::move(copy);
        if (!writer_.joinable()) writer_ = std::thread([this] { run(); });
    }
    wake_.notify_all();
}

void RecoveryEntry::join() {
    std::unique_lock lock(queue_);
    idle_.wait(lock, [this] { return !writing_ && !waiting_ && !removal_; });
}

bool RecoveryEntry::idle() {
    const std::lock_guard lock(queue_);
    return !writing_ && !waiting_ && !removal_;
}

void RecoveryEntry::run() {
    for (;;) {
        std::optional<edi::Project> copy;
        int number = 0;
        {
            std::unique_lock lock(queue_);
            wake_.wait(lock, [this] { return stop_ || waiting_.has_value() || removal_; });
            if (removal_) {
                writing_ = true;
                lock.unlock();
                removeFolder();
                lock.lock();
                removal_ = writing_ = false;
                idle_.notify_all();
                continue;
            }
            if (!waiting_) return;
            copy = std::move(waiting_);
            waiting_.reset();
            writing_ = true;
            number = ++writes_;
        }
        const fs::path entry = path_of(QDir(root()).filePath(id_));
        const fs::path staged = entry / (".part-" + std::to_string(number)), project = entry / "project";
        std::error_code ec;
        bool written = false;
        try {
            fs::create_directories(entry);
            fs::remove_all(staged, ec);
            edi::save_project_copy(*copy, staged.string());
            written = true;
        } catch (const std::exception& error) {
            qCWarning(lcApp, "recovery copy not written: %s", error.what());
        }
        if (written && before_put_for_test) before_put_for_test();
        // The staged copy is whole and on disk: putting it in place is two renames, decided with the deletion under
        // one lock, so nothing is put in place once close has returned. A stop between them leaves the earlier copy
        // beside the folder, and the next start puts it back.
        // An earlier copy beside the folder goes only once a copy is in place: one that a refused write left in place
        // of the copy comes back first, and stays if it cannot.
        const fs::path earlier = entry / ".earlier";
        bool put = false;
        // A copy is in place beside it: the earlier one is only a leftover.
        if (written && fs::exists(earlier, ec) && fs::exists(project, ec)) fs::remove_all(earlier, ec);
        if (written) {
            const std::lock_guard guard(put_);
            // The earlier copy comes back under the same decision as the new one: not once the entry is deleted.
            if (!closed_ && fs::exists(earlier, ec) && !fs::exists(project, ec)) fs::rename(earlier, project, ec);
            if (!closed_ && fs::exists(earlier, ec)) {
                qCWarning(lcApp, "recovery copy not put in place: its earlier copy is still beside it");
            } else if (!closed_) {
                ec.clear();
                const bool replacing = fs::exists(project, ec);
                if (replacing) fs::rename(project, earlier, ec);
                if (!ec && during_put_for_test) during_put_for_test();
                if (!ec) fs::rename(staged, project, ec);
                put = !ec;
                std::error_code back;
                if (!put && replacing && !fs::exists(project, back)) fs::rename(earlier, project, back);
                if (!put) qCWarning(lcApp, "recovery copy not put in place: %s", ec.message().c_str());
            }
        }
        if (put && after_put_for_test) after_put_for_test();
        if (put) fs::remove_all(earlier, ec);
        fs::remove_all(staged, ec);
        if (closed_) removeFolder();
        {
            const std::lock_guard lock(queue_);
            writing_ = false;
        }
        idle_.notify_all();
    }
}

bool RecoveryEntry::close() {
    {
        const std::lock_guard guard(put_);  // a copy being put in place is in place before this returns
        // The mark goes before the writer can see the entry closed and delete it: a start that finds the mark deletes
        // the entry rather than offer it.
        if (!marked_) {
            QFile mark(QDir(root()).filePath(id_ + QStringLiteral(".closed")));
            if (mark.open(QIODevice::WriteOnly) && mark.flush()) marked_ = true;
            else
                qCWarning(lcApp, "recovery copy %s not marked deleted: %s", qUtf8Printable(id_),
                          qUtf8Printable(mark.errorString()));
        }
        closed_ = true;
    }
    {
        const std::lock_guard lock(queue_);
        waiting_.reset();
        if (!stop_ && !removed_) {
            removal_ = true;
            if (!writer_.joinable()) writer_ = std::thread([this] { run(); });
        }
    }
    wake_.notify_all();
    return marked_;
}

void RecoveryEntry::removeFolder() {
    const std::lock_guard guard(remove_);
    if (removed_) return;
    if (before_remove_for_test) before_remove_for_test();
    const QString base = root();
    const fs::path entry = path_of(QDir(base).filePath(id_));
    const fs::path gone = path_of(QDir(base).filePath(id_ + QStringLiteral(".gone")));
    std::error_code ec;
    if (fs::exists(entry, ec)) {
        fs::rename(entry, gone, ec);
        if (ec) {
            qCWarning(lcApp, "recovery copy %s could not be deleted: %s", entry.string().c_str(), ec.message().c_str());
            return;
        }
    }
    fs::remove_all(gone, ec);
    if (ec || fs::exists(gone)) return;  // tried again after the write, and when the entry is let go
    fs::remove(path_of(QDir(base).filePath(id_ + QStringLiteral(".closed"))), ec);
    removed_ = true;
    if (lock_) lock_->release(true);
}

}  // namespace edi_app
