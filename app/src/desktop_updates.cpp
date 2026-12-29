// SPDX-License-Identifier: BSD-3-Clause
#include "desktop_updates.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDate>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSettings>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#ifndef __EMSCRIPTEN__
#include <QProcess>
#endif
#if !defined(__EMSCRIPTEN__) && !defined(Q_OS_WIN)
#define EDI_TOOL_LOCK 1
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif
#if !defined(__EMSCRIPTEN__) && !defined(Q_OS_WIN)
#include <csignal>
#elif defined(Q_OS_WIN)
#include "../../core/src/windows_sdk.hpp"
#endif
#ifdef Q_OS_MACOS
#include <sys/proc.h>
#include <sys/sysctl.h>
#endif
#include <algorithm>
#include <limits>
#include <array>
#include <optional>
#include <memory>
#include <utility>

#include "build_version.hpp"

namespace edi_app {
std::optional<ReleaseKey> release_version_key(const QString& value) {
    static const QRegularExpression year(QStringLiteral(R"(\A([1-9][0-9])\.([1-9][0-9]*)(?:\.([1-9][0-9]*))?\z)"));
    static const QRegularExpression old(QStringLiteral(R"(\A([0-9]{4})\.(0[1-9]|1[0-2])\.(0|[1-9][0-9]*)\z)"));
    const auto number = [](const QString& text) {
        bool ok = false;
        const auto result = text.toULongLong(&ok);
        return ok ? std::optional<quint64>(result) : std::nullopt;
    };
    if (const auto match = year.match(value); match.hasMatch()) {
        const auto yy = number(match.captured(1)), n = number(match.captured(2));
        const auto preview = match.capturedLength(3) > 0 ? number(match.captured(3)) : std::optional<quint64>(0);
        if (!yy || !n || !preview) return {};
        return ReleaseKey{2000 + *yy, 1, *n, *preview};
    }
    const auto match = old.match(value);
    if (!match.hasMatch()) return {};
    const auto y = number(match.captured(1)), m = number(match.captured(2)), n = number(match.captured(3));
    if (!y || !m || !n || *y < 2000) return {};
    return ReleaseKey{*y, 0, *m, *n};
}
namespace {
// The lock every writer of the Maintenance Tool's files takes (ADR-0109). The kernel drops it when its holder exits, so
// an update stopped by a crash or a power cut never leaves it taken. The app never waits for it: busy means an update
// is changing the files right now. Windows has no swap and so no lock: there it is never held.
class ToolLock {
public:
    explicit ToolLock(const QString& target) {
#ifdef EDI_TOOL_LOCK
        const QByteArray path = QFile::encodeName(target + QStringLiteral("/.MaintenanceTool.lock"));
        fd_ = ::open(path.constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (fd_ < 0) return;
        int result = 0;
        do result = ::flock(fd_, LOCK_EX | LOCK_NB);
        while (result != 0 && errno == EINTR);
        if (result != 0) {
            ::close(fd_);
            fd_ = -1;
        }
#else
        Q_UNUSED(target);
#endif
    }
    ~ToolLock() {
#ifdef EDI_TOOL_LOCK
        if (fd_ >= 0) ::close(fd_);
#endif
    }
    ToolLock(const ToolLock&) = delete;
    ToolLock& operator=(const ToolLock&) = delete;
    bool held() const { return fd_ >= 0; }

private:
    int fd_ = -1;
};
// The folder an update swaps in for the installed one (ADR-0109), or an empty string: the bundle holding `executable`
// on macOS, the Qt runtime beside the tool on Linux. Windows has none, the Framework writes the tool itself.
QString swapped_item(const QString& executable) {
    if (executable.isEmpty() || executable.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) return {};
    QString bundle = QDir::cleanPath(executable + QStringLiteral("/../../.."));
    if (bundle.endsWith(QStringLiteral(".app"))) return bundle;
    return QFileInfo(executable).absolutePath() + QStringLiteral("/installer-runtime");
}
// Whether `folder`, the item or its kept copy, has the file that makes the item usable, as the scripts test it.
bool usable_item(const QString& folder, const QString& item, const QString& executable) {
    const QString probe = item.endsWith(QStringLiteral(".app"))
                              ? QStringLiteral("/Contents/MacOS/") + QFileInfo(executable).fileName()
                              : QStringLiteral("/dependencies.json");
    return QFileInfo(folder + probe).isFile();
}
bool present(const QString& path) {
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}
bool remove_path(const QString& path) {
    const QFileInfo info(path);
    return info.isDir() && !info.isSymLink() ? QDir(path).removeRecursively() : QFile::remove(path);
}
// Whether the tool named in a kept item's mark, "<token> <pid> <start>", still runs: the same process number with the
// same start time, read as the scripts read it (ADR-0109). Only the cleanup asks, so a wrong yes merely leaves the
// backup to the next start; when it cannot tell, it says yes.
bool marked_tool_running(const QString& mark_file) {
#ifdef EDI_TOOL_LOCK
    QFile file(mark_file);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const QStringList fields = QString::fromUtf8(file.read(4096)).simplified().split(QLatin1Char(' '));
    bool number = false;
    const qint64 pid = fields.value(1).toLongLong(&number);
    if (!number || pid <= 0) return false;
    // Without a start time the process cannot be told from a later one with the same number.
    if (fields.size() < 3) return true;
    QProcess ps;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("TZ"), QStringLiteral("UTC0"));
    environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    ps.setProcessEnvironment(environment);
    ps.start(QStringLiteral("/bin/ps"),
             {QStringLiteral("-o"), QStringLiteral("lstart="), QStringLiteral("-p"), QString::number(pid)});
    if (!ps.waitForFinished(3000)) {
        ps.kill();
        ps.waitForFinished(1000);
        return true;
    }
    if (ps.exitStatus() != QProcess::NormalExit) return true;
    if (ps.exitCode() != 0) return false;  // no such process
    return QString::fromUtf8(ps.readAllStandardOutput()).simplified() == fields.mid(2).join(QLatin1Char(' '));
#else
    Q_UNUSED(mark_file);
    return false;
#endif
}
}  // namespace
#ifndef __EMSCRIPTEN__
// A kept tool beside the one holding `executable`: a swap is running or stopped, and the installation is managed.
static bool kept_maintenance_tool(const QString& executable) {
    const QString item = swapped_item(executable);
    return !item.isEmpty() && usable_item(item + QStringLiteral(".old"), item, executable);
}
#endif
bool restore_kept_maintenance_tool(const QString& executable) {
    const QString item = swapped_item(executable);
    if (item.isEmpty()) return false;
    const QString kept = item + QStringLiteral(".old");
    const QString drop = item + QStringLiteral(".drop");
    const auto needed = [&] { return !usable_item(item, item, executable) && usable_item(kept, item, executable); };
    if (!needed()) return false;
    // Busy, an update is between its renames and finishes or undoes them itself; the launch actions try again later.
    // Held, the state is read again: the update may have ended just before.
    const ToolLock lock(QFileInfo(item).absolutePath());
    if (!lock.held() || !needed()) return false;
    // Part of an item in its place leaves it in one rename first, as in the swap. The staged item stays: the retried
    // update finishes the swap with it.
    if (present(item)) {
        QDir(drop).removeRecursively();
        if (!QDir().rename(item, drop)) return false;
    }
    if (!QDir().rename(kept, item)) {
        if (!present(item)) QDir().rename(drop, item);
        return false;
    }
    QFile::remove(item + QStringLiteral(".old-token"));
    QDir(drop).removeRecursively();
    return true;
}
bool remove_maintenance_tool_leftovers(const QString& executable) {
    // Windows keeps its staged tool as on edi main (ADR-0109 decision 9), and the app could never tell when an update
    // starts to need it, so it touches none.
    if (executable.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) return false;
    const QString item = swapped_item(executable);
    if (item.isEmpty()) return false;
    const QString target = QFileInfo(item).absolutePath();
    const QString staging = target + QStringLiteral("/maintenance-update");
    const QString mark = item + QStringLiteral(".old-token");
    QStringList leftovers{item + QStringLiteral(".old"), mark, staging};
    if (!usable_item(item, item, executable) || std::none_of(leftovers.cbegin(), leftovers.cend(), present))
        return false;
    const ToolLock lock(target);
    if (!lock.held() || !usable_item(item, item, executable)) return false;
    // An update claims the staging folder before it unpacks into it, so the folder is in use while the claiming tool
    // runs, whatever it holds yet; the backup is its undo's until the tool that kept it has exited. Anything else is
    // left over from an update that has ended.
    if (marked_tool_running(staging + QStringLiteral("/.claim"))) leftovers.removeLast();
    if (marked_tool_running(mark)) leftovers.remove(0, 2);
    bool removed = false;
    for (const QString& path : leftovers) {
        if (present(path) && remove_path(path)) removed = true;
    }
    return removed;
}
namespace {
QString maintenance_path() {
#ifdef __EMSCRIPTEN__
    return {};
#else
    const QDir binary(QCoreApplication::applicationDirPath());
#ifdef Q_OS_MACOS
    return binary.absoluteFilePath(QStringLiteral("../../../MaintenanceTool.app/Contents/MacOS/MaintenanceTool"));
#elif defined(Q_OS_WIN)
    return binary.absoluteFilePath(QStringLiteral("../MaintenanceTool.exe"));
#else
    return binary.absoluteFilePath(QStringLiteral("../MaintenanceTool"));
#endif
#endif
}
#ifndef __EMSCRIPTEN__
// The installation's one stored choice of test builds, which the Maintenance Tool reads and writes too (ADR-0071).
QString channel_path() {
    const QDir installation(QFileInfo(maintenance_path()).absoluteDir());
#ifdef Q_OS_MACOS
    return QDir::cleanPath(installation.absoluteFilePath(QStringLiteral("../../../update-channel.txt")));
#else
    return installation.absoluteFilePath(QStringLiteral("update-channel.txt"));
#endif
}
#endif
QString channel_settings(const QString& legacy) {
    return QFileInfo(legacy).absoluteDir().filePath(QStringLiteral("update-channel.ini"));
}
bool channel_is_testing(const QString& legacy) {
    QSettings choice(channel_settings(legacy), QSettings::IniFormat);
    choice.sync();
    const auto channel = choice.value(QStringLiteral("channel")).toString();
    if (channel == QLatin1String("testing")) return true;
    if (channel == QLatin1String("stable")) return false;
    QFile marker(legacy);
    return marker.open(QIODevice::ReadOnly) && marker.read(32).trimmed() == "testing";
}
QList<QUrl> stable_feed_urls() {
    QFile policy(QStringLiteral(":/edi/distribution.json"));
    if (!policy.open(QIODevice::ReadOnly)) return {};
    const auto object = QJsonDocument::fromJson(policy.readAll()).object();
    QList<QUrl> result;
    QStringList bases{object.value(QStringLiteral("primary_base")).toString()};
    for (const auto& mirror : object.value(QStringLiteral("mirror_bases")).toArray()) bases.append(mirror.toString());
    // Apps up to 2026.11.31 read stable.json and drop the whole file over a YY.N version,
    // so it stays a legacy feed for them and this app reads the -v2 files (ADR-0106).
    for (const auto& base : bases) {
        const QUrl url = QUrl(base).resolved(QUrl(QStringLiteral("releases/stable-v2.json")));
        if (url.scheme() == QLatin1String("https") && !url.host().isEmpty()) result.append(url);
    }
    return result;
}
QString markdown_plain(QString text) {
    text = text.toHtmlEscaped();
    for (const QChar character : QStringLiteral("\\`*_[]!#")) text.replace(character, QStringLiteral("\\") + character);
    return text;
}
// A title as Markdown: `code` between two backticks and the text of a <sub> or <sup> pair are tagged, which the dialog
// draws (WhatsNewDialog.qml). Everything else is text, as a lone backtick or any other tag.
QString markdown_title(const QString& title) {
    static const QRegularExpression drawn(QStringLiteral("`([^`]+)`|<(sub|sup)>([^<>`]+)</\\2>"));
    QString text;
    qsizetype from = 0;
    for (auto found = drawn.globalMatch(title); found.hasNext();) {
        const auto match = found.next();
        const bool code = match.hasCaptured(1);
        const QString tag = code ? QStringLiteral("code") : match.captured(2);
        text += markdown_plain(title.mid(from, match.capturedStart() - from)) +
                QStringLiteral("<%1>%2</%1>").arg(tag, markdown_plain(match.captured(code ? 1 : 3)));
        from = match.capturedEnd();
    }
    return text + markdown_plain(title.mid(from));
}
// Whether this app shows a change: one that names its interfaces names this app. Older changes name none.
bool shown_here(const QJsonObject& item) {
#ifdef __EMSCRIPTEN__
    const QString here = QStringLiteral("web");
#else
    const QString here = QStringLiteral("desktop");
#endif
    const auto interfaces = item.value(QStringLiteral("interfaces"));
    return !interfaces.isArray() || interfaces.toArray().contains(here);
}
// One change as a line of the list, or an empty string when its title or its pull request is not valid.
QString change_line(const QJsonObject& item, bool preview) {
    const auto title = item.value(QStringLiteral("title")).toString();
    const auto number = item.value(QStringLiteral("pull_request")).toInteger();
    if (title.trimmed().isEmpty() || title.size() > 512 || title.contains('\n') || title.contains('\r') ||
        (!preview && number <= 0))
        return {};
    return QStringLiteral("- ") + markdown_title(title) + QStringLiteral("\n");
}
// The changes of one release this app shows, under their section headings; empty when none is for this app. No value
// when there are no changes at all or one is not valid.
std::optional<QString> notes_text(const QJsonObject& notes, bool preview) {
    QString text;
    bool any = false;
    static const std::pair<QString, QString> sections[] = {
        {QStringLiteral("Added"), QStringLiteral("➕ Added")},
        {QStringLiteral("Changed"), QStringLiteral("🔄 Changed")},
        {QStringLiteral("Fixed"), QStringLiteral("🐞 Fixed")},
    };
    for (const auto& [group, heading] : sections) {
        if (!notes.value(group).isArray()) return std::nullopt;
        QString lines;
        for (const auto& entry : notes.value(group).toArray()) {
            const auto item = entry.toObject();
            const QString line = change_line(item, preview);
            if (line.isEmpty()) return std::nullopt;
            any = true;
            if (shown_here(item)) lines += line;
        }
        if (!lines.isEmpty()) text += QStringLiteral("## ") + heading + QStringLiteral("\n\n") + lines + QLatin1Char('\n');
    }
    if (!any) return std::nullopt;
    return text;
}
// Whether a release's date is a day of the calendar, written YYYY-MM-DD.
bool valid_date(const QString& date) {
    return QDate::fromString(date, Qt::ISODate).isValid() &&
           QDate::fromString(date, Qt::ISODate).toString(Qt::ISODate) == date;
}
// Whether a release's commit is a whole commit id.
bool valid_commit(const QString& id) {
    static const QRegularExpression commit(QStringLiteral("\\A[0-9a-f]{40}\\z"));
    return commit.match(id).hasMatch();
}
}  // namespace

QVariantList release_changes(const QByteArray& content, const QString& current, bool* valid, bool allow_preview) {
    if (valid) *valid = false;
    const auto upper = release_version_key(current);
    if ((!current.isEmpty() && !upper) || content.size() > qsizetype{1024} * 1024) return {};
    const auto document = QJsonDocument::fromJson(content);
    const auto object = document.object();
    const auto schema = object.value(QStringLiteral("schema")).toString();
    const bool preview = allow_preview && schema == QLatin1String("edi.preview-releases/1");
    if ((!preview && schema != QLatin1String("edi.releases/1")) ||
        !object.value(QStringLiteral("releases")).isArray()) return {};
    QVariantList result;
    QSet<QString> seen;
    for (const auto& value : object.value(QStringLiteral("releases")).toArray()) {
        const auto release = value.toObject();
        const QString version = release.value(QStringLiteral("version")).toString();
        const auto key = release_version_key(version);
        const auto date = release.value(QStringLiteral("date")).toString();
        const auto notes = release.value(QStringLiteral("notes")).toObject();
        if (!key || seen.contains(version) || !valid_date(date) ||
            !valid_commit(release.value(QStringLiteral("commit")).toString()) || notes.size() != 3)
            return {};
        seen.insert(version);
        const auto text = notes_text(notes, preview);
        if (!text) return {};
        if (!upper || *key <= *upper) {
            QVariantMap entry{{QStringLiteral("version"), version},
                              {QStringLiteral("date"), date},
                              {QStringLiteral("text"), text->trimmed()}};
            if (preview) entry.insert(QStringLiteral("preview"), true);
            result.append(entry);
        }
    }
    std::sort(result.begin(), result.end(), [](const QVariant& a, const QVariant& b) {
        return release_version_key(a.toMap().value(QStringLiteral("version")).toString()) >
               release_version_key(b.toMap().value(QStringLiteral("version")).toString());
    });
    if (valid) *valid = true;
    return result;
}

bool desktop_installation_managed() {
#ifdef __EMSCRIPTEN__
    return false;
#else
    const auto maintenance = maintenance_path();
    return release_version_key(QString::fromUtf8(app_version())).has_value() &&
           (QFileInfo(maintenance).isExecutable() || kept_maintenance_tool(maintenance));
#endif
}
bool desktop_testing_channel() {
#ifdef __EMSCRIPTEN__
    return false;
#else
    return channel_is_testing(channel_path());
#endif
}
DesktopUpdates::DesktopUpdates(QObject* parent)
    : DesktopUpdates(QString::fromUtf8(app_version()), maintenance_path(), stable_feed_urls(), true, parent) {
#ifndef __EMSCRIPTEN__
    if (managed_) setChannelFile(channel_path());
#endif
}
void DesktopUpdates::setChannelFile(const QString& path) {
#ifndef __EMSCRIPTEN__
    if (!channel_watch_.files().isEmpty()) channel_watch_.removePaths(channel_watch_.files());
    if (!channel_watch_.directories().isEmpty()) channel_watch_.removePaths(channel_watch_.directories());
#endif
    channel_path_ = path.isEmpty() ? QString{} : QFileInfo(path).absoluteFilePath();
    refreshChannel();
}
bool DesktopUpdates::refreshChannel() {
    if (channel_path_.isEmpty()) return false;
    const auto path = channel_settings(channel_path_);
    const QFileInfo file(path);
    const QFileInfo folder(file.absolutePath());
#ifndef __EMSCRIPTEN__
    if (folder.isDir() && !channel_watch_.directories().contains(folder.absoluteFilePath()))
        channel_watch_.addPath(folder.absoluteFilePath());
    for (const auto& candidate : {path, channel_path_})
        if (QFileInfo::exists(candidate) && !channel_watch_.files().contains(candidate))
            channel_watch_.addPath(candidate);
#endif

    const bool writable = folder.isWritable() && (!file.exists() || file.isWritable());
    if (test_builds_writable_ != writable) {
        test_builds_writable_ = writable;
        emit testBuildsWritableChanged();
    }
    const bool testing = channel_is_testing(channel_path_);
    if (test_builds_ == testing) return false;
    test_builds_ = testing;
    for (auto& url : feeds_) {
        const auto route = url.path();
        if (route.endsWith(QLatin1String("/releases/stable-v2.json")) ||
            route.endsWith(QLatin1String("/releases/testing-v2.json"))) {
            const auto leaf = testing ? QStringLiteral("testing-v2.json") : QStringLiteral("stable-v2.json");
            url = url.resolved(QUrl(leaf));
        }
    }

    auto* obsolete = std::exchange(pending_reply_, nullptr);
    const bool was_checking = std::exchange(checking_, false);
    if (obsolete) obsolete->abort();
    available_version_.clear();
    available_test_build_ = false;
    available_changes_.clear();
    status_ = tr("Updates have not been checked yet.");
    if (was_checking) emit checkingChanged();
    emit testBuildsChanged();
    emit availableChanged();
    emit availableVersionChanged();
    emit availableTestBuildChanged();
    emit availableChangesChanged();
    emit statusChanged();
    emit changed();
    return true;
}
void DesktopUpdates::setTestBuilds(bool on) {
    const bool changed_externally = refreshChannel();
    if (on == test_builds_ || !test_builds_writable_ || channel_path_.isEmpty()) {
        if (changed_externally) checkNow(true);
        return;
    }
    const QByteArray value = on ? QByteArrayLiteral("[General]\nchannel=testing\n") :
                                  QByteArrayLiteral("[General]\nchannel=stable\n");
    QSaveFile choice(channel_settings(channel_path_));
    if (!choice.open(QIODevice::WriteOnly) || choice.write(value) != value.size() || !choice.commit()) {
        status_ = tr("The update choice could not be saved: %1").arg(choice.errorString());
        emit statusChanged();
        emit changed();
        return;
    }
    refreshChannel();
    checkNow(true);
}
DesktopUpdates::DesktopUpdates(QString version, QString maintenance, QList<QUrl> feeds, bool automatic, QObject* parent)
    : QObject(parent), version_(std::move(version)), maintenance_(std::move(maintenance)), feeds_(std::move(feeds)) {
#ifndef __EMSCRIPTEN__
    const bool release = release_version_key(version_).has_value();
    if (release) {
        restore_kept_maintenance_tool(maintenance_);
        remove_maintenance_tool_leftovers(maintenance_);
    }
    // While an update still runs, the tool may be aside: the launch actions put it back once that update has ended.
    managed_ = release && (QFileInfo(maintenance_).isExecutable() || kept_maintenance_tool(maintenance_));
    const QString state_dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (managed_ && !state_dir.isEmpty()) {
        // Keep the key stable while the updater is moving its app bundle aside.
        QString key = QDir::cleanPath(QFileInfo(maintenance_).absoluteFilePath());
#ifdef Q_OS_WIN
        key = key.toCaseFolded();
#endif
        const auto digest = QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex();
        tool_run_path_ = state_dir + QStringLiteral("/maintenance-runs/") + QString::fromLatin1(digest);
        refreshTool();
    }
#endif
    status_ = managed_ ? tr("Updates have not been checked yet.") : tr("Updates are available for installed desktop releases.");
#ifndef __EMSCRIPTEN__
    const auto choiceChanged = [this] {
        const bool manual = checking_ && manual_;
        if (refreshChannel()) checkNow(manual);
    };
    connect(&channel_watch_, &QFileSystemWatcher::fileChanged, this, choiceChanged);
    connect(&channel_watch_, &QFileSystemWatcher::directoryChanged, this, choiceChanged);
#endif
    if (managed_ && automatic && !QCoreApplication::arguments().contains(QStringLiteral("--testmode")) &&
        !QCoreApplication::arguments().contains(QStringLiteral("--test-observer"))) {
        QTimer::singleShot(2000, this, [this] { checkNow(); });
        auto* timer = new QTimer(this);
        timer->setInterval(60 * 60 * 1000);
        connect(timer, &QTimer::timeout, this, [this] { checkNow(); });
        timer->start();
    }
}
bool DesktopUpdates::newerVersion(const QString& candidate, const QString& previous) const {
    const auto a = release_version_key(candidate), b = release_version_key(previous);
    return a && b && *a > *b;
}
namespace {
// One release's entry as the What's new dialog shows it, the same type the app's own history gives.
ChangeDay change_day(const QVariant& release) {
    const auto item = release.toMap();
    return ChangeDay{item.value(QStringLiteral("date")).toString(), item.value(QStringLiteral("text")).toString(),
                     item.value(QStringLiteral("version")).toString()};
}
}  // namespace

QList<ChangeDay> DesktopUpdates::releaseChanges() const {
    QFile history(QStringLiteral(":/edi/releases.json"));
    QList<ChangeDay> days;
    if (history.open(QIODevice::ReadOnly)) {
        for (const auto& release : release_changes(history.readAll(), version_, nullptr, true)) days.append(change_day(release));
    }
    return days;
}
void DesktopUpdates::checkNow(bool manual) {
    if (!managed_) return;
    refreshChannel();
    if (checking_) return;
    checking_ = true;
    manual_ = manual;
    next_feed_ = 0;
    status_ = tr("Checking for updates…");
    emit checkingChanged();
    emit statusChanged();
    emit changed();
    fetchNext();
}
void DesktopUpdates::fetchNext() {
    if (next_feed_ >= feeds_.size()) {
        checking_ = false;
        status_ = tr("Unable to check for updates.");
        emit checkingChanged();
        emit statusChanged();
        emit changed();
        return;
    }
    QNetworkRequest request(feeds_.at(next_feed_++));
    request.setTransferTimeout(15000);
    request.setMaximumRedirectsAllowed(4);
    auto* reply = network_.get(request);
    pending_reply_ = reply;
    reply->setReadBufferSize(qint64{64} * 1024);
    auto bytes = std::make_shared<QByteArray>();
    const auto read = [reply, bytes] {
        bytes->append(reply->read(1024 * 1024 + 1 - bytes->size()));
        if (bytes->size() > qsizetype{1024} * 1024) reply->abort();
    };
    connect(reply, &QIODevice::readyRead, this, read);
    connect(reply, &QNetworkReply::finished, this, [this, reply, bytes, read] {
        reply->deleteLater();
        if (reply != pending_reply_) return;
        pending_reply_ = nullptr;
        const bool manual = manual_;
        if (refreshChannel()) {
            checkNow(manual);
            return;
        }
        read();
        bool valid = false;
        const bool preview = reply->request().url().path().endsWith(QStringLiteral("/releases/testing-v2.json"));
        const auto history = release_changes(*bytes, QString{}, &valid, preview);
        const bool success = reply->error() == QNetworkReply::NoError && valid;
        if (!success) { fetchNext(); return; }
        available_version_.clear();
        available_test_build_ = false;
        available_changes_.clear();
        const auto latest = history.isEmpty() ? QString{} :
            history.first().toMap().value(QStringLiteral("version")).toString();
        if (!latest.isEmpty()) {
            if (newerVersion(latest, version_)) {
                available_version_ = latest;
                available_test_build_ = history.first().toMap().value(QStringLiteral("preview")).toBool();
                for (const auto& change : history) {
                    if (newerVersion(change.toMap().value(QStringLiteral("version")).toString(), version_))
                        available_changes_.append(change_day(change));
                }
            }
        }
        checking_ = false;
        status_ = history.isEmpty() ? tr("No published releases are available.") :
                  available() ? (available_test_build_ ? tr("Test build %1 is available.") :
                                                         tr("EasyDiffraction %1 is available.")).arg(available_version_) :
                                latest == version_ ? tr("You are using the latest release, %1.").arg(version_) :
                                       tr("You are using release %1.").arg(version_);
        emit checkingChanged();
        emit availableChanged();
        emit availableVersionChanged();
        emit availableTestBuildChanged();
        emit availableChangesChanged();
        emit statusChanged();
        emit changed();
        emit checkFinished(manual);
    });
}
namespace {
#ifndef __EMSCRIPTEN__
// No value means the process exited. An empty value means its birth is unavailable; a live receipt stays active.
std::optional<QByteArray> process_birth(qint64 pid) {
    if (pid <= 0 || pid > std::numeric_limits<qint32>::max()) return std::nullopt;
#ifdef Q_OS_WIN
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!process) {
        if (GetLastError() == ERROR_INVALID_PARAMETER) return std::nullopt;
        return QByteArray();
    }
    const DWORD state = WaitForSingleObject(process, 0);
    FILETIME birth{}, ended{}, kernel{}, user{};
    const bool dated = state == WAIT_TIMEOUT && GetProcessTimes(process, &birth, &ended, &kernel, &user);
    CloseHandle(process);
    if (state == WAIT_OBJECT_0) return std::nullopt;
    if (!dated) return QByteArray();
    return QByteArray::number((quint64(birth.dwHighDateTime) << 32) | birth.dwLowDateTime);
#else
    if (::kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH) return std::nullopt;
#ifdef Q_OS_MACOS
    int request[] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(pid)};
    struct kinfo_proc process{};
    size_t size = sizeof(process);
    if (::sysctl(request, 4, &process, &size, nullptr, 0) != 0) return QByteArray();
    if (!size || process.kp_proc.p_stat == SZOMB) return std::nullopt;
    const auto birth = process.kp_proc.p_starttime;
    return QByteArray::number(birth.tv_sec) + ':' + QByteArray::number(birth.tv_usec);
#else
    QFile file(QStringLiteral("/proc/%1/stat").arg(pid));
    if (!file.open(QIODevice::ReadOnly)) return QByteArray();
    // Field 2 is the command in parentheses and may contain spaces and closing parentheses.
    const QByteArray stat = file.readAll();
    const auto fields = stat.mid(stat.lastIndexOf(')') + 2).split(' ');
    if (fields.size() < 20) return QByteArray();
    if (fields[0] == "Z" || fields[0] == "X") return std::nullopt;
    QFile boot(QStringLiteral("/proc/sys/kernel/random/boot_id"));
    if (!boot.open(QIODevice::ReadOnly)) return QByteArray();
    const auto boot_id = boot.readAll().trimmed();
    if (boot_id.isEmpty()) return QByteArray();
    return boot_id + ':' + fields[19];  // starttime, field 22, is relative to this boot.
#endif
#endif
}

