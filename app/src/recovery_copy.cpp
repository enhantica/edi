#include "recovery_copy.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <filesystem>

#include "edi/io.hpp"
#include "engine_setup.hpp"
#include "run_log.hpp"

#if defined(_WIN32)
#include <windows.h>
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
struct RecoveryEntry::Lock {
    fs::path path;
#if defined(_WIN32)
    HANDLE handle = INVALID_HANDLE_VALUE;
#else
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
    void release(bool remove) {
        std::error_code ignored;
#if defined(_WIN32)
        if (handle == INVALID_HANDLE_VALUE) return;
        if (remove) fs::remove(path, ignored);
        CloseHandle(std::exchange(handle, INVALID_HANDLE_VALUE));
#else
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

std::vector<std::shared_ptr<RecoveryEntry>> RecoveryEntry::claimLeft() {
    std::vector<std::shared_ptr<RecoveryEntry>> left;
    const QString folder = root();
    if (folder.isEmpty()) return left;
    const fs::path base = path_of(folder);
    std::error_code ec;
    if (!fs::is_directory(base, ec)) return left;
    std::vector<fs::path> locks;
    for (const auto& item : fs::directory_iterator(base, ec)) {
        const fs::path path = item.path();
        if (path.extension() == ".gone") fs::remove_all(path, ec);  // a deletion a stop left part way
        else if (path.extension() == ".lock") locks.push_back(path);
    }
    for (const fs::path& path : locks) {
        auto lock = Lock::take(path);
        if (!lock) continue;  // another app has it
        const QString id = QString::fromStdString(path.stem().string());
        const fs::path entry = base / path.stem(), project = entry / "project";
        const fs::path mark = base / (path.stem().string() + ".closed");
        if (fs::exists(mark, ec)) {
            // Deleted by the app that wrote it, which stopped before the folder went: whatever it holds goes now.
            fs::remove_all(entry, ec);
            if (!fs::exists(entry, ec) && fs::remove(mark, ec)) lock->release(true);
            continue;
        }
        // A write stopped while it swapped folders leaves the earlier copy beside: it comes back first. One that cannot
        // come back now is kept as it is, for a later start, and never deleted: it may be the only copy.
        try {
            edi::recover_project_writes(project.string());
        } catch (const std::exception& error) {
            qCWarning(lcApp, "recovery copy in %s kept, not offered: %s", entry.string().c_str(), error.what());
            continue;
        }
        if (!fs::exists(project, ec)) {
            // Deleted only when all it holds is what writes left before they put a copy in place.
            bool parts = !ec;
            for (fs::directory_iterator item(entry, ec), end; parts && !ec && item != end; item.increment(ec))
                parts = item->path().filename().string().rfind(".part-", 0) == 0;
            if (fs::exists(entry) && (!parts || ec)) {
                qCWarning(lcApp, "recovery entry %s kept: it holds no copy, but more than unfinished writes",
                          entry.string().c_str());
                continue;
            }
            fs::remove_all(entry, ec);
            if (!fs::exists(entry, ec)) lock->release(true);
            continue;
        }
        for (const auto& item : fs::directory_iterator(entry, ec))
            if (item.path().filename().string().rfind(".part-", 0) == 0) fs::remove_all(item.path(), ec);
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
            edi::save_project(*copy, staged.string());
            written = true;
        } catch (const std::exception& error) {
            qCWarning(lcApp, "recovery copy not written: %s", error.what());
        }
        if (written && before_put_for_test) before_put_for_test();
        // A write the entry's deletion came before puts nothing in place. One it came during is put in place and goes
        // again at once, on this thread, before the lock does: no other app can see it meanwhile.
        if (written && !closed_) {
            if (after_check_for_test) after_check_for_test();
            try {
                if (!fs::exists(project)) {
                    fs::rename(staged, project);
                } else {
                    const auto held = edi::lock_project(project.string());
                    edi::publish_folder(staged.string(), project.string());
                }
            } catch (const std::exception& error) {
                qCWarning(lcApp, "recovery copy not put in place: %s", error.what());
            }
        }
        if (written && after_put_for_test) after_put_for_test();
        fs::remove_all(staged, ec);
        if (closed_) removeFolder();
        {
            const std::lock_guard lock(queue_);
            writing_ = false;
        }
        idle_.notify_all();
    }
}

void RecoveryEntry::close() {
    if (closed_.exchange(true)) return;
    // The mark goes before anything else can: a start that finds it deletes the entry rather than offer it.
    const QString base = root();
    if (QFile mark(QDir(base).filePath(id_ + QStringLiteral(".closed"))); !mark.open(QIODevice::WriteOnly))
        qCWarning(lcApp, "recovery copy %s not marked deleted: %s", qUtf8Printable(id_),
                  qUtf8Printable(mark.errorString()));
    {
        const std::lock_guard lock(queue_);
        waiting_.reset();
        if (stop_) return;  // let go already: the destructor removes it
        removal_ = true;
        if (!writer_.joinable()) writer_ = std::thread([this] { run(); });
    }
    wake_.notify_all();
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
