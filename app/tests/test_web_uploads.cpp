// SPDX-License-Identifier: BSD-3-Clause
// TestUploads (QML singleton, import edi.app.test): a browser upload as it arrives, its files copied into the app's
// memory folder and handed to WebFiles, so a case can check who keeps the copies without a browser.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QQmlEngine>
#include <QStandardPaths>
#include <QUrl>
#include <utility>

#include "web_files.hpp"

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

   private:
    QQmlEngine* engine_;
    int count_ = 0;
};

void register_test_uploads() {
    qmlRegisterSingletonType<TestUploads>("edi.app.test", 1, 0, "TestUploads",
                                          [](QQmlEngine* engine, QJSEngine*) -> QObject* { return new TestUploads(engine); });
}
Q_COREAPP_STARTUP_FUNCTION(register_test_uploads)

}  // namespace

#include "test_web_uploads.moc"
