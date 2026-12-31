// SPDX-License-Identifier: BSD-3-Clause
// Every end of an assistant turn while a follow-up waits: the follow-up is either sent as a turn
// the panel shows, or reported unsent. It never runs unseen and never ends another turn. The
// expected order on the wire is that of the Agent Client Protocol: one session/prompt per shown
// turn, and a session/cancel only while one is open.
//
// edi_assistant_ui_tests runs these cases after its own.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <memory>
#include <utility>

#include "assistant_runtime_translator.hpp"
#include "copilot_session.hpp"

using namespace edi_app;

namespace {
constexpr int kWait = 20000;  // a start runs four small programs, slow on a loaded machine

// What the panel is told of a conversation, through the assistant's public signals.
class Panel : public QObject {
   public:
    QStringList log, unsent;
    QString thread, turn;

    explicit Panel(AssistantProvider& assistant) : assistant_(assistant) {
        connect(&assistant, &AssistantProvider::response, this,
                [this](const QString& id, const QString&, const QJsonObject& envelope) {
                    answers_.insert(id, envelope);
                });
        connect(&assistant, &AssistantProvider::event, this, &Panel::note);
        connect(&assistant, &AssistantProvider::failed, this, [this] { log.append("failed"); });
    }
    // The answer to one request, or an empty one after the time is over.
    QJsonObject ask(const QString& method, const QJsonObject& params) {
        const auto id = assistant_.request(method, params, {});
        if (id.isEmpty() || !QTest::qWaitFor([&] { return answers_.contains(id); }, kWait))
            return {};
        return answers_.value(id);
    }
    bool open(const QString& workspace) {
        const auto result = ask("thread/start", {{"cwd", workspace}}).value("result").toObject();
        thread = result.value("thread").toObject().value("id").toString();
        return !thread.isEmpty();
    }
    // As the panel sends: a new turn, or a follow-up of the turn that is open.
    bool send(const QString& text) {
        const bool follows = !turn.isEmpty();
        QJsonObject params{{"threadId", thread},
                           {"clientUserMessageId", text},
                           {"input", QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}}}};
        if (follows) params["expectedTurnId"] = turn;
        const auto answer = ask(follows ? "turn/steer" : "turn/start", params);
        return answer.contains("result") &&
               QTest::qWaitFor([&] { return !turn.isEmpty(); }, kWait);
    }
    bool stop() {
        return ask("turn/interrupt", {{"threadId", thread}, {"turnId", turn}}).contains("result");
    }
    qsizetype ends() const { return log.filter(QRegularExpression("^(end|failed)")).size(); }

   private:
    AssistantProvider& assistant_;
    QHash<QString, QJsonObject> answers_;

    void note(const QString& method, const QJsonObject& params) {
        const auto about = params["turn"].toObject();
        if (method == "turn/started") {
            turn = about["id"].toString();
        } else if (method == "turn/completed") {
            turn.clear();
            log.append("end " + about["status"].toString());
        } else if (method == "item/agentMessage/delta") {
            log.append("text " + params["delta"].toString());
        } else if (method == "edi/messages/unsent") {
            for (const auto& id : params["messageIds"].toArray()) unsent.append(id.toString());
        }
    }
};

#if defined(EDI_ASSISTANT_GUARD_PATH) && (defined(Q_OS_LINUX) || defined(Q_OS_MACOS))
// A conversation with an offline Copilot program (held_turns_peer.py), which hands every prompt
// and cancel edi writes to this process and prints what it answers.
class Conversation {
    // Before the assistant, so that they are there until its program has ended.
    QTemporaryDir folder_;
    QTcpServer server_;
    QTcpSocket* program_ = nullptr;
    QList<QJsonValue> prompts_;  // the request ids

   public:
    QStringList wire;  // "prompt <text>" or "cancel", in the order edi wrote them
    std::unique_ptr<AssistantRuntimeTranslator> assistant;
    std::unique_ptr<Panel> panel;