bool matches_tool_run(qint64 pid, const QByteArray& birth) {
    const auto current = process_birth(pid);
    return current && (current->isEmpty() || *current == birth);
}

bool legacy_tool_running(const QString& path) {
    QFile saved(path);
    if (!saved.open(QIODevice::ReadOnly)) return false;
    const auto fields = saved.read(256).trimmed().split(' ');
    bool ok = false;
    const qint64 pid = fields.front().toLongLong(&ok);
    return ok && fields.size() == 2 && !fields[1].isEmpty() && matches_tool_run(pid, fields[1]);
}

enum class ToolLaunch { failed, busy, started };

#ifdef Q_OS_WIN
QString tool_job_name(const QString& path) {
    const auto key = QCryptographicHash::hash(path.toCaseFolded().toUtf8(), QCryptographicHash::Sha256).toHex();
    return QStringLiteral("Global\\EasyDiffraction.MaintenanceTool.") + QString::fromLatin1(key);
}

bool owned_tool_running(const QString& path) {
    const auto name = tool_job_name(path).toStdWString();
    const HANDLE job = OpenJobObjectW(JOB_OBJECT_QUERY, FALSE, name.c_str());
    if (!job) return GetLastError() == ERROR_ACCESS_DENIED;
    CloseHandle(job);
    return true;
}

