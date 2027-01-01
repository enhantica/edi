// SPDX-License-Identifier: BSD-3-Clause
#include "file_state.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#if defined(_WIN32)
#include "../../core/src/windows_sdk.hpp"
#else
#include <sys/stat.h>
#endif

namespace edi_app {

QString long_path(const QString& native) {
    if (native.startsWith(QLatin1String(R"(\\?\)")) || native.startsWith(QLatin1String(R"(\\.\)"))) return native;
    if (native.startsWith(QLatin1String(R"(\\)"))) return QLatin1String(R"(\\?\UNC\)") + native.mid(2);
    return QLatin1String(R"(\\?\)") + native;
}

QJsonObject frame_state(const QFileInfo& frame) {
    QJsonObject state{{QStringLiteral("size"), QJsonValue()},
                      {QStringLiteral("modified"), QJsonValue()},
                      {QStringLiteral("changed"), QJsonValue()},
                      {QStringLiteral("file"), QJsonValue()}};
    const auto file_id = [](quint64 device, quint64 number) {
        return QString::number(device) + QLatin1Char(':') + QString::number(number);
    };
#if defined(_WIN32)
    // Kept also beside a handle's answer, for a look that gets none.
    if (frame.exists()) {
        state.insert(QStringLiteral("size"), static_cast<double>(frame.size()));
        state.insert(QStringLiteral("written"), QString::number(frame.lastModified().toMSecsSinceEpoch()));
    }
    const QString native = long_path(QDir::toNativeSeparators(QDir::cleanPath(frame.absoluteFilePath())));
    const HANDLE file = ::CreateFileW(reinterpret_cast<const wchar_t*>(native.utf16()), FILE_READ_ATTRIBUTES,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (file == INVALID_HANDLE_VALUE) return state;
    const auto joined = [](DWORD high, DWORD low) { return (static_cast<quint64>(high) << 32) | static_cast<quint64>(low); };
    BY_HANDLE_FILE_INFORMATION info{};
    if (::GetFileInformationByHandle(file, &info) != 0) {
        state.insert(QStringLiteral("size"), static_cast<double>(joined(info.nFileSizeHigh, info.nFileSizeLow)));
        state.insert(QStringLiteral("modified"),
                     QString::number(joined(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime)));
        state.insert(QStringLiteral("file"),
                     file_id(static_cast<quint64>(info.dwVolumeSerialNumber), joined(info.nFileIndexHigh, info.nFileIndexLow)));
    }
    FILE_BASIC_INFO times{};
    if (::GetFileInformationByHandleEx(file, FileBasicInfo, &times, sizeof times) != 0 &&
        times.ChangeTime.QuadPart != 0)  // 0: the file system keeps none (FAT, some network folders)
        state.insert(QStringLiteral("changed"), QString::number(static_cast<qint64>(times.ChangeTime.QuadPart)));
    ::CloseHandle(file);
#else
    struct stat status {};
    if (::stat(QFile::encodeName(frame.filePath()).constData(), &status) == 0) {
#if defined(__APPLE__)
        const timespec written = status.st_mtimespec, changed = status.st_ctimespec;
#else
        const timespec written = status.st_mtim, changed = status.st_ctim;
#endif
        // Whole numbers of nanoseconds as text: a double cannot hold them exactly.
        const auto nanoseconds = [](const timespec& time) {
            return QString::number(static_cast<qint64>(time.tv_sec)) + QLatin1Char('.') +
                   QStringLiteral("%1").arg(static_cast<qint64>(time.tv_nsec), 9, 10, QLatin1Char('0'));
        };
        state.insert(QStringLiteral("size"), static_cast<double>(status.st_size));
        state.insert(QStringLiteral("modified"), nanoseconds(written));
        state.insert(QStringLiteral("changed"), nanoseconds(changed));
        state.insert(QStringLiteral("file"), file_id(static_cast<quint64>(status.st_dev), static_cast<quint64>(status.st_ino)));
    }
#endif
    return state;
}

FrameChange frame_change(const QJsonObject& noted, const QJsonObject& now) {
    const auto known = [&](const QString& field) { return !noted.value(field).isNull() && !now.value(field).isNull() &&
                                                          noted.contains(field) && now.contains(field); };
    const auto differs = [&](const QString& field) { return known(field) && noted.value(field) != now.value(field); };
    const QString modified = QStringLiteral("modified");
    if (differs(QStringLiteral("size")) || differs(known(modified) ? modified : QStringLiteral("written")))
        return FrameChange::Replaced;
    return differs(QStringLiteral("changed")) &&
                   (noted.value(QStringLiteral("settled")).toBool() || differs(QStringLiteral("file")))
               ? FrameChange::Touched
               : FrameChange::None;
}

QJsonObject file_state(const QString& path) {
    const QFileInfo info(path);
    QJsonObject state = frame_state(info);
    state.remove(QStringLiteral("file"));
    const QJsonValue written = state.take(QStringLiteral("written"));
    if (!written.isUndefined() && state.value(QStringLiteral("modified")).isNull()) state.insert(QStringLiteral("modified"), written);
    state.insert(QStringLiteral("physical"), info.canonicalFilePath());
    return state;
}

}  // namespace edi_app