    // Empty when the conversation is open, else what went wrong.
    QString open() {
        if (!folder_.isValid() || !server_.listen(QHostAddress::LocalHost))
            return "no folder or no local server";
        QObject::connect(&server_, &QTcpServer::newConnection, &server_, [this] {
            program_ = server_.nextPendingConnection();
            QObject::connect(program_, &QTcpSocket::readyRead, &server_, [this] { read(); });
        });
        const auto home = folder_.filePath("accounts/one");
        const auto workspace = folder_.filePath("workspace");
        if (!QDir().mkpath(home) || !QDir().mkpath(workspace))
            return "no account or workspace folder";
        if (!write(home + "/fixture-account.txt", "octo-fixture")) return "no account file";
        // edi passes a fixed set of variables on, so the program gets the test's own from this
        // script.
        const auto script = folder_.filePath("program");  // edi keeps a folder "copilot" here
        const auto text =
            QStringLiteral(
                "#!/bin/sh\nexport EDI_PROVIDER_TEST_RECEIPT='%1' EDI_PROVIDER_TEST_GUARD='%2' "
                "EDI_PROVIDER_TEST_PORT='%3'\nexec '%4' -I '%5' copilot \"$@\" 2>>'%6'\n")
                .arg(folder_.filePath("receipt.jsonl"), QStringLiteral(EDI_ASSISTANT_GUARD_PATH),
                     QString::number(server_.serverPort()),
                     QStandardPaths::findExecutable("python3"),
                     QStringLiteral(EDI_SOURCE_DIR
                                    "/tests/fixtures/assistant_providers/held_turns_peer.py"),
                     folder_.filePath("errors.txt"));
        if (!write(script, text) ||
            !QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
            return "no program";
        AssistantRuntimeLaunch launch;
        launch.guard = QStringLiteral(EDI_ASSISTANT_GUARD_PATH);
        launch.account = {AssistantProviderId::Copilot, "one", home, "github.com", "octo-fixture"};
        launch.environment = QProcessEnvironment::systemEnvironment();
        assistant = std::make_unique<AssistantRuntimeTranslator>(
            AssistantProviderId::Copilot,
            std::make_unique<CopilotSession>(folder_.filePath("accounts")), launch);
        panel = std::make_unique<Panel>(*assistant);
        if (!assistant->start(script, workspace) || !panel->open(workspace))
            return "the program did not start: " + errors();
        return {};
    }
    bool written(qsizetype count) {
        return QTest::qWaitFor([&] { return wire.size() >= count; }, kWait);
    }
    bool ended(qsizetype count) {
        return QTest::qWaitFor([&] { return panel->ends() >= count; }, kWait);
    }
    // The program's answer to the n-th prompt.
    void answer(int n, const QString& reason) {
        QJsonObject reply{{"jsonrpc", "2.0"}, {"id", prompts_.value(n)}};
        if (reason == "error")
            reply["error"] = QJsonObject{{"code", -32603}, {"message", "limit reached"}};
        else
            reply["result"] = QJsonObject{{"stopReason", reason}};
        print(reply);
    }
    void text(const QString& value) {
        const QJsonObject content{{"type", "text"}, {"text", value}};
        const QJsonObject update{{"sessionUpdate", "agent_message_chunk"}, {"content", content}};
        print({{"jsonrpc", "2.0"},
               {"method", "session/update"},
               {"params", QJsonObject{{"sessionId", panel->thread}, {"update", update}}}});
    }
    void exit() { program_->write("exit\n"); }

   private:
    static bool write(const QString& path, const QString& text) {
        QFile file(path);
        const auto bytes = text.toUtf8();
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    }
    void print(const QJsonObject& record) {
        program_->write(QJsonDocument(record).toJson(QJsonDocument::Compact) + '\n');
    }
    void read() {
        while (program_->canReadLine()) {
            const auto record = QJsonDocument::fromJson(program_->readLine()).object();
            if (record["method"].toString() == "session/cancel") {
                wire.append("cancel");
                continue;
            }
            prompts_.append(record["id"]);
            // edi writes its own heading first; the message is the last line.
            const auto text = record["params"]["prompt"][0]["text"].toString();
            wire.append("prompt " + text.section('\n', -1));
        }
    }
    QString errors() const {
        QFile file(folder_.filePath("errors.txt"));
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).right(1500)
                                              : QString();
    }
};
#endif

#if defined(EDI_ASSISTANT_GUARD_PATH)
// A runtime without a program: the test says what its turns do. It lists edi's tools through the
// real guard, without which no conversation opens.
class ScriptedSession : public AssistantRuntimeSession {
   public:
    QStringList sent;
    int cancelled = 0;

