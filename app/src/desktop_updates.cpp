// SPDX-License-Identifier: BSD-3-Clause
#include "desktop_updates.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QPointer>
#include <QThreadPool>
#include <QDate>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <QXmlStreamReader>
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
#include <algorithm>
#include <filesystem>
#include <array>
#include <optional>
#include <memory>

#include "build_version.hpp"

namespace edi_app {
std::optional<ReleaseKey> release_version_key(const QString& value) {
    static const QRegularExpression year(QStringLiteral(R"(\A([1-9][0-9])\.([1-9][0-9]*)\z)"));
    static const QRegularExpression old(QStringLiteral(R"(\A([0-9]{4})\.(0[1-9]|1[0-2])\.(0|[1-9][0-9]*)\z)"));
    const auto number = [](const QString& text) {
        bool ok = false;
        const auto result = text.toULongLong(&ok);
        return ok ? std::optional<quint64>(result) : std::nullopt;
    };
    if (const auto match = year.match(value); match.hasMatch()) {
        const auto yy = number(match.captured(1)), n = number(match.captured(2));
        if (!yy || !n) return {};
        return ReleaseKey{2000 + *yy, 1, *n, 0};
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
// Windows (ADR-0109 decision 9): the record the update writes beside the tool, `MaintenanceTool.expected`: the
// signed tool's SHA-256, then the one of the tool it replaced ("none" after a first installation). Where there is no
// record file, an update that found none staged `MaintenanceTool.expected.staged`: the signed tool's SHA-256, then the
// release it belongs to. That counts once the Framework has committed that release, which `components.xml` then
// lists as the tool's component, and replaces none. Read once: the SHA-256 the app's helper checks is of the bytes
// the decision parsed.
struct ToolRecord {
    QByteArray signed_tool;
    QByteArray previous;
    QString file;       // the file the record was read from
    QByteArray digest;  // that file's SHA-256 when it was read
};
// At most 256 bytes of `path`, or nothing for a missing or longer file.
std::optional<QByteArray> small_file(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 256) return std::nullopt;
    const QByteArray bytes = file.read(257);
    if (bytes.size() > 256) return std::nullopt;
    return bytes;
}
// The release of the tool's component that the Framework committed, from `components.xml` in `folder`.
QString committed_release(const QString& folder) {
    QFile file(folder + QStringLiteral("/components.xml"));
    if (!file.open(QIODevice::ReadOnly)) return {};
    QXmlStreamReader xml(&file);
    QString name, version, found;
    int matches = 0;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QLatin1String("Package")) {
            name.clear();
            version.clear();
        } else if (xml.isStartElement() && xml.name() == QLatin1String("Name")) {
            name = xml.readElementText();
        } else if (xml.isStartElement() && xml.name() == QLatin1String("Version")) {
            version = xml.readElementText();
        } else if (xml.isEndElement() && xml.name() == QLatin1String("Package") &&
                   name == QLatin1String("org.easydiffraction.app.maintenancetool")) {
            found = version;
            ++matches;
        }
    }
    return xml.hasError() || matches != 1 ? QString() : found;
}
std::optional<ToolRecord> tool_record(const QString& executable) {
    if (!executable.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) return std::nullopt;
    const QString folder = QFileInfo(executable).absolutePath();
    const auto sha = [](const QByteArray& bytes) { return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex(); };
    // The record's one validity rule, the same in the scripts, over the file's bytes: at most 256 of them, the signed
    // tool's SHA-256, a line break, the replaced tool's or "none", and at most one more line break, in lower case. A
    // byte-order mark or any other byte makes it no record: it vouches for nothing.
    const QString record = folder + QStringLiteral("/MaintenanceTool.expected");
    if (QFileInfo::exists(record)) {
        const auto bytes = small_file(record);
        if (!bytes) return std::nullopt;
        static const QRegularExpression rule(QStringLiteral("\\A([0-9a-f]{64})\\r?\\n([0-9a-f]{64}|none)(\\r?\\n)?\\z"));
        const auto match = rule.match(QString::fromLatin1(*bytes));
        if (!match.hasMatch()) return std::nullopt;
        const QByteArray previous = match.captured(2).toLatin1();
        return ToolRecord{match.captured(1).toLatin1(), previous == "none" ? QByteArray() : previous,
                          QStringLiteral("MaintenanceTool.expected"), sha(*bytes)};
    }
    const auto bytes = small_file(folder + QStringLiteral("/MaintenanceTool.expected.staged"));
    if (!bytes) return std::nullopt;
    static const QRegularExpression staged(
        QStringLiteral("\\A([0-9a-f]{64})\\r?\\n([0-9A-Za-z][0-9A-Za-z.+~_-]{0,63})(\\r?\\n)?\\z"));
    const auto match = staged.match(QString::fromLatin1(*bytes));
    if (!match.hasMatch() || match.captured(2) != committed_release(folder)) return std::nullopt;
    return ToolRecord{match.captured(1).toLatin1(), QByteArray(), QStringLiteral("MaintenanceTool.expected.staged"),
                      sha(*bytes)};
}
QByteArray file_sha256(const QString& path) {
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) return {};
    return hash.result().toHex();
}
// Windows, steps 5c and 5d: what puts the tool back is a file the record names. With no tool in place: a `.new`, a
// tool the Framework moved aside, or the recovery copy the update kept, `MaintenanceTool.recovery-<D>.exe`, each of the
// signed tool, else a tool moved aside that is the one it replaced. With a tool in place that is not the signed one
// (the final write or the first rename failed, or the tool is not one the record names): a `.new` or the recovery
// copy of the signed tool goes in and the tool in place moves aside first. Only a tool the record names ever moves
// back; nothing happens without a record.
struct ToolRecovery {
    QString source;
    QByteArray source_digest;
    bool aside = false;
    QByteArray aside_digest;      // what the tool in place was when this was decided
    bool aside_recorded = false;  // the record names it, so it may move back
    QString record_file;          // the record this was decided by, and its SHA-256 then, unchanged when carried out
    QByteArray record_digest;
};
std::optional<ToolRecovery> windows_tool_recovery(const QString& executable) {
    const auto record = tool_record(executable);
    if (!record) return std::nullopt;
    const QFileInfo tool(executable);
    const QString written = executable + QStringLiteral(".new");
    const QString kept = tool.absolutePath() + QStringLiteral("/MaintenanceTool.recovery-") +
                         QString::fromLatin1(record->signed_tool) + QStringLiteral(".exe");
    const auto is = [](const QString& path, const QByteArray& digest) {
        return !digest.isEmpty() && QFileInfo(path).isFile() && file_sha256(path) == digest;
    };
    const QByteArray& D = record->signed_tool;
    const auto into_place = [&record](const QString& source, const QByteArray& digest) {
        ToolRecovery recovery;
        recovery.source = source;
        recovery.source_digest = digest;
        recovery.record_file = record->file;
        recovery.record_digest = record->digest;
        return recovery;
    };
    const auto aside = tool.absoluteDir().entryInfoList({tool.fileName() + QStringLiteral(".tmp.*")}, QDir::Files,
                                                         QDir::Time);
    if (!present(executable)) {
        if (is(written, D)) return into_place(written, D);
        for (const QFileInfo& info : aside) {
            if (is(info.absoluteFilePath(), D)) return into_place(info.absoluteFilePath(), D);
        }
        if (is(kept, D)) return into_place(kept, D);
        for (const QFileInfo& info : aside) {
            if (is(info.absoluteFilePath(), record->previous))
                return into_place(info.absoluteFilePath(), record->previous);
        }
        return std::nullopt;
    }
    const QByteArray in_place = file_sha256(executable);
    if (in_place.isEmpty() || in_place == D) return std::nullopt;
    const bool recorded = !record->previous.isEmpty() && in_place == record->previous;
    for (const QString& source : {written, kept}) {
        if (!is(source, D)) continue;
        ToolRecovery recovery = into_place(source, D);
        recovery.aside = true;
        recovery.aside_digest = in_place;
        recovery.aside_recorded = recorded;
        return recovery;
    }
    return std::nullopt;
}
// Windows (ADR-0109 decision 9, ownership): the installation's mutex, as in tools/installer/maintenancescript.qs,
// whose comments say more; check_packaging.py compares them.
// handoff-lock-key:
[[maybe_unused]] constexpr char lock_key[] = R"($p = (Get-CimInstance Win32_Process -Filter ('ProcessId=' + $PID)).ParentProcessId; $d = [IO.Path]::GetFullPath('.'); $k = $d.TrimEnd('\').ToLowerInvariant(); $w = $false; if ($env:OS -eq 'Windows_NT') { try { Add-Type -TypeDefinition 'public static class EdiHandoff { [System.Runtime.InteropServices.DllImport("kernel32.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode)] static extern Microsoft.Win32.SafeHandles.SafeFileHandle CreateFileW(string n, uint a, uint s, System.IntPtr sa, uint d, uint f, System.IntPtr t); [System.Runtime.InteropServices.DllImport("kernel32.dll")] static extern bool GetFileInformationByHandle(Microsoft.Win32.SafeHandles.SafeFileHandle h, uint[] i); [System.Runtime.InteropServices.DllImport("kernel32.dll")] static extern System.IntPtr OpenProcess(uint a, bool i, int p); [System.Runtime.InteropServices.DllImport("kernel32.dll")] static extern System.IntPtr GetCurrentProcess(); [System.Runtime.InteropServices.DllImport("kernel32.dll")] static extern bool DuplicateHandle(System.IntPtr sp, System.IntPtr sh, System.IntPtr tp, out System.IntPtr th, uint a, bool i, uint o); [System.Runtime.InteropServices.DllImport("kernel32.dll")] static extern uint WaitForSingleObject(System.IntPtr h, uint ms); public static string Id(string p) { using (var h = CreateFileW(p, 0, 7, System.IntPtr.Zero, 3, 0x02000000, System.IntPtr.Zero)) { var i = new uint[13]; if (h.IsInvalid || !GetFileInformationByHandle(h, i)) throw new System.Exception(); return i[7] + "-" + i[11] + "-" + i[12]; } } public static System.IntPtr Give(System.Threading.Mutex m, int pid) { var p = OpenProcess(0x00100040, false, pid); System.IntPtr t; if (p == System.IntPtr.Zero || !DuplicateHandle(GetCurrentProcess(), m.SafeWaitHandle.DangerousGetHandle(), p, out t, 0, false, 2)) return System.IntPtr.Zero; return p; } public static System.IntPtr Watch(int pid) { return OpenProcess(0x00100000, false, pid); } public static bool Wait(System.IntPtr p) { return WaitForSingleObject(p, 0xFFFFFFFF) == 0; } }'; $k = [EdiHandoff]::Id($d); $w = $true } catch { $p = $null } }; $h = -join ([Security.Cryptography.SHA256]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes($k)) | ForEach-Object { $_.ToString('x2') }); $n = 'Global\EasyDiffraction-Handoff-' + $h; )";
// handoff-lock-acquire:
[[maybe_unused]] constexpr char lock_acquire[] = R"($c = $false; $g = [IntPtr]::Zero; if ($p) { try { $m = New-Object Threading.Mutex($false, $n); try { $c = $m.WaitOne(0) } catch [Threading.AbandonedMutexException] { $c = $false } } catch { $c = $false } }; if ($c -and $w -and $give) { $g = [EdiHandoff]::Give($m, $p); if ($g -eq [IntPtr]::Zero) { $m.ReleaseMutex(); $c = $false } }; )";
// Windows: renames `from` to `to`, which must not exist, in one step: std::filesystem::rename never copies, unlike
// QFile::rename's fallback, so a file is either at its old name or its new one.
[[maybe_unused]] bool move_whole(const QString& from, const QString& to) {
    if (present(to)) return false;
    std::error_code error;
    std::filesystem::rename(std::filesystem::path(from.toStdU16String()), std::filesystem::path(to.toStdU16String()),
                            error);
    return !error;
}
// Windows: the PowerShell the app's helper runs in the installation folder: it takes the mutex without giving the
// app a handle; checks that the record, the file to put in place and the tool in place are still what the app's
// decision read (a staged record also still has no record beside it); makes the renames; and lets go. Its inputs
// come as data in the environment, never in its text: the record's name and SHA-256 (EDI_RECORD_FILE, EDI_RECORD),
// the source's and the tool's SHA-256, the source's and the aside name (EDI_SOURCE_DIGEST, EDI_ASIDE_DIGEST,
// EDI_SOURCE, EDI_ASIDE), and EDI_BACK set when the tool in place may move back. Exit 0 when the
// tool is in place, 3 when the installation is busy, 4 when anything changed since the decision, 1 otherwise.
constexpr char recovery_plan[] = R"($h = { param($f) if (Test-Path -LiteralPath $f) { (Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash.ToLower() } else { '' } }; $ok = $false; try { if ((& $h $env:EDI_RECORD_FILE) -ne $env:EDI_RECORD -or ($env:EDI_RECORD_FILE -ne 'MaintenanceTool.expected' -and (Test-Path -LiteralPath 'MaintenanceTool.expected')) -or (& $h $env:EDI_SOURCE) -ne $env:EDI_SOURCE_DIGEST -or (& $h 'MaintenanceTool.exe') -ne $env:EDI_ASIDE_DIGEST) { $m.ReleaseMutex(); exit 4 }; if ($env:EDI_ASIDE_DIGEST -ne '') { [IO.File]::Move('MaintenanceTool.exe', $env:EDI_ASIDE) }; try { [IO.File]::Move($env:EDI_SOURCE, 'MaintenanceTool.exe'); $ok = $true } catch { if ($env:EDI_BACK -eq '1') { [IO.File]::Move($env:EDI_ASIDE, 'MaintenanceTool.exe') } } } catch { }; $m.ReleaseMutex(); if ($ok) { exit 0 } else { exit 1 })";
[[maybe_unused]] QString recovery_command() {
    return QStringLiteral("$give = $false; ") + QString::fromLatin1(lock_key) + QString::fromLatin1(lock_acquire) +
           QStringLiteral("if (-not $c) { exit 3 }; ") + QString::fromLatin1(recovery_plan);
}
// The environment recovery_command reads its inputs from, for `recovery` with the tool in place going to `aside`.
[[maybe_unused]] QProcessEnvironment recovery_environment(const ToolRecovery& recovery, const QString& aside) {
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("EDI_RECORD_FILE"), recovery.record_file);
    environment.insert(QStringLiteral("EDI_RECORD"), QString::fromLatin1(recovery.record_digest));
    environment.insert(QStringLiteral("EDI_SOURCE"), QFileInfo(recovery.source).fileName());
    environment.insert(QStringLiteral("EDI_SOURCE_DIGEST"), QString::fromLatin1(recovery.source_digest));
    environment.insert(QStringLiteral("EDI_ASIDE_DIGEST"),
                       recovery.aside ? QString::fromLatin1(recovery.aside_digest) : QString());
    environment.insert(QStringLiteral("EDI_ASIDE"), aside);
    environment.insert(QStringLiteral("EDI_BACK"),
                       recovery.aside && recovery.aside_recorded ? QStringLiteral("1") : QStringLiteral("0"));
    return environment;
}
// Windows: makes `recovery`'s renames as the installation's only writer. On Windows the helper makes them itself
// (recovery_command), so nothing of the app outlives the renames and its death stops them. Elsewhere, in the app's
// tests, the same renames run here, unless EDI_TEST_INSTALLATION_BUSY stands for a busy mutex.
bool run_recovery(const QString& executable, const ToolRecovery& recovery, const QString& moved) {
    const QString source = QFileInfo(recovery.source).fileName();
    const QString aside = QFileInfo(moved).fileName();
#if defined(Q_OS_WIN)
    QProcess shell;
    shell.setWorkingDirectory(QFileInfo(executable).absolutePath());
    shell.setProcessEnvironment(recovery_environment(recovery, aside));
    shell.start(qEnvironmentVariable("SystemRoot", QStringLiteral("C:\\Windows")) +
                    QStringLiteral("\\System32\\WindowsPowerShell\\v1.0\\powershell.exe"),
                {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-Command"),
                 recovery_command()});
    if (!shell.waitForFinished(60000)) {
        shell.kill();
        shell.waitForFinished(1000);
        return false;
    }
    return shell.exitStatus() == QProcess::NormalExit && shell.exitCode() == 0;
#else
    if (!qEnvironmentVariableIsEmpty("EDI_TEST_INSTALLATION_BUSY")) return false;
    const QString folder = QFileInfo(executable).absolutePath() + QLatin1Char('/');
    if (file_sha256(folder + recovery.record_file) != recovery.record_digest) return false;
    if (recovery.record_file != QLatin1String("MaintenanceTool.expected") &&
        QFileInfo::exists(folder + QStringLiteral("MaintenanceTool.expected")))
        return false;
    if (file_sha256(folder + source) != recovery.source_digest) return false;
    if (recovery.aside) {
        if (file_sha256(executable) != recovery.aside_digest || !move_whole(executable, folder + aside)) return false;
    } else if (present(executable)) {
        return false;
    }
    if (move_whole(folder + source, executable)) return true;
    if (recovery.aside && recovery.aside_recorded) move_whole(folder + aside, executable);
    return false;
#endif
}
// Windows: whether the app may open `executable`: only the signed tool or the one it replaced, as the record names
// them (or a committed staged record, the signed tool alone). Every committed installation of this app has one or
// the other, so none means its verification failed; a tool that is not a Windows `.exe` is not concerned (decision 9,
// opening the tool).
bool recorded_tool(const QString& executable) {
    if (!executable.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) return true;
    const auto record = tool_record(executable);
    if (!record) return false;
    const QByteArray digest = file_sha256(executable);
    return !digest.isEmpty() && (digest == record->signed_tool || digest == record->previous);
}
}  // namespace
#ifndef __EMSCRIPTEN__
// A kept tool beside the one holding `executable`: a swap is running or stopped, or on Windows the Framework's last
// renames stopped half way, and the installation is managed.
static bool kept_maintenance_tool(const QString& executable) {
    if (windows_tool_recovery(executable)) return true;
    const QString item = swapped_item(executable);
    return !item.isEmpty() && usable_item(item + QStringLiteral(".old"), item, executable);
}
#endif
bool restore_kept_maintenance_tool(const QString& executable) {
    // Windows: the renames the Framework left undone (steps 5c and 5d), only with files the record names, made as the
    // installation's only writer. A tool moved aside keeps a name the next run's step 1 removes; it goes back only if
    // the record names it and the rename after fails.
    if (const auto recovery = windows_tool_recovery(executable)) {
        const QString moved =
            executable + QStringLiteral(".tmp.edi.") + QString::number(QDateTime::currentMSecsSinceEpoch());
        return run_recovery(executable, *recovery, moved);
    }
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
bool windows_tool_recorded(const QString& executable) { return recorded_tool(executable); }
bool windows_tool_not_updated(const QString& executable) {
    const auto record = tool_record(executable);
    return record && !record->previous.isEmpty() && record->previous != record->signed_tool && present(executable) &&
           !windows_tool_recovery(executable) && file_sha256(executable) == record->previous;
}
bool remove_maintenance_tool_leftovers(const QString& executable) {
    // Windows: the update itself leaves no staging (ADR-0109), and the app cannot tell from here whether an update in
    // another session needs it, so it touches none.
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
QList<QUrl> feed_urls() {
    const QDir installation(QFileInfo(maintenance_path()).absoluteDir());
#ifdef Q_OS_MACOS
    const auto channelPath = installation.absoluteFilePath(QStringLiteral("../../../update-channel.txt"));
#else
    const auto channelPath = installation.absoluteFilePath(QStringLiteral("update-channel.txt"));
#endif
    QFile channelFile(channelPath);
    const bool testing = channelFile.open(QIODevice::ReadOnly) && channelFile.read(32).trimmed() == "testing";
    QFile policy(QStringLiteral(":/edi/distribution.json"));
    if (!policy.open(QIODevice::ReadOnly)) return {};
    const auto object = QJsonDocument::fromJson(policy.readAll()).object();
    QList<QUrl> result;
    QStringList bases{object.value(QStringLiteral("primary_base")).toString()};
    for (const auto& mirror : object.value(QStringLiteral("mirror_bases")).toArray()) bases.append(mirror.toString());
    // Apps up to 2026.11.31 read stable.json and drop the whole file over a YY.N version,
    // so it stays a legacy feed for them and this app reads the -v2 files (ADR-0106).
    for (const auto& base : bases) {
        const QUrl url = QUrl(base).resolved(QUrl(testing ? QStringLiteral("releases/testing-v2.json") : QStringLiteral("releases/stable-v2.json")));
        if (url.scheme() == QLatin1String("https") && !url.host().isEmpty()) result.append(url);
    }
    return result;
}
QString markdown_title(QString text) {
    text = text.toHtmlEscaped();
    for (const QChar character : QStringLiteral("\\`*_[]!#")) text.replace(character, QStringLiteral("\\") + character);
    return text;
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
        static const QRegularExpression commit(QStringLiteral("\\A[0-9a-f]{40}\\z"));
        const auto notes = release.value(QStringLiteral("notes")).toObject();
        if (!key || seen.contains(version) || (!QDate::fromString(date, Qt::ISODate).isValid() || QDate::fromString(date, Qt::ISODate).toString(Qt::ISODate) != date) ||
            !commit.match(release.value(QStringLiteral("commit")).toString()).hasMatch() || notes.isEmpty()) return {};
        seen.insert(version);
        QString text;
        for (const auto& group : {QStringLiteral("Added"), QStringLiteral("Fixed"), QStringLiteral("Changed")}) {
            if (!notes.value(group).isArray()) return {};
            const auto entries = notes.value(group).toArray();
            if (entries.isEmpty()) continue;
            text += QStringLiteral("### ") + group + QStringLiteral("\n\n");
            for (const auto& entry : entries) {
                const auto item = entry.toObject();
                const auto title = item.value(QStringLiteral("title")).toString();
                const auto number = item.value(QStringLiteral("pull_request")).toInteger();
                if (title.trimmed().isEmpty() || title.size() > 512 || title.contains('\n') || title.contains('\r') || (!preview && number <= 0)) return {};
                text += QStringLiteral("- ") + markdown_title(title) + QStringLiteral("\n");
            }
            text += QLatin1Char('\n');
        }
        if (text.isEmpty()) return {};
        if (!upper || *key <= *upper) {
            QVariantMap entry{{QStringLiteral("version"), version},
                              {QStringLiteral("date"), date},
                              {QStringLiteral("text"), text.trimmed()}};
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

int restore_maintenance_tool_command() {
#ifdef __EMSCRIPTEN__
    return 1;
#else
    const QString tool = maintenance_path();
    restore_kept_maintenance_tool(tool);
    return QFileInfo::exists(tool) && !windows_tool_recovery(tool) ? 0 : 1;
#endif
}

DesktopUpdates::DesktopUpdates(QObject* parent)
    : DesktopUpdates(QString::fromUtf8(app_version()), maintenance_path(), feed_urls(), true, parent) {}
DesktopUpdates::DesktopUpdates(QString version, QString maintenance, QList<QUrl> feeds, bool automatic, QObject* parent)
    : QObject(parent), version_(std::move(version)), maintenance_(std::move(maintenance)), feeds_(std::move(feeds)) {
#ifndef __EMSCRIPTEN__
    const bool release = release_version_key(version_).has_value();
    // Windows: the recovery runs its renames in a PowerShell, so it never runs on the window's thread; and whether the
    // installation is managed is read before it starts, which could otherwise change the answer half way.
    const bool windows = maintenance_.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive);
    if (release && !windows) restore_kept_maintenance_tool(maintenance_);
    if (release) remove_maintenance_tool_leftovers(maintenance_);
    // While an update still runs, the tool may be aside: the launch actions put it back once that update has ended.
    managed_ = release && (QFileInfo(maintenance_).isExecutable() || kept_maintenance_tool(maintenance_));
    if (release && windows && windows_tool_recovery(maintenance_)) restoreInBackground([this] { refreshToolNote(); });
#endif
    status_ = managed_ ? tr("Updates have not been checked yet.") : tr("Updates are available for installed desktop releases.");
#ifndef __EMSCRIPTEN__
    // Windows, step 5c: the update was recorded but its final write of the tool failed, so the older signed tool runs.
    if (managed_ && windows_tool_not_updated(maintenance_))
        tool_note_ = tool_not_updated_note();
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
    if (!managed_ || checking_) return;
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
    reply->setReadBufferSize(qint64{64} * 1024);
    auto bytes = std::make_shared<QByteArray>();
    const auto read = [reply, bytes] {
        bytes->append(reply->read(1024 * 1024 + 1 - bytes->size()));
        if (bytes->size() > qsizetype{1024} * 1024) reply->abort();
    };
    connect(reply, &QIODevice::readyRead, this, read);
    connect(reply, &QNetworkReply::finished, this, [this, reply, bytes, read] {
        read();
        bool valid = false;
        const bool preview = reply->request().url().path().endsWith(QStringLiteral("/releases/testing-v2.json"));
        const auto history = release_changes(*bytes, QString{}, &valid, preview);
        const bool success = reply->error() == QNetworkReply::NoError && valid;
        reply->deleteLater();
        if (!success) { fetchNext(); return; }
        available_version_.clear();
        available_changes_.clear();
        const auto latest = history.isEmpty() ? QString{} :
            history.first().toMap().value(QStringLiteral("version")).toString();
        if (!latest.isEmpty()) {
            if (newerVersion(latest, version_)) {
                available_version_ = latest;
                for (const auto& change : history) {
                    if (newerVersion(change.toMap().value(QStringLiteral("version")).toString(), version_))
                        available_changes_.append(change_day(change));
                }
            }
        }
        checking_ = false;
        status_ = history.isEmpty() ? tr("No published releases are available.") :
                  available() ? tr("EasyDiffraction %1 is available.").arg(available_version_) :
                                latest == version_ ? tr("You are using the latest release, %1.").arg(version_) :
                                       tr("You are using release %1.").arg(version_);
        const bool manual = manual_;
        emit checkingChanged();
        emit availableChanged();
        emit availableVersionChanged();
        emit availableChangesChanged();
        emit statusChanged();
        emit changed();
        emit checkFinished(manual);
    });
}
QString DesktopUpdates::status() const {
    return tool_note_.isEmpty() ? status_ : status_ + QLatin1Char('\n') + tool_note_;
}

QString DesktopUpdates::tool_not_updated_note() const {
    return tr("The Maintenance Tool was not updated; the previous one still works. The next update replaces it, as does "
              "removing EasyDiffraction and installing this release again.");
}

QString DesktopUpdates::tool_not_recorded_message() const {
    return tr("The Maintenance Tool is not the one EasyDiffraction installed, so it was not opened. Remove "
              "EasyDiffraction in the system's settings and install it again.");
}

bool DesktopUpdates::startMaintenance() {
    return launchTool({}, true, tr("The Maintenance Tool could not be opened."));
}

bool DesktopUpdates::startUpdate() {
    return launchTool({QStringLiteral("--start-updater")}, available(),
                      tr("The updater could not be opened. Your project is still open."));
}

// Opens the tool, first putting back a tool an update left aside since the app started (see
// restore_kept_maintenance_tool). On Windows, when that needs the rights of a protected folder, it asks for them and
// opens the tool once they have put it back, without holding up the window: false then, with `launching` set, and
// launchFinished tells the outcome.
bool DesktopUpdates::launchTool(const QStringList& arguments, bool allowed, const QString& failure) {
#ifndef __EMSCRIPTEN__
    if (launching_) return false;
    if (managed_ && allowed) {
        if (windows_tool_recovery(maintenance_)) {
            launching_ = true;
            status_ = tr("Putting the Maintenance Tool back in place…");
            emit launchingChanged();
            emit statusChanged();
            emit changed();
            restoreInBackground([this, arguments, failure] { continueLaunch(arguments, failure); });
            return false;
        }
        // Windows recovery runs only in the worker above; elsewhere it is a few renames under a file lock.
        if (!maintenance_.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive))
            restore_kept_maintenance_tool(maintenance_);
        if (!windows_tool_recorded(maintenance_)) {
            status_ = tool_not_recorded_message();
            emit statusChanged();
            emit changed();
            return false;
        }
        if (QProcess::startDetached(maintenance_, arguments, QFileInfo(maintenance_).absolutePath())) return true;
    }
#else
    Q_UNUSED(arguments);
    Q_UNUSED(allowed);
#endif
    status_ = failure;
    emit statusChanged();
    emit changed();
    return false;
}

// Puts back a tool an update left aside in a worker thread, then runs `then` on this object's thread.
void DesktopUpdates::restoreInBackground(std::function<void()> then) {
    const QString tool = maintenance_;
    const QPointer<DesktopUpdates> self(this);
    QThreadPool::globalInstance()->start([tool, self, then = std::move(then)] {
        restore_kept_maintenance_tool(tool);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, then] {
            if (self) then();
        }, Qt::QueuedConnection);
    });
}

