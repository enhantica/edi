// SPDX-License-Identifier: BSD-3-Clause
// TestFiles (QML singleton, import edi.app.test): whether a folder exists and how many files it holds, so a case can
// check what a load left on disk; and a scratch copy of a fixture, with a file written into it, for a case that needs a
// project in a state it cannot commit (results a fit would write).
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QQmlEngine>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QUrl>
#include <memory>
#include <vector>

#include "session.hpp"

namespace {

class TestFiles : public QObject {
    Q_OBJECT

   public:
    using QObject::QObject;

    Q_INVOKABLE void archiveTrash(const QUrl& directory) const {
        const QString path = directory.toLocalFile();
        edi_app::Session::trashFile = [path](const QString& file) {
            return !path.isEmpty() && QFile::rename(file, QDir(path).filePath(QFileInfo(file).fileName()));
        };
    }

    Q_INVOKABLE bool replaceArchive(const QUrl& source, const QUrl& destination) const {
        if (!source.isLocalFile() || !destination.isLocalFile()) return false;
        QFile input(source.toLocalFile());
        QSaveFile output(destination.toLocalFile());
        if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly)) return false;
        const auto bytes = input.readAll();
        return input.error() == QFileDevice::NoError && !bytes.isEmpty() &&
               output.write(bytes) == bytes.size() && output.commit();
    }

    // The number of files in the folder at `path`, or -1 when there is no such folder.
    Q_INVOKABLE int fileCount(const QString& path) const {
        const QDir folder(path);
        if (!folder.exists()) return -1;
        return static_cast<int>(folder.entryList(QDir::Files).size());
    }

    // A copy of the folder at `from` (a path or a file URL) in a new scratch folder kept until the run ends; its path,
    // or empty when it could not be made.
    Q_INVOKABLE QString copyFolder(const QString& from) {
        const QString source = local(from);
        auto scratch = std::make_unique<QTemporaryDir>();
        if (!scratch->isValid() || !QFileInfo(source).isDir()) return {};
        QString target = scratch->filePath(QFileInfo(source).fileName());
        QDirIterator it(source, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        if (!QDir().mkpath(target)) return {};
        while (it.hasNext()) {
            const QString path = it.next();
            const QString copy = target + QLatin1Char('/') + QDir(source).relativeFilePath(path);
            const bool done = it.fileInfo().isDir() ? QDir().mkpath(copy) : QFile::copy(path, copy);
            if (!done) return {};
        }
        scratch_.push_back(std::move(scratch));
        return target;
    }

    // The file URL of a local path, as Session.openProject takes it.
    Q_INVOKABLE QUrl url(const QString& path) const { return QUrl::fromLocalFile(path); }

    // The text of the file at `path`, empty when it cannot be read.
    Q_INVOKABLE QString readText(const QString& path) const {
        QFile file(local(path));
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    }

    // Writes `text` to the file at `path`, replacing it; whether it was written.
    Q_INVOKABLE bool writeText(const QString& path, const QString& text) const {
        QFile file(local(path));
        if (!QDir().mkpath(QFileInfo(file).absolutePath()) || !file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return false;
        }
        const QByteArray bytes = text.toUtf8();
        return file.write(bytes) == bytes.size();
    }

    // A link at a new path in a scratch folder, leading to `target`; its path, or empty when it could not be made.
    Q_INVOKABLE QString linkTo(const QString& target) {
        auto scratch = std::make_unique<QTemporaryDir>();
        QString link = scratch->filePath(QStringLiteral("link"));
        if (!scratch->isValid() || !QFile::link(target.isEmpty() ? link : target, link)) return {};
        scratch_.push_back(std::move(scratch));
        return link;
    }

    // Whether the user may write into the folder at `path` from now on; whether that was set.
    Q_INVOKABLE bool setWritable(const QString& path, bool writable) const {
        const auto own = QFile::ReadOwner | QFile::ExeOwner;
        return QFile::setPermissions(path, writable ? own | QFile::WriteOwner : own);
    }

   private:
    static QString local(const QString& path) {
        const QUrl url(path);
        return url.isLocalFile() ? url.toLocalFile() : path;
    }
    std::vector<std::unique_ptr<QTemporaryDir>> scratch_;
};

void register_test_files() {
    edi_app::Session::trashFile = [](const QString&) { return false; };
    qmlRegisterSingletonType<TestFiles>("edi.app.test", 1, 0, "TestFiles",
                                        [](QQmlEngine*, QJSEngine*) -> QObject* { return new TestFiles; });
}
Q_COREAPP_STARTUP_FUNCTION(register_test_files)

}  // namespace

#include "test_files.moc"