    ~ScriptedSession() override { end(); }
    bool start(const AssistantRuntimeLaunch& launch) override {
        server_ = launch.toolServer;
        QMetaObject::invokeMethod(this, [this] { emit ready({}, {}, {}); }, Qt::QueuedConnection);
        return true;
    }
    void retire() override { end(); }
    quint64 generation() const noexcept override { return 1; }
    void signIn(const AssistantRuntimeLaunch&) override {}
    void cancelSignIn() override {}
    void answerSignIn(const QString&) override {}
    void signOut(const AssistantRuntimeLaunch&) override {}
    void openThread(const QString&, const QString&, const QString&) override {
        auto environment = QProcessEnvironment::systemEnvironment();
        const auto given = server_["env"].toObject();
        for (auto it = given.begin(); it != given.end(); ++it)
            environment.insert(it.key(), it->toString());
        QStringList arguments;
        for (const auto& argument : server_["args"].toArray())
            arguments.append(argument.toString());
        bridge_.setProcessEnvironment(environment);
        bridge_.start(server_["command"].toString(), arguments);
        tell({{"id", 1},
              {"method", "initialize"},
              {"params", QJsonObject{{"protocolVersion", "2025-11-25"},
                                     {"capabilities", QJsonObject{}},
                                     {"clientInfo", QJsonObject{{"name", "offline-test"},
                                                                {"version", "1.0"}}}}}});
        tell({{"method", "notifications/initialized"}});
        tell({{"id", 2}, {"method", "tools/list"}, {"params", QJsonObject{}}});
        emit threadOpened("thread");
    }
    void sendMessage(const QString&, const QString&, const QString& text) override {
        sent.append(text);
    }
    void cancelTurn(const QString&) override { ++cancelled; }
    void selectModel(const QString&, const QString&, const QString&) override {}
    bool reportsUsage() const noexcept override { return false; }

   private:
    QJsonObject server_;
    QProcess bridge_;

    void tell(QJsonObject record) {
        record["jsonrpc"] = "2.0";
        bridge_.write(QJsonDocument(record).toJson(QJsonDocument::Compact) + '\n');
    }
    void end() {
        if (bridge_.state() == QProcess::NotRunning) return;
        bridge_.kill();
        bridge_.waitForFinished();
    }
};
#endif
}  // namespace

