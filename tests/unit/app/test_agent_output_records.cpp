// SPDX-License-Identifier: BSD-3-Clause
// What the connection to ChatGPT's runtime reports for the lines a program prints, as plain text
// for its Qt Quick cases. The program is a shell script behind the real process guard.
#include <QtQml/qqml.h>

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>

#include "assistant_process_receipt.hpp"
#include "codex_agent.hpp"
#include "report_observer_environment.hpp"

class AgentOutputPeer : public QObject {
    Q_OBJECT
    // One line per signal of the connection, in order.
    Q_PROPERTY(QString log READ log NOTIFY changed)
    Q_PROPERTY(QString processEnd READ processEnd NOTIFY changed)
    // The connection reported a failure, or 300 ms have passed since a signal's receiver ended it.
    Q_PROPERTY(bool done READ done NOTIFY changed)

    QTemporaryDir folder_;
    edi_app::CodexAgent* agent_ = nullptr;
    QStringList log_;
    QString first_action_;
    bool done_ = false;
    AssistantProcessReceipt receipt_;

    static QString text(const QJsonObject& object) {
        const auto compact =
            QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
        return compact.size() > 200 ? QStringLiteral("%1 characters").arg(compact.size())
                                    : compact;
    }
    static QString text(const QJsonValue& id) {
        const auto list = QJsonDocument(QJsonArray{id}).toJson(QJsonDocument::Compact);
        return QString::fromUtf8(list.mid(1, list.size() - 2));
    }
    bool writeFile(const QString& name, const QString& content) const {
        QFile file(folder_.filePath(name));
        const auto bytes = content.toUtf8();
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    }
    void add(const QString& line, bool last) {
        log_.append(line);
        if (first_action_.isEmpty()) {
            done_ = done_ || last;
        } else if (log_.size() == 1) {
            // Ends the connection while its own signal is being delivered.
            if (first_action_ == QLatin1StringView("delete")) {
                delete agent_;
                agent_ = nullptr;
            } else {
                agent_->retire();
            }
            QTimer::singleShot(300, this, [this] {
                done_ = true;
                emit changed();
            });
        }
        emit changed();
    }
    // Asks for the usage and then for the account, which gives the usage up. The script prints
    // when its file is there.
    void ask(QString records) {
        const auto usage = agent_->request(QStringLiteral("account/rateLimits/read"), {});
        const auto account = agent_->request(QStringLiteral("account/read"), {});
        records.replace(QLatin1StringView("@usage"), usage);
        records.replace(QLatin1StringView("@account"), account);
        if (!writeFile(QStringLiteral("part"), records) ||
            !QFile::rename(folder_.filePath(QStringLiteral("part")),
                           folder_.filePath(QStringLiteral("records"))))
            add(QStringLiteral("the records could not be written"), true);
    }

   public:
    using QObject::QObject;
    ~AgentOutputPeer() override { delete agent_; }

    QString log() const { return log_.join('\n'); }
    QString processEnd() const { return receipt_.text(); }
    bool done() const { return done_; }

    // Prints `records` and then runs `ending`, a shell command; without one the program itself is
    // missing. `firstAction` is what the first signal's receiver does with the connection:
    // nothing, "delete" or "retire".
    Q_INVOKABLE bool start(const QString& records, const QString& ending,
                           const QString& firstAction) {
        const auto program = folder_.filePath(QStringLiteral("program"));
        const auto file = folder_.filePath(QStringLiteral("records"));
        const QStringList script{
            QStringLiteral("#!/bin/sh"),
            QStringLiteral("read -r usage"),
            QStringLiteral("read -r account"),
            QStringLiteral("while [ ! -f '%1' ]; do sleep 0.1; done").arg(file),
            QStringLiteral("cat '%1'").arg(file),
            ending,
            QString()};
        const auto owner = QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner;
        if (!ending.isEmpty() && (!writeFile(QStringLiteral("program"), script.join('\n')) ||
                                  !QFile::setPermissions(program, owner)))
            return false;
        first_action_ = firstAction;
        agent_ = new edi_app::CodexAgent(this);
        using Agent = edi_app::CodexAgent;
        connect(agent_, &Agent::started, this, [this, records] { ask(records); });
        connect(agent_, &Agent::event, this,
                [this](const QString& method, const QJsonObject& params) {
                    add(QStringLiteral("event %1 %2").arg(method, text(params)), false);
                });
        connect(agent_, &Agent::serverRequest, this,
                [this](const QJsonValue& id, const QString& method, const QJsonObject& params) {
                    const auto shown = QStringLiteral("request %1 %2 %3");
                    add(shown.arg(text(id), method, text(params)), false);
                });
        connect(agent_, &Agent::response, this,
                [this](const QString&, const QString& method, QJsonObject envelope) {
                    envelope.remove(QStringLiteral("id"));
                    add(QStringLiteral("reply %1 %2").arg(method, text(envelope)), false);
                });
        connect(agent_, &Agent::failed, this, [this](const QString& explanation) {
            add(QStringLiteral("failed %1").arg(explanation), true);
        });
        return receipt_.observeStart(*agent_, [&] {
            return agent_->start(program, folder_.path(), edi_app::test::assistantStandInEnvironment());
        });
    }

   signals:
    void changed();
};

static void registerAgentOutputPeer() {
    qmlRegisterType<AgentOutputPeer>("AgentOutputReading", 1, 0, "AgentOutputPeer");
}
Q_COREAPP_STARTUP_FUNCTION(registerAgentOutputPeer)
#include "test_agent_output_records.moc"