ToolLaunch launch_owned_tool(const QString& path, const QString& executable, bool updater) {
    const auto name = tool_job_name(path).toStdWString();
    SetLastError(ERROR_SUCCESS);
    const HANDLE job = CreateJobObjectW(nullptr, name.c_str());
    if (!job) return GetLastError() == ERROR_ACCESS_DENIED ? ToolLaunch::busy : ToolLaunch::failed;
    const bool already_open = GetLastError() == ERROR_ALREADY_EXISTS;
    const auto close_job = qScopeGuard([job] { CloseHandle(job); });
    if (already_open) return ToolLaunch::busy;

    // The restarted App must be free of the job. Windows keeps the job alive for the tool itself.
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        return ToolLaunch::failed;
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    if (!size) return ToolLaunch::failed;
    QByteArray storage(static_cast<qsizetype>(size), Qt::Uninitialized);
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(list, 1, 0, &size)) return ToolLaunch::failed;
    HANDLE jobs[] = {job};
    const auto close_list = qScopeGuard([list] { DeleteProcThreadAttributeList(list); });
    if (!UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, static_cast<void*>(jobs), sizeof(jobs),
                                   nullptr, nullptr))
        return ToolLaunch::failed;

    const auto program = QDir::toNativeSeparators(executable).toStdWString();
    const auto working_dir = QDir::toNativeSeparators(QFileInfo(executable).absolutePath()).toStdWString();
    auto command = L'"' + program + L'"';
    if (updater) command += L" --start-updater";
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = list;
    PROCESS_INFORMATION process{};
    // A shell elevation fallback would launch outside the job. The installed tool requests rights when needed.
    if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE,
                        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr, working_dir.c_str(),
                        &startup.StartupInfo, &process)) return ToolLaunch::failed;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return ToolLaunch::started;
}
#else
int owner_lock(int fd, int operation, struct flock& region) {
    int result;
    do result = ::fcntl(fd, operation, &region);
    while (result == -1 && errno == EINTR);
    return result;
}

