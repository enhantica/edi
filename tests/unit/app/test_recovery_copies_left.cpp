// SPDX-License-Identifier: BSD-3-Clause
// What a start does with the recovery folder another run left, for its Qt Quick cases.
#include <QtQml/qqml.h>

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QScopeGuard>
#include <QStringList>
#include <QTemporaryDir>
#include <memory>

#include "recovery_copy.hpp"

class RecoveryFolderLeft final : public QObject {
    Q_OBJECT

   public:
    using QObject::QObject;

    // Makes a recovery folder with these empty files and the folders they stand in.
    Q_INVOKABLE bool lay(const QStringList& files) {
        data_ = std::make_unique<QTemporaryDir>();
        if (!data_->isValid() || !QDir().mkpath(folder())) return false;
        for (const QString& name : files) {
            const QString path = QDir(folder()).filePath(name);
            QFile file(path);
            if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !file.open(QIODevice::WriteOnly))
                return false;
        }
        return true;
    }

    // Reads the folder as a start of the app does: the names of the copies it offers.
    Q_INVOKABLE QStringList start() const {
        const bool hadData = qEnvironmentVariableIsSet("EDI_APP_DATA_DIR");
        const QByteArray oldData = qgetenv("EDI_APP_DATA_DIR");
        const auto restoreData = qScopeGuard([&] {
            if (hadData) qputenv("EDI_APP_DATA_DIR", oldData);
            else qunsetenv("EDI_APP_DATA_DIR");
        });
        qputenv("EDI_APP_DATA_DIR", data_->path().toUtf8());
        QStringList offered;
        for (const auto& entry : edi_app::RecoveryEntry::claimLeft())
            offered.append(entry->id());
        return offered;
    }

    // Every file and folder in it now, sorted.
    Q_INVOKABLE QStringList left() const {
        QStringList names;
        QDirIterator item(folder(), QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot,
                          QDirIterator::Subdirectories);
        while (item.hasNext()) names.append(QDir(folder()).relativeFilePath(item.next()));
        names.sort();
        return names;
    }

   private:
    QString folder() const { return data_->filePath(QStringLiteral("recovery")); }

    std::unique_ptr<QTemporaryDir> data_;
};

static void registerRecoveryFolderLeft() {
    qmlRegisterType<RecoveryFolderLeft>("RecoveryCopiesLeft", 1, 0, "RecoveryFolderLeft");
}
Q_COREAPP_STARTUP_FUNCTION(registerRecoveryFolderLeft)
#include "test_recovery_copies_left.moc"