void DesktopUpdates::refreshToolNote() {
    tool_note_ = windows_tool_not_updated(maintenance_) ? tool_not_updated_note() : QString();
    emit statusChanged();
    emit changed();
}

// After a background recovery for a launch: the rights of a protected folder if it is still needed, else the tool.
void DesktopUpdates::continueLaunch(const QStringList& arguments, const QString& failure) {
#if defined(Q_OS_WIN)
    if (windows_tool_recovery(maintenance_)) {
        restoreElevated(arguments, failure);
        return;
    }
#endif
    bool launched = false;
    if (!windows_tool_recorded(maintenance_))
        status_ = tool_not_recorded_message();
    else if (!(launched = QProcess::startDetached(maintenance_, arguments, QFileInfo(maintenance_).absolutePath())))
        status_ = failure;
    launching_ = false;
    tool_note_ = windows_tool_not_updated(maintenance_) ? tool_not_updated_note() : QString();
    emit launchingChanged();
    emit statusChanged();
    emit changed();
    emit launchFinished(launched);
}

#if defined(Q_OS_WIN)
// Windows: runs the app elevated with --restore-maintenance-tool, which puts the tool back as step 5d says and nothing
// else (ADR-0109 decision 9). The system's own PowerShell asks for the rights; the app's path reaches it in an
// environment variable, never in the command's text. A refusal, a failed start, a failed restore and no answer within
// two minutes each end with their own message.
void DesktopUpdates::restoreElevated(const QStringList& arguments, const QString& failure) {
    enum Outcome { Restored = 0, NotRestored = 1, Refused = 3, Stopped = 4, NotStarted = 5, TimedOut = 6 };
    auto* shell = new QProcess(this);
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("EDI_RESTORE_APP"), QDir::toNativeSeparators(QCoreApplication::applicationFilePath()));
    shell->setProcessEnvironment(environment);
    shell->setProgram(qEnvironmentVariable("SystemRoot", QStringLiteral("C:\\Windows")) +
                      QStringLiteral("\\System32\\WindowsPowerShell\\v1.0\\powershell.exe"));
    shell->setArguments({QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-WindowStyle"),
                         QStringLiteral("Hidden"), QStringLiteral("-Command"),
                         QStringLiteral("try { $p = Start-Process -Verb RunAs -WindowStyle Hidden -Wait -PassThru "
                                        "-FilePath $env:EDI_RESTORE_APP -ArgumentList '--restore-maintenance-tool' } "
                                        "catch { exit 3 }; exit $p.ExitCode")});
    const auto done = [this, shell, arguments, failure](int outcome) {
        if (shell->property("done").toBool()) return;
        shell->setProperty("done", true);
        shell->deleteLater();
        launching_ = false;
        bool launched = false;
        const bool recorded = windows_tool_recorded(maintenance_);
        if (outcome == Restored && QFileInfo::exists(maintenance_) && !windows_tool_recovery(maintenance_) && recorded)
            launched = QProcess::startDetached(maintenance_, arguments, QFileInfo(maintenance_).absolutePath());
        tool_note_ = windows_tool_not_updated(maintenance_) ? tool_not_updated_note() : QString();
        if (!launched && outcome == Restored && !recorded) {
            status_ = tool_not_recorded_message();
        } else if (!launched) {
            switch (outcome) {
            case Refused:
                status_ = tr("Administrator rights are needed to put the Maintenance Tool back in place.");
                break;
            case NotStarted:
                status_ = tr("Windows could not be asked for the rights to put the Maintenance Tool back in place.");
                break;
            case TimedOut:
                status_ = tr("Putting the Maintenance Tool back in place did not finish in time.");
                break;
            case Restored:
                status_ = failure;
                break;
            default:
                status_ = tr("The Maintenance Tool could not be put back in place. Install this release again to repair "
                             "it.");
            }
        }
        emit launchingChanged();
        emit statusChanged();
        emit changed();
        emit launchFinished(launched);
    };
    connect(shell, &QProcess::finished, this, [done](int code, QProcess::ExitStatus status) {
        done(status == QProcess::NormalExit ? code : Stopped);
    });
    connect(shell, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) done(NotStarted);
    });
    QTimer::singleShot(120000, shell, [shell, done] {
        done(TimedOut);
        shell->kill();
    });
    launching_ = true;
    status_ = tr("Waiting for the rights to put the Maintenance Tool back in place…");
    emit launchingChanged();
    emit statusChanged();
    emit changed();
    shell->start();
}
#endif
}  // namespace edi_app
