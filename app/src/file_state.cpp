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

QJsonObject file_state(const QString& path) {
    const QFileInfo info(path);
    QJsonObject state{{QStringLiteral("physical"), info.canonicalFilePath()},
                      {QStringLiteral("size"), static_cast<double>(info.size())},
                      {QStringLiteral("modified"), static_cast<double>(info.lastModified().toMSecsSinceEpoch())},
                      {QStringLiteral("changed"), QJsonValue()}};
#if defined(_WIN32)
    const QString native = QDir::toNativeSeparators(path);
    const HANDLE file = ::CreateFileW(reinterpret_cast<const wchar_t*>(native.utf16()), FILE_READ_ATTRIBUTES,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (file == INVALID_HANDLE_VALUE) return state;
    FILE_BASIC_INFO times{};
    if (::GetFileInformationByHandleEx(file, FileBasicInfo, &times, sizeof times) != 0 &&
        times.ChangeTime.QuadPart != 0)  // 0: the file system keeps none (FAT, some network folders)
        state.insert(QStringLiteral("changed"), QString::number(static_cast<qint64>(times.ChangeTime.QuadPart)));
    ::CloseHandle(file);
#else
    struct stat status {};
    if (::stat(QFile::encodeName(path).constData(), &status) == 0) {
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
    }
#endif
    return state;
}

}  // namespace edi_app
