// SPDX-License-Identifier: BSD-3-Clause
// TestUploads (QML singleton, import edi.app.test): a browser upload as it arrives, its files copied into the app's
// memory folder and handed to WebFiles or, for an edi project being opened, to its session, so a case can check who keeps
// the copies without a browser.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QQmlEngine>
#include <QStandardPaths>
#include <QUrl>
#include <filesystem>
#include <map>
#include <utility>

#include "edi/project_archive.hpp"
#include "session.hpp"
#include "web_files.hpp"
#include "web_storage.hpp"

namespace {

class TestUploads : public QObject {
    Q_OBJECT

   public:
    explicit TestUploads(QQmlEngine* engine) : engine_(engine) {}

    // Answers `request` with copies of `files` as the browser's files, or as the files of one dataset folder; the
    // folder that holds the copies, empty when they could not be made.
    Q_INVOKABLE QString deliver(int request, const QList<QUrl>& files, bool asFolder = false) {
        auto* web = engine_->singletonInstance<edi_app::WebFiles*>("edi.app", "WebFiles");
        const QString root = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                 .filePath(QStringLiteral("edi-web/test-%1-%2").arg(QCoreApplication::applicationPid()).arg(++count_));
        const QString folder = asFolder ? root + QStringLiteral("/datasets") : root;
        if (web == nullptr || !QDir().mkpath(folder)) return {};
        auto upload = edi_app::WebFiles::adopt(root);
        QList<QUrl> copies;
        for (const QUrl& file : files) {
            const QString copy = QDir(folder).filePath(QFileInfo(file.toLocalFile()).fileName());
            if (!QFile::copy(file.toLocalFile(), copy)) return {};
            copies.append(QUrl::fromLocalFile(copy));
        }
        if (asFolder) web->deliverFolder(request, std::move(upload), folder);
        else web->deliverFiles(request, std::move(upload), copies);
        return root;
    }

    // Starts opening an edi project as Open project does in the browser; the folder its copy goes to.
    Q_INVOKABLE QString startOpen(bool recovery = false) {
        const QString root = QString::fromStdString(edi::fresh_archive_directory("web"));
        auto* session = engine_->singletonInstance<edi_app::Session*>("edi.app", "Session");
        opens_[root] = session->webOpenAnswer(root, !recovery, recovery);
        return root;
    }
    // The browser's answer to it, once the project's folder or archive at `from` is copied; nothing copied, cancelled.
    Q_INVOKABLE bool answerOpen(const QString& root, const QUrl& from) {
        const auto open = opens_.find(root);
        if (open == opens_.end()) return false;
        const auto answer = std::exchange(open->second, {});
        opens_.erase(open);
        edi_app::WebStorageAnswer given;
        const QFileInfo source(from.toLocalFile());
        given.ok = !from.isEmpty();
        given.cancelled = from.isEmpty();
        given.kind = QStringLiteral("browser");
        given.name = source.fileName();
        given.path = QDir(root).filePath(given.name);
        if (given.ok) {
            std::error_code failed;
            std::filesystem::copy(source.filesystemFilePath(), std::filesystem::path(given.path.toStdString()),
                                  std::filesystem::copy_options::recursive, failed);
            if (failed) return false;
        }
        answer(given);
        return true;
    }
    // The .zip of the project folder `from`, in a new temporary folder.
    Q_INVOKABLE QUrl archiveOf(const QUrl& from) {
        const QString path = QDir(QString::fromStdString(edi::fresh_archive_directory("test"))).filePath(QStringLiteral("project.zip"));
        edi::write_project_archive(from.toLocalFile().toStdString(), path.toStdString());
        return QUrl::fromLocalFile(path);
    }

   private:
    QQmlEngine* engine_;
    std::map<QString, edi_app::WebStorage::Answer> opens_;
    int count_ = 0;
};

void register_test_uploads() {
    qmlRegisterSingletonType<TestUploads>("edi.app.test", 1, 0, "TestUploads",
                                          [](QQmlEngine* engine, QJSEngine*) -> QObject* { return new TestUploads(engine); });
}
Q_COREAPP_STARTUP_FUNCTION(register_test_uploads)

}  // namespace

#include "test_web_uploads.moc"
