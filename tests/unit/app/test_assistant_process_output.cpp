// SPDX-License-Identifier: BSD-3-Clause
// Runs shell scripts in place of an assistant and tells tst_assistant_process_output.qml what the
// app read from them.
#include <QtQml/qqml.h>

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "assistant_process.hpp"
#include "assistant_process_receipt.hpp"
#include "report_observer_environment.hpp"

class AssistantOutputReader : public QObject {
    Q_OBJECT

    static QVariantMap runOne(edi_app::AssistantProcess& process, const QString& program,
                              const QString& script) {
        using FailureKind = edi_app::AssistantProcess::FailureKind;
        QStringList records;
        QStringList notes;
        QStringList ends;
        bool overLimit = false;
        QEventLoop loop;
        AssistantProcessReceipt receipt;
        connect(&process, &edi_app::AssistantProcess::record, &loop,
                [&records](const QJsonObject& record) {
                    records.append(
                        QString::fromUtf8(QJsonDocument(record).toJson(QJsonDocument::Compact)));
                });
        connect(&process, &edi_app::AssistantProcess::stderrLine, &loop,
                [&notes](const QString& line) { notes.append(line); });
        connect(&process, &edi_app::AssistantProcess::failed, &loop,
                [&](const QString& explanation, FailureKind kind) {
                    ends.append(explanation);
                    overLimit = kind == FailureKind::LocalCapacity;
                    loop.quit();
                });
        const bool started = receipt.observeStart(process, [&] {
            return process.start(edi_app::AssistantProcess::guardExecutable(), program, {"-c", script},
                                 QDir::tempPath(), edi_app::test::assistantStandInEnvironment());
        });
        if (started && ends.isEmpty()) {
            QTimer::singleShot(20000, &loop, &QEventLoop::quit);
            loop.exec();
        }
        return {{"started", started},
                {"records", records.join('|')},
                {"notes", notes.join('|')},
                {"end", ends.join('|')},
                {"processEnd", receipt.text()},
                {"overLimit", overLimit}};
    }

   public:
    using QObject::QObject;

    // One result per script, all from the same object, each started after the last one ended.
    Q_INVOKABLE QVariantList run(const QString& program, const QStringList& scripts,
                                 int recordBytes) const {
        edi_app::AssistantProcess process;
        process.setLimits(static_cast<quint64>(recordBytes),
                          edi_app::AssistantProcess::Limits::request_bytes);
        QVariantList results;
        for (const QString& script : scripts) results.append(runOne(process, program, script));
        return results;
    }
};

static void registerAssistantOutputReader() {
    qmlRegisterType<AssistantOutputReader>("AssistantOutputReading", 1, 0,
                                           "AssistantOutputReader");
}
Q_COREAPP_STARTUP_FUNCTION(registerAssistantOutputReader)
#include "test_assistant_process_output.moc"