class CopilotFollowUpTests : public QObject {
    Q_OBJECT
   private slots:
#if defined(EDI_ASSISTANT_GUARD_PATH) && (defined(Q_OS_LINUX) || defined(Q_OS_MACOS))
    void init() {
        const QString test = QTest::currentTestFunction();
        if (test != "aRefusedTurnEndsNoOtherTurn" &&
            QStandardPaths::findExecutable("python3").isEmpty())
            QSKIP("The offline Copilot program needs python3");
    }
    void aFailedTurnReturnsItsFollowUps_data() {
        QTest::addColumn<QString>("reason");
        QTest::newRow("an error") << "error";
        QTest::newRow("a refusal") << "refusal";
    }
    void aFailedTurnReturnsItsFollowUps() {
        QFETCH(QString, reason);
        Conversation talk;
        const auto problem = talk.open();
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        for (const auto* text : {"one", "two", "three"})
            QVERIFY2(talk.panel->send(text), "edi takes each message");
        QVERIFY2(talk.written(1), "The first message is sent");
        talk.answer(0, reason);
        QVERIFY2(talk.ended(1), "The panel sees the turn end");
        QVERIFY2((talk.panel->unsent == QStringList{"two", "three"}),
                 "Both waiting messages go back to the user");
        QVERIFY2(talk.panel->send("four"), "The user can send again");
        QVERIFY2(talk.written(2), "The next message is sent");
        talk.text("answer four");
        talk.answer(1, "end_turn");
        QVERIFY2(talk.ended(2), "The panel sees the next turn end");
        // No message that was given back is sent after all.
        QCOMPARE(talk.wire, (QStringList{"prompt one", "prompt four"}));
        QCOMPARE(talk.panel->log,
                 (QStringList{"end failed", "text answer four", "end completed"}));
    }
    void aCompletedTurnGoesOnWithItsFollowUp() {
        Conversation talk;
        const auto problem = talk.open();
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        for (const auto* text : {"one", "two"})
            QVERIFY2(talk.panel->send(text), "edi takes each message");
        QVERIFY2(talk.written(1), "The first message is sent");
        talk.answer(0, "end_turn");
        QVERIFY2(talk.written(2), "The follow-up is sent once the first message is answered");
        talk.text("answer two");
        talk.answer(1, "end_turn");
        QVERIFY2(talk.ended(1), "The panel sees one turn end");
        QCOMPARE(talk.wire, (QStringList{"prompt one", "prompt two"}));
        QCOMPARE(talk.panel->log, (QStringList{"text answer two", "end completed"}));
        QVERIFY2(talk.panel->unsent.isEmpty(), "A message that was sent is not given back");
    }
    void aStoppedTurnReturnsItsFollowUp_data() {
        QTest::addColumn<QString>("reason");
        QTest::newRow("answered as cancelled") << "cancelled";
        QTest::newRow("crossed by the turn's own end") << "end_turn";
    }
    void aStoppedTurnReturnsItsFollowUp() {
        QFETCH(QString, reason);
        Conversation talk;
        const auto problem = talk.open();
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        for (const auto* text : {"one", "two"})
            QVERIFY2(talk.panel->send(text), "edi takes each message");
        QVERIFY2(talk.written(1), "The first message is sent");
        QVERIFY2(talk.panel->stop(), "edi takes the Stop");
        QVERIFY2(talk.written(2), "The Stop is sent");
        talk.answer(0, reason);
        QVERIFY2(talk.ended(1), "The panel sees the stopped turn end");
        QCOMPARE(talk.panel->unsent, QStringList{"two"});
        QVERIFY2(talk.panel->send("three"), "The user can send again");
        QVERIFY2(talk.written(3), "The next message is sent");
        talk.answer(1, "end_turn");
        QVERIFY2(talk.ended(2), "The panel sees the next turn end");
        QCOMPARE(talk.wire, (QStringList{"prompt one", "cancel", "prompt three"}));
        QCOMPARE(talk.panel->log.last(), QString("end completed"));
    }
    void aProgramThatDiesReturnsTheFollowUp() {
        Conversation talk;
        const auto problem = talk.open();
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        for (const auto* text : {"one", "two"})
            QVERIFY2(talk.panel->send(text), "edi takes each message");
        QVERIFY2(talk.written(1), "The first message is sent");
        talk.exit();
        QVERIFY2(QTest::qWaitFor([&] { return talk.panel->log.contains("failed"); }, kWait),
                 "The panel is told that the assistant stopped");
        QCOMPARE(talk.panel->unsent, QStringList{"two"});
    }
    void aFailedFollowUpReturnsTheOneBehindIt() {
        Conversation talk;
        const auto problem = talk.open();
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        for (const auto* text : {"one", "two", "three"})
            QVERIFY2(talk.panel->send(text), "edi takes each message");
        QVERIFY2(talk.written(1), "The first message is sent");
        talk.answer(0, "end_turn");
        QVERIFY2(talk.written(2), "The first follow-up is sent");
        talk.answer(1, "error");
        QVERIFY2(talk.ended(1), "The panel sees the turn end");
        QCOMPARE(talk.panel->unsent, QStringList{"three"});
        QVERIFY2(talk.panel->send("four"), "The user can send again");
        QVERIFY2(talk.written(3), "The next message is sent");
        QCOMPARE(talk.wire, (QStringList{"prompt one", "prompt two", "prompt four"}));
    }
#endif
#if defined(EDI_ASSISTANT_GUARD_PATH)
    // A turn the runtime began by itself is refused. Its end comes while the user's next turn
    // waits for the runtime.
    void aRefusedTurnEndsNoOtherTurn() {
        QTemporaryDir workspace;
        auto owned = std::make_unique<ScriptedSession>();
        auto* session = owned.get();
        AssistantRuntimeLaunch launch;
        launch.guard = QStringLiteral(EDI_ASSISTANT_GUARD_PATH);
        AssistantRuntimeTranslator assistant(AssistantProviderId::Claude, std::move(owned),
                                             launch);
        Panel panel(assistant);
        QVERIFY2(assistant.start(launch.guard, workspace.path()), "The assistant starts");
        QVERIFY2(panel.open(workspace.path()), "The conversation opens");
        emit session->turnStarted("thread", "unasked");
        QCOMPARE(session->cancelled, 1);
        QVERIFY2(panel.send("one"), "edi takes the user's message");
        QCOMPARE(session->sent, QStringList{"one"});
        emit session->turnFinished("thread", "unasked", "interrupted", {});
        emit session->turnStarted("thread", "asked");
        emit session->turnFinished("thread", "asked", "completed", {});
        QVERIFY2(QTest::qWaitFor([&] { return panel.ends() > 0; }, kWait),
                 "The panel sees the user's turn end");
        QCOMPARE(panel.log, QStringList{"end completed"});
    }
#endif
};

int copilot_follow_up_tests(int argc, char** argv) {
    CopilotFollowUpTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "copilot_follow_up_tests.moc"