struct flock tool_lock_region() {
    struct flock region{};
    region.l_type = F_WRLCK;
    region.l_whence = SEEK_SET;
    return region;
}

bool owned_tool_running(const QString& path) {
    QFile owner(path + QStringLiteral(".owner"));
    if (!owner.open(QIODevice::ReadOnly)) return false;
    auto region = tool_lock_region();
    return owner_lock(owner.handle(), F_GETLK, region) == 0 && region.l_type != F_UNLCK;
}

ToolLaunch launch_owned_tool(const QString& path, const QString& executable, bool updater) {
    QFile launch(path + QStringLiteral(".launch"));
    if (!launch.open(QIODevice::ReadWrite)) return ToolLaunch::failed;
    int result;
    do result = ::flock(launch.handle(), LOCK_EX | LOCK_NB);
    while (result == -1 && errno == EINTR);
    if (result == -1) return errno == EWOULDBLOCK ? ToolLaunch::busy : ToolLaunch::failed;

    QFile owner(path + QStringLiteral(".owner"));
    if (!owner.open(QIODevice::ReadWrite)) return ToolLaunch::failed;
    auto region = tool_lock_region();
    const int fd = owner.handle();
    if (owner_lock(fd, F_GETLK, region) != 0) return ToolLaunch::failed;
    if (region.l_type != F_UNLCK) return ToolLaunch::busy;

    QProcess process;
    process.setProgram(executable);
    process.setWorkingDirectory(QFileInfo(executable).absolutePath());
    if (updater) process.setArguments({QStringLiteral("--start-updater")});
    process.setChildProcessModifier([fd, &process] {
        // The child inherits the launch lock until exec. Take its own lock before letting that one go.
        auto ownership = tool_lock_region();
        if (owner_lock(fd, F_SETLK, ownership) != 0 || ::fcntl(fd, F_SETFD, 0) == -1)
            process.failChildProcessModifier("Maintenance Tool ownership", errno);
    });
    return process.startDetached() ? ToolLaunch::started : ToolLaunch::failed;
}
#endif
#endif
}  // namespace

