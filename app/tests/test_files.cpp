// SPDX-License-Identifier: BSD-3-Clause
// TestFiles (QML singleton, import edi.app.test): whether a folder exists and how many files it holds, so a case can
// check what a load left on disk.
#include <QCoreApplication>
#include <QDir>
#include <QQmlEngine>

namespace {

class TestFiles : public QObject {
    Q_OBJECT

   public:
    using QObject::QObject;

    // The number of files in the folder at `path`, or -1 when there is no such folder.
    Q_INVOKABLE int fileCount(const QString& path) const {
        const QDir folder(path);
        if (!folder.exists()) return -1;
        return static_cast<int>(folder.entryList(QDir::Files).size());
    }
};

void register_test_files() {
    qmlRegisterSingletonType<TestFiles>("edi.app.test", 1, 0, "TestFiles",
                                        [](QQmlEngine*, QJSEngine*) -> QObject* { return new TestFiles; });
}
Q_COREAPP_STARTUP_FUNCTION(register_test_files)

}  // namespace

#include "test_files.moc"