bool DesktopUpdates::startTool(bool updater) {
#ifndef __EMSCRIPTEN__
    if (!managed_ || tool_run_path_.isEmpty() || !QDir().mkpath(QFileInfo(tool_run_path_).absolutePath())) return false;
    // Older releases may still be starting a tool that uses the PID receipt.
    QLockFile launch_lock(tool_run_path_ + QStringLiteral(".lock"));
    launch_lock.setStaleLockTime(0);
    if (!launch_lock.tryLock(0)) {
        refreshTool();
        return false;
    }
    const QFileInfo previous(tool_run_path_);
    if (previous.isFile() && !previous.isReadable()) return false;
    refreshTool();
    if (toolOpen()) return false;
    restore_kept_maintenance_tool(maintenance_);
    const auto launch = launch_owned_tool(tool_run_path_, maintenance_, updater);
    // A failed exec can still be releasing the child's lock. Report the launch error to this caller.
    if (launch == ToolLaunch::busy) setToolOpen(true);
    else if (launch == ToolLaunch::started) refreshTool();
    return launch == ToolLaunch::started;
#else
    Q_UNUSED(updater);
    return false;
#endif
}

void DesktopUpdates::refreshTool() {
#ifndef __EMSCRIPTEN__
    if (!tool_run_path_.isEmpty())
        setToolOpen(owned_tool_running(tool_run_path_) || legacy_tool_running(tool_run_path_));
#endif
}

void DesktopUpdates::setToolOpen(bool open) {
    if (tool_open_ == open) return;
    tool_open_ = open;
    if (open && !tool_watch_) {
        tool_watch_ = new QTimer(this);
        tool_watch_->setInterval(500);
        connect(tool_watch_, &QTimer::timeout, this, &DesktopUpdates::refreshTool);
    }
    if (tool_watch_) {
        if (open) tool_watch_->start();
        else tool_watch_->stop();
    }
    emit toolOpenChanged();
    emit changed();
}
bool DesktopUpdates::startMaintenance() {
    refreshTool();
    if (!toolOpen() && startTool(false)) return true;
    status_ = toolOpen() ? tr("The Maintenance Tool is already open.") : tr("The Maintenance Tool could not be opened.");
    emit statusChanged();
    emit changed();
    return false;
}

bool DesktopUpdates::startUpdate() {
    refreshTool();
    if (!toolOpen() && available() && startTool(true)) return true;
    status_ = toolOpen() ? tr("The updater is already open.") : tr("The updater could not be opened. Your project is still open.");
    emit statusChanged();
    emit changed();
    return false;
}
}  // namespace edi_app
