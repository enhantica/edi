// SPDX-License-Identifier: BSD-3-Clause
#include "edi/research.hpp"
#include "edi/version.hpp"
#include <filesystem>
#include <QtTest/QtTest>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSemaphore>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QDesktopServices>
#include <QMetaMethod>
#include <QProcess>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QCryptographicHash>
#include <QClipboard>
#include <QGuiApplication>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <csignal>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <numbers>
#include "edi/display.hpp"
#include "edi/project_archive.hpp"
#ifndef __EMSCRIPTEN__
#include "codex_agent.hpp"
#include "claude_session.hpp"
#include "assistant_native_tools.hpp"
#include "assistant_accounts.hpp"
#include "assistant_providers.hpp"
#include "copilot_session.hpp"
#include "assistant_runtime_config.hpp"
#endif
#include "edi/categories.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"
#include "edi/symmetry.hpp"
#include "fit_view_model.hpp"
#include <QtQml/qqmlextensionplugin.h>
#include "assistant_view_model.hpp"
#include "engine_setup.hpp"
#include "neutral_formats.hpp"
#include "session.hpp"
#include "assistant_test_settings.hpp"
#include "assistant_widget_input.hpp"
#include "row_table_model.hpp"
#include "project_view_model.hpp"
#include "block_text.hpp"
#include "load_wait.hpp"
#include "run_log.hpp"
#include "online_search.hpp"
#include "speech_recogniser.hpp"
#include "voice_input.hpp"
#include "parameter_item.hpp"
#if defined(Q_OS_UNIX)
#include "assistant_file_primitives.hpp"
#include <sys/stat.h>
#include <sys/xattr.h>
#endif
#if defined(Q_OS_LINUX)
#include <cerrno>
#include <sys/inotify.h>
#include <unistd.h>
#endif

// The answers the question cards are given, as the dictionary names them.
static QString neutronLabel() {
    return QString::fromStdString(edi::option_label("experiment_type.radiation_probe", "neutron"));
}
static QString powderLabel() { return QString::fromStdString(edi::option_label("experiment_type.sample_form", "powder")); }
#ifndef __EMSCRIPTEN__  // the browser build runs none of the tests that ask for it
static QString wavelengthLabel() { return QString::fromStdString(edi::label("instrument.setup_wavelength")); }
#endif

// Keeps what a retried check found, for the steps after it, without an assignment inside the check.
template <class T, class U>
bool take(T*& slot, U* found) {
    slot = found;
    return found != nullptr;
}
Q_IMPORT_QML_PLUGIN(edi_appPlugin)

#ifndef __EMSCRIPTEN__
// An authored local peer delivers one requested tool call through the real assistant transport.
// It has no provider connection and never performs an application edit itself.
static int assistantToolPeer() {
    using Object = QJsonObject;
    const auto write = [](const Object& row) {
        std::cout << QJsonDocument(row).toJson(QJsonDocument::Compact).toStdString() << '\n' << std::flush;
    };
    const auto event = [&](const QString& method, const Object& params) {
        write({{"method", method}, {"params", params}});
    };
    Object policy, item;
    bool held = false;  // the last card's answers were read and are held unacknowledged
    const auto sequence = QJsonDocument::fromJson(qgetenv("EDI_UI_TOOL_SEQUENCE")).array();
    // EDI_UI_REPLIES: whole replies by method, {"result": ...} or {"error": ...}, sent in place of this peer's own.
    const auto replies = QJsonDocument::fromJson(qgetenv("EDI_UI_REPLIES")).object();
    // EDI_UI_TURN_END: every turn ends at once with this status and error, without a tool call.
    const auto turnEnd = QJsonDocument::fromJson(qgetenv("EDI_UI_TURN_END")).object();
    qsizetype step = 0;
    int turnCount = 0;  // a later turn of the same conversation gets ids of its own, as a real provider's
    QString turnId = QStringLiteral("load-turn");
    int threadCount = 0;  // and a later conversation an id of its own
    QString threadId = QStringLiteral("load-thread");
    const auto issue = [&] {
        const auto specification = sequence.isEmpty() ? Object{} : sequence.at(step).toObject();
        const auto tool = specification.value("tool").toString(qEnvironmentVariable("EDI_UI_TOOL", "load_data"));
        const auto arguments = sequence.isEmpty() ? QJsonDocument::fromJson(qgetenv("EDI_UI_LOAD_ARGUMENTS")).object()
                                                  : specification.value("arguments").toObject();
        const auto identity = (sequence.isEmpty() ? QStringLiteral("load-item") : QStringLiteral("load-item-%1").arg(step)) +
                              (turnCount > 1 ? QStringLiteral("-t%1").arg(turnCount) : QString());
        const auto rpc = sequence.isEmpty() ? QStringLiteral("load-call") : QStringLiteral("load-call-%1").arg(step);
        item = {{"id", identity}, {"type", "dynamicToolCall"}, {"tool", tool},
            {"arguments", arguments}, {"status", "inProgress"}};
        event("item/started", {{"threadId", threadId}, {"turnId", turnId}, {"item", item}});
        if (tool == "request_user_input") {
            write({{"id", rpc}, {"method", "item/tool/requestUserInput"}, {"params", Object{
                {"threadId", threadId}, {"turnId", turnId}, {"itemId", identity},
                {"questions", arguments.value("questions")}, {"isBlocking", true}, {"autoResolutionMs", QJsonValue::Null}}}});
            return;
        }
        write({{"id", rpc}, {"method", "item/tool/call"},
            {"params", Object{{"threadId", threadId}, {"turnId", turnId}, {"callId", identity},
                {"tool", tool}, {"arguments", specification.contains("called") ? specification.value("called") : QJsonValue(arguments)}}}});
    };
    for (std::string line; std::getline(std::cin, line);) {
        const auto request = QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
        const auto method = request.value("method").toString();
        const auto params = request.value("params").toObject();
        if (method.isEmpty()) {
            const auto rpc = sequence.isEmpty() ? QStringLiteral("load-call") : QStringLiteral("load-call-%1").arg(step);
            if (request.value("id") != rpc) continue;
            item["status"] = "completed";
            const auto result = request.value("result").toObject();
            // EDI_UI_RECORD_RESULTS: what each tool call answered, one JSON line each, as the provider receives it.
            if (qEnvironmentVariableIsSet("EDI_UI_RECORD_RESULTS")) {
                QFile results(qEnvironmentVariable("EDI_UI_POLICY_RECEIPT") + ".results");
                if (!results.open(QIODevice::Append)) return 1;
                results.write(result.value("contentItems").toArray().at(0).toObject().value("text").toString().toUtf8() + '\n');
            }
            if (item.value("tool") == "request_user_input") {
                QFile answer(qEnvironmentVariable("EDI_UI_POLICY_RECEIPT") + ".answer");
                if (!answer.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 1;
                answer.write(QJsonDocument(result).toJson(QJsonDocument::Compact));
                answer.close();
                // EDI_UI_HOLD_LAST_RECEIPT: the last card's answers are read and never acknowledged; a resolution of
                // another request arrives instead, then a usage update whose read marks that edi has seen both.
                if (step + 1 == sequence.size() && qEnvironmentVariableIsSet("EDI_UI_HOLD_LAST_RECEIPT")) {
                    held = true;
                    event("serverRequest/resolved", {{"threadId", threadId}, {"requestId", "another-request"}});
                    event("account/rateLimits/updated", {{"rateLimits", Object{}}});
                    continue;
                }
                // As Codex does on taking the response: the acknowledgement edi waits for before the card ends.
                event("serverRequest/resolved", {{"threadId", threadId}, {"requestId", rpc}});
                item["success"] = result.contains("answers");
                item["contentItems"] = QJsonArray{};
            } else {
                item["success"] = result.value("success");
                item["contentItems"] = result.value("contentItems");
            }
            event("item/completed", {{"threadId", threadId}, {"turnId", turnId}, {"item", item}});
            if (++step < sequence.size()) { issue(); continue; }
            event("turn/completed", {{"threadId", threadId}, {"turn", Object{{"id", turnId}, {"status", "completed"}, {"error", QJsonValue::Null}}}});
            continue;
        }
        if (!request.contains("id")) continue;
        if (replies.contains(method)) {
            auto reply = replies.value(method).toObject();
            reply["id"] = request.value("id");
            write(reply);
            continue;
        }
        Object result;
        if (method == "account/read")
            result = {{"account", Object{{"type", "chatgpt"}, {"email", "ui@example.invalid"}, {"planType", "plus"}}}, {"requiresOpenaiAuth", false}};
        else if (method == "model/list")
            result = {{"data", QJsonArray{Object{{"id", "gpt-6-luna"}, {"model", "gpt-6-luna"}, {"displayName", "Local UI peer"},
                {"hidden", false}, {"defaultReasoningEffort", "medium"},
                {"supportedReasoningEfforts", QJsonArray{Object{{"reasoningEffort", "medium"}}}}}}}, {"nextCursor", QJsonValue::Null}};
        else if (method == "skills/list") {
            QJsonArray skills;
            const auto folders = params.value("cwds").toArray();
            if (!folders.isEmpty()) {
                const QString folder = folders.first().toString();
                const QDir root(folder + "/.agents/skills");
                for (const auto& name : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
                    skills.append(Object{{"name", name}, {"path", root.filePath(name + "/SKILL.md")}, {"enabled", true}});
                result = {{"data", QJsonArray{Object{{"cwd", folder}, {"skills", skills}, {"errors", QJsonArray{}}}}}};
            }
        } else if (method == "thread/read" && qEnvironmentVariableIsSet("EDI_UI_RESUMABLE")) {
            // EDI_UI_RESUMABLE: this peer confirms edi's own conversation, so an automatic reopen succeeds.
            result = {{"thread", Object{{"id", params.value("threadId")}, {"originator", "edi"}, {"updatedAt", 1764000000},
                {"status", Object{{"type", "idle"}}}}}};
        } else if (method == "thread/start" || method == "thread/resume") {
            if (method == "thread/start" && ++threadCount > 1) threadId = QStringLiteral("load-thread-%1").arg(threadCount);
            const auto receipt = qEnvironmentVariable("EDI_UI_POLICY_RECEIPT");
            // With EDI_UI_RECORD_RESULTS, one line per conversation started.
            if (qEnvironmentVariableIsSet("EDI_UI_RECORD_RESULTS") && method == "thread/start") {
                QFile threads(receipt + ".threads");
                if (!threads.open(QIODevice::Append)) return 1;
                threads.write(method.toUtf8() + '\n');
            }
            if (!receipt.isEmpty() && method == "thread/start") {
                QFile file(receipt);
                if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 1;
                file.write((params.value("baseInstructions").toString() + params.value("developerInstructions").toString()).toUtf8());
            }
            const auto effort = params.value("config").toObject().value("model_reasoning_effort");
            const auto tools = params.value("dynamicTools").toArray();
            QJsonArray advertised;
            for (const auto& value : tools) {
                const auto tool = value.toObject();
                advertised.append(Object{{"type", "function"}, {"name", tool.value("name")}, {"parameters", tool.value("inputSchema")}});
            }
            policy = {{"schema", "edi.runtime-policy/1"}, {"flavour", "edi-app-server/1"},
                {"upstreamVersion", EDI_CODEX_RUNTIME_VERSION}, {"upstreamCommit", "092d3acd6bec3e3a14bdc7e7a2810ab628ab759d"},
                {"sourcePatchSha256", edi_app::CodexAgent::policyPatch()}, {"threadId", threadId}, {"turnId", QJsonValue::Null},
                {"isolation", "isolated"}, {"toolMode", "direct"}, {"sandbox", "readOnly"}, {"approvalPolicy", "never"},
                {"modelNetwork", false}, {"requestedTools", tools}, {"advertisedTools", advertised}, {"dispatchEqualsAdvertisement", true},
                {"model", params.value("model")}, {"reasoningEffort", effort}};
            Object thread{{"id", threadId}, {"ephemeral", false}};
            // EDI_UI_OWNED_THREADS: the conversation is edi's own, as the runtime records it, so it can be archived.
            if (qEnvironmentVariableIsSet("EDI_UI_OWNED_THREADS")) {
                thread["originator"] = "edi";
                thread["updatedAt"] = 1764000000;
            }
            result = {{"thread", thread}, {"cwd", params.value("cwd")},
                {"modelProvider", "openai"}, {"model", params.value("model")}, {"reasoningEffort", effort},
                {"approvalPolicy", "never"}, {"approvalsReviewer", "user"},
                {"sandbox", Object{{"type", "readOnly"}, {"networkAccess", false}}}, {"ediPolicy", policy}};
        } else if (method == "turn/start") {
            if (qEnvironmentVariableIsSet("EDI_UI_RECORD_RESULTS")) {
                QFile turn(qEnvironmentVariable("EDI_UI_POLICY_RECEIPT") + ".turn");
                if (!turn.open(QIODevice::WriteOnly)) return 1;
                turn.write(QJsonDocument(params).toJson(QJsonDocument::Compact));
                QFile turns(qEnvironmentVariable("EDI_UI_POLICY_RECEIPT") + ".turns");
                if (!turns.open(QIODevice::Append)) return 1;
                turns.write(QJsonDocument(params).toJson(QJsonDocument::Compact) + '\n');
            }
            ++turnCount;
            turnId = turnCount > 1 ? QStringLiteral("load-turn-t%1").arg(turnCount) : QStringLiteral("load-turn");
            policy["turnId"] = turnId;
            result = {{"turn", Object{{"id", turnId}, {"status", "inProgress"}}}, {"ediPolicy", policy}};
        } else if (method == "thread/list") result = {{"data", QJsonArray{}}, {"nextCursor", QJsonValue::Null}};
        // A reopened conversation's history: this peer keeps none, so one empty page.
        else if (method == "thread/items/list") {
            result = {{"data", QJsonArray{}}, {"nextCursor", QJsonValue::Null}};
            QFile asked(qEnvironmentVariable("EDI_UI_POLICY_RECEIPT") + ".history");
            if (!asked.open(QIODevice::WriteOnly)) qWarning("The history marker could not be written");
        }
        // With EDI_UI_RECORD_RESULTS, the names edi gives its conversation, one a line.
        else if (method == "thread/name/set" && qEnvironmentVariableIsSet("EDI_UI_RECORD_RESULTS")) {
            QFile names(qEnvironmentVariable("EDI_UI_POLICY_RECEIPT") + ".names");
            if (!names.open(QIODevice::Append)) return 1;
            names.write(params.value("name").toString().toUtf8() + '\n');
        }
        else if (method == "account/rateLimits/read") {
            result = {{"rateLimits", QJsonValue::Null}};
            if (held) {
                QFile seen(qEnvironmentVariable("EDI_UI_POLICY_RECEIPT") + ".held-seen");
                if (!seen.open(QIODevice::WriteOnly)) qWarning("The held-seen marker could not be written");
            }
        }
        write({{"id", request.value("id")}, {"result", result}});
        if (method == "turn/start") {
            event("turn/started", {{"threadId", threadId}, {"turn", Object{{"id", turnId}, {"status", "inProgress"}}}});
            if (!turnEnd.isEmpty()) {
                auto turn = turnEnd;
                turn["id"] = turnId;
                event("turn/completed", {{"threadId", threadId}, {"turn", turn}});
                continue;
            }
            step = 0;
            issue();
        }
    }
    return 0;
}

namespace {
QQuickItem* namedItem(QQuickItem* item, const QString& name) {
    if (!item || item->objectName() == name) return item;
    for (auto* child : item->childItems())
        if (auto* match = namedItem(child, name)) return match;
    return nullptr;
}

// Every item of that name under `item`. A Repeater's items are its parent's visual children, not QObject children.
void namedItems(QQuickItem* item, const QString& name, QList<QQuickItem*>& found) {
    if (item->objectName() == name) found.append(item);
    for (auto* child : item->childItems())
        namedItems(child, name, found);
}

// The tooltip gui-components' ToolButton shows on hover: its child with `requested` and `text`.
QObject* hoverToolTip(QObject* control) {
    for (auto* child : control->findChildren<QObject*>()) {
        const auto* meta = child->metaObject();
        if (meta->indexOfProperty("requested") >= 0 && meta->indexOfProperty("text") >= 0) return child;
    }
    return nullptr;
}

// The object behind `control`'s Accessible attached properties.
QObject* accessibleOf(QObject* control) {
    for (auto* child : control->findChildren<QObject*>(Qt::FindDirectChildrenOnly))
        if (QByteArray(child->metaObject()->className()) == "QQuickAccessibleAttached") return child;
    return nullptr;
}

QRectF sceneBox(const QQuickItem& item) {
    return item.mapRectToScene(QRectF(0, 0, item.width(), item.height()));
}

// Owner's limits for a stuck control and all controls of one shown item.
constexpr int shownControlLimit = 10000;
constexpr int shownItemLimit = 45000;
constexpr int shownObservationMargin = 750;

// The speech detector `pixi run voice-models --test` stages; voice input needs it beside the model.
QString stagedDetector() {
    const auto chosen = qEnvironmentVariable("EDI_VOICE_TEST_DETECTOR");
    return chosen.isEmpty() ? QStringLiteral(EDI_SOURCE_DIR "/build/voice-models/ggml-silero-v6.2.0.bin") : chosen;
}

QString fileText(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString{};
}

bool copyEditableProject(const QDir& copy) {
    const QDir fixture(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/e04_t1/editable-project"));
    for (const auto* relative : {"project.edi", "analysis/analysis.edi", "experiments/hrpt.edi", "structures/lbco.edi"}) {
        const auto name = QString::fromLatin1(relative);
        const auto path = copy.filePath(name);
        if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !QFile::copy(fixture.filePath(name), path)) return false;
    }
    return true;
}

QStringList assistantErrors(edi_app::RunLog& log) {
    QStringList errors;
    for (const auto& line : log.logText().split('\n'))
        if (line.contains("ERROR") && line.contains("assistant:")) errors.append(line);
    return errors;
}

auto offlinePeer(const QJsonArray& sequence, const QString& receipt = {}) {
    const QList<QPair<QByteArray, QByteArray>> values{
        {"EDI_CODEX_DEVELOPMENT_EXECUTABLE", QCoreApplication::applicationFilePath().toUtf8()},
        {"EDI_UI_TOOL_SEQUENCE", QJsonDocument(sequence).toJson(QJsonDocument::Compact)},
        {"EDI_UI_POLICY_RECEIPT", receipt.toUtf8()},
    };
    QList<QPair<QByteArray, QByteArray>> originals;
    for (const auto& [name, value] : values) {
        originals.append(qMakePair(name, qgetenv(name.constData())));
        qputenv(name.constData(), value);
    }
    return qScopeGuard([originals] {
        for (const auto& [name, value] : originals) {
            if (value.isNull()) qunsetenv(name.constData());
            else qputenv(name.constData(), value);
        }
    });
}

// Observe and retain Qt's delivered events, including their original device and timestamp.
// A later copy with a new device would be a new manual click and prove nothing about retirement.
class HeldAssistantPress : public QObject {
public:
    QPointer<QQuickItem> target;
    std::unique_ptr<QMouseEvent> press, release;
    QElapsedTimer sincePress;

    bool eventFilter(QObject*, QEvent* event) override {
        if (!target || (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseButtonRelease))
            return false;
        const auto* mouse = static_cast<const QMouseEvent*>(event);
        if (mouse->pointingDevice()->name() != QStringLiteral("EDI assistant input") ||
            !sceneBox(*target).contains(mouse->scenePosition())) return false;
        if (event->type() == QEvent::MouseButtonPress && !press) {
            sincePress.start();
            press.reset(mouse->clone());
        }
        if (event->type() == QEvent::MouseButtonRelease && press && !release) release.reset(mouse->clone());
        return false;
    }
};
}  // namespace

#endif

class WorkingAssistant : public edi_app::AssistantViewModel {
    Q_OBJECT
    Q_PROPERTY(QString state READ fixtureState NOTIFY fixtureStateChanged)
public:
    QString fixtureState() const { return state_; }
    void setFixtureState(const QString& value) { state_ = value; emit fixtureStateChanged(); }
signals:
    void fixtureStateChanged();
private:
    QString state_ = "idle";
};

#ifndef __EMSCRIPTEN__
// Catches the pages the app opens in the browser (QDesktopServices), so a sign-in's page is checked, not opened.
class SignInUrlCatcher : public QObject {
    Q_OBJECT
public:
    QList<QUrl> urls;
public slots:
    void openUrl(const QUrl& url) { urls.append(url); }
};

// Calls onHit for every signal connected to hit().
class SignalTap : public QObject {
    Q_OBJECT
public:
    std::function<void()> onHit;
public slots:
    void hit() {
        if (onHit) onHit();
    }
};

class AssistantProviderProbe : public QObject {
    Q_OBJECT
private slots:
    void claudeSignIn() {
        const auto home = qEnvironmentVariable("EDI_PROVIDER_TEST_LOGIN_HOME");
        QFile identity(home + "/fixture-account.txt");
        QVERIFY2(identity.open(QIODevice::WriteOnly), "Prepare the offline login's own config home");
        identity.close();

        edi_app::ClaudeSession runtime;
        edi_app::AssistantRuntimeLaunch launch;
        launch.executable = qEnvironmentVariable("EDI_PROVIDER_TEST_LOGIN_EXECUTABLE");
        launch.account.home = home;
        launch.environment = QProcessEnvironment::systemEnvironment();
        QSignalSpy opened(&runtime, &edi_app::AssistantRuntimeSession::signInOpened);
        QSignalSpy finished(&runtime, &edi_app::AssistantRuntimeSession::signInFinished);
        runtime.signIn(launch);
        QTRY_VERIFY2_WITH_TIMEOUT(std::any_of(opened.cbegin(), opened.cend(), [](const auto& event) {
            return event.at(0) == QString("https://claude.ai/oauth/authorize") &&
                event.at(2) == QString("Paste the sign-in code") && event.at(3).toBool();
        }), "The real login process must publish its browser and callback prompt", 3000);
        QPointer<QProcess> login = runtime.findChild<QProcess*>();
        QVERIFY2(login && login->state() == QProcess::Running && finished.isEmpty(),
                 "The original process must remain alive while the fixture withholds the callback");
        if (qEnvironmentVariableIsSet("EDI_PROVIDER_TEST_CANCEL_LOGIN")) {
            runtime.cancelSignIn();
            QTRY_VERIFY2_WITH_TIMEOUT(login.isNull(), "Cancel must stop and dispose of the login child", 3000);
            QCOMPARE(finished.size(), 1);
            QVERIFY2(!finished.at(0).at(0).toBool() &&
                     finished.at(0).at(1).toString().contains("cancelled", Qt::CaseInsensitive),
                     "Cancel must report one unsuccessful login without waiting for the callback");
            return;
        }
        // Deliver any login deadline as Qt would, without waiting minutes for wall time.
        for (auto* timer : login->findChildren<QTimer*>()) {
            if (!timer->isActive()) continue;
            QTimerEvent elapsed(timer->timerId());
            QCoreApplication::sendEvent(timer, &elapsed);
        }
        QVERIFY2(login && login->state() == QProcess::Running && finished.isEmpty(),
                 "The original login process must survive its former deadline");
        runtime.answerSignIn("offline-fixture-code");
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
        QVERIFY2(finished.at(0).at(0).toBool() && finished.at(0).at(1).toString().isEmpty(),
                 "The delayed callback must finish the same login successfully");
        QTRY_VERIFY2_WITH_TIMEOUT(login.isNull(), "The successful login must dispose of its child", 3000);
    }

    void accountTurn() {
        edi_app::use_fresh_settings();
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QFile fixture(qEnvironmentVariable("EDI_PROVIDER_TEST_CASE"));
        QVERIFY2(fixture.open(QIODevice::ReadOnly), "The provider probe needs an isolated account case");
        const auto test = QJsonDocument::fromJson(fixture.readAll()).object();
        QSettings settings(edi_app::settings_file_path(), QSettings::IniFormat);
        const auto provider = test.value("provider").toString();
        const auto scenario = test.value("scenario").toString();
        auto account = test.value("account").toObject();
        const auto id = account.value("id").toString();
        const auto otherLogin = test.value("otherLogin").toString();
        const auto accountParent = edi_app::app_local_data_location()
            + "/assistant/accounts/" + provider + "/";
        const auto home = accountParent + id;
        QVERIFY2(QDir().mkpath(home), "Each selected account needs its own config home");
        QVERIFY2(QFile::setPermissions(home, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                      QFileDevice::ExeOwner), "The fixture must have an owner-only account home");
        account.insert("home", home);
        QFile identity(home + "/fixture-account.txt");
        QVERIFY2(identity.open(QIODevice::WriteOnly), "Set the identity returned by the offline runtime");
        identity.write(test.value("runtimeEmail").toString().toUtf8());
        identity.close();
        QFile credential(home + "/.credentials.json");
        QVERIFY2(credential.open(QIODevice::WriteOnly), "Plant a credential file that edi must leave alone");
        credential.write("{\"fixture\": \"private account sentinel\"}");
        credential.close();
        // Copilot's config.json, where the CLI keeps a plain-text token when no keychain exists: edi never opens it.
        QFile copilotConfig(home + "/config.json");
        if (provider == "copilot") {
            QVERIFY2(copilotConfig.open(QIODevice::WriteOnly), "Plant Copilot's credential fallback file");
            copilotConfig.write("{\"fixture\": \"private copilot token sentinel\"}");
            copilotConfig.close();
        }
#if defined(Q_OS_LINUX)
        const int watcher = ::inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
        QVERIFY2(watcher >= 0, "The credential test needs a real file-access observer");
        const auto closeWatcher = qScopeGuard([&] { ::close(watcher); });
        QVERIFY2(::inotify_add_watch(watcher, QFile::encodeName(credential.fileName()).constData(),
                                  IN_OPEN | IN_ACCESS | IN_MODIFY | IN_MOVE_SELF | IN_DELETE_SELF) >= 0,
                 "The credential observer must watch the planted file");
        if (provider == "copilot")
            QVERIFY2(::inotify_add_watch(watcher, QFile::encodeName(copilotConfig.fileName()).constData(),
                                         IN_OPEN | IN_ACCESS | IN_MODIFY | IN_MOVE_SELF | IN_DELETE_SELF) >= 0,
                     "The credential observer must watch Copilot's config.json");
        char activity[1024];
        QVERIFY2(credential.open(QIODevice::ReadOnly), "Prove the credential observer detects a read");
        credential.read(1);
        credential.close();
        QVERIFY2(::read(watcher, activity, sizeof(activity)) > 0,
                 "An actual open and read must reach the observer");
#endif
        auto other = account;
        const auto otherId = test.value("otherId").toString();
        const auto otherHome = accountParent + otherId;
        other.insert("id", otherId);
        other.insert("email", otherLogin);
        other.insert("home", otherHome);
        QVERIFY2(QDir().mkpath(otherHome), "The other signed-in account must have a separate home");
        QFile otherIdentity(otherHome + "/fixture-account.txt");
        QVERIFY2(otherIdentity.open(QIODevice::WriteOnly), "Set the other account's offline identity");
        otherIdentity.write(otherLogin.toUtf8());
        otherIdentity.close();
        const auto key = "Assistant/Providers/" + provider;
        settings.setValue(key + "/accounts",
                          QJsonDocument(QJsonObject{{"version", 1}, {"accounts", QJsonArray{other, account}}})
                              .toJson(QJsonDocument::Compact));
        settings.setValue("Assistant/activeAccount", provider + "/" + id);
        if (scenario == "copilot-partial-catalogue")
            settings.setValue(key + "/Accounts/" + QString::fromLatin1(id.toUtf8().toHex()) + "/selection",
                              QStringList{"unlisted-model", "high"});
        const auto foreignThread = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QJsonObject foreign{
            {"thread", foreignThread}, {"originator", "edi"}, {"account", otherId},
            {"provider", provider}, {"title", "Other account conversation"}};
        settings.setValue(key + "/sessions",
                          QJsonDocument(QJsonObject{{"version", 1}, {"threads", QJsonObject{{foreignThread, foreign}}}})
                              .toJson(QJsonDocument::Compact));
        settings.sync();
        QVERIFY2(settings.status() == QSettings::NoError, "The account fixture must reach the settings store");

        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY2(session, "The probe must reach the application's normal desktop session");
        auto* assistant = session->assistant();
        QStringList available;
        QStringList offered;
        for (const auto& entry : assistant->providers()) {
            offered.append(entry.provider);
            if (entry.installed) available.append(entry.provider);
        }
        offered.sort();
        QVERIFY2((offered == QStringList{"chatgpt", "claude", "copilot"}),
                 "The Account dialog must get one availability record for each provider");
        QVERIFY2((available == QStringList{provider}),
                 "An installed runtime must be usable without enabling the other providers");
        assistant->switchAccount(provider, id);
        QVERIFY2(assistant->activeProvider().provider == provider,
                 "The connection offer must use the installed provider the user selected");
        // The owner's order (attach-after-connect): connect with nothing attached and no project, then attach
        // files and send them in the first turn.
        const bool refuseOpen = scenario == "refused-open";
        const bool checkSendApproval = scenario == "copilot-personal-send" || scenario == "copilot-work-send";
        const bool attachLater = scenario == "attach-after-connect" || refuseOpen || checkSendApproval;
        QScopedPointer<QObject> workAccountWindow;
        if (checkSendApproval) {
            QQmlComponent component(&engine);
            component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
            workAccountWindow.reset(component.create());
            auto* window = qobject_cast<QQuickWindow*>(workAccountWindow.data());
            QVERIFY2(window, qPrintable(component.errorString()));
            window->requestActivate();
            QVERIFY(QTest::qWaitForWindowActive(window));
            QVERIFY(session->hasProject() || session->startUntitledProject());
            QQuickItem* projectTab = nullptr;
            QTRY_VERIFY(take(projectTab, namedItem(window->contentItem(), "appBar.tab.project")) && projectTab->isEnabled());
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                             projectTab->mapToScene(projectTab->boundingRect().center()).toPoint());
        }
        QString fileId;
        if (!attachLater) {
            const auto selection = assistant->beginFileSelection();
            QVERIFY2(!selection.isEmpty(), "The assistant must accept file selection before the connection offer");
            QVERIFY2(assistant->addSelectedFiles(selection, {QUrl::fromLocalFile(test.value("file").toString())}),
                     qPrintable(assistant->lastError()));
            fileId = assistant->selectedFiles()->text(0, "id");
            QVERIFY2(!fileId.isEmpty(), "The attached sample must have an edi file identity");
        }
        const auto consent = assistant->contextConsentIdentity();
        QVERIFY2(!consent.isEmpty() && (attachLater || assistant->contextConsentRequired()),
                 "The newly attached sample must be covered by the user's outgoing context approval");
        // copilot-sign-in: an account without a login signs in through GitHub's device page before it connects.
        const bool copilotSignIn = scenario.startsWith("copilot-sign-in");
        SignInUrlCatcher signInPages;
        if (copilotSignIn) QDesktopServices::setUrlHandler("https", &signInPages, "openUrl");
        const auto restoreUrlHandler = qScopeGuard([copilotSignIn] {
            if (copilotSignIn) QDesktopServices::unsetUrlHandler("https");
        });
        const auto approval = assistant->acceptConnectionOffer(consent);
        QVERIFY2(approval == "submitted", qPrintable(assistant->lastError() + " Approval: " + approval));
        if (test.value("mismatch").toBool()) {
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->lastError().contains(test.value("runtimeEmail").toString()),
                                     qPrintable(assistant->lastError()), 3000);
            QVERIFY2(!assistant->connected(), "A mismatched runtime must not connect");
            assistant->send("Do not send this prompt");
            return;
        }
        if (test.value("credential").toBool()) {
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(),
                                     qPrintable(assistant->lastError()), 3000);
            QQmlComponent component(&engine);
            component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
            QScopedPointer<QObject> root(component.create());
            auto* window = qobject_cast<QQuickWindow*>(root.data());
            QVERIFY2(window, qPrintable(component.errorString()));
            auto* dialog = root->findChild<QObject*>("assistant.accountDialog");
            QVERIFY2(dialog && dialog->setProperty("parent", QVariant::fromValue(window->contentItem())) &&
                            QMetaObject::invokeMethod(dialog, "open"),
                     "The desktop Account dialog must open on the test window");
            // The credential line itself, shown only for a key or token: it names the key's environment variable. The
            // account rows are a Repeater's, so they are found through the item tree, not as QObject children.
            const auto showsCredentialSource = [&] {
                const auto shows = [](QQuickItem* item, auto&& self) -> bool {
                    if (item->objectName() == "assistant.accountCredential" && item->isVisible()) {
                        const auto text = item->property("text").toString();
                        if (text.contains("ANTHROPIC_API_KEY") || text.contains("own API key", Qt::CaseInsensitive)) return true;
                    }
                    for (auto* child : item->childItems())
                        if (self(child, self)) return true;
                    return false;
                };
                auto* content = dialog->property("contentItem").value<QQuickItem*>();
                return content && shows(content, shows);
            };
            QTRY_VERIFY2_WITH_TIMEOUT(dialog->property("visible").toBool(),
                                      "The Account dialog must actually open", 500);
            for (const auto* child : dialog->findChildren<QObject*>())
                QVERIFY2(!child->property("text").toString().contains("fixture-api-key-never-displayed"),
                         "Account details must never display the key value");
            QVERIFY2(showsCredentialSource(), "The Account dialog must identify the active Claude environment key");
            return;
        }
        if (checkSendApproval) {
            auto* window = qobject_cast<QQuickWindow*>(workAccountWindow.data());
            const auto shown = [&](const char* name) {
                auto* item = namedItem(window->contentItem(), name);
                return item && item->isVisible() && item->isEnabled() ? item : nullptr;
            };
            const bool work = scenario == "copilot-work-send";
            const QString notice = "Messages, attachments and project data go to your organisation's GitHub Copilot at work.ghe.com, under its policies.";
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
            if (!shown("assistant.composer")) {
                QTRY_VERIFY(shown("assistant.toggle"));
                QVERIFY(QMetaObject::invokeMethod(shown("assistant.toggle"), "clicked"));
            }
            QQuickItem* editor = nullptr;
            QTRY_VERIFY(take(editor, shown("assistant.composer")));
            if (work) {
                QTRY_VERIFY(shown("assistant.workAccount") && shown("assistant.workAccountNotice"));
                QCOMPARE(shown("assistant.workAccount")->property("text").toString(), QString("Work account · work.ghe.com"));
                QCOMPARE(shown("assistant.workAccountNotice")->property("noticeText").toString(), notice);
                QSignalSpy connectionChanges(assistant, &edi_app::AssistantViewModel::connectedChanged);
                QTRY_VERIFY(shown("assistant.toggle"));
                QVERIFY(QMetaObject::invokeMethod(shown("assistant.toggle"), "clicked"));
                QTRY_VERIFY(!shown("assistant.composer"));
                QTRY_VERIFY(shown("assistant.toggle"));
                QVERIFY(QMetaObject::invokeMethod(shown("assistant.toggle"), "clicked"));
                QTRY_VERIFY(take(editor, shown("assistant.composer")) && shown("assistant.workAccount"));
                QVERIFY(!shown("assistant.workAccountNotice"));
                QVERIFY(assistant->connected());
                QCOMPARE(connectionChanges.size(), 0);
            } else {
                QVERIFY(!shown("assistant.workAccount") && !shown("assistant.workAccountNotice"));
                QVERIFY(assistant->workAccountHost().isEmpty());
            }
            auto* dialog = workAccountWindow->findChild<QObject*>("assistant.contextApprovalDialog");
            QVERIFY(dialog);
            QSignalSpy opened(dialog, SIGNAL(opened()));
            QVERIFY(opened.isValid());
            const auto selection = assistant->beginFileSelection();
            QVERIFY(!selection.isEmpty());
            QVERIFY2(assistant->addSelectedFiles(selection, {QUrl::fromLocalFile(test.value("file").toString())}), qPrintable(assistant->lastError()));
            const auto attachedId = assistant->selectedFiles()->text(0, "id");
            QVERIFY(!attachedId.isEmpty() && assistant->contextConsentRequired());
            const auto draft = "Read the attached sample. fixture-file-id=" + attachedId;
            QVERIFY(editor->setProperty("text", draft));
            QTRY_VERIFY(shown("assistant.send"));
            QVERIFY(QMetaObject::invokeMethod(shown("assistant.send"), "clicked"));
            const auto sentCount = [&] {
                const auto* rows = assistant->messages();
                int sent = 0;
                for (int i = 0; i < rows->rowCount(); ++i)
                    if (rows->text(i, "kind") == "user" && rows->text(i, "text") == draft && rows->text(i, "status") == "completed") ++sent;
                return sent;
            };
            if (!work) {
                QTRY_COMPARE(opened.size(), 1);
                QCOMPARE(dialog->property("title").toString(), QString("Approve project information"));
                QCOMPARE(sentCount(), 0);
                return;
            }
            QTRY_COMPARE_WITH_TIMEOUT(sentCount(), 1, 15000);
            QCOMPARE(opened.size(), 0);
            QTRY_VERIFY(assistant->state() == "idle" && !assistant->canCancel());
            assistant->disconnectAccount();
            const auto outputOwner = [&] {
                const auto report = QJsonDocument::fromJson(assistant->workReportDocument().toUtf8()).object();
                return report.value("scope_coverage").toObject().value("current_settings_observation").toObject()
                    .value("current_output_owner").toString();
            };
            QTRY_COMPARE_WITH_TIMEOUT(outputOwner(), QString("released"), 10000);
            QVERIFY(!assistant->connected());
            assistant->signIn();
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected(), qPrintable(assistant->lastError()), 10000);
            QTRY_VERIFY(shown("assistant.workAccount"));
            QVERIFY(!shown("assistant.workAccountNotice"));
            QCOMPARE(opened.size(), 0);
            return;
        }
        bool connectionDropped = false;
        QMetaObject::Connection connectionObservation;
        const auto disconnectObservation = qScopeGuard([&] { QObject::disconnect(connectionObservation); });
        if (attachLater) {
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->state() == "idle" &&
                                          assistant->draftAdmissionReady(),
                                     qPrintable(assistant->lastError()), 3000);
            QVERIFY2(!session->project() && assistant->selectedFiles()->rowCount() == 0,
                     "The account must connect before a project or any attachment is present");
            if (refuseOpen) {
                QFile receipt(test.value("runtimeReceipt").toString());
                QVERIFY2(receipt.open(QIODevice::ReadOnly), "The connected runtime must record its launch");
                QString instructions;
                while (!receipt.atEnd() && instructions.isEmpty()) {
                    const auto argv = QJsonDocument::fromJson(receipt.readLine()).object().value("argv").toArray();
                    for (qsizetype index = 0; index + 1 < argv.size(); ++index)
                        if (argv.at(index).toString() == "--system-prompt-file")
                            instructions = argv.at(index + 1).toString();
                }
                QVERIFY2(QFile::remove(instructions) && QDir().mkdir(instructions),
                         "A directory at the connected runtime's prompt-file path must refuse the next open");
            }
            connectionObservation = QObject::connect(assistant, &edi_app::AssistantViewModel::connectedChanged,
                [&] { connectionDropped |= !assistant->connected(); });
            QList<QUrl> files;
            for (const auto& path : test.value("files").toArray()) files.append(QUrl::fromLocalFile(path.toString()));
            QVERIFY2(files.size() >= 2, "The case attaches two files, as the owner did");
            const auto selection = assistant->beginFileSelection();
            QVERIFY2(!selection.isEmpty() && assistant->addSelectedFiles(selection, files), qPrintable(assistant->lastError()));
            QCOMPARE(assistant->selectedFiles()->rowCount(), files.size());
            fileId = assistant->selectedFiles()->text(0, "id");
            const auto attached = assistant->contextConsentIdentity();
            QVERIFY2(!attached.isEmpty() && assistant->contextConsentRequired(),
                     "Files attached after connecting must be covered by a new approval");
            // What the panel does when Send finds new attachments: the dialog's approval, then the held draft.
            const auto again = assistant->acceptConnectionOffer(attached);
            if (refuseOpen) {
                QTRY_VERIFY2_WITH_TIMEOUT(assistant->lastError().contains("could not open the conversation") ||
                                              !assistant->connected(), qPrintable(assistant->lastError()), 3000);
                QVERIFY2(!connectionDropped && assistant->connected() &&
                             assistant->account().email == account.value("email").toString(),
                         qPrintable("A refused conversation open must keep the selected account connected: " +
                                    assistant->lastError()));
                return;
            }
            QVERIFY2(again == "approved", qPrintable(assistant->lastError() + " Approval: " + again));
        }
        const auto prompt = "Read the attached sample. fixture-file-id=" + fileId;
        if (scenario == "copilot-mcp-blocked") {
            // A policy that keeps edi's tools from the model refuses the connection in words, never a tool-less chat.
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->lastError().contains("policy does not allow edi's tools"),
                                     qPrintable(assistant->lastError()), 3000);
            QVERIFY2(!assistant->connected() && assistant->submitDraft(prompt).isEmpty(),
                     "Copilot must refuse Send when its policy blocks edi's tools");
            return;
        }
        // copilot-other-process-account: the conversation process names another account than the auth status;
        // copilot-no-process-account: it names none.
        // copilot-settings-no-options: the CLI answers the conversation's model setting without its options, so the
        // conversation is refused as it opens.
        // copilot-stale-log: an earlier process's log names the right account while this process names none.
        if (scenario == "wrong-login" || scenario == "wrong-host" || scenario == "copilot-other-process-account" ||
            scenario == "copilot-no-process-account" || scenario == "copilot-stale-log" ||
            scenario == "copilot-retiring-log" ||
            scenario == "copilot-settings-no-options") {
            const QString differing = scenario == "wrong-login" ? "different-user"
                : scenario == "wrong-host" ? "other.ghe.com"
                : scenario == "copilot-other-process-account" ? "uses different-user"
                : scenario == "copilot-no-process-account" || scenario == "copilot-stale-log" || scenario == "copilot-retiring-log"
                    ? "which account this conversation uses"
                : "did not report the settings";
            // The process is given a few seconds to name its account before that refuses.
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->lastError().contains(differing),
                                     qPrintable(assistant->lastError()), 20000);
            QVERIFY2(!assistant->connected() && assistant->submitDraft(prompt).isEmpty(),
                     "Copilot must refuse Send when its selected login or host differs");
            return;
        }
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->state() == "idle" && assistant->draftAdmissionReady(),
                                 qPrintable(assistant->lastError()), 3000);
        if (scenario == "copilot-partial-catalogue") {
            QCOMPARE(assistant->selectedModel(), QString("gpt-4.1"));
            QVERIFY2(assistant->lastError().isEmpty(), qPrintable(assistant->lastError()));
            return;
        }
        if (scenario == "copilot-late-default")
            QCOMPARE(assistant->selectedModel(), QString("gpt-4.1"));
        if (provider == "claude" && !attachLater) {
            assistant->setSelectedModel("sonnet");
            QVERIFY2(assistant->selectedModel() == "sonnet", "The selected model must come from Claude's readback");
        }
        assistant->refreshSessions();
        QTRY_VERIFY2_WITH_TIMEOUT(!assistant->sessionsLoading(), "The account thread list must settle", 1000);
        const auto* sessions = assistant->sessions();
        for (int row = 0; row < sessions->rowCount(); ++row)
            QVERIFY2(sessions->text(row, "id") != foreignThread, "Another account's thread must stay out of this list");
        QStringList errors;
        const auto errorObservation = QObject::connect(assistant, &edi_app::AssistantViewModel::lastErrorChanged,
            [&] { errors.append(assistant->lastError()); });
        const auto disconnectErrors = qScopeGuard([&] { QObject::disconnect(errorObservation); });
        if (attachLater) {
            // The panel submits the held draft once the conversation is ready.
            QTRY_VERIFY2_WITH_TIMEOUT(!assistant->connected() || (!assistant->contextConsentRequired() &&
                                          assistant->state() == "idle" && !assistant->canCancel()),
                                      qPrintable(assistant->lastError()), 3000);
            QVERIFY2(assistant->connected(), qPrintable("Opening the conversation for the attached files kept the "
                                                        "account connected: " + assistant->lastError()));
        }
        const auto appearsInTranscript = [&] {
            auto* rows = assistant->messages();
            for (int row = 0; row < rows->rowCount(); ++row)
                if (rows->text(row, "kind") == "assistant" && rows->text(row, "text").contains("visible")) return true;
            return false;
        };
        // copilot-settings-*: the fixture's second model takes a reasoning effort (low, medium, high; default medium).
        // The runtime records the model and effort each prompt ran with.
        if (scenario.startsWith("copilot-settings-")) {
            const auto promptSettings = [] {
                QList<QJsonObject> seen;
                QFile receipt(qEnvironmentVariable("EDI_PROVIDER_TEST_RECEIPT"));
                if (!receipt.open(QIODevice::ReadOnly)) return seen;
                while (!receipt.atEnd()) {
                    const auto event = QJsonDocument::fromJson(receipt.readLine()).object();
                    if (event.value("event") == "copilot-prompt-settings") seen.append(event);
                }
                return seen;
            };
            QTRY_VERIFY2_WITH_TIMEOUT((assistant->setSelectedModel("fixture-effort"), assistant->selectedModel() == "fixture-effort"),
                                      "The model with reasoning efforts must be offered", 3000);
            if (scenario == "copilot-settings-no-default") {
                // Auto on a model with an effort choice but no listed default: the effort it would run with is
                // unproved, so no message goes.
                QVERIFY(assistant->selectedEffort().isEmpty());
                assistant->send(prompt);
                QTRY_VERIFY2_WITH_TIMEOUT(!assistant->lastError().isEmpty() && !assistant->canCancel(),
                                          "Auto without a default must stop the message", 3000);
                QVERIFY2(promptSettings().isEmpty(), "No prompt may run with an unproved effort");
                return;
            }
            // Its efforts come from the CLI's model list, which may arrive after the model is offered.
            QTRY_VERIFY2_WITH_TIMEOUT((assistant->setSelectedEffort("high"), assistant->selectedEffort() == "high"),
                                      "The model's reasoning efforts must be offered", 3000);
            const auto before = assistant->messages()->rowCount();
            if (scenario != "copilot-settings-kept")
                // The change in the open conversation settles on the runtime's answer before the next message.
                QTRY_VERIFY2_WITH_TIMEOUT(assistant->state() == "idle" && assistant->draftAdmissionReady(),
                                          qPrintable(assistant->lastError()), 3000);
            assistant->send(prompt);
            if (scenario == "copilot-settings-kept" || scenario == "copilot-settings-no-options") {
                // A runtime that keeps its old values, or answers without them, gets no message.
                QTRY_VERIFY2_WITH_TIMEOUT(!assistant->lastError().isEmpty() && !assistant->canCancel(),
                                          "An unproved setting must stop the message", 3000);
                QVERIFY2(promptSettings().isEmpty(), "No prompt may run before its settings are proven");
                return;
            }
            QTRY_VERIFY2_WITH_TIMEOUT(appearsInTranscript() && assistant->state() == "idle",
                                      qPrintable(assistant->lastError()), 3000);
            QVERIFY2(!promptSettings().isEmpty() && promptSettings().last().value("model") == "fixture-effort" &&
                         promptSettings().last().value("effort") == "high",
                     "The prompt must run with the model and effort chosen");
            if (scenario == "copilot-settings-auto") {
                // Back to Auto: the model's default replaces the effort chosen before the next prompt.
                assistant->setSelectedEffort("");
                QTRY_VERIFY2_WITH_TIMEOUT(assistant->state() == "idle" && assistant->draftAdmissionReady(),
                                          qPrintable(assistant->lastError()), 3000);
                const auto runs = promptSettings().size();
                assistant->send(prompt);
                QTRY_VERIFY2_WITH_TIMEOUT(promptSettings().size() > runs && assistant->state() == "idle",
                                          qPrintable(assistant->lastError()), 3000);
                QCOMPARE(promptSettings().last().value("effort").toString(), QString("medium"));
            }
            QVERIFY(assistant->messages()->rowCount() > before);
            return;
        }
        assistant->send(prompt);
        // claude-thread-hook: the conversation's own process runs an organisation hook as it starts (the start's
        // process ran none); claude-late-hook: one runs while the first message is answered. Either way the Account
        // dialog's note appears, no message reaches Claude until it is acknowledged, then Send works again.
        if (scenario == "claude-thread-hook" || scenario == "claude-late-hook") {
            QTRY_VERIFY2_WITH_TIMEOUT(!assistant->managedSettingsNotice().isEmpty(), qPrintable(assistant->lastError()), 3000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 3000);
            if (scenario == "claude-thread-hook")
                QVERIFY2(!appearsInTranscript(), "The message must not reach a process whose policy is not acknowledged");
            QVERIFY2(assistant->submitDraft("Do not send this prompt").isEmpty(),
                     "The next draft must wait for the acknowledgement");
            assistant->acknowledgeManagedSettings();
            QVERIFY(assistant->managedSettingsNotice().isEmpty());
            const auto before = assistant->messages()->rowCount();
            assistant->send(prompt);
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->messages()->rowCount() > before && appearsInTranscript() &&
                                          assistant->state() == "idle",
                                      qPrintable(assistant->lastError()), 3000);
            return;
        }
        // copilot-question-no-text: the question tool arrives with no text per question, as Copilot sent it; the card
        // shows each question by its header, and both answers reach the runtime.
        // copilot-question-at-limit: a shared text exactly at the card's limit is shown as it is, never pushed over by a
        // header, so the card is taken and answered.
        // copilot-question-exit-before-receipt: both answers are written in the card's field and sent; the CLI reads them
        // from the bridge and exits before it reports the call completed. Nothing shows as answered, the field text of
        // both questions comes back once to this conversation's draft, ahead of what was typed there, with a notice, and
        // reopening the saved conversation restores exactly that draft.
        // copilot-question-late-output: the same, with output the runtime had buffered before the read, and another call
        // of the same tool reported completed, arriving before the exit: neither is this call's receipt.
        // copilot-question-receipt-then-exit: the CLI reports this very call completed and exits at once: the receipt
        // stands through the failure, the answers show as sent, and nothing comes back.
        if (scenario == "copilot-question-exit-before-receipt" || scenario == "copilot-question-late-output" ||
            scenario == "copilot-question-receipt-then-exit") {
            // Stands in for the composer: returned text goes ahead of its draft (composerTakeReturnedMessages).
            QObject::connect(assistant, &edi_app::AssistantViewModel::queuedMessageReturned, assistant, [assistant] {
                const auto text = assistant->takeReturnedMessages();
                if (text.isEmpty()) return;
                const auto existing = assistant->sessionDraft();
                assistant->setSessionDraft(existing.isEmpty() ? text : text + "\n\n" + existing);
            });
            const QString shared = "Which probe and wavelength were used?";
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().text == "Probe: " + shared, qPrintable(assistant->lastError()), 3000);
            assistant->setSessionDraft("already in the composer");
            assistant->answerQuestion(assistant->pendingQuestion().question_id, neutronLabel());
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().text == "Wavelength: " + shared, qPrintable(assistant->lastError()), 3000);
            assistant->answerQuestion(assistant->pendingQuestion().question_id, "1.494 Å");
            const auto answerTexts = [&] {
                QStringList texts;
                auto* rows = assistant->messages();
                for (int row = 0; row < rows->rowCount(); ++row)
                    if (rows->text(row, "id").endsWith("/answer")) texts.append(rows->text(row, "text"));
                return texts;
            };
            if (scenario == "copilot-question-receipt-then-exit") {
                QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().question_id.isEmpty() && !assistant->connected(),
                                          qPrintable(errors.join(u'\n')), 5000);
                QCOMPARE(answerTexts(), QStringList({neutronLabel(), "1.494 Å"}));
                QCOMPARE(assistant->sessionDraft(), QString("already in the composer"));
                QVERIFY2(std::none_of(errors.cbegin(), errors.cend(), [](const QString& line) { return line.contains("question card"); }),
                         qPrintable(errors.join(u'\n')));
                return;
            }
            const QString expected = neutronLabel() + "\n\n1.494 Å\n\nalready in the composer";
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().question_id.isEmpty() && !assistant->connected() &&
                                          std::any_of(errors.cbegin(), errors.cend(), [](const QString& line) {
                                              return line.contains("What you typed in the question card is in the message box.");
                                          }),
                                      qPrintable(errors.join(u'\n')), 5000);
            QCOMPARE(assistant->sessionDraft(), expected);
            const auto answerRows = [&] {
                int count = 0;
                auto* rows = assistant->messages();
                for (int row = 0; row < rows->rowCount(); ++row) count += rows->text(row, "id").endsWith("/answer");
                return count;
            };
            QCOMPARE(answerRows(), 0);
            // The CLI did read the answers before it exited.
            QFile receipt(qEnvironmentVariable("EDI_PROVIDER_TEST_RECEIPT"));
            QVERIFY(receipt.open(QIODevice::ReadOnly));
            bool read = false;
            while (!receipt.atEnd()) read |= QJsonDocument::fromJson(receipt.readLine()).object().value("event") == "copilot-question-answered";
            QVERIFY2(read, "The runtime read the answers from the bridge before it exited");
            // What a reopen reads: the conversation's saved record already holds exactly that draft.
            const auto savedDraft = [&] {
                QSettings saved(edi_app::settings_file_path(), QSettings::IniFormat);
                QStringList drafts;
                for (const auto& name : saved.allKeys()) {
                    if (!name.endsWith("/sessions")) continue;
                    const auto threads = QJsonDocument::fromJson(saved.value(name).toByteArray()).object().value("threads").toObject();
                    for (const auto& record : threads)
                        if (record.toObject().value("account") == id) drafts.append(record.toObject().value("draft").toString());
                }
                return drafts;
            };
            QCOMPARE(savedDraft(), QStringList{expected});
            // Reopen that conversation on a new connection: the draft it shows is exactly the recovered text.
            assistant->signIn();
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->state() == "idle" && assistant->draftAdmissionReady(),
                                      qPrintable(assistant->lastError()), 10000);
            assistant->refreshSessions();
            QTRY_VERIFY2_WITH_TIMEOUT(!assistant->sessionsLoading() && assistant->sessions()->rowCount() > 0,
                                      qPrintable(assistant->sessionsError()), 5000);
            assistant->selectSession(assistant->sessions()->text(0, "id"));
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->state() == "idle" && assistant->sessionSelection().isEmpty(),
                                      qPrintable(assistant->lastError()), 10000);
            QCOMPARE(assistant->sessionDraft(), expected);
            QCOMPARE(savedDraft(), QStringList{expected});
            QCOMPARE(answerRows(), 0);
            return;
        }
        if (scenario == "copilot-question-at-limit") {
            const QString shared(4096, u'Q');
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().text == shared, qPrintable(assistant->lastError()), 3000);
            assistant->answerQuestion(assistant->pendingQuestion().question_id, neutronLabel());
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().text == shared, qPrintable(assistant->lastError()), 3000);
            assistant->answerQuestion(assistant->pendingQuestion().question_id, powderLabel());
            QTRY_VERIFY2_WITH_TIMEOUT(appearsInTranscript() && assistant->state() == "idle", qPrintable(assistant->lastError()), 3000);
            return;
        }
        // claude-question-write-fails: the bridge to edi's tools ends while the card is open; claude-question-cancelled:
        // the runtime cancels the card's call. Either way the card follows its call: it ends, says the assistant stopped
        // waiting, offers no resend and never shows an answer as sent; an answer given just as the call went changes
        // nothing.
        if (scenario == "claude-question-write-fails" || scenario == "claude-question-cancelled") {
            QTRY_VERIFY2_WITH_TIMEOUT(!assistant->pendingQuestion().question_id.isEmpty(), qPrintable(assistant->lastError()), 3000);
            const auto question = assistant->pendingQuestion().question_id;
            // Text sits in the card's own field, not yet entered, when the call goes.
            const QString inCard = "typed in the card, not yet entered";
            assistant->setQuestionDraft(question, inCard);
            // The text is already held when the card goes, before any later callback runs (a window closing then would
            // save it with the draft).
            QString atCardEnd;
            bool cardEnded = false;
            const auto watch = QObject::connect(assistant, &edi_app::AssistantViewModel::pendingQuestionChanged, assistant, [&] {
                if (cardEnded || !assistant->pendingQuestion().question_id.isEmpty()) return;
                cardEnded = true;
                atCardEnd = assistant->takeReturnedMessages();
            });
            const auto unwatch = qScopeGuard([watch] { QObject::disconnect(watch); });
            // The card follows its call: it ends and says why, offering no resend (waiting on the card, not on time).
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().question_id.isEmpty() &&
                                          std::any_of(errors.cbegin(), errors.cend(), [](const QString& line) {
                                              return line.contains("stopped waiting for this answer. What you typed in the card is in the message box");
                                          }),
                                      qPrintable(errors.join(u'\n')), 5000);
            QVERIFY2(std::none_of(errors.cbegin(), errors.cend(), [](const QString& line) { return line.contains("send it again"); }),
                     "A call that is gone is never offered a resend");
            // The field's text came back to the composer, exactly as typed, and was held as the card ended.
            QCOMPARE(atCardEnd, inCard);
            QCOMPARE(assistant->takeReturnedMessages(), QString());
            // The composer's own text, sent now, is an ordinary new message: never an answer to the ended card.
            const QString inComposer = "typed in the composer";
            const auto admission = assistant->submitDraftAdmission(inComposer);
            QVERIFY2(!admission.row_id.endsWith("/answer"), qPrintable(admission.row_id));
            const auto sentAsMessage = [&] {
                auto* rows = assistant->messages();
                for (int row = 0; row < rows->rowCount(); ++row)
                    if (rows->text(row, "kind") == "user" && rows->text(row, "text") == inComposer) return true;
                return false;
            };
            QTRY_VERIFY2_WITH_TIMEOUT(sentAsMessage(), qPrintable(admission.status + " " + assistant->lastError()), 3000);
            auto* rows = assistant->messages();
            for (int row = 0; row < rows->rowCount(); ++row)
                QVERIFY2(rows->text(row, "id") != question + "/answer", "An answer the runtime did not get is not shown as sent");
            return;
        }
        // copilot-question-composer: while the card waits the composer does not answer it (feedback 141: an answer sent
        // from the composer ended the card and lost the answers). A choice and the field answer by their own control:
        // field text left beside a clicked choice that reads the same is not taken by the click, and comes back to the
        // composer once the runtime has the card's answers.
        // Each question shows its header and the shared prompt, which the model gave only once.
        if (scenario == "copilot-question-no-text" || scenario == "copilot-question-composer") {
            const QString shared = "Which probe and wavelength were used?";
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().text == "Probe: " + shared, qPrintable(assistant->pendingQuestion().text), 3000);
            if (scenario == "copilot-question-composer") {
                const auto first = assistant->pendingQuestion();
                assistant->setQuestionDraft(first.question_id, neutronLabel());
                assistant->chooseQuestionOption(first.question_id, first.options.first().id);
            } else
                assistant->answerQuestion(assistant->pendingQuestion().question_id, neutronLabel());
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().text == "Wavelength: " + shared, qPrintable(assistant->pendingQuestion().text), 3000);
            if (scenario == "copilot-question-composer") {
                const auto question = assistant->pendingQuestion().question_id;
                // Both of the composer's entries (Send and Enter) leave the text unsent and the card as it was.
                QCOMPARE(assistant->submitDraft("1.494 Å"), QString());
                const auto refused = assistant->submitDraftAdmission("1.494 Å");
                QVERIFY2(refused.status != "admitted" && refused.row_id.isEmpty(), qPrintable(refused.status));
                QCOMPARE(assistant->pendingQuestion().question_id, question);
                assistant->answerQuestion(question, "1.494 Å");
                QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().text == "Sample: " + shared,
                                          qPrintable(assistant->pendingQuestion().text), 3000);
                assistant->answerQuestion(assistant->pendingQuestion().question_id, powderLabel());
                // The field text the choice did not take comes back once, exactly.
                QString returned;
                const auto returnedOnce = [&] {
                    returned += assistant->takeReturnedMessages();
                    return returned == neutronLabel();
                };
                QTRY_VERIFY2_WITH_TIMEOUT(returnedOnce(), qPrintable(returned), 3000);
            } else
                assistant->answerQuestion(assistant->pendingQuestion().question_id, "1.494 Å");
            QTRY_VERIFY2_WITH_TIMEOUT(appearsInTranscript() && assistant->state() == "idle", qPrintable(assistant->lastError()), 3000);
            QFile receipt(qEnvironmentVariable("EDI_PROVIDER_TEST_RECEIPT"));
            QVERIFY(receipt.open(QIODevice::ReadOnly));
            QString answered;
            while (!receipt.atEnd()) {
                const auto event = QJsonDocument::fromJson(receipt.readLine()).object();
                if (event.value("event") == "copilot-question-answered")
                    answered = QString::fromUtf8(QJsonDocument(event.value("result").toObject()).toJson(QJsonDocument::Compact));
            }
            // Each answer under its own question, exactly as given.
            const auto parsed = QJsonDocument::fromJson(answered.toUtf8()).object();
            QString text;
            for (const auto& item : parsed.value("content").toArray()) text += item.toObject().value("text").toString();
            const auto answers = QJsonDocument::fromJson(text.toUtf8()).object().value("answers").toObject();
            QCOMPARE(answers.value("radiation_probe").toObject().value("answers").toArray(), QJsonArray{neutronLabel()});
            QCOMPARE(answers.value("wavelength").toObject().value("answers").toArray(), QJsonArray{"1.494 Å"});
            if (scenario == "copilot-question-composer")
                QCOMPARE(answers.value("sample").toObject().value("answers").toArray(), QJsonArray{powderLabel()});
            return;
        }
        // copilot-late-name: the unlisted tool is named only in a later update of a call titled as one of edi's.
        if (scenario == "foreign-tool" || scenario == "copilot-late-name") {
            QTRY_VERIFY2_WITH_TIMEOUT(
                std::any_of(errors.cbegin(), errors.cend(), [](const QString& failure) {
                    return failure.contains("fixture_unlisted_tool") && failure.contains("turn was stopped");
                }),
                qPrintable(errors.join(u'\n')), 3000);
            QVERIFY2(!appearsInTranscript(), "An unlisted tool must stop the turn without a tool reply");
            return;
        }
        if (attachLater) {
            // The first turn with attachments and no project keeps the account connected: no connection failure.
            QTRY_VERIFY2_WITH_TIMEOUT(appearsInTranscript() || !assistant->connected() ||
                                          std::any_of(errors.cbegin(), errors.cend(), [](const QString& failure) {
                                              return failure.contains("could not connect");
                                          }),
                                      qPrintable(assistant->lastError()), 3000);
            QVERIFY2(std::none_of(errors.cbegin(), errors.cend(), [](const QString& failure) {
                         return failure.contains("could not connect");
                     }), qPrintable(errors.join(u'\n')));
            QVERIFY2(assistant->connected(), "The account must stay connected through its first turn");
        }
        QTRY_VERIFY2_WITH_TIMEOUT(appearsInTranscript(), qPrintable(assistant->lastError()), 3000);
        if (scenario == "copilot-bridge-lost") {
            // The session's bridge exits after the turn and Copilot starts no other: that conversation ends with the
            // reason rather than take the next message without edi's tools. (Within a remembered approval edi may
            // connect again at once, with a new session and a new bridge.)
            QTRY_VERIFY2_WITH_TIMEOUT(std::any_of(errors.cbegin(), errors.cend(), [](const QString& failure) {
                                          return failure.contains("edi's tools disconnected");
                                      }),
                                      qPrintable(errors.join(u'\n')), 3000);
            // The fixture records the close once its bridge has gone, which may come just after edi saw it go.
            QString closed;
            bool leaked = false;
            const auto readReceipt = [&] {
                QFile receipt(qEnvironmentVariable("EDI_PROVIDER_TEST_RECEIPT"));
                if (!receipt.open(QIODevice::ReadOnly)) return false;
                closed.clear();
                while (!receipt.atEnd()) {
                    const auto event = QJsonDocument::fromJson(receipt.readLine()).object();
                    if (event.value("event") == "copilot-bridge-closed") closed = event.value("session").toString();
                    else if (!closed.isEmpty() && event.value("event") == "prompt" && event.value("session").toString() == closed)
                        leaked = true;
                }
                return !closed.isEmpty();
            };
            QTRY_VERIFY2_WITH_TIMEOUT(readReceipt(), "The fixture must have closed the conversation's bridge", 3000);
            QVERIFY2(!leaked, "No message may reach the session that lost its bridge");
            return;
        }
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 3000);
        QVERIFY2(!connectionDropped && assistant->connected(),
                 "The account must stay connected through the tool reply");
        if (scenario == "copilot-late-default") {
            QCOMPARE(assistant->selectedModel(), QString("gpt-6.2-sol"));
            QCOMPARE(assistant->selectedEffort(), QString("medium"));
        }
        if (provider == "copilot") {
            // The plan's premium-request quota, read through the CLI's server mode: 52 % remaining is 48 % used.
            const auto planUsed = [&] {
                for (const auto& bucket : assistant->usage().value("buckets").toList())
                    for (const auto& window : bucket.toMap().value("windows").toList())
                        if (window.toMap().value("windowDurationMins").toInt() == 43200) return window.toMap().value("usedPercent").toInt();
                return -1;
            };
            assistant->refreshUsage();  // as the Usage dialog asks
            QTRY_VERIFY2_WITH_TIMEOUT(planUsed() == 48,
                                      qPrintable(QJsonDocument::fromVariant(assistant->usage()).toJson(QJsonDocument::Compact)), 3000);
        }
        if (scenario == "copilot-unnamed-tool") {
            // The CLI's own notice is logged, never shown as the assistant's reply.
            auto* rows = assistant->messages();
            for (int row = 0; row < rows->rowCount(); ++row)
                QVERIFY2(!rows->text(row, "text").contains("Disabled tools"), "A runtime notice must not be shown as a reply");
        }
        if (copilotSignIn) {
            // copilot-sign-in-web: the CLI opened its own browser sign-in, so edi opens no second page.
            if (scenario == "copilot-sign-in-web")
                QVERIFY2(signInPages.urls.isEmpty(), "edi must not open a second sign-in page");
            else
                QVERIFY2(signInPages.urls.contains(QUrl("https://github.com/login/device")),
                         "A Copilot account without a login must open GitHub's device sign-in page");
            const auto accounts = assistant->accounts();
            QVERIFY2(std::any_of(accounts.cbegin(), accounts.cend(), [&](const auto& entry) {
                         return entry.provider == "copilot" && entry.email == test.value("runtimeEmail").toString();
                     }), "The sign-in's login must be recorded on the account");
        }
        // misnamed-tool: edi's tools called several times, then one without its prefix, which the runtime refuses.
        QVERIFY2(std::none_of(errors.cbegin(), errors.cend(), [](const QString& failure) {
                     return failure.contains("turn was stopped");
                 }), qPrintable("An offered tool must never stop the turn: " + errors.join(u'\n')));
        if (provider == "claude") {
            QVERIFY2(QMetaObject::invokeMethod(assistant, "switchAccount", Q_ARG(QString, provider), Q_ARG(QString, otherId)),
                     "Switch account must reach the view model's normal account action");
            // Approval is remembered per account (ADR-0057): the other account, never approved, takes its own
            // approval through the connect offer before it connects; another account's approval never stands in.
            if (!assistant->connected() && assistant->state() != "connecting" && !assistant->resumeConnection()) {
                const auto own = assistant->contextConsentIdentity();
                QVERIFY2(!own.isEmpty(), "The other account must offer its own approval");
                QCOMPARE(assistant->acceptConnectionOffer(own), QString("submitted"));
            }
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->account().email == otherLogin,
                                     "Switching must connect using the other account's own identity", 3000);
            QVERIFY2(!appearsInTranscript(), "Switch account must not carry over the previous account's reply");
        }

#if defined(Q_OS_LINUX)
        const auto events = ::read(watcher, activity, sizeof(activity));
        const auto readError = errno;
        QVERIFY2(events == -1 && readError == EAGAIN,
                 "The credential observer must report no opens, reads or changes");
#endif
    }
};
#endif

class AssistantUiTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        qputenv("QT_QUICK_CONTROLS_HOVER_ENABLED", "1");
        edi_app::use_fresh_settings();
        QVERIFY(QDir().mkpath(edi_app::app_local_data_location()));
        const auto root = QString::fromUtf8(EDI_SOURCE_DIR);
        const auto cod = QUrl::fromLocalFile(root + "/tests/fixtures/online_sources/cod/").toString();
        const auto edb = QUrl::fromLocalFile(root + "/tests/fixtures/online_sources/easydiffraction/").toString();
        qputenv("EDI_ONLINE_SOURCES", ("cod=" + cod + ";easydiffraction=" + edb).toUtf8());
    }
#ifndef __EMSCRIPTEN__
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
    // A second Sign out while the first still runs is refused, so one sign-out holds the account until it settles: one
    // logout runs, and the account cannot be chosen meanwhile.
    void repeatedSignOutKeepsItsReservation() {
        edi_app::use_fresh_settings();
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto runs = scratch.filePath("runs.txt");
        const auto program = scratch.filePath("claude");
        QFile script(program);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write(QStringLiteral("#!/bin/sh\necho \"$*\" >> '%1'\nsleep 1\nexit 0\n").arg(runs).toUtf8());
        script.close();
        QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const auto previous = qgetenv("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE");
        qputenv("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE", QFile::encodeName(program));
        const auto restore = qScopeGuard([&] {
            if (previous.isEmpty()) qunsetenv("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE");
            else qputenv("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE", previous);
        });
        edi_app::AssistantAccounts store(edi_app::settings_file_path(), edi_app::AssistantAccounts::defaultAccountsRoot());
        auto record = store.create(edi_app::AssistantProviderId::Claude, {});
        record.email = "signing-out@example.invalid";
        store.save(record);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        auto* assistant = session->assistant();
        assistant->signOutAccount("claude", record.id);
        assistant->signOutAccount("claude", record.id);
        QVERIFY2(assistant->lastError().contains("already signing out"), qPrintable(assistant->lastError()));
        assistant->switchAccount("claude", record.id);
        QVERIFY2(assistant->lastError().contains("still signing out"), qPrintable(assistant->lastError()));
        QTRY_VERIFY2_WITH_TIMEOUT(!QFileInfo::exists(record.home), "The one sign-out must finish and remove the home", 10000);
        QFile log(runs);
        QVERIFY(log.open(QIODevice::ReadOnly));
        QCOMPARE(log.readAll().count('\n'), 1);
        QVERIFY(!store.find(edi_app::AssistantProviderId::Claude, record.id));
    }
#endif
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
    // Signing out the active account reserves it before retiring its connection, which publishes changes at once: a
    // Sign out started again from any of those changes is refused, and one logout runs.
    void activeSignOutReservesBeforeRetiring() {
        edi_app::use_fresh_settings();
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto runs = scratch.filePath("runs.txt");
        const auto program = scratch.filePath("claude");
        QFile script(program);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write(QStringLiteral("#!/bin/sh\necho \"$*\" >> '%1'\nsleep 1\nexit 0\n").arg(runs).toUtf8());
        script.close();
        QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const auto previous = qgetenv("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE");
        qputenv("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE", QFile::encodeName(program));
        const auto restore = qScopeGuard([&] {
            if (previous.isEmpty()) qunsetenv("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE");
            else qputenv("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE", previous);
        });
        edi_app::AssistantAccounts store(edi_app::settings_file_path(), edi_app::AssistantAccounts::defaultAccountsRoot());
        auto record = store.create(edi_app::AssistantProviderId::Claude, {});
        record.email = "active@example.invalid";
        store.save(record);
        store.setActive(edi_app::AssistantProviderId::Claude, record.id);
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        auto* assistant = session->assistant();
        // Every change the view model publishes while the first Sign out runs asks for another.
        SignalTap tap;
        QStringList refusals;
        bool inside = false;
        tap.onHit = [&] {
            if (inside) return;
            inside = true;
            assistant->signOutAccount("claude", record.id);
            if (assistant->lastError().contains("already signing out")) refusals.append(assistant->lastError());
            inside = false;
        };
        const auto hit = tap.metaObject()->method(tap.metaObject()->indexOfSlot("hit()"));
        for (int index = 0; index < assistant->metaObject()->methodCount(); ++index) {
            const auto method = assistant->metaObject()->method(index);
            if (method.methodType() == QMetaMethod::Signal) QObject::connect(assistant, method, &tap, hit);
        }
        assistant->signOutAccount("claude", record.id);
        QVERIFY2(!refusals.isEmpty(), "A Sign out asked for while the first one publishes must be refused");
        QTRY_VERIFY2_WITH_TIMEOUT(!QFileInfo::exists(record.home), "The one sign-out must finish and remove the home", 10000);
        assistant->disconnect(&tap);
        QFile log(runs);
        QVERIFY(log.open(QIODevice::ReadOnly));
        QCOMPARE(log.readAll().count('\n'), 1);
    }
#endif
    // A Text tab's Apply that first asks about measured data ends as the answer does: the tab shows the text applied,
    // or keeps the edit, and what waited for the edit goes on, or stays.
    void aTextAppliedAfterAQuestionGoesOn_data() {
        QTest::addColumn<bool>("leaving");
        QTest::addColumn<bool>("yes");
        QTest::addColumn<bool>("typing");
        for (const bool leaving : {false, true}) {
            for (const bool yes : {false, true})
                QTest::addRow("%s, %s", leaving ? "leaving" : "apply", yes ? "yes" : "no") << leaving << yes << false;
            // Typed on while the text just confirmed is calculated: that is another edit, and stays.
            QTest::addRow("%s, typing on", leaving ? "leaving" : "apply") << leaving << true << true;
        }
    }
    void aTextAppliedAfterAQuestionGoesOn() {
        QFETCH(bool, leaving);
        QFETCH(bool, yes);
        QFETCH(bool, typing);
        edi_app::use_fresh_settings();
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QFile pattern(root.filePath("pattern.xye"));
        QVERIFY(pattern.open(QIODevice::WriteOnly));
        pattern.write("10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n");
        pattern.close();
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session && session->createProject("text", {}));
        auto* project = session->project();
        const bool started = project->loadDataIntoNewExperiment(QUrl::fromLocalFile(pattern.fileName()));
        QVERIFY2(edi_app::wait_for_load_answered(*project, started), qPrintable(project->lastError()));
        QTRY_VERIFY2_WITH_TIMEOUT(project->readyForEdit(), qPrintable(project->undoBlocked()), 15000);
        // The file as the tab holds it has another measured value, which the tab shows no line of.
        std::string name = edi::experiment_file(project->project(), project->project().experiments.front()->name);
        edi_app::BlockText source(
            [&] {
                QString held = QString::fromStdString(project->savedFile(name));
                return held.replace(QRegularExpression("\\b120(\\.0*)?\\b"), "125").toStdString();
            },
            nullptr, [&] { return name; });
        engine.rootContext()->setContextProperty("heldText", &source);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import edi.app
            Window {
                id: window
                property int went: 0
                property int stayed: 0
                property alias tab: textTab
                width: 900; height: 900; visible: true
                function settle() { textTab.settleEdit(() => window.went += 1, () => window.stayed += 1); }
                TextTab { id: textTab; objectName: "tab"; width: 800; height: 800; source: heldText }
                Component.onCompleted: Preferences.textShow = "editable"
            })", QUrl());
        QScopedPointer<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        auto* tab = window->property("tab").value<QObject*>();
        auto* editor = window->findChild<QObject*>("text.view");
        QVERIFY(tab && editor);
        const auto value = [&] { return project->project().experiments.front()->data->intensity_meas.get().at(1); };
        const QString changed = editor->property("text").toString() + QStringLiteral("\n");
        editor->setProperty("text", changed);
        QVERIFY(tab->property("dirty").toBool());
        QSignalSpy asked(project, &edi_app::ProjectViewModel::oneWayAsked);
        if (leaving) {
            QVERIFY(QMetaObject::invokeMethod(window.data(), "settle"));
            QObject* dialog = nullptr;
            for (QObject* each : tab->findChildren<QObject*>())
                if (each->objectName() == "text.discard") dialog = each;
            QVERIFY(dialog && QMetaObject::invokeMethod(dialog, "applied"));
        } else {
            QVERIFY(QMetaObject::invokeMethod(tab, "applyEdit"));
        }
        QCOMPARE(asked.count(), 1);
        QCOMPARE(window->property("went").toInt() + window->property("stayed").toInt(), 0);
        project->answerOneWay(asked.at(0).at(0).toInt(), yes);
        const QString longer = changed + QStringLiteral("# more\n");
        if (typing) {
            QVERIFY(project->textApplyAsked());  // not calculated yet
            editor->setProperty("text", longer);
        }
        QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit(), 15000);
        QCOMPARE(value(), yes ? 125.0 : 120.0);
        // Applied, the text stands once the pattern is calculated with it, and only then is it said.
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && !project->textApplyAsked(), 15000);
        if (typing) {
            QCOMPARE(editor->property("text").toString(), longer);
            QVERIFY(tab->property("dirty").toBool());
            QVERIFY(tab->property("refusal").toString().isEmpty());
            QCOMPARE(window->property("went").toInt(), 0);
            QCOMPARE(window->property("stayed").toInt(), leaving ? 1 : 0);
            return;
        }
        QCOMPARE(window->property("went").toInt(), leaving && yes ? 1 : 0);
        QCOMPARE(window->property("stayed").toInt(), leaving && !yes ? 1 : 0);
        QCOMPARE(tab->property("dirty").toBool(), !yes);
        QCOMPARE(tab->property("refusal").toString().isEmpty(), yes);
        if (!yes) QCOMPARE(editor->property("text").toString(), changed);
    }
    // An answer that measured data may be replaced goes with the chooser it was for: closing that without files, or
    // the question it leads to, lets go of it, and the next load asks.
    void aClosedChooserTakesItsAnswerWithIt_data() {
        QTest::addColumn<QString>("way");
        for (const char* way : {"address", "online", "series", "browser cancel", "browser failure"})
            QTest::newRow(way) << QString::fromLatin1(way);
    }
    void aClosedChooserTakesItsAnswerWithIt() {
        QFETCH(QString, way);
        edi_app::use_fresh_settings();
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QFile pattern(root.filePath("pattern.xye"));
        QVERIFY(pattern.open(QIODevice::WriteOnly));
        pattern.write("10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n");
        pattern.close();
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session && session->createProject("chooser", {}));
        auto* project = session->project();
        const QUrl file = QUrl::fromLocalFile(pattern.fileName());
        QVERIFY2(edi_app::wait_for_load_answered(*project, project->loadDataIntoNewExperiment(file)),
                 qPrintable(project->lastError()));
        QTRY_VERIFY2_WITH_TIMEOUT(project->readyForEdit(), qPrintable(project->undoBlocked()), 15000);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import edi.app
            ApplicationWindow {
                id: window
                width: 900; height: 900; visible: true
                readonly property var target: Session.project.currentExperiment
                readonly property var overlay: Overlay.overlay
                function open(way) {
                    if (way === "address") address.openFor("data", window.target);
                    else if (way === "online") online.openFor("data", window.target);
                    else if (way === "series") group.askFileSeries(window.target, "file:/run.h5", 3);
                }
                function finish(way) {
                    if (way === "address") address.close();
                    else if (way === "online") online.close();
                    else {
                        group.webRequest = 7;  // the request the answer was given for
                        if (way === "browser cancel") WebFiles.cancelled(7);
                        else WebFiles.failed(7, "refused");
                    }
                }
                WebAddressDialog { id: address; project: Session.project }
                OnlineLoadDialog { id: online; project: Session.project }
                ExperimentsGroup { id: group; width: 600; project: Session.project }
            })", QUrl());
        QScopedPointer<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        QSignalSpy asked(project, &edi_app::ProjectViewModel::oneWayAsked);
        project->askReplacing(project->currentExperiment(), QJSValue());
        QCOMPARE(asked.count(), 1);
        project->answerOneWay(asked.at(0).at(0).toInt(), true);
        QVERIFY(QMetaObject::invokeMethod(window.data(), "open", Q_ARG(QVariant, way)));
        if (way == "series") {
            QObject* dialog = nullptr;
            const auto shown = [&] {
                for (QObject* each : window->property("overlay").value<QObject*>()->findChildren<QObject*>())
                    if (each->property("patterns").toInt() == 3 && each->property("visible").toBool()) dialog = each;
                return dialog != nullptr;
            };
            QTRY_VERIFY(shown());
            QVERIFY(QMetaObject::invokeMethod(dialog, "reject"));
        } else {
            QVERIFY(QMetaObject::invokeMethod(window.data(), "finish", Q_ARG(QVariant, way)));
        }
        QTest::qWait(300);  // a dialog closes at the end of its transition
        QVERIFY(!project->loadDataInto(project->currentExperiment(), file));
        QCOMPARE(asked.count(), 2);
    }
    // Another chooser that is cancelled, or fails, leaves the answer to the load it was given for.
    void anotherChooserLeavesTheAnswer() {
        edi_app::use_fresh_settings();
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QFile pattern(root.filePath("pattern.xye"));
        QVERIFY(pattern.open(QIODevice::WriteOnly));
        pattern.write("10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n");
        pattern.close();
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session && session->createProject("chooser", {}));
        auto* project = session->project();
        const QUrl file = QUrl::fromLocalFile(pattern.fileName());
        QVERIFY2(edi_app::wait_for_load_answered(*project, project->loadDataIntoNewExperiment(file)),
                 qPrintable(project->lastError()));
        QTRY_VERIFY2_WITH_TIMEOUT(project->readyForEdit(), qPrintable(project->undoBlocked()), 15000);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import edi.app
            ApplicationWindow {
                width: 900; height: 900; visible: true
                function finish() {
                    group.webRequest = 7;
                    group.instrumentRequest = 8;
                    WebFiles.cancelled(8);
                    WebFiles.failed(9, "refused");
                }
                ExperimentsGroup { id: group; width: 600; project: Session.project }
            })", QUrl());
        QScopedPointer<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        QSignalSpy asked(project, &edi_app::ProjectViewModel::oneWayAsked);
        project->askReplacing(project->currentExperiment(), QJSValue());
        QCOMPARE(asked.count(), 1);
        project->answerOneWay(asked.at(0).at(0).toInt(), true);
        QVERIFY(QMetaObject::invokeMethod(window.data(), "finish"));
        (void)project->loadDataInto(project->currentExperiment(), file);
        QCOMPARE(asked.count(), 1);
    }
    // The account store refuses to save the existing ChatGPT login without a named identity while a removal stands,
    // so an unnamed readback of a re-add leaves the saved accounts and the removal as they were.
    void unnamedReAddIsNotSaved() {
        edi_app::use_fresh_settings();
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);  // publishes the settings path the store writes to
        edi_app::AssistantAccounts store(edi_app::settings_file_path(), edi_app::AssistantAccounts::defaultAccountsRoot());
        auto kept = store.createDefaultChatGpt();
        kept.email = "kept@example.invalid";
        store.save(kept);
        store.setDefaultRemoved(true);
        store.setLoginRemoved("removed@example.invalid", true);
        const auto before = store.accounts(edi_app::AssistantProviderId::ChatGpt);
        const auto removedBefore = store.removedLogins();
        auto unnamed = store.createDefaultChatGpt();
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, store.save(unnamed));
        QCOMPARE(store.accounts(edi_app::AssistantProviderId::ChatGpt).size(), before.size());
        QVERIFY(store.defaultRemoved());
        QCOMPARE(store.removedLogins(), removedBefore);
        QVERIFY(store.removedLogins().contains("removed@example.invalid"));
        // A named identity comes back, and its own removal and the existing login's are lifted.
        unnamed.email = "removed@example.invalid";
        store.save(unnamed);
        QCOMPARE(store.accounts(edi_app::AssistantProviderId::ChatGpt).size(), before.size() + 1);
        QVERIFY(!store.defaultRemoved());
        QVERIFY(!store.removedLogins().contains("removed@example.invalid"));
    }
#if defined(EDI_ASSISTANT_GUARD_PATH) && (defined(Q_OS_LINUX) || defined(Q_OS_MACOS))
    // The adverse Copilot cases of the offline provider probe (accountTurn against the wire peer), run here so the
    // committed suite covers them: the conversation process names another account, an earlier process's log names
    // the right one while this process names none, the launch being replaced writes a matching log after this one
    // started, the account is named late, a setting kept or Auto without a
    // default, a lost bridge and a tool named late.
    void copilotAdverseVariants() {
        const auto python = QStandardPaths::findExecutable(QStringLiteral("python3"));
        if (python.isEmpty()) QSKIP("The wire peer needs python3");
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        QFile sample(scratch.filePath("sample.txt"));
        QVERIFY(sample.open(QIODevice::WriteOnly));
        sample.write("xxvisible fixture text");
        sample.close();
        for (const auto* scenario : {"copilot-other-process-account", "copilot-stale-log", "copilot-retiring-log",
                                     "copilot-delayed-process-account", "copilot-question-no-text", "copilot-question-composer",
                                     "copilot-question-at-limit", "copilot-question-exit-before-receipt", "copilot-question-late-output",
                                     "copilot-question-receipt-then-exit",
                                     "copilot-settings-kept", "copilot-settings-no-default", "copilot-bridge-lost",
                                     "copilot-late-name", "wrong-host", "copilot-partial-catalogue",
                                     "copilot-late-default", "copilot-personal-send", "copilot-work-send"}) {
            const auto folder = scratch.filePath(QString::fromLatin1(scenario));
            QVERIFY(QDir().mkpath(folder + "/home"));
            QFile fixture(folder + "/case.json");
            QVERIFY(fixture.open(QIODevice::WriteOnly));
            fixture.write(QJsonDocument(QJsonObject{
                {"provider", "copilot"}, {"scenario", scenario},
                {"account", QJsonObject{{"id", "acct-one"}, {"provider", "copilot"}, {"email", "octo-fixture"},
                    {"host", QLatin1StringView(scenario) == "copilot-work-send" ? "work.ghe.com" : "github.com"}}},
                {"runtimeEmail", "octo-fixture"}, {"otherId", "acct-two"}, {"otherLogin", "other-fixture"},
                {"file", sample.fileName()}}).toJson(QJsonDocument::Compact));
            fixture.close();
            // Copilot's child environment is an allow-list, so the peer gets its receipt, guard and scenario from its
            // own wrapper; its errors go beside the receipt, so a failing case shows them.
            const auto peer = folder + "/copilot";
            QFile wrapper(peer);
            QVERIFY(wrapper.open(QIODevice::WriteOnly));
            wrapper.write(QStringLiteral("#!/bin/sh\nexport EDI_PROVIDER_TEST_RECEIPT='%1' EDI_PROVIDER_TEST_GUARD='%2' "
                                         "EDI_PROVIDER_TEST_SCENARIO='%3'\nexec '%4' -I '%5' copilot \"$@\" 2>>'%1.stderr'\n")
                              .arg(folder + "/receipt.jsonl", QStringLiteral(EDI_ASSISTANT_GUARD_PATH), QString::fromLatin1(scenario), python,
                                   QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/assistant_providers/wire_peer.py"))
                              .toUtf8());
            wrapper.close();
            QVERIFY(wrapper.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
            auto env = QProcessEnvironment::systemEnvironment();
            for (const auto& name : env.keys())
                if (name.startsWith("CLAUDE") || name.startsWith("ANTHROPIC_") || name == "AI_AGENT") env.remove(name);
            env.insert("QT_QPA_PLATFORM", "offscreen");
            env.insert("HOME", folder + "/home");
            env.insert("XDG_DATA_HOME", folder + "/data");
            env.insert("XDG_CONFIG_HOME", folder + "/config");
            env.insert("EDI_PROVIDER_TEST_CASE", fixture.fileName());
            env.insert("EDI_PROVIDER_TEST_RECEIPT", folder + "/receipt.jsonl");
            env.insert("EDI_PROVIDER_TEST_GUARD", QStringLiteral(EDI_ASSISTANT_GUARD_PATH));
            env.insert("EDI_PROVIDER_TEST_SCENARIO", scenario);
            env.insert("EDI_COPILOT_DEVELOPMENT_EXECUTABLE", peer);
            env.insert("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE", "/nonexistent/claude");
            env.insert("EDI_CODEX_DEVELOPMENT_EXECUTABLE", "/nonexistent/codex");
            env.insert("ANTHROPIC_API_KEY", "fixture-api-key-never-displayed");
            env.insert("QT_LOGGING_RULES", "edi.assistant.elapsed=false");
            QProcess probe;
            probe.setProcessEnvironment(env);
            probe.setProcessChannelMode(QProcess::MergedChannels);
            probe.start(QCoreApplication::applicationFilePath(), {"accountTurn", "-maxwarnings", "0"});
            QVERIFY2(probe.waitForFinished(120000), scenario);
            auto output = QString::fromUtf8(probe.readAll());
            QFile peerErrors(folder + "/receipt.jsonl.stderr");
            if (peerErrors.open(QIODevice::ReadOnly)) output += "\npeer: " + QString::fromUtf8(peerErrors.readAll()).right(1500);
            QVERIFY2(probe.exitStatus() == QProcess::NormalExit && probe.exitCode() == 0,
                     qPrintable(QStringLiteral("%1:\n%2").arg(QString::fromLatin1(scenario), output.right(3500))));
        }
    }
#endif
    // Re-adding the existing ChatGPT login after one of its identities was removed stays pending until its sign-in
    // reads a login: choosing it and then another account leaves the saved accounts, the removal and the labels as they
    // were, and a removed identity's e-mail never labels a row.
    void cancelledReAddKeepsTheRemoval() {
        edi_app::use_fresh_settings();
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QSettings settings(edi_app::settings_file_path(), QSettings::IniFormat);
        const QJsonObject older{{"id", "older-identity"}, {"provider", "chatgpt"}, {"email", "older@example.invalid"}};
        settings.setValue("Assistant/Providers/chatgpt/accounts",
                          QJsonDocument(QJsonObject{{"version", 1}, {"accounts", QJsonArray{older}}}).toJson(QJsonDocument::Compact));
        settings.setValue("Assistant/Providers/chatgpt/existingLoginRemoved", true);
        settings.setValue("Assistant/Providers/chatgpt/removedExistingLogins", QStringList{"removed@example.invalid"});
        // A conversation saved before accounts were recorded, by the removed identity.
        const auto thread = QUuid::createUuid().toString(QUuid::WithoutBraces);
        settings.setValue("Assistant/Providers/chatgpt/sessions",
                          QJsonDocument(QJsonObject{{"version", 1}, {"threads", QJsonObject{{thread, QJsonObject{
                              {"thread", thread}, {"originator", "edi"}, {"provider", "chatgpt"},
                              {"email", "removed@example.invalid"}, {"updatedAt", 1.0}, {"title", "Old"}}}}}})
                              .toJson(QJsonDocument::Compact));
        settings.setValue("Assistant/activeAccount", "chatgpt/older-identity");
        settings.sync();
        const auto saved = settings.value("Assistant/Providers/chatgpt/accounts").toByteArray();
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        auto* assistant = session->assistant();
        const auto labels = [&] {
            QStringList seen;
            for (const auto& entry : assistant->accounts())
                if (entry.provider == "chatgpt") seen.append(entry.email);
            return seen;
        };
        QVERIFY2(!labels().contains("removed@example.invalid"), qPrintable(labels().join(", ")));
        assistant->switchAccount("chatgpt", QString());
        assistant->switchAccount("chatgpt", "older-identity");
        QSettings after(edi_app::settings_file_path(), QSettings::IniFormat);
        QCOMPARE(after.value("Assistant/Providers/chatgpt/accounts").toByteArray(), saved);
        QVERIFY(after.value("Assistant/Providers/chatgpt/existingLoginRemoved").toBool());
        QCOMPARE(after.value("Assistant/Providers/chatgpt/removedExistingLogins").toStringList(), QStringList{"removed@example.invalid"});
        QVERIFY2(!labels().contains("removed@example.invalid"), qPrintable(labels().join(", ")));
    }
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
    // The Account dialog connects the selected account itself: a primary Connect beside Close, and under the table the
    // sentence naming where that account's data goes; no second dialog for an existing account.
    void accountDialogConnectsTheSelectedAccount() {
        edi_app::use_fresh_settings();
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto program = scratch.filePath("claude");
        QFile script(program);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\nexit 1\n");
        script.close();
        QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const auto previous = qgetenv("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE");
        qputenv("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE", QFile::encodeName(program));
        const auto restore = qScopeGuard([&] {
            if (previous.isEmpty()) qunsetenv("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE");
            else qputenv("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE", previous);
        });
        edi_app::AssistantAccounts store(edi_app::settings_file_path(), edi_app::AssistantAccounts::defaultAccountsRoot());
        const auto before = store.active();
        auto record = store.create(edi_app::AssistantProviderId::Claude, {});
        record.email = "selected@example.invalid";
        store.save(record);
        store.setActive(edi_app::AssistantProviderId::Claude, record.id);
        // The next cases share this settings file: they start on the account that was active before.
        const auto unselect = qScopeGuard([&] {
            store.remove(edi_app::AssistantProviderId::Claude, record.id);
            if (before) store.setActive(before->provider, before->id);
            else store.setActive(edi_app::AssistantProviderId::ChatGpt, {});
        });
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        session->assistant()->switchAccount("claude", record.id);
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY2(window, qPrintable(component.errorString()));
        auto* dialog = root->findChild<QObject*>("assistant.accountDialog");
        QVERIFY(dialog && dialog->setProperty("parent", QVariant::fromValue(window->contentItem())));
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_VERIFY2_WITH_TIMEOUT(dialog->property("visible").toBool(), "The Account dialog must open", 1000);
        const auto item = [&](const char* name) {
            const auto find = [name](QQuickItem* from, auto&& self) -> QQuickItem* {
                if (from->objectName() == QLatin1StringView(name)) return from;
                for (auto* child : from->childItems())
                    if (auto* hit = self(child, self)) return hit;
                return nullptr;
            };
            QQuickItem* hit = nullptr;
            for (const char* part : {"contentItem", "footer"})
                if (!hit)
                    if (auto* start = dialog->property(part).value<QQuickItem*>()) hit = find(start, find);
            return hit;
        };
        auto* connect = item("assistant.connectAccount");
        QVERIFY2(connect, "The Account dialog must have its own Connect button");
        QCOMPARE(connect->property("text").toString(), QString("Connect"));
        QVERIFY2(connect->isEnabled(), "Connect is enabled for the selected, not connected account");
        auto* close = item("assistant.closeAccounts");
        QVERIFY(close);
        QVERIFY2(close->x() < connect->x(), "Close comes first and Connect, the action, is rightmost");
        auto* destination = item("assistant.accountDestination");
        QVERIFY2(destination && destination->isVisible(), "The selected account's destination sentence shows under the table");
        QVERIFY2(destination->property("text").toString().contains("Messages and project data go to Anthropic"),
                 qPrintable(destination->property("text").toString()));
        // An explanation under the table, so in the secondary text colour, not the values' colour.
        // ADR-0140's secondary text: #696969 in the light theme, #b1b1b1 in the dark one.
        const QString ink = destination->property("color").value<QColor>().name();
        QVERIFY2(ink == "#696969" || ink == "#b1b1b1", qPrintable(ink));
    }
#endif
    // One tool list for every provider: each runtime's names for edi's tools, as edi derives them, are the names that
    // runtime itself reported for edi's server (recorded from the real programs), and every edi tool gets one.
    void toolNamesMatchEachRuntime() {
        QFile file(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/assistant_providers/runtime_tool_names.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto recorded = QJsonDocument::fromJson(file.readAll()).object();
        QStringList loaders;
        for (const auto& value : recorded.value("loaders").toArray()) loaders.append(value.toString());
        QStringList catalogue;
        for (const auto& tool : edi_app::assistant_native_mcp_tools(edi_app::assistant_native_tool_specs()))
            catalogue.append(tool.toObject().value("name").toString());
        QVERIFY(catalogue.size() > 10);
        QCOMPARE(recorded.value("providers").toArray().size(), 3);
        for (const auto& value : recorded.value("providers").toArray()) {
            const auto entry = value.toObject();
            const auto provider = edi_app::assistant_provider_from_key(entry.value("provider").toString());
            if (!provider) QFAIL("The recorded provider is unknown");
            QStringList derived, reported;
            for (const auto& tool : entry.value("tools").toArray())
                derived.append(edi_app::assistant_provider_tool_name(*provider, tool.toString()));
            for (const auto& name : entry.value("reported").toArray())
                if (!loaders.contains(name.toString())) reported.append(name.toString());
            derived.sort();
            reported.sort();
            QCOMPARE(derived, reported);
            for (const auto& name : reported)
                QVERIFY2(entry.value("tools").toArray().contains(edi_app::assistant_provider_edi_tool(*provider, name)),
                         qPrintable(name));
            // Every tool of edi's list gets its own name, which maps back to it.
            QSet<QString> names;
            for (const auto& tool : catalogue) {
                const auto name = edi_app::assistant_provider_tool_name(*provider, tool);
                QCOMPARE(edi_app::assistant_provider_edi_tool(*provider, name), tool);
                names.insert(name);
            }
            QCOMPARE(names.size(), catalogue.size());
        }
        // Copilot's closed tool list holds every edi tool under that name, the skill loader and its page reader.
        const auto copilot = edi_app::CopilotSession::availableTools(catalogue);
        QCOMPARE(copilot.size(), catalogue.size() + 2);
        QVERIFY(copilot.contains("skill") && copilot.contains("web_fetch"));
        for (const auto& tool : catalogue)
            QVERIFY(copilot.contains(edi_app::assistant_provider_tool_name(edi_app::AssistantProviderId::Copilot, tool)));
        // The instructions and skills name the question tool as each provider calls it; Claude and Copilot have it from
        // edi's server, ChatGPT natively.
        QVERIFY(catalogue.contains("request_user_input"));
        // Codex's request_user_input_async exists only for ChatGPT.
        const QString policy = "ask with request_user_input, never request_user_input_async or plain text; then run_fit";
        QCOMPARE(edi_app::assistant_provider_text(edi_app::AssistantProviderId::ChatGpt, policy), policy);
        QCOMPARE(edi_app::assistant_provider_text(edi_app::AssistantProviderId::Claude, policy),
                 "ask with mcp__edi__request_user_input, never plain text; then mcp__edi__run_fit");
        QCOMPARE(edi_app::assistant_provider_text(edi_app::AssistantProviderId::Copilot, policy),
                 "ask with edi-request_user_input, never plain text; then edi-run_fit");
        QCOMPARE(edi_app::assistant_provider_text(edi_app::AssistantProviderId::Copilot, "edi-run_fit and mcp__edi__run_fit"),
                 "edi-run_fit and mcp__edi__run_fit");
        // After a slash, backtick, parenthesis or at a line start the name is still edi's; inside a word it is not.
        QCOMPARE(edi_app::assistant_provider_text(edi_app::AssistantProviderId::Copilot,
                                                  "create_experiment/load_data, `run_fit` (set_free)\nlist_parameters; my_run_fit run_fits"),
                 "edi-create_experiment/edi-load_data, `edi-run_fit` (edi-set_free)\nedi-list_parameters; my_run_fit run_fits");
        QFile skill(QStringLiteral(EDI_SOURCE_DIR "/data/assistant/skills/project-assistance/SKILL.md"));
        QVERIFY(skill.open(QIODevice::ReadOnly));
        const auto text = QString::fromUtf8(skill.readAll());
        QVERIFY(text.contains("request_user_input"));
        const QRegularExpression bare("(?<![\\w-])request_user_input(?![\\w-])");
        QVERIFY(!edi_app::assistant_provider_text(edi_app::AssistantProviderId::Copilot, text).contains(bare));
        QVERIFY(!edi_app::assistant_provider_text(edi_app::AssistantProviderId::Claude, text).contains(bare));
        // Every tool description names edi's tools as the provider calls them, never by the bare name.
        const auto served = edi_app::assistant_native_mcp_tools(edi_app::assistant_native_tool_specs());
        for (const auto provider : {edi_app::AssistantProviderId::Claude, edi_app::AssistantProviderId::Copilot}) {
            const auto spelled = QString::fromUtf8(QJsonDocument(edi_app::assistant_provider_tools(provider, served)).toJson());
            for (const auto& tool : catalogue) {
                const QRegularExpression bareTool(QStringLiteral("\"description\": \"[^\"]*(?<![\\w-])%1(?![\\w-])").arg(QRegularExpression::escape(tool)));
                QVERIFY2(!spelled.contains(bareTool), qPrintable(tool));
            }
            QCOMPARE(edi_app::assistant_provider_tools(provider, served).size(), served.size());
        }
        QVERIFY(QJsonDocument(edi_app::assistant_provider_tools(edi_app::AssistantProviderId::ChatGpt, served)).toJson() ==
                QJsonDocument(served).toJson());
        // Every provider reads the same research guidance, web reading included; edi's research tool is spelled as
        // the provider calls it and the ordinary word "research" is left alone.
        const QString research = "A. Use hosted public search/read when needed. No research detour is required.\nB. Then look "
                                 "things up with `research`. Search https://easydiffraction.org/.\nC.";
        QCOMPARE(edi_app::assistant_provider_instructions(edi_app::AssistantProviderId::ChatGpt, research), research);
        for (const auto provider : {edi_app::AssistantProviderId::Claude, edi_app::AssistantProviderId::Copilot}) {
            auto expected = research;
            expected.replace("`research`", QLatin1Char('`') + edi_app::assistant_provider_tool_name(provider, "research") + QLatin1Char('`'));
            QCOMPARE(edi_app::assistant_provider_instructions(provider, research), expected);
        }
        QCOMPARE(edi_app::assistant_provider_text(edi_app::AssistantProviderId::Copilot, "No research detour; call `research`."),
                 "No research detour; call `edi-research`.");
    }
    void fitReportCardShowsTheStandardFitTable() {
        // The standard fit's card shows edi's own table from the fit records, for that tool's row only.
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import edi.app\nAssistantFitReport { width: 400 }", QUrl());
        QScopedPointer<QObject> card(component.create());
        QVERIFY2(card, qPrintable(component.errorString()));
        const QString table = "Fit: completed (plateau)\nReduced chi-square: 1.297  N 3098  P 15\n";
        card->setProperty("payload", QVariantMap{{"tool", "run_fit_sequence"},
                                                 {"nativeOutcome", QVariantMap{{"status", "done"}, {"report_table", table}}}});
        QCOMPARE(card->property("table").toString(), table);
        QVERIFY(card->property("shown").toBool());
        card->setProperty("payload", QVariantMap{{"tool", "run_fit"},
                                                 {"nativeOutcome", QVariantMap{{"status", "done"}, {"report_table", table}}}});
        QVERIFY(!card->property("shown").toBool());
    }
    void researchToolReadsOnlyTheCatalogue() {
        // Every provider is offered the same research tool, and its bundled pages and citations need no network.
        const auto names = edi_app::assistant_native_tool_names();
        QVERIFY(names.contains(QStringLiteral("research")) && edi_app::assistant_native_tool(QStringLiteral("research")));
        int network = 0;
        const edi::research::Get get = [&](const std::string&, const edi::research::Limits&) {
            ++network;
            return edi::research::Response{};
        };
        const auto run = [&](const QJsonObject& request) {
            const auto text = QJsonDocument(request).toJson(QJsonDocument::Compact).toStdString();
            return QJsonDocument::fromJson(QByteArray::fromStdString(edi::research::run(text, get))).object();
        };
        const auto found = run({{"operation", "search"}, {"query", "Caglioti peak width"}});
        QCOMPARE(found.value("status").toString(), QStringLiteral("ok"));
        const auto results = found.value("results").toArray();
        QVERIFY(!results.isEmpty() && results.size() <= 5);
        QVERIFY(std::any_of(results.begin(), results.end(), [](const QJsonValue& hit) {
            return hit.toObject().value("id").toString() == QStringLiteral("physics/profiles/cw");
        }));
        const auto page = run({{"operation", "fetch"}, {"source", "https://easydiffraction.org/physics/profiles/cw/"}, {"section", "Caglioti"}});
        QVERIFY2(page.value("status").toString() == QStringLiteral("ok") &&
                     page.value("text").toString().contains(QStringLiteral("H^2=U\\tan^2\\theta")),
                 qPrintable(QJsonDocument(page).toJson()));
        QCOMPARE(page.value("revision").toString(), QString::fromLatin1(edi::build_commit()));
        const auto paper = run({{"operation", "fetch"}, {"source", "doi:10.1107/S0021889898009856"}});
        QCOMPARE(paper.value("status").toString(), QStringLiteral("metadata_only"));
        QVERIFY(paper.value("citation").toString().contains(QStringLiteral("McCusker")));
        for (const char* refused : {"https://example.com/", "https://192.168.1.1/physics/",
                                    "http://easydiffraction.org/physics/profiles/cw/", "/etc/passwd", "file:///etc/passwd",
                                    "~/project/notes.md"})
            QCOMPARE(run({{"operation", "fetch"}, {"source", refused}}).value("status").toString(), QStringLiteral("source_denied"));
        QCOMPARE(network, 0);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, edi_app::assistant_native_arguments(
            QStringLiteral("research"), QJsonObject{{"operation", "search"}, {"source", "x"}}));
        edi_app::assistant_native_arguments(QStringLiteral("research"),
                                            QJsonObject{{"operation", "fetch"}, {"source", "toby-2006"}, {"part", 2}});
    }
    // Which objects are accepted follows the published schemas of the assistant's tools (required fields, no others, the
    // limits of max_bytes and part) and, for the background, the stated 512 anchors per page. The class of a refusal and
    // its error/field are a pin of today's output.
    void nativeArgumentShapes_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QJsonObject>("args");
        QTest::addColumn<QString>("outcome");  // ok | invalid | runtime | <error>/<field> of an ActionRefusal
        const auto row = [](const char* tag, const char* name, const QJsonObject& args, const char* outcome) {
            QTest::newRow(tag) << QString::fromLatin1(name) << args << QString::fromLatin1(outcome);
        };
        row("report", "show_report", {}, "ok");
        row("report-extra", "show_report", {{"purpose", "x"}, {"extra", 1}}, "invalid");
        row("report-blank-purpose", "show_report", {{"purpose", "  "}}, "invalid");
        row("sequence-scope-text", "run_fit_sequence", {{"scope", "all"}}, "runtime");
        row("research-search", "research", {{"operation", "search"}, {"query", "profile"}}, "ok");
        row("research-group", "research", {{"operation", "search"}, {"query", "profile"}, {"group", "web"}}, "runtime");
        row("research-part-0", "research", {{"operation", "fetch"}, {"source", "toby-2006"}, {"part", 0}}, "runtime");
        row("research-part-half", "research", {{"operation", "fetch"}, {"source", "toby-2006"}, {"part", 1.5}}, "runtime");
        row("research-operation", "research", {{"operation", "browse"}}, "runtime");
        row("diagnostics", "diagnostics", {}, "ok");
        row("diagnostics-empty", "diagnostics", {{"developer_feedback", ""}}, "invalid");
        row("anchors-512", "inspect_data", {{"dataset_id", "d"}, {"start", 0}, {"count", 512}, {"source", "background"}}, "ok");
        row("anchors-513", "inspect_data", {{"dataset_id", "d"}, {"start", 0}, {"count", 513}, {"source", "background"}}, "runtime");
        row("project", "create_project", {}, "ok");
        row("project-name-empty", "create_project", {{"name", ""}}, "unsupported_input/field");
        row("project-title-number", "create_project", {{"title", 5}}, "unsupported_input/field");
        row("estimate", "estimate_background", {{"experiment", "hrpt"}}, "ok");
        row("estimate-empty", "estimate_background", {{"experiment", ""}}, "target_unavailable/experiment");
        row("estimate-none", "estimate_background", {}, "invalid");
        row("load-data", "load_data", {{"experiment", "hrpt"}, {"file_id", "f1"}}, "ok");
        row("load-data-extra", "load_data", {{"experiment", "hrpt"}, {"file_id", "f1"}, {"extra", 1}}, "invalid");
        row("load-data-no-file", "load_data", {{"experiment", "hrpt"}}, "input_required/file_id");
        row("load-data-no-experiment", "load_data", {{"file_id", "f1"}}, "target_unavailable/experiment");
        row("type-no-experiment", "set_experiment_type", {{"axis", "beamMode"}, {"token", "neutron"}}, "target_unavailable/experiment");
        row("relation-remove", "edit_relation", {{"id", "a1"}, {"operation", "alias_remove"}}, "ok");
        row("relation-operation", "edit_relation", {{"id", "a1"}, {"operation", "alias_swap"}, {"value", "x"}}, "invalid");
        row("relation-flag-text", "edit_relation", {{"id", "c1"}, {"operation", "constraint_enabled"}, {"value", "yes"}}, "invalid");
        row("experiment-select", "edit_experiment", {{"experiment", "hrpt"}, {"operation", "select"}}, "ok");
        row("experiment-region", "edit_experiment", {{"experiment", "hrpt"}, {"operation", "exclusion_start"}, {"region", "r1"}, {"value", 10.5}}, "ok");
        row("experiment-cutoff-text", "edit_experiment", {{"experiment", "hrpt"}, {"operation", "cutoff_widths"}, {"value", "8"}}, "invalid_range/value");
        row("experiment-phase-flag", "edit_experiment", {{"experiment", "hrpt"}, {"operation", "phase_enabled"}, {"phase", "lbco"}, {"value", 1}}, "unsupported_input/value");
        row("experiment-operation", "edit_experiment", {{"experiment", "hrpt"}, {"operation", "rename"}}, "unsupported_input/field");
        row("experiment-empty", "edit_experiment", {{"experiment", ""}, {"operation", "select"}}, "target_unavailable/experiment");
        row("structure-create", "create_structure", {}, "ok");
        row("structure-none", "edit_structure", {{"operation", "select"}}, "target_unavailable/structure");
        row("atom-remove", "edit_atom", {{"structure", "lbco"}, {"operation", "remove"}, {"atom", "La"}}, "ok");
        row("atom-remove-no-atom", "edit_atom", {{"structure", "lbco"}, {"operation", "remove"}}, "invalid");
        row("file-read", "read_selected_file", {{"file_id", "f1"}, {"offset", 0}, {"max_bytes", 65536}}, "ok");
        row("file-read-too-much", "read_selected_file", {{"file_id", "f1"}, {"offset", 0}, {"max_bytes", 65537}}, "invalid_range/max_bytes");
        row("file-read-negative", "read_selected_file", {{"file_id", "f1"}, {"offset", -1}, {"max_bytes", 0}}, "invalid_range/offset");
        row("background-remove", "edit_background", {{"experiment", "hrpt"}, {"operation", "remove"}, {"id", "p1"}}, "ok");
        row("save", "save_project", {}, "ok");
        row("save-fresh", "save_project", {{"destination", "fresh"}, {"name", "copy"}}, "ok");
        row("save-current-name", "save_project", {{"destination", "current"}, {"name", "x"}}, "invalid");
        row("save-elsewhere", "save_project", {{"destination", "elsewhere"}}, "invalid");
        row("values", "set_parameters", {{"values", QJsonArray{}}}, "ok");
        row("undo-extra", "undo_fit", {{"note", "x"}}, "invalid");
        row("unknown-tool", "delete_everything", {}, "invalid");
    }
    void nativeArgumentShapes() {
        QFETCH(QString, name);
        QFETCH(QJsonObject, args);
        QFETCH(QString, outcome);
        QString actual = QStringLiteral("ok");
        try { edi_app::assistant_native_arguments(name, args); }
        catch (const edi_app::ActionRefusal& refusal) {
            actual = QString::fromLatin1(refusal.error) + QLatin1Char('/') + QString::fromLatin1(refusal.field);
        }
        catch (const std::invalid_argument&) { actual = QStringLiteral("invalid"); }
        catch (const std::runtime_error&) { actual = QStringLiteral("runtime"); }
        QCOMPARE(actual, outcome);
    }
    void shownStepFallback_data() {
        QTest::addColumn<QString>("fault");
        for (const auto* fault : {"absent", "covered", "disabled", "late", "mute", "working", "unrelated-motion"})
            QTest::newRow(fault) << QString::fromLatin1(fault);
    }
    void shownStepFallback() {
        QFETCH(QString, fault);
        // ADR-0057 times an unresponsive control separately from the whole item.
        // Observer wall time also includes event-loop stalls and ordinary fallback.
        const QString control = QStringLiteral("experiments.create");
        const QString tool = QStringLiteral("create_experiment");
        const QJsonObject step{{"tool", tool}, {"arguments", QJsonObject{}}};
        const auto restore = offlinePeer(QJsonArray{step, step});
        QTemporaryDir storage;
        QVERIFY2(storage.isValid(), "The actor needs its own real run log");
        edi_app::RunLog log({storage.path(), {}, 3, 5'000'000, false});
        auto* previous = edi_app::RunLog::instance();
        edi_app::RunLog::install(&log);
        const auto restoreLog = qScopeGuard([&] { edi_app::RunLog::install(previous); });
        QVERIFY2(log.start({}), "The app's regular logging path must write to disk");
        log.setLevel("Info");

        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY2(window, "The actor must have a real app window");
        window->requestActivate();
        QVERIFY2(QTest::qWaitForWindowActive(window), "Shown input needs the active app window");
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY2(session && (session->hasProject() || session->startUntitledProject()) && session->untitled(),
                 "The fallback actor must use untitled work without a saved fixture directory");
        auto* project = session->project();
        QVERIFY2(project, "Tool effects are counted on the original project owner");
        QVERIFY2(project->loadStructure(QUrl::fromLocalFile(QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/assistant_save_replay/lbco.cif")),
                 "The saved independent structure enables the ordinary Experiment page");
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(true);
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        const auto find = [window](const QString& name) { return namedItem(window->contentItem(), name); };
        QQuickItem* tab = nullptr;
        QTRY_VERIFY2(take(tab, find("appBar.tab.experiment")) && tab->isEnabled(),
                     "The actual Experiment tab must be reachable before injecting a control fault");
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, tab->mapToScene(tab->boundingRect().center()).toPoint());
        QQuickItem* target = nullptr;
        QTRY_VERIFY2(take(target, find(control)) && target->isVisible() && target->isEnabled(),
                     "The original Create experiment control exists before the fault");
        const QPointer<QQuickItem> original(target);
        QSignalSpy genuineClicks(target, SIGNAL(clicked()));
        QVERIFY2(genuineClicks.isValid(), "The actor can observe the real button's click delivery");

        const bool replacement = fault == "mute" || fault == "late";
        QScopedPointer<QObject> faultItem;
        QTimer followCoveredButton;
        HeldAssistantPress held, nextInput;
        if (replacement || fault == "covered") {
            QQmlComponent faultComponent(&engine);
            faultComponent.setData(replacement
                ? "import QtQuick.Controls\nButton { anchors.fill: parent; property int taken: 0; onClicked: ++taken }"
                : "import QtQuick\nMouseArea { objectName: \"acceptance.cover\" }", QUrl());
            faultItem.reset(faultComponent.create());
            auto* item = qobject_cast<QQuickItem*>(faultItem.data());
            QVERIFY2(item, qPrintable(faultComponent.errorString()));
            if (replacement) {
                // The Create button's parent is a Row. A sibling would take a
                // new slot. The substitute fills the existing slot instead.
                item->setParentItem(target);
                item->setZ(1);
                original->setObjectName("acceptance.original");
                item->setObjectName(control);
                held.target = item;
                window->installEventFilter(&held);
            } else {
                item->setParentItem(window->contentItem());
                item->setZ(10000);
                const auto follow = [original, item] {
                    if (!original) return;
                    const auto box = original->mapRectToItem(item->parentItem(),
                        QRectF(0, 0, original->width(), original->height()));
                    item->setPosition(box.topLeft());
                    item->setSize(box.size());
                };
                follow();
                connect(&followCoveredButton, &QTimer::timeout, item, follow);
                followCoveredButton.start(16);
            }
            QTRY_VERIFY2(sceneBox(*item).contains(sceneBox(*target).center()),
                         "The fault item actually covers the real button's hit point");
        } else if (fault == "absent" || fault == "unrelated-motion") {
            original->setObjectName("acceptance.original");
            QVERIFY2(!find(control), "The missing control has no same-name substitute in the app");
        } else if (fault == "disabled") {
            original->setEnabled(false);
            QVERIFY2(!original->isEnabled(), "The original target is effectively disabled");
        }

        // A separate viewport changes its scroll position while Create stays absent.
        // It does not cover the control or take focus, so it cannot advance that step.
        QScopedPointer<QObject> unrelatedViewport;
        int moved = 0;
        QTimer unrelatedMotion;
        if (fault == "unrelated-motion") {
            QQmlComponent viewportComponent(&engine);
            viewportComponent.setData("import QtQuick\nFlickable { width: 40; height: 40; contentHeight: 20000; interactive: false }", QUrl());
            unrelatedViewport.reset(viewportComponent.create());
            auto* viewport = qobject_cast<QQuickItem*>(unrelatedViewport.data());
            QVERIFY2(viewport, qPrintable(viewportComponent.errorString()));
            viewport->setParentItem(window->contentItem());
            viewport->setPosition(QPointF(window->width() - 50, window->height() - 50));
            QVERIFY2(viewport->isVisible() && !sceneBox(*viewport).intersects(sceneBox(*original)),
                     "Unrelated visible scroll motion stays away from the Create hit box");
            connect(&unrelatedMotion, &QTimer::timeout, viewport, [viewport, &moved] {
                viewport->setProperty("contentY", viewport->property("contentY").toDouble() + 24);
                ++moved;
            });
            unrelatedMotion.start(100);
        }

        const auto count = [project] { return project->assistantProject()->experiments.size(); };
        const auto base = count();
        QList<decltype(count())> effects;
        QElapsedTimer elapsed;
        QList<qint64> effectTimes;
        qint64 firstRevealAt = -1;
        int firstPress = 0, secondPress = 0, muteClicks = 0;
        QPointF pointer;
        QObject observation;
        connect(assistant, &edi_app::AssistantViewModel::actionControlsRequested, &observation, [&] {
            if (elapsed.isValid() && firstRevealAt < 0) firstRevealAt = elapsed.elapsed();
        });
        connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observation, [&](const QPointF& point) { pointer = point; });
        connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observation, [&] {
            auto* shown = find(control);
            if (!shown || !sceneBox(*shown).contains(pointer)) return;
            if (count() == base) ++firstPress;
            if (count() == base + 1 && shown == original) ++secondPress;
        });
        connect(project, &edi_app::ProjectViewModel::edited, &observation, [&] {
            const auto now = count();
            if (now == base || (!effects.isEmpty() && effects.back() == now)) return;
            effects.append(now);
            effectTimes.append(elapsed.elapsed());
            if (effects.size() != 1) return;
            followCoveredButton.stop();
            unrelatedMotion.stop();
            if (replacement && faultItem) muteClicks = faultItem->property("taken").toInt();
            if (original) {
                original->setObjectName(control);
                original->setEnabled(true);
            }
            if (auto* item = qobject_cast<QQuickItem*>(faultItem.data())) {
                item->setVisible(false);
                item->setObjectName("acceptance.retired");
            }
            if (fault == "late") {
                nextInput.target = original;
                window->installEventFilter(&nextInput);
            }
        });
        if (fault == "unrelated-motion") {
            QTRY_VERIFY2_WITH_TIMEOUT(moved >= 5, "The unrelated viewport is already scrolling when the tool starts", 1500);
            QVERIFY2(unrelatedViewport->property("contentY").toDouble() >= 120 && !find(control),
                     "The observed motion leaves the requested control absent");
        }
        const int movesAtSend = moved;
        elapsed.start();
        assistant->send("Create two new experiments with two separate ordinary actions.");
        const int loggedWaitLimit = shownControlLimit + shownObservationMargin;
        // The watchdog's 500 ms look period can elapse before it notices a stuck control.
        // The unrelated-motion effect must also reach the observer after ordinary fallback.
        constexpr int shownLookPeriod = 500;
        const bool waitForOwnControl = fault == "absent" || fault == "mute";
        const int firstEffectLimit =
            fault == "working" || waitForOwnControl
                ? shownItemLimit + shownObservationMargin
                : loggedWaitLimit + (fault == "unrelated-motion" ? shownLookPeriod : 0);
        constexpr int nextLimit = shownItemLimit + shownObservationMargin;
        QTRY_VERIFY2_WITH_TIMEOUT(firstRevealAt >= 0, "The local peer's first item reaches the app's shown-control route", 10000);
        QTRY_VERIFY2_WITH_TIMEOUT(!effectTimes.isEmpty(), "The initial effect must arrive within the shown step's limit", firstEffectLimit);
        const auto firstEffectDelay = effectTimes[0] - firstRevealAt;
        QVERIFY2(firstEffectDelay >= 0 && firstEffectDelay <= firstEffectLimit,
                 qPrintable(QStringLiteral("The first effect took %1 ms from control reveal after %2 ms of peer admission. The limit is %3 ms.")
                     .arg(firstEffectDelay).arg(firstRevealAt).arg(firstEffectLimit)));
        if (fault == "unrelated-motion" && firstEffectDelay >= 500)
            QVERIFY2(moved > movesAtSend, "Unrelated scroll motion continues while the stuck control is waiting");
        QTRY_COMPARE_WITH_TIMEOUT(count(), base + 2, nextLimit);
        QVERIFY2(effectTimes.size() == 2 && effectTimes[1] - effectTimes[0] <= nextLimit,
                 "The following shown item settles within its own total limit");
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 5000);
        QVERIFY2(assistant->showActions() && secondPress > 0, "The following tool really shows its genuine Create control");
        QCOMPARE(genuineClicks.size(), fault == "working" ? 2 : 1);
        if (fault == "working") QVERIFY2(firstPress > 0, "An ordinary working first step reaches the real pointer press");
        if (replacement) QVERIFY2(muteClicks == 1, "The mute control receives a genuine click and makes no project edit of its own");
        if (fault == "late") {
            QVERIFY2(held.press && held.release, "The late control retained both original device-stamped events");
            QVERIFY2(nextInput.press && nextInput.release && nextInput.press->pointingDevice() == held.press->pointingDevice() &&
                         nextInput.press->timestamp() > held.release->timestamp(),
                     "A later genuine action took a new input frame on the same device before replay");
            QVERIFY2(original && original->isVisible() && original->isEnabled(), "The late replay addresses a live original action");
            // The newly added rows moved the button. Preserve the retired
            // device and stamps at its current hit rectangle on both sides of the backstop.
            const auto replayRetiredClick = [&] {
                const auto centre = sceneBox(*original).center();
                for (const auto* saved : {held.press.get(), held.release.get()}) {
                    QMouseEvent replay(saved->type(), centre, window->mapToGlobal(centre),
                                       saved->button(), saved->buttons(), saved->modifiers(), saved->pointingDevice());
                    replay.setTimestamp(saved->timestamp());
                    QCoreApplication::sendEvent(window, &replay);
                }
                QCoreApplication::processEvents();
            };
            QVERIFY2(elapsed.elapsed() < shownItemLimit,
                     "The first replay follows retirement and precedes the original item's backstop");
            replayRetiredClick();
            QCOMPARE(genuineClicks.size(), 1);
            QCOMPARE(count(), base + 2);
            QTRY_VERIFY2_WITH_TIMEOUT(held.sincePress.elapsed() >= shownItemLimit,
                                     "The second replay is past the backstop even when measured from the original press", nextLimit);
            QVERIFY2(original && original->isVisible() && original->isEnabled(), "The real control still admits ordinary input at the second replay");
            replayRetiredClick();
            QCOMPARE(genuineClicks.size(), 1);
        }
        QCOMPARE(effects, (QList<decltype(count())>{base + 1, base + 2}));
        QCOMPARE(count(), base + 2);

        const auto errors = assistantErrors(log);
        QCOMPARE(errors.size(), fault == "working" ? 0 : 1);
        if (fault != "working") {
            const auto& error = errors.front();
            QVERIFY2(error.contains("tool create_experiment") && error.contains("control experiments.create"), qPrintable(error));
            QVERIFY2(error.contains("page experiment") && error.contains("group group.experiments"), qPrintable(error));
            const auto wait = QRegularExpression(R"(waited (\d+) ms)").match(error);
            QVERIFY2(wait.hasMatch(), qPrintable(error));
            const auto totalWait = wait.captured(1).toLongLong();
            if (waitForOwnControl) {
                QVERIFY2(error.contains("did not answer within 10 s"), qPrintable(error));
                QVERIFY2(totalWait >= shownControlLimit && totalWait <= nextLimit,
                         qPrintable(error));
            } else {
                QVERIFY2(totalWait <= loggedWaitLimit, qPrintable(error));
            }
            if (fault == "absent" || fault == "unrelated-motion") QVERIFY2(error.contains("not in the window"), qPrintable(error));
            if (fault == "covered") QVERIFY2(error.contains("covered by") && error.contains("acceptance.cover"), qPrintable(error));
            if (fault == "disabled") QVERIFY2(error.contains("enabled no"), qPrintable(error));
        }
    }

    void saveAndReportSurviveLostCue_data() {
        QTest::addColumn<QString>("lostTool");
        QTest::newRow("save") << QStringLiteral("save_project");
        QTest::newRow("report") << QStringLiteral("show_report");
    }

    void saveAndReportSurviveLostCue() {
        QFETCH(QString, lostTool);
        QTemporaryDir storage;
        QVERIFY2(storage.isValid(), "Save and Report require their own project and run log directory");
        const QString receipt = storage.filePath("receipt");
        const auto restore = offlinePeer({
            QJsonObject{{"tool", "save_project"}, {"arguments", QJsonObject{{"destination", "current"}}}},
            QJsonObject{{"tool", "show_report"}, {"arguments", QJsonObject{}}},
        }, receipt);
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unrecorded = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QDir copy(storage.filePath("editable-project"));
        QVERIFY2(copyEditableProject(copy), "Save operates on an independent, writable copy of a saved project");
        edi_app::RunLog log({storage.path(), {}, 3, 5'000'000, false});
        auto* previous = edi_app::RunLog::instance();
        edi_app::RunLog::install(&log);
        const auto restoreLog = qScopeGuard([&] { edi_app::RunLog::install(previous); });
        QVERIFY2(log.start({}), "A lost cue must be diagnosed in the ordinary run log");

        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY2(window, "The standard window exposes the real Save and Report controls");
        window->requestActivate();
        QVERIFY2(QTest::qWaitForWindowActive(window), "Shown input uses the active app window");
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY2(session && session->openProject(QUrl::fromLocalFile(copy.absolutePath())) && !session->needsSaveAs(),
                 "The ordinary Save route has an owned current directory and requires no human chooser");
        const QPointer<edi_app::ProjectViewModel> project(session->project());
        QVERIFY2(project, "Both operations apply to the same original project");
        const QString title = QStringLiteral("Acceptance edit saved after a lost cue");
        project->setTitle(title);
        const auto diskTitle = [&] {
            const auto saved = edi::load_project(copy.absolutePath().toStdString(), edi::ProjectLoadMode::Construction);
            return QString::fromStdString(saved.metadata.title);
        };
        QVERIFY2(project->modified() && diskTitle() != title, "The unsaved title distinguishes a real disk Save from a cue or reply");

        const auto find = [window](const QString& name) { return namedItem(window->contentItem(), name); };
        const QString saveName = QStringLiteral("appBar.button.save");
        const QString reportName = QStringLiteral("appBar.tab.report");
        QQuickItem* save = nullptr;
        QQuickItem* report = nullptr;
        QTRY_VERIFY2(take(save, find(saveName)) && save->isVisible() && save->isEnabled() &&
                         take(report, find(reportName)) && report->isVisible() && report->isEnabled(),
                     "Both genuine controls are usable before either cue is lost");
        QVERIFY2(!report->property("checked").toBool(), "Report starts unopened so its navigation is observable");
        const bool loseSave = lostTool == "save_project";
        const QPointer<QQuickItem> lost(loseSave ? save : report);
        const QPointer<QQuickItem> intact(loseSave ? report : save);
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(true);
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        QPointF pointer;
        int lostCues = 0, lostPresses = 0, intactPresses = 0;
        QObject observer;
        connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&](const QPointF& position) {
            pointer = position;
            if (lostCues != 0 || !lost || !sceneBox(*lost).contains(pointer)) return;
            ++lostCues;
            // Lose the visual target between movement and press while the underlying Save/Report action remains valid.
            lost->setOpacity(0);
        });
        connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&] {
            if (lost && sceneBox(*lost).contains(pointer)) ++lostPresses;
            if (intact && intact->isVisible() && sceneBox(*intact).contains(pointer)) ++intactPresses;
        });
        assistant->send("Save the current project, then open its Report preview.");
        constexpr int limit = shownItemLimit + shownObservationMargin;
        QTRY_COMPARE_WITH_TIMEOUT(lostCues, 1, limit);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), limit);
        QVERIFY2(lost && lost->opacity() == 0 && assistant->showActions(), "The cue stays lost without turning off Show actions");
        QVERIFY2(project && session->project() == project && !project->modified(), "The ordinary Save settles on the original project");
        QCOMPARE(diskTitle(), title);
        QCOMPARE(lostPresses, 0);
        QCOMPARE(intactPresses, 1);
        QQuickItem* preview = nullptr;
        QTRY_VERIFY2(report->property("checked").toBool() && take(preview, find("report.preview")) &&
                         preview->isVisible() && preview->property("drawn").toBool() &&
                         preview->property("report").value<QObject*>() == project->report(),
                     "Report opens the original project's live preview");
        const auto errors = assistantErrors(log);
        QCOMPARE(errors.size(), 1);
        QVERIFY2(errors.front().contains("tool " + lostTool) &&
                     errors.front().contains("control " + (loseSave ? saveName : reportName)),
                 qPrintable(errors.front()));
        // The answer of the call whose click was lost says so, and only that one.
        const auto answers = fileText(receipt + ".results").split('\n', Qt::SkipEmptyParts);
        QCOMPARE(answers.size(), 2);
        for (int i = 0; i < 2; ++i)
            QCOMPARE(answers.at(i).contains("without the visible click"), (i == 0) == loseSave);
    }

    // Save project as through the window, as the assistant's save and a report's first save use it (ADR-0052).
    void saveAsThroughTheWindowNeedsANewName_data() {
        QTest::addColumn<QString>("route");
        QTest::addColumn<QString>("there");
        for (const char* route : {"assistant", "report"})
            for (const char* there : {"notes", "new"})
                QTest::addRow("%s-%s", route, there) << QString::fromLatin1(route) << QString::fromLatin1(there);
    }

    void saveAsThroughTheWindowNeedsANewName() {
        QFETCH(QString, route);
        QFETCH(QString, there);
        const QString name = QStringLiteral("window-save");
        QTemporaryDir home;
        QVERIFY(home.isValid());
        const QString receipt = home.filePath(QStringLiteral("receipt"));
        const auto restore = offlinePeer({QJsonObject{
            {"tool", "save_project"}, {"arguments", QJsonObject{{"destination", "fresh"}, {"name", name}}}}}, receipt);
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unrecorded = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QDir places(QFileInfo(home.path()).canonicalFilePath());
        const QString target = places.filePath(name), notes = target + QStringLiteral("/notes.txt");
        if (there == QLatin1String("notes")) {
            QFile file(notes);
            QVERIFY(QDir().mkpath(target) && file.open(QIODevice::WriteOnly) && file.write("the only copy\n") > 0);
        }

        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        // The assistant suggests a place beside the open archive. The report's first save needs a project with data and no
        // place of its own: an example of this build opens as a copy.
        const bool first = route == QLatin1String("report");
        QString open = QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project");
        if (!first) {
            const QString folder = places.filePath(QStringLiteral("folder"));
            open = places.filePath(QStringLiteral("open.zip"));
            QVERIFY(copyEditableProject(QDir(folder)));
            edi::write_project_archive(folder.toStdString(), open.toStdString());
        }
        QVERIFY2(session->openProject(QUrl::fromLocalFile(open)), qPrintable(session->lastError()));
        QTRY_VERIFY2_WITH_TIMEOUT(session->project() && session->needsSaveAs() == first, qPrintable(session->lastError()), 15000);
        QTRY_VERIFY(session->project()->readyForEdit());

        // The folder window the report's save opens; the assistant's OK saves to its own suggestion without one.
        const auto pick = [&] {
            QObject* shown = nullptr;  // the last one of that title: the window that shows the dialog
            return QTest::qWaitFor([&] {
                       for (auto* object : root->findChildren<QObject*>())
                           if (object->property("title").toString() == QStringLiteral("Save the project as a folder")) shown = object;
                       return shown && shown->property("visible").toBool();
                   }, 30000) &&
                   shown->setProperty("selectedFile", QUrl::fromLocalFile(target)) &&
                   QTest::qWaitFor([&] { return shown->property("selectedFile").toUrl().toLocalFile() == target; }, 5000) &&
                   QMetaObject::invokeMethod(shown, "accept");
        };
        if (route == QLatin1String("assistant")) {
            auto* assistant = session->assistant();
            assistant->setActionWindow(window);
            assistant->setShowActions(true);
            assistant->signIn();
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
            assistant->send("Save the project as window-save.");
            QByteArray answer;
            QTRY_VERIFY2_WITH_TIMEOUT([&] {
                QFile results(receipt + QStringLiteral(".results"));
                if (results.open(QIODevice::ReadOnly)) answer = results.readAll();
                return !answer.isEmpty() && assistant->state() == QLatin1String("idle");
            }(), qPrintable(assistant->state()), 30000);
            QVERIFY2(answer.contains("already exists; it was not overwritten") == (there != QLatin1String("new")), answer.constData());
        } else {
            const auto press = [&](const char* control) {
                QQuickItem* item = nullptr;
                return QTest::qWaitFor([&] { return take(item, namedItem(window->contentItem(), QString::fromLatin1(control))) && item->isEnabled(); }, 30000) &&
                       QMetaObject::invokeMethod(item, "click");
            };
            QVERIFY(press("appBar.tab.report"));
            QVERIFY(press("report.save"));
            QVERIFY(pick());
        }
        if (there == QLatin1String("new")) {
            QTRY_VERIFY2_WITH_TIMEOUT(QFileInfo::exists(target + QStringLiteral("/project.edi")), qPrintable(session->lastError()), 15000);
            QVERIFY(!session->needsSaveAs());
            if (route == QLatin1String("report"))
                QTRY_VERIFY2_WITH_TIMEOUT(!QDir(target + QStringLiteral("/reports")).entryList({QStringLiteral("*.html")}, QDir::Files).isEmpty(),
                                          qPrintable(session->lastError()), 30000);
            return;
        }
        QTest::qWait(300);
        QCOMPARE(session->needsSaveAs(), first);
        QCOMPARE(QDir(target).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot), QStringList{QStringLiteral("notes.txt")});
        QFile file(notes);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("the only copy\n"));
        if (route == QLatin1String("report")) QVERIFY2(session->lastError().endsWith(QStringLiteral("Choose a new name.")), qPrintable(session->lastError()));
    }

    void questionsRequireCards() {
        const QString question = QStringLiteral("Which probe did the measurement use?");
        const QJsonArray choices{QJsonObject{{"label", "Neutrons"}, {"description", "Use the neutron probe."}},
                                 QJsonObject{{"label", "X-rays"}, {"description", "Use the X-ray probe."}}};
        const QJsonArray questions{QJsonObject{{"id", "probe"}, {"header", "Probe"}, {"question", question},
                                             {"isOther", true}, {"isSecret", false}, {"options", choices}}};
        const QJsonArray sequence{QJsonObject{{"tool", "request_user_input"}, {"arguments", QJsonObject{{"questions", questions}}}}};
        QTemporaryDir storage;
        QVERIFY2(storage.isValid(), "The local question peer needs its own runtime instruction receipt");
        const auto path = storage.filePath("instructions.txt");
        const auto restore = offlinePeer(sequence, path);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY2(window, "The real question actor runs in the ordinary app window");
        window->requestActivate();
        QVERIFY2(QTest::qWaitForWindowActive(window), "The question card must accept ordinary pointer input");
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY2(session && (session->hasProject() || session->startUntitledProject()) && session->untitled(),
                 "The question actor must use untitled work without a saved fixture directory");
        QQuickItem* projectTab = nullptr;
        QTRY_VERIFY2(take(projectTab, namedItem(window->contentItem(), "appBar.tab.project")) && projectTab->isEnabled(),
                     "The ordinary Project page can host the Assistant panel");
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          projectTab->mapToScene(projectTab->boundingRect().center()).toPoint());
        auto* assistant = session->assistant();
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        assistant->send("Set up a powder measurement. The radiation probe is unspecified.");
        QQuickItem* option = nullptr;
        const auto cardReady = [&] {
            const auto* popup = window->findChild<QObject*>("assistant.popup");
            return popup && popup->property("opened").toBool() &&
                take(option, namedItem(window->contentItem(), "assistant.question.option.0")) &&
                option->isVisible() && option->isEnabled() &&
                QRectF(0, 0, window->width(), window->height()).contains(sceneBox(*option).center());
        };
        QTRY_VERIFY2_WITH_TIMEOUT(cardReady(), "The question panel rests and option zero is inside the window", 10000);
        auto* second = namedItem(window->contentItem(), "assistant.question.option.1");
        auto* free = namedItem(window->contentItem(), "assistant.question.answer");
        QVERIFY2(second && second->isVisible() && free && free->isVisible(),
                 "The card offers both choices and a free answer on the same visible surface");
        const auto hasLabel = [](const QQuickItem* control, const QString& label) {
            const auto descendants = control->findChildren<QQuickItem*>();
            return std::any_of(descendants.cbegin(), descendants.cend(), [&](const auto* item) {
                return item->isVisible() && item->property("text").toString().simplified() == label;
            });
        };
        QVERIFY2(hasLabel(option, "1. Neutrons") && hasLabel(second, "2. X-rays"),
                 "The rendered choices retain the original local peer's options");
        QCOMPARE(assistant->pendingQuestion().text, question);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, sceneBox(*option).center().toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        const auto answer = QJsonDocument::fromJson(fileText(path + ".answer").toUtf8()).object()
            .value("answers").toObject().value("probe").toObject().value("answers").toArray();
        QCOMPARE(answer, QJsonArray{"Neutrons"});

        const auto policy = fileText(path);
        // A model that misreads which tools it has must not stop the work on that reading (edi-feedback 139): no
        // "not offered, say so and stop" clause in the instructions or the skill.
        QVERIFY2(policy.contains("Ask every question with the request_user_input tool") &&
                 policy.contains("never in plain text or through another question tool") &&
                 !policy.contains("not offered") && !policy.contains("questions cannot be asked here"),
                 "The actual runtime contract requires clickable questions and never tells the model to stop instead");
        const auto skill = fileText(QString::fromUtf8(EDI_SOURCE_DIR) + "/data/assistant/skills/project-assistance/SKILL.md");
        QVERIFY2(skill.contains("A question is always a card with options to click, never plain text") &&
                 !skill.contains("not offered") && !skill.contains("questions cannot be asked here"),
                 "The shipped project skill must also close the plain-question fallback without a stop clause");
        QVERIFY2(!policy.contains("plain final question", Qt::CaseInsensitive) &&
                 !skill.contains("plain final question", Qt::CaseInsensitive),
                 "Neither instruction source may authorize the old plain question escape");
    }
    // Two questions with one id cannot be told apart. The request is answered with an error, which by JSON-RPC 2.0 has no
    // result, no card is shown, and the turn ends with the assistant still connected.
    void aQuestionThatCannotBeReadIsRefused() {
        const QJsonObject asked{{"id", "probe"}, {"header", "Probe"}, {"question", "Which probe?"}, {"isOther", true},
                                {"isSecret", false}, {"options", QJsonArray{QJsonObject{{"label", "Neutrons"}, {"description", ""}}}}};
        const QJsonObject arguments{{"questions", QJsonArray{asked, asked}}};
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const auto path = storage.filePath("instructions.txt");
        const auto restore = offlinePeer({QJsonObject{{"tool", "request_user_input"}, {"arguments", arguments}}}, path);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session && (session->hasProject() || session->startUntitledProject()));
        auto* assistant = session->assistant();
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        assistant->send("Set up a powder measurement.");
        // The peer writes down the result it was given: an empty object when there is none.
        QTRY_COMPARE_WITH_TIMEOUT(fileText(path + ".answer"), QString("{}"), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        QVERIFY(assistant->pendingQuestion().text.isEmpty());
        QVERIFY(assistant->connected());
        assistant->clearHistory();
    }

#if defined(Q_OS_LINUX)
    // A question card on the real window and the real ChatGPT transport (the local peer), waiting on what the window
    // shows, never on time. The card's answers are held until Codex acknowledges the final write; each control answers
    // for itself (field text that reads like the clicked choice is not taken by the click); the composer cannot answer
    // while the card waits; and a transport failure hands the card's text to this conversation's composer and its saved
    // draft, with a notice.
    void questionCardHoldsAnswersUntilConfirmed() {
        const auto choice = [](const QString& label) { return QJsonObject{{"label", label}, {"description", ""}}; };
        const QJsonArray questions{
            QJsonObject{{"id", "probe"}, {"header", "Probe"}, {"question", "Which probe?"}, {"isOther", true}, {"isSecret", false},
                        {"options", QJsonArray{choice("Neutrons"), choice("X-rays")}}},
            QJsonObject{{"id", "wavelength"}, {"header", wavelengthLabel()}, {"question", "Which wavelength?"}, {"isOther", true},
                        {"isSecret", false}, {"options", QJsonArray{choice("1.494 Å")}}},
            QJsonObject{{"id", "sample"}, {"header", "Sample"}, {"question", "Which sample form?"}, {"isOther", true},
                        {"isSecret", false}, {"options", QJsonArray{choice(powderLabel())}}}};
        const QJsonArray sequence{QJsonObject{{"tool", "request_user_input"}, {"arguments", QJsonObject{{"questions", questions}}}},
                                  QJsonObject{{"tool", "request_user_input"}, {"arguments", QJsonObject{{"questions", QJsonArray{questions.first()}}}}}};
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const auto path = storage.filePath("instructions.txt");
        qputenv("EDI_UI_HOLD_LAST_RECEIPT", "1");
        const auto unhold = qScopeGuard([] { qunsetenv("EDI_UI_HOLD_LAST_RECEIPT"); });
        const auto restore = offlinePeer(sequence, path);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY2(window, qPrintable(component.errorString()));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session && (session->hasProject() || session->startUntitledProject()));
        QQuickItem* projectTab = nullptr;
        QTRY_VERIFY(take(projectTab, namedItem(window->contentItem(), "appBar.tab.project")) && projectTab->isEnabled());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, projectTab->mapToScene(projectTab->boundingRect().center()).toPoint());
        auto* assistant = session->assistant();
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        assistant->send("Set up a powder measurement.");
        const auto shown = [&](const char* name) {
            auto* item = namedItem(window->contentItem(), name);
            return item && item->isVisible() && item->isEnabled() ? item : nullptr;
        };
        // The card field's own text, set on the real QML field: its change handler is what keeps the draft.
        const auto typeInto = [&](QQuickItem* field, const QString& text) { QVERIFY(field->setProperty("text", text)); };
        QQuickItem* composer = nullptr;
        QTRY_VERIFY2_WITH_TIMEOUT(take(composer, shown("assistant.composer")), "The composer is shown", 10000);
        int firstRow = 0;  // rows of earlier runs' history in this home come before
        const auto answerRows = [&] {
            QStringList texts;
            auto* rows = assistant->messages();
            for (int row = firstRow; row < rows->rowCount(); ++row)
                if (rows->text(row, "id").endsWith("/answer")) texts.append(rows->text(row, "text"));
            return texts;
        };
        // 1. The field holds the same words as a choice, and the choice is clicked: the click answers, and takes nothing
        // from the field; nothing is shown as sent yet.
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().text == "Which probe?" && shown("assistant.question.answer") &&
                                      shown("assistant.question.option.0"),
                                  qPrintable(assistant->lastError()), 10000);
        firstRow = assistant->messages()->rowCount();
        QTRY_VERIFY2(shown("assistant.question.answer")->hasActiveFocus(), "The card's field takes the focus");
        typeInto(shown("assistant.question.answer"), "Neutrons");
        QVERIFY(QMetaObject::invokeMethod(shown("assistant.question.option.0"), "clicked"));  // the card's own choice
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().text == "Which wavelength?", qPrintable(assistant->lastError()), 10000);
        QCOMPARE(composer->property("text").toString(), QString());
        QVERIFY2(answerRows().isEmpty(), qPrintable(answerRows().join(u'|')));
        // 2. While the card waits the composer does not send, and says where the answer goes.
        QVERIFY(composer->setProperty("text", QString("typed in the composer")));
        QQuickItem* note = nullptr;
        QTRY_VERIFY(take(note, shown("assistant.composer.questionNote")));
        QCOMPARE(note->property("text").toString(), QString("Answer the question above"));
        auto* send = namedItem(window->contentItem(), "assistant.send");
        QVERIFY(send);
        QTRY_VERIFY2(!send->isEnabled(), "Send is off while the card waits");
        QCOMPARE(assistant->pendingQuestion().text, QString("Which wavelength?"));
        typeInto(shown("assistant.question.answer"), "1.494 Å");
        QVERIFY(QMetaObject::invokeMethod(shown("assistant.question.answer"), "accepted"));  // Enter in the field
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().text == "Which sample form?", qPrintable(assistant->lastError()), 10000);
        QCOMPARE(answerRows(), QStringList{});
        // 3. The last answer from the field: Codex takes the card's answers and acknowledges them; only then does the
        // card end, the answers show as sent, and the field text the click did not take come back, beside the
        // composer's own text.
        const auto last = assistant->pendingQuestion().question_id;
        typeInto(shown("assistant.question.answer"), powderLabel());
        QVERIFY(QMetaObject::invokeMethod(shown("assistant.question.answer"), "accepted"));
        // The card ends (the peer's next card may already follow it).
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().question_id != last &&
                                      answerRows() == QStringList({"Neutrons", "1.494 Å", powderLabel()}),
                                  qPrintable(answerRows().join(u'|') + " " + assistant->lastError()), 10000);
        const auto answers = QJsonDocument::fromJson(fileText(path + ".answer").toUtf8()).object().value("answers").toObject();
        QCOMPARE(answers.value("probe").toObject().value("answers").toArray(), QJsonArray{"Neutrons"});
        QCOMPARE(answers.value("wavelength").toObject().value("answers").toArray(), QJsonArray{"1.494 Å"});
        QCOMPARE(answers.value("sample").toObject().value("answers").toArray(), QJsonArray{powderLabel()});
        QTRY_COMPARE_WITH_TIMEOUT(composer->property("text").toString(), QString("Neutrons\n\ntyped in the composer"), 5000);
        // 4. The next card's answer is entered; Codex reads it and never acknowledges it, so the card shows it is sending
        // and takes no more. Then the transport fails (the peer process ends): the answer comes back to this
        // conversation's composer and draft, with a notice, and nothing shows as answered.
        QVERIFY(composer->setProperty("text", QString()));
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().text == "Which probe?" && shown("assistant.question.answer"),
                                  qPrintable(assistant->lastError()), 10000);
        auto* field = shown("assistant.question.answer");
        typeInto(field, "typed when the transport failed");
        QVERIFY(QMetaObject::invokeMethod(field, "accepted"));
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().sending, qPrintable(assistant->lastError()), 10000);
        QQuickItem* sendingLine = nullptr;
        QTRY_VERIFY(take(sendingLine, namedItem(window->contentItem(), "assistant.question.sending")) && sendingLine->isVisible());
        QCOMPARE(sendingLine->property("text").toString(), QString("Sending…"));
        QVERIFY2(field->property("readOnly").toBool(), "The field takes no more text while the answers are sent");
        QCOMPARE(field->property("text").toString(), QString("typed when the transport failed"));
        auto* option = namedItem(window->contentItem(), "assistant.question.option.0");
        QVERIFY2(option && !option->isEnabled(), "Choices are off while the answers are sent");
        QVERIFY2(!namedItem(window->contentItem(), "assistant.composer.questionNote")->isVisible(),
                 "The composer no longer asks for an answer while it is being sent");
        // A resolution of another request is no receipt for this one: once edi has seen it, the card still sends.
        const auto sendingId = assistant->pendingQuestion().question_id;
        QTRY_VERIFY2_WITH_TIMEOUT(QFileInfo::exists(path + ".held-seen"), "edi reads the usage after the other resolution", 10000);
        QVERIFY2(assistant->pendingQuestion().question_id == sendingId && assistant->pendingQuestion().sending,
                 "Only this request's resolution confirms its answers");
        QDir tasks(QStringLiteral("/proc/self/task"));
        bool ended = false;
        for (const auto& task : tasks.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            QFile children(tasks.filePath(task + "/children"));
            if (!children.open(QIODevice::ReadOnly)) continue;
            for (const auto& id : children.readAll().split(' ')) {
                const auto pid = id.trimmed().toLongLong();
                if (pid > 0 && fileText(QStringLiteral("/proc/%1/cmdline").arg(pid)).contains("--listen"))
                    ended = ::kill(static_cast<pid_t>(pid), SIGKILL) == 0 || ended;
            }
        }
        QVERIFY2(ended, "The local ChatGPT peer must be found and ended");
        // edi then reopens the conversation once by itself; the local peer cannot confirm it, so that reopen fails too.
        // Before, during and after it, the notice still says where the card's text went.
        const auto failureSeen = [&] {
            return QStringLiteral("question '%1', connected %2, state %3, composer '%4', error '%5'")
                .arg(assistant->pendingQuestion().question_id).arg(assistant->connected())
                .arg(assistant->state(), composer->property("text").toString(), assistant->lastError());
        };
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().question_id.isEmpty() && !assistant->connected() &&
                                      assistant->lastError().contains("What you typed in the question card is in the message box."),
                                  qPrintable(failureSeen()), 10000);
        QCOMPARE(composer->property("text").toString(), QString("typed when the transport failed"));
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->lastError().contains("could not read the conversation") &&
                                      assistant->lastError().contains("What you typed in the question card is in the message box."),
                                  qPrintable(failureSeen()), 10000);
        QCOMPARE(composer->property("text").toString(), QString("typed when the transport failed"));
        QCOMPARE(answerRows(), QStringList({"Neutrons", "1.494 Å", powderLabel()}));
        // The conversation's draft, the text its record is saved with before the teardown (the local peer's conversation
        // is not one edi keeps a record for, so the reopen itself is not exercised here).
        QCOMPARE(assistant->sessionDraft(), QString("typed when the transport failed"));
    }

    // The question card notice belongs to the conversation whose card text went to the composer. A successful automatic
    // reopen ends it, so after New session an unrelated failure says nothing about card text; and a reopen that fails
    // while it starts keeps the notice beside its own reason.
    void questionCardNoticeFollowsItsConversation() {
        const auto choice = [](const QString& label) { return QJsonObject{{"label", label}, {"description", ""}}; };
        const QJsonArray sequence{QJsonObject{{"tool", "request_user_input"}, {"arguments", QJsonObject{{"questions", QJsonArray{
            QJsonObject{{"id", "probe"}, {"header", "Probe"}, {"question", "Which probe?"}, {"isOther", true}, {"isSecret", false},
                        {"options", QJsonArray{choice("Neutrons"), choice("X-rays")}}}}}}}}};
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const auto path = storage.filePath("instructions.txt");
        qputenv("EDI_UI_HOLD_LAST_RECEIPT", "1");
        qputenv("EDI_UI_RESUMABLE", "1");
        const auto unhold = qScopeGuard([] { qunsetenv("EDI_UI_HOLD_LAST_RECEIPT"); qunsetenv("EDI_UI_RESUMABLE"); });
        const auto restore = offlinePeer(sequence, path);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY2(window, qPrintable(component.errorString()));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session && (session->hasProject() || session->startUntitledProject()));
        QQuickItem* projectTab = nullptr;
        QTRY_VERIFY(take(projectTab, namedItem(window->contentItem(), "appBar.tab.project")) && projectTab->isEnabled());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, projectTab->mapToScene(projectTab->boundingRect().center()).toPoint());
        auto* assistant = session->assistant();
        const auto shown = [&](const char* name) {
            auto* item = namedItem(window->contentItem(), name);
            return item && item->isVisible() && item->isEnabled() ? item : nullptr;
        };
        const QString notice("What you typed in the question card is in the message box.");
        const auto seen = [&] {
            return QStringLiteral("question '%1', connected %2, state %3, error '%4'")
                .arg(assistant->pendingQuestion().question_id).arg(assistant->connected()).arg(assistant->state(), assistant->lastError());
        };
        // The card's answer is sent and never acknowledged, so it is still the card's when the transport ends.
        const auto cardSending = [&](const QString& text) {
            assistant->signIn();
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(seen()), 10000);
            assistant->send("Set up a powder measurement.");
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().text == "Which probe?" && shown("assistant.question.answer"),
                                      qPrintable(seen()), 10000);
            auto* field = shown("assistant.question.answer");
            QVERIFY(field->setProperty("text", text));
            QVERIFY(QMetaObject::invokeMethod(field, "accepted"));
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().sending, qPrintable(seen()), 10000);
            QTRY_VERIFY2_WITH_TIMEOUT(QFileInfo::exists(path + ".held-seen"), "edi reads the usage after the other resolution", 10000);
            QFile::remove(path + ".held-seen");
        };
        const auto endPeer = [&] {
            bool ended = false;
            QDir tasks(QStringLiteral("/proc/self/task"));
            for (const auto& task : tasks.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                QFile children(tasks.filePath(task + "/children"));
                if (!children.open(QIODevice::ReadOnly)) continue;
                for (const auto& id : children.readAll().split(' ')) {
                    const auto pid = id.trimmed().toLongLong();
                    if (pid > 0 && fileText(QStringLiteral("/proc/%1/cmdline").arg(pid)).contains("--listen"))
                        ended = ::kill(static_cast<pid_t>(pid), SIGKILL) == 0 || ended;
                }
            }
            return ended;
        };
        // 1. The transport fails with the card's text in the composer; the peer confirms the conversation, so edi's
        // automatic reopen succeeds and the notice ends with it.
        cardSending("typed before the reopen");
        QVERIFY2(endPeer(), "The local ChatGPT peer must be found and ended");
        // The reopen also reads the conversation's history; the peer answers with a valid empty page, so no error
        // can follow the reopen's success.
        QTRY_VERIFY2_WITH_TIMEOUT(QFileInfo::exists(path + ".history") && assistant->pendingQuestion().question_id.isEmpty() &&
                                      assistant->connected() && assistant->draftAdmissionReady() && assistant->lastError().isEmpty(),
                                  qPrintable(seen()), 10000);
        // 2. New session, then a failure that has nothing to do with any card: its message says nothing about card text.
        QQuickItem* clear = nullptr;
        QTRY_VERIFY(take(clear, shown("assistant.clear")));
        QVERIFY(QMetaObject::invokeMethod(clear, "clicked"));
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady() && assistant->lastError().isEmpty(),
                                  qPrintable(seen()), 10000);
        QVERIFY2(endPeer(), "The local ChatGPT peer of the new session must be found and ended");
        QTRY_VERIFY2_WITH_TIMEOUT(!assistant->connected() && !assistant->lastError().isEmpty(), qPrintable(seen()), 10000);
        QVERIFY2(!assistant->lastError().contains(notice), qPrintable(seen()));
        // 3. Again a card's text goes to the composer, and the reopen fails while it starts (the agent can no longer be
        // launched): its reason and the notice both show.
        cardSending("typed before the failed reopen");
        qputenv("EDI_CODEX_DEVELOPMENT_EXECUTABLE", "/nonexistent/edi-ui-peer");
        QVERIFY2(endPeer(), "The local ChatGPT peer must be found and ended again");
        QTRY_VERIFY2_WITH_TIMEOUT(!assistant->connected() && assistant->lastError().contains("could not reconnect") &&
                                      assistant->lastError().contains(notice),
                                  qPrintable(seen()), 10000);
    }

    // A provider that refuses to start sends no failure signal: Connect and the automatic reopen both leave Connecting,
    // show the reason (and the card notice at the reopen), keep the message box and its draft, and offer Try again,
    // and connecting again works once the cause is gone. An added ChatGPT account whose home folder is missing is such a refusal.
    void refusedStartOffersTryAgain() {
        const auto choice = [](const QString& label) { return QJsonObject{{"label", label}, {"description", ""}}; };
        const QJsonArray sequence{QJsonObject{{"tool", "request_user_input"}, {"arguments", QJsonObject{{"questions", QJsonArray{
            QJsonObject{{"id", "probe"}, {"header", "Probe"}, {"question", "Which probe?"}, {"isOther", true}, {"isSecret", false},
                        {"options", QJsonArray{choice("Neutrons"), choice("X-rays")}}}}}}}}};
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const auto path = storage.filePath("instructions.txt");
        qputenv("EDI_UI_HOLD_LAST_RECEIPT", "1");
        qputenv("EDI_UI_RESUMABLE", "1");
        const auto unhold = qScopeGuard([] { qunsetenv("EDI_UI_HOLD_LAST_RECEIPT"); qunsetenv("EDI_UI_RESUMABLE"); });
        const auto restore = offlinePeer(sequence, path);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        // The added account is this test's only: the record and the active choice go back afterwards.
        edi_app::AssistantAccounts store(edi_app::settings_file_path(), edi_app::AssistantAccounts::defaultAccountsRoot());
        const auto previousActive = QSettings(edi_app::settings_file_path(), QSettings::IniFormat).value("Assistant/activeAccount");
        auto record = store.create(edi_app::AssistantProviderId::ChatGpt, {});
        record.email = "ui@example.invalid";
        store.save(record);
        store.setActive(edi_app::AssistantProviderId::ChatGpt, record.id);
        const auto forget = qScopeGuard([&] {
            store.remove(edi_app::AssistantProviderId::ChatGpt, record.id);
            (void)store.removeHome(record.home);
            QSettings settings(edi_app::settings_file_path(), QSettings::IniFormat);
            if (previousActive.isValid()) settings.setValue("Assistant/activeAccount", previousActive);
            else settings.remove("Assistant/activeAccount");
        });
        const auto homeGone = [&] { return QDir(record.home).removeRecursively() && !QFileInfo::exists(record.home); };
        const auto homeBack = [&] {
            return QDir().mkpath(record.home) &&
                   QFile::setPermissions(record.home, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        };
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY2(window, qPrintable(component.errorString()));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session && (session->hasProject() || session->startUntitledProject()));
        QQuickItem* projectTab = nullptr;
        QTRY_VERIFY(take(projectTab, namedItem(window->contentItem(), "appBar.tab.project")) && projectTab->isEnabled());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, projectTab->mapToScene(projectTab->boundingRect().center()).toPoint());
        auto* assistant = session->assistant();
        const auto shown = [&](const char* name) {
            auto* item = namedItem(window->contentItem(), name);
            return item && item->isVisible() && item->isEnabled() ? item : nullptr;
        };
        const QString notice("What you typed in the question card is in the message box.");
        const auto seen = [&] {
            return QStringLiteral("question '%1', connected %2, state %3, error '%4'")
                .arg(assistant->pendingQuestion().question_id).arg(assistant->connected()).arg(assistant->state(), assistant->lastError());
        };
        // 1. Connect while the account's home is missing: the start is refused, Connecting ends with the reason and
        // Try again, and Try again connects once the home is back.
        // The panel is opened if an earlier run closed it: Try again is one of its controls.
        if (!shown("assistant.connection")) {
            QQuickItem* toggle = nullptr;
            QTRY_VERIFY(take(toggle, namedItem(window->contentItem(), "assistant.toggle")) && toggle->isEnabled());
            QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
            QTRY_VERIFY(shown("assistant.connection"));
        }
        QVERIFY(homeGone());
        assistant->switchAccount("chatgpt", record.id);
        // One list per attempt: both iterators must come from the same copy.
        const auto addedActive = [&] {
            const auto accounts = assistant->accounts();
            return std::any_of(accounts.cbegin(), accounts.cend(),
                               [&](const auto& entry) { return entry.id == record.id && entry.active; });
        };
        QTRY_VERIFY2(addedActive(), "The added account is the active one");
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->state() != "connecting" && !assistant->connected() &&
                                      assistant->lastError().contains("could not be started"),
                                  qPrintable(seen()), 10000);
        QQuickItem* tryAgain = nullptr;
        QTRY_VERIFY2_WITH_TIMEOUT(take(tryAgain, shown("assistant.tryAgain")), qPrintable(seen()), 10000);
        // This test connected without the consent dialog, so Try again would open it; the retry is the dialog's own
        // sign-in, once the home is back.
        QVERIFY(homeBack());
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(seen()), 10000);
        // 2. A card answer is held when the transport ends, and the home is gone again: the automatic reopen's start is
        // refused. Connecting ends with its reason and the card notice, the text stays in the message box and the
        // draft, and Try again is offered.
        QQuickItem* composer = nullptr;
        QTRY_VERIFY2_WITH_TIMEOUT(take(composer, shown("assistant.composer")), "The composer is shown", 10000);
        assistant->send("Set up a powder measurement.");
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().text == "Which probe?" && shown("assistant.question.answer"),
                                  qPrintable(seen()), 10000);
        auto* field = shown("assistant.question.answer");
        QVERIFY(field->setProperty("text", QString("typed before the refused reopen")));
        QVERIFY(QMetaObject::invokeMethod(field, "accepted"));
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->pendingQuestion().sending, qPrintable(seen()), 10000);
        QTRY_VERIFY2_WITH_TIMEOUT(QFileInfo::exists(path + ".held-seen"), "edi reads the usage after the other resolution", 10000);
        QVERIFY(homeGone());
        bool ended = false;
        QDir tasks(QStringLiteral("/proc/self/task"));
        for (const auto& task : tasks.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            QFile children(tasks.filePath(task + "/children"));
            if (!children.open(QIODevice::ReadOnly)) continue;
            for (const auto& id : children.readAll().split(' ')) {
                const auto pid = id.trimmed().toLongLong();
                if (pid > 0 && fileText(QStringLiteral("/proc/%1/cmdline").arg(pid)).contains("--listen"))
                    ended = ::kill(static_cast<pid_t>(pid), SIGKILL) == 0 || ended;
            }
        }
        QVERIFY2(ended, "The local ChatGPT peer must be found and ended");
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->state() != "connecting" && !assistant->connected() &&
                                      assistant->lastError().contains("could not reconnect") && assistant->lastError().contains(notice),
                                  qPrintable(seen()), 10000);
        QTRY_VERIFY2_WITH_TIMEOUT(take(tryAgain, shown("assistant.tryAgain")), qPrintable(seen()), 10000);
        QCOMPARE(composer->property("text").toString(), QString("typed before the refused reopen"));
        QCOMPARE(assistant->sessionDraft(), QString("typed before the refused reopen"));
        QVERIFY(homeBack());
    }
#endif
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
    // A new Copilot account's host, typed one key at a time or pasted: Connect is on whenever the field holds a valid
    // host, off while it holds a partial one, and on again once the field is emptied.
    void copilotHostEnablesConnect() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto program = scratch.filePath("copilot");
        QFile script(program);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\nexec sleep 600\n");
        script.close();
        QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const auto previous = qgetenv("EDI_COPILOT_DEVELOPMENT_EXECUTABLE");
        qputenv("EDI_COPILOT_DEVELOPMENT_EXECUTABLE", QFile::encodeName(program));
        const auto restore = qScopeGuard([&] {
            if (previous.isEmpty()) qunsetenv("EDI_COPILOT_DEVELOPMENT_EXECUTABLE");
            else qputenv("EDI_COPILOT_DEVELOPMENT_EXECUTABLE", previous);
        });
        edi_app::use_fresh_settings();
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY2(window, qPrintable(component.errorString()));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session && (session->hasProject() || session->startUntitledProject()));
        QQuickItem* projectTab = nullptr;
        QTRY_VERIFY(take(projectTab, namedItem(window->contentItem(), "appBar.tab.project")) && projectTab->isEnabled());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, projectTab->mapToScene(projectTab->boundingRect().center()).toPoint());
        auto* assistant = session->assistant();
        assistant->addAccount("copilot", "");
        QCOMPARE(assistant->activeProvider().provider, QString("copilot"));
        QQuickItem* toggle = nullptr;
        QTRY_VERIFY(take(toggle, namedItem(window->contentItem(), "assistant.toggle")) && toggle->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
        QQuickItem* connection = nullptr;
        QTRY_VERIFY(take(connection, namedItem(window->contentItem(), "assistant.connection")) && connection->isVisible());
        QVERIFY(QMetaObject::invokeMethod(connection, "clicked"));
        QQuickItem* host = nullptr;
        // With accounts to choose from, Connect opens the account table first: its Add account opens the dialog.
        const auto hostShown = [&] {
            auto* add = namedItem(window->contentItem(), "assistant.addAccount");
            if (add && add->isVisible()) QMetaObject::invokeMethod(add, "clicked");
            return take(host, namedItem(window->contentItem(), "assistant.connection.host")) && host->isVisible() && host->isEnabled();
        };
        QTRY_VERIFY2(hostShown(), qPrintable("A new Copilot account asks for its host: " + assistant->state() + " " + assistant->lastError()));
        auto* popup = host->parentItem();
        while (popup && !popup->inherits("QQuickPopupItem")) popup = popup->parentItem();
        QVERIFY(popup);
        const std::function<QQuickItem*(QQuickItem*)> connect = [&](QQuickItem* item) -> QQuickItem* {
            if (item->inherits("QQuickAbstractButton") && item->property("text").toString() == "Connect") return item;
            for (auto* child : item->childItems())
                if (auto* found = connect(child)) return found;
            return nullptr;
        };
        const auto connectOn = [&] { auto* button = connect(popup); return button && button->isEnabled(); };
        const auto message = [&] { return namedItem(popup, "assistant.connection.hostMessage")->isVisible(); };
        // The Enterprise hint shows whenever the invalid-host message does not, never with it.
        auto* hint = namedItem(popup, "assistant.connection.hostHint");
        QVERIFY(hint);
        QCOMPARE(hint->property("text").toString(),
                 QString("For GitHub Enterprise Cloud, enter your host, such as name.ghe.com. Leave empty for github.com."));
        const auto hintOnly = [&] { return hint->isVisible() && !message(); };
        const auto seen = [&] {
            auto* button = connect(popup);
            return QStringLiteral("button %1 enabled %2, host '%3' shown %4, message %5, state %6, error %7")
                .arg(button ? "found" : "missing").arg(button && button->isEnabled()).arg(host->property("text").toString())
                .arg(host->isVisible()).arg(message()).arg(assistant->state(), assistant->lastError());
        };
        QTRY_VERIFY2(connectOn() && hintOnly(), "Connect is on for github.com, the empty field, under the hint");
        // The account table closes as the dialog opens; typing starts once it has gone.
        QTRY_VERIFY2(!namedItem(window->contentItem(), "assistant.addAccount") ||
                         !namedItem(window->contentItem(), "assistant.addAccount")->isVisible(), "The account table closes");
        // The dialog takes the focus once it has opened, so the field takes it after that.
        QObject* dialog = nullptr;
        for (auto* candidate : root->findChildren<QObject*>())
            if (candidate->inherits("QQuickPopup") && candidate->property("visible").toBool() &&
                candidate->property("title").toString() == "Connect assistant")
                dialog = candidate;
        QVERIFY(dialog);
        QTRY_VERIFY2(dialog->property("opened").toBool(), "The dialog opens");
        // Each key goes to the field: offscreen, the panel can take the focus back between keys.
        const auto focusHost = [&] {
            host->forceActiveFocus();
            QVERIFY(host->hasActiveFocus());
        };
        const auto typeKeys = [&](const char* keys) {
            for (const auto* key = keys; *key; ++key) {
                focusHost();
                QTest::keyClick(window, *key);
            }
        };
        typeKeys("ess.ghe");
        QTRY_VERIFY2(!connectOn() && message() && !hint->isVisible(), "A partial host turns Connect off and says what to enter");
        typeKeys(".com");
        QTRY_VERIFY2(connectOn() && hintOnly(), qPrintable("A typed .ghe.com host turns Connect on: " + seen()));
        focusHost();
        QTest::keySequence(window, QKeySequence::SelectAll);
        focusHost();
        QTest::keyClick(window, Qt::Key_Backspace);
        QCOMPARE(host->property("text").toString(), QString());
        QTRY_VERIFY2(connectOn() && hintOnly(), "An emptied field turns Connect on again, for github.com");
        QGuiApplication::clipboard()->setText("ess.ghe.com");
        focusHost();
        QTest::keySequence(window, QKeySequence::Paste);
        QCOMPARE(host->property("text").toString(), QString("ess.ghe.com"));
        QTRY_VERIFY2(connectOn() && hintOnly(), "A pasted .ghe.com host turns Connect on");
    }
#endif
    void fallbackReturnsToShownInsideABatchedTool() {
        constexpr double length = 4.01, adp = 0.65;
        constexpr int stageDelay = 5500;
        const QJsonArray values{
            QJsonObject{{"path", "structure.cell.length_a"}, {"value", length}},
            QJsonObject{{"path", "structure.atom_sites[La].adp_iso"}, {"value", adp}},
        };
        const auto restore = offlinePeer({QJsonObject{{"tool", "set_parameters"}, {"arguments", QJsonObject{{"values", values}}}}});
        QTemporaryDir storage;
        QVERIFY2(storage.isValid(), "The batch needs its own project and run log directory");
        const QDir copy(storage.filePath("editable-project"));
        QVERIFY2(copyEditableProject(copy), "The batch has a writeable copy of the independent input files");
        edi_app::RunLog log({storage.path(), {}, 3, 5'000'000, false});
        auto* previous = edi_app::RunLog::instance();
        edi_app::RunLog::install(&log);
        const auto restoreLog = qScopeGuard([&] { edi_app::RunLog::install(previous); });
        QVERIFY2(log.start({}), "The batch's ordinary run log must be writable");
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY2(window, "The batched native edit uses the real app window");
        window->requestActivate();
        QVERIFY2(QTest::qWaitForWindowActive(window), "Shown batch input uses the active app window");
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY2(session && session->openProject(QUrl::fromLocalFile(copy.absolutePath())),
                 "The isolated copy of the independently saved structure supplies both parameters");
        auto* project = session->project();
        QVERIFY2(project, "The batch retains its current original project");
        auto* a = project->parameterNamed("lbco.cell.length_a");
        auto* b = project->parameterNamed("lbco.atom_site.La.adp_iso");
        QVERIFY2(a && b && a->value() != length && b->value() != adp, "Each test edit has an independent original value");
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(true);
        const auto find = [window](const QString& name) { return namedItem(window->contentItem(), name); };
        QQuickItem* tab = nullptr;
        QTRY_VERIFY2(take(tab, find("appBar.tab.structure")) && tab->isEnabled(), "The Structure page exposes the original cell field");
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, tab->mapToScene(tab->boundingRect().center()).toPoint());
        QQuickItem* group = nullptr;
        QTRY_VERIFY2(take(group, find("group.cell")) && group->isVisible(), "The original cell group is present");
        QVERIFY2(group->setProperty("collapsed", false), "Opening the cell group materializes its numeric fields");
        QQuickItem* first = nullptr;
        QTRY_VERIFY2(take(first, find("cell.length_a")) && first->isVisible(), "The actual first numeric field is available before the fault");
        first->setEnabled(false);
        QVERIFY2(!first->isEnabled(), "Only the first editor is disabled for the batched operation");
        QQuickItem* adpGroup = nullptr;
        const QString groupName = QStringLiteral("group.atom_site_aniso");
        QTRY_VERIFY2(take(adpGroup, find(groupName)) && adpGroup->isVisible(),
                     "The real Atomic displacement group is available for a timed reveal");
        QVERIFY2(adpGroup->setProperty("collapsed", true) && adpGroup->property("collapsed").toBool(),
                 "The second item must open the Atomic displacement group itself");
        const QPointer<QQuickItem> heldGroup(adpGroup);
        heldGroup->setObjectName("acceptance.heldAdpGroup");
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        QPointF point;
        QElapsedTimer elapsed;
        qint64 firstEffect = -1, secondEffect = -1, groupShown = -1, cellShown = -1, editorShown = -1;
        bool editorRestored = false;
        QObject observer;
        connect(project, &edi_app::ProjectViewModel::edited, &observer, [&] {
            if (firstEffect < 0 && a->value() == length) {
                firstEffect = elapsed.elapsed();
                QTimer::singleShot(stageDelay, &observer, [heldGroup, groupName] {
                    if (heldGroup) heldGroup->setObjectName(groupName);
                });
            }
            if (secondEffect < 0 && b->value() == adp) secondEffect = elapsed.elapsed();
        });
        connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&](const QPointF& position) { point = position; });
        connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&] {
            if (firstEffect < 0 || b->value() == adp) return;
            // The real group reveal and the cell cue must make progress between the two holds.
            auto* title = heldGroup ? heldGroup->property("titleArea").value<QQuickItem*>() : nullptr;
            if (groupShown < 0 && title && title->isVisible() && sceneBox(*title).contains(point))
                groupShown = elapsed.elapsed();
            QPointer<QQuickItem> cell(find("atomSiteAdp.iso.0"));
            if (cellShown < 0 && cell && cell->isVisible() && sceneBox(*cell).contains(point)) {
                const auto editorComponent = cell->property("editorComponent");
                if (editorComponent.value<QQmlComponent*>() &&
                    cell->setProperty("editorComponent", QVariant::fromValue(static_cast<QQmlComponent*>(nullptr)))) {
                    cellShown = elapsed.elapsed();
                    QTimer::singleShot(stageDelay, &observer, [cell, editorComponent, &editorRestored] {
                        if (cell) editorRestored = cell->setProperty("editorComponent", editorComponent);
                    });
                }
            }
            // Shown input cues the actual popup's editor after its own staged availability.
            if (auto* editor = find("atomSiteAdp.iso.0.popup.value"); editor &&
                editorRestored && editor->isVisible() && editor->isEnabled() &&
                sceneBox(*editor).contains(point))
                editorShown = elapsed.elapsed();
        });
        constexpr int itemLimit = shownItemLimit + shownObservationMargin;
        elapsed.start();
        assistant->send("Set the two specified independent parameter values.");
        QTRY_VERIFY2_WITH_TIMEOUT(firstEffect >= 0, "The disabled field falls back within the first item's total limit", itemLimit);
        QTRY_VERIFY2_WITH_TIMEOUT(secondEffect >= 0, "The next shown edit completes within its own total limit", itemLimit);
        QVERIFY2(firstEffect <= itemLimit && firstEffect <= secondEffect && secondEffect - firstEffect <= itemLimit,
                 "Both effects arrive in order within their respective item limits");
        QCOMPARE(a->value(), length);
        QCOMPARE(b->value(), adp);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 5000);
        const auto errors = assistantErrors(log);
        QCOMPARE(errors.size(), 1);
        QVERIFY2(errors.front().contains("tool set_parameters control cell.length_a"),
                 "The batched operation really took the first field's diagnosed fallback");
        QVERIFY2(firstEffect < groupShown && groupShown <= cellShown && cellShown < editorShown && editorShown <= secondEffect,
                 "After fallback the genuine group, cell, and popup-editor cues precede the second model effect");
        QVERIFY2(editorShown - firstEffect > shownControlLimit,
                 "The working second item genuinely progresses past the stuck-control limit without another fallback");
    }
    // Each flag asked for is the opposite of the one in the project file, so only a real change passes.
    void setFreeShownSetsEachFlag() {
        const auto restore = offlinePeer(QJsonArray{});
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const QDir copy(storage.filePath("editable-project"));
        QVERIFY(copyEditableProject(copy));
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session && session->openProject(QUrl::fromLocalFile(copy.absolutePath())));
        auto* project = session->project();
        QVERIFY(project);
        auto* a = project->parameterNamed("lbco.cell.length_a");
        auto* b = project->parameterNamed("lbco.atom_site.La.adp_iso");
        QVERIFY(a && b);
        const bool wantA = !a->isFree(), wantB = !b->isFree();
        const QJsonArray flags{
            QJsonObject{{"path", "structure.cell.length_a"}, {"free", wantA}},
            QJsonObject{{"path", "structure.atom_sites[La].adp_iso"}, {"free", wantB}},
        };
        const QJsonArray sequence{QJsonObject{{"tool", "set_free"}, {"arguments", QJsonObject{{"flags", flags}}}}};
        qputenv("EDI_UI_TOOL_SEQUENCE", QJsonDocument(sequence).toJson(QJsonDocument::Compact));
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(true);
        const auto find = [window](const QString& name) { return namedItem(window->contentItem(), name); };
        QQuickItem* tab = nullptr;
        QTRY_VERIFY(take(tab, find("appBar.tab.structure")) && tab->isEnabled());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, tab->mapToScene(tab->boundingRect().center()).toPoint());
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        int presses = 0;
        QObject observer;
        connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&] { ++presses; });
        constexpr int itemLimit = shownItemLimit + shownObservationMargin;
        assistant->send("Flip the two fit flags.");
        QTRY_VERIFY2_WITH_TIMEOUT(a->isFree() == wantA && b->isFree() == wantB, qPrintable(assistant->lastError()), 2 * itemLimit);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        QVERIFY2(presses > 0, "The flags were set through shown controls, not past them");
        QCOMPARE(a->isFree(), wantA);
        QCOMPARE(b->isFree(), wantB);
    }

    void shippedBinaryExcludesAssistantDemo() {
        const QDir bin(QCoreApplication::applicationDirPath());
        QFile product;
        for (const auto* name : {"edi_app", "edi_app.exe", "EasyDiffraction", "EasyDiffraction.exe",
                                 "edi_app.app/Contents/MacOS/edi_app", "EasyDiffraction.app/Contents/MacOS/EasyDiffraction"}) {
            product.setFileName(bin.filePath(QString::fromLatin1(name)));
            if (product.open(QIODevice::ReadOnly)) break;
        }
        QVERIFY2(product.isOpen(), "The boundary gate inspects an actual product binary next to the app test target");
        auto* mapped = product.map(0, product.size());
        QVERIFY2(mapped, qPrintable(product.errorString()));
        const auto unmap = qScopeGuard([&] { product.unmap(mapped); });
        const QByteArrayView executable(reinterpret_cast<const char*>(mapped), product.size());
        // Public demo selector, former entry and environment key. The Qt
        // launcher used QStringLiteral, so scan UTF-16 as well as ordinary symbols.
        for (const QByteArray token : {"assistant-tools", "start_assistant_demo", "EDI_ASSISTANT_PEER_DIR"}) {
            QByteArray utf16;
            for (const char byte : token) { utf16.append(byte); utf16.append('\0'); }
            QVERIFY2(!executable.contains(token) && !executable.contains(utf16), token.constData());
        }
    }
#endif
    void skillsReplayCurrentLoadMenus() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi::Project empty;
        empty.structures.clear();
        empty.experiments.clear();
        edi_app::ProjectViewModel project(std::move(empty), nullptr);
        engine.rootContext()->setContextProperty("testProject", &project);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import edi.app
            ApplicationWindow {
                width: 800; height: 1000; visible: true
                ExperimentsGroup { project: testProject; width: 700 }
                StructuresGroup { project: testProject; width: 700; y: 450 }
            }
        )", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        edi_app::AssistantWidgetInput input(*window);
        QString diagnostic;
        const auto findItem = [&](const char* name) {
            const auto walk = [&](QQuickItem* item, auto&& self) -> QQuickItem* {
                if(item->objectName() == name) return item;
                for(auto* child : item->childItems())
                    if(auto* found = self(child, self)) return found;
                return nullptr;
            };
            if(auto* item = walk(window->contentItem(), walk)) return item;
            return root->findChild<QQuickItem*>(name);
        };
        const auto click = [&](const char* name) {
            auto* target = findItem(name);
            if (!target) { diagnostic = QString("Missing %1").arg(name); return false; }
            bool done = false, delivered = false;
            edi_app::AssistantWidgetInput::Request request;
            request.kind = edi_app::AssistantWidgetInput::Kind::Navigate;
            request.target = target;
            request.current = [target, window] { return target->window() == window; };
            request.restoreCurrent = request.current;
            request.prepareCommit = [] { return true; };
            request.finishCommit = [] {};
            request.completed = [&](bool ok, const QString& message, edi_app::ControlCause) {
                delivered = ok; diagnostic = message; done = true;
            };
            if (!QTest::qWaitFor([&] { return input.usableTarget(*target); }, 3000)) {
                diagnostic = QString("Unavailable %1 (visible=%2 enabled=%3 sameWindow=%4)")
                    .arg(name).arg(target->isVisible()).arg(target->isEnabled()).arg(target->window() == window);
                return false;
            }
            try { input.start(std::move(request)); }
            catch (const std::exception& error) { diagnostic = QString::fromUtf8(error.what()); return false; }
            const bool completed = QTest::qWaitFor([&] { return done; }, 5000);
            if (!completed) input.cancel();
            return completed && delivered;
        };
        QVERIFY2(click("experiments.create"), qPrintable(diagnostic));
        QTRY_VERIFY(findItem("experiments.createDialog.create"));
        QVERIFY2(click("experiments.createDialog.create"), qPrintable(diagnostic));
        QTRY_VERIFY(project.currentExperiment());
        // The dialog's modal overlay takes clicks until it has closed.
        auto* createDialog = root->findChild<QObject*>("experiments.createDialog");
        QVERIFY(createDialog);
        QTRY_VERIFY(!createDialog->property("visible").toBool());
        auto* group = root->findChild<QQuickItem*>("group.experiments");
        QVERIFY(group);
        group->setProperty("collapsed", true);
        auto* title = qobject_cast<QQuickItem*>(group->property("titleArea").value<QObject*>());
        QVERIFY(title);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          title->mapToScene(QPointF(title->width() / 2, title->height() / 2)).toPoint());
        QTRY_VERIFY(!group->property("collapsed").toBool());
        QTRY_VERIFY(findItem("experiments.loadData.0"));
        QVERIFY2(click("experiments.loadData.0"), qPrintable(diagnostic));
        auto* menu = root->findChild<QObject*>("experiments.load.dataMenu");
        QVERIFY(menu);
        QTRY_VERIFY(menu->property("visible").toBool());
        QCOMPARE(menu->property("target").value<QObject*>(), project.currentExperiment());
        // The local-files source takes the place of the Text columns menu action.
        QTRY_VERIFY(findItem("experiments.load.dataFiles"));
        auto* localFiles = findItem("experiments.load.dataFiles");
        QCOMPARE(localFiles->property("text").toString(), QString("From files on this computer…"));
        QVERIFY(localFiles->isEnabled());
        QVERIFY2(click("experiments.load.dataWeb"), qPrintable(diagnostic));
        auto* popup = root->findChild<QObject*>("onlineLoad");
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("visible").toBool());
        QCOMPARE(popup->property("kind").toString(), QString("data"));
        QVERIFY(root->findChild<QObject*>("onlineLoad.source"));
        QVERIFY(root->findChild<QObject*>("onlineLoad.search"));
        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
        QTRY_VERIFY(!popup->property("visible").toBool());
        auto* structures = root->findChild<QQuickItem*>("group.structures");
        QVERIFY(structures);
        if(structures->property("collapsed").toBool()) {
            auto* structureTitle = qobject_cast<QQuickItem*>(structures->property("titleArea").value<QObject*>());
            QVERIFY(structureTitle);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              structureTitle->mapToScene(QPointF(structureTitle->width() / 2, structureTitle->height() / 2)).toPoint());
        }
        QTRY_VERIFY(!structures->property("collapsed").toBool());
        QVERIFY2(click("structures.load"), qPrintable(diagnostic));
        auto* structureFile = root->findChild<QQuickItem*>("structures.load.file");
        QVERIFY(structureFile);
        QVERIFY(structureFile->isVisible());
        QVERIFY2(click("structures.load.web"), qPrintable(diagnostic));
        const auto popups = root->findChildren<QObject*>("onlineLoad");
        bool structurePopup = false;
        for (auto* original : popups)
            structurePopup |= original->property("visible").toBool() && original->property("kind") == "structure";
        QVERIFY(structurePopup);
    }
#ifndef __EMSCRIPTEN__
    void keyedAliasAndBackgroundNamingShown_data() {
        QTest::addColumn<bool>("alias");
        QTest::newRow("background-position-button") << false;
        QTest::newRow("keyed-atom-alias") << true;
    }
    void keyedAliasAndBackgroundNamingShown() {
        QFETCH(bool, alias);
        const auto previousPeer = qgetenv("EDI_CODEX_DEVELOPMENT_EXECUTABLE");
        const auto previousArguments = qgetenv("EDI_UI_LOAD_ARGUMENTS");
        const auto previousTool = qgetenv("EDI_UI_TOOL");
        const auto restore = qScopeGuard([&] {
            for (const auto& entry : {qMakePair("EDI_CODEX_DEVELOPMENT_EXECUTABLE", previousPeer),
                     qMakePair("EDI_UI_LOAD_ARGUMENTS", previousArguments), qMakePair("EDI_UI_TOOL", previousTool)}) {
                if (entry.second.isNull()) qunsetenv(entry.first);
                else qputenv(entry.first, entry.second);
            }
        });
        qputenv("EDI_CODEX_DEVELOPMENT_EXECUTABLE", QCoreApplication::applicationFilePath().toUtf8());
        qputenv("EDI_UI_TOOL", alias ? "add_relations" : "edit_background");
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        if (!session->hasProject()) QVERIFY(session->startUntitledProject());
        auto* project = session->project();
        QVERIFY(project->loadStructure(QUrl::fromLocalFile(QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/assistant_save_replay/lbco.cif")));
        project->createExperiment();
        QTRY_VERIFY(project->currentExperiment());
        QVERIFY(wait_for_load_answered(*project, project->loadDataInto(project->currentExperiment(), QUrl::fromLocalFile(QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/plain_data/cwl/three_columns/pattern.xye")), false));  // the points stay the test's own to edit
        auto* background = project->currentExperiment()->background();
        background->append();
        QVERIFY(background->count() > 0);
        QVERIFY(background->setId(0, "manual-anchor"));
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->viewSettled(), 10000);
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(true);
        const auto find = [&](const QString& name) {
            const auto walk = [&](QQuickItem* item, auto&& self) -> QQuickItem* {
                if (item->objectName() == name) return item;
                for (auto* child : item->childItems()) if (auto* found = self(child, self)) return found;
                return nullptr;
            };
            return walk(window->contentItem(), walk);
        };
        QString path, uniqueName;
        for (const auto& entry : edi::parameter_entries(*project->assistantProject())) {
            if (!QString::fromStdString(entry.path).contains("atom_sites[La].adp_iso")) continue;
            path = QString::fromStdString(entry.path);
            for (const auto& slot : edi::named_slots(*project->assistantProject()))
                if (slot.parameter == entry.parameter) uniqueName = QString::fromStdString(slot.unique_name);
        }
        QCOMPARE(path, QString("structure.atom_sites[La].adp_iso"));
        QCOMPARE(uniqueName, QString("lbco.atom_site.La.adp_iso"));
        const QJsonObject arguments = alias
            ? QJsonObject{{"purpose", "Alias the La isotropic displacement"},
                {"aliases", QJsonArray{QJsonObject{{"id", "la_adp"}, {"path", path}}}}, {"constraints", QJsonArray{}}}
            : QJsonObject{{"purpose", "Name background points by position"},
                {"experiment", project->experiments()->text(0, "name")}, {"operation", "name_from_positions"}};
        qputenv("EDI_UI_LOAD_ARGUMENTS", QJsonDocument(arguments).toJson(QJsonDocument::Compact));
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected(), qPrintable(assistant->lastError()), 10000);
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        QPointF pointer;
        bool buttonPressed = false, selectedEntryPressed = false;
        QString typed;
        QObject observer;
        connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer,
            [&](const QPointF& point) { pointer = point; });
        QTimer searchObserver;
        const auto sampleSearch = [&] {
            auto* combo = find("alias.parameter.0");
            auto* popup = combo ? combo->property("popup").value<QObject*>() : nullptr;
            auto* content = popup ? popup->property("contentItem").value<QObject*>() : nullptr;
            auto* header = content ? content->property("headerItem").value<QObject*>() : nullptr;
            auto* search = header ? header->findChild<QObject*>("comboBox.search") : nullptr;
            if (search && !search->property("text").toString().isEmpty())
                typed = search->property("text").toString();
        };
        connect(&searchObserver, &QTimer::timeout, &observer, sampleSearch);
        searchObserver.start(10);
        connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&] {
            sampleSearch();
            auto* button = find("background.namePoints");
            if (button && button->isVisible() &&
                QLineF(pointer, button->mapToScene(QPointF(button->width() / 2, button->height() / 2))).length() < 1)
                buttonPressed = true;
            auto* combo = find("alias.parameter.0");
            auto* popup = combo ? combo->property("popup").value<QObject*>() : nullptr;
            auto* content = popup ? popup->property("contentItem").value<QObject*>() : nullptr;
            QQuickItem* entry = nullptr;
            const int option = combo ? static_cast<int>(combo->property("names").toStringList().indexOf(uniqueName)) : -1;
            if (content && option >= 0 && typed == uniqueName &&
                QMetaObject::invokeMethod(content, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, entry), Q_ARG(int, option)) &&
                entry && entry->isVisible() && entry->mapRectToScene(entry->boundingRect()).contains(pointer))
                selectedEntryPressed = true;
        });
        assistant->send(alias ? "Alias the La atom isotropic displacement as la_adp." : "Name the background points from their positions.");
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 30000);
        searchObserver.stop();
        if (alias) {
            QCOMPARE(typed, uniqueName);
            QVERIFY(selectedEntryPressed);
            auto* combo = find("alias.parameter.0");
            QVERIFY(combo);
            const auto option = combo->property("names").toStringList().indexOf(uniqueName);
            QVERIFY(option >= 0);
            QCOMPARE(combo->property("currentIndex").toInt(), option);
            QCOMPARE(combo->property("model").toStringList()[option].section(" · ", 1), uniqueName);
            const auto& aliases = project->assistantProject()->aliases;
            QCOMPARE(aliases.size(), std::size_t(1));
            QCOMPARE(QString::fromStdString(aliases[0]->id.value()), QString("la_adp"));
            QCOMPARE(QString::fromStdString(aliases[0]->parameter_unique_name.value()), uniqueName);
            qInfo().noquote() << "Shown alias search:" << typed << "selected:" << uniqueName;
        } else {
            QVERIFY2(buttonPressed, qPrintable(assistant->lastError()));
            const auto expected = edi::position_point_ids(*project->currentExperiment()->experiment());
            for (std::size_t i = 0; i < expected.size(); ++i)
                QCOMPARE(background->text(static_cast<int>(i), "id"), QString::fromStdString(expected[i]));
            qInfo() << "Shown background naming: cue pressed background.namePoints; position IDs applied";
        }
        assistant->clearHistory();
    }
    void loadDataReplaysShownActions_data() {
        QTest::addColumn<bool>("show");
        QTest::newRow("shown") << true;
        QTest::newRow("ordinary") << false;
    }
    void loadDataReplaysShownActions() {
        QFETCH(bool, show);
        const auto previousPeer = qgetenv("EDI_CODEX_DEVELOPMENT_EXECUTABLE");
        const auto previousArguments = qgetenv("EDI_UI_LOAD_ARGUMENTS");
        const auto restore = qScopeGuard([&] {
            if (previousPeer.isNull()) qunsetenv("EDI_CODEX_DEVELOPMENT_EXECUTABLE");
            else qputenv("EDI_CODEX_DEVELOPMENT_EXECUTABLE", previousPeer);
            if (previousArguments.isNull()) qunsetenv("EDI_UI_LOAD_ARGUMENTS");
            else qputenv("EDI_UI_LOAD_ARGUMENTS", previousArguments);
        });
        qputenv("EDI_CODEX_DEVELOPMENT_EXECUTABLE", QCoreApplication::applicationFilePath().toUtf8());
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        if (!session->hasProject()) QVERIFY(session->startUntitledProject());
        auto* project = session->project();
        QVERIFY(project->loadStructure(QUrl::fromLocalFile(QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/assistant_save_replay/lbco.cif")));
        project->createExperiment();
        QTRY_VERIFY(project->currentExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->viewSettled(), 10000);
        // The three-column fixture has no wavelength in its header.
        const auto setWavelength = [project] {
            auto& wavelength = project->assistantProject()->experiments.back()->instrument.setup_wavelength;
            return wavelength && project->assign_parameter_value(*wavelength, 1.494).isEmpty();
        };
        QVERIFY2(setWavelength(), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->viewSettled(), 10000);
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(show);
        const auto find = [&](const QString& name) {
            const auto walk = [&](QQuickItem* item, auto&& self) -> QQuickItem* {
                if (item->objectName() == name) return item;
                for (auto* child : item->childItems()) if (auto* found = self(child, self)) return found;
                return nullptr;
            };
            if (auto* item = walk(window->contentItem(), walk)) return item;
            return root->findChild<QQuickItem*>(name);
        };
        auto* tab = find("appBar.tab.experiment");
        QVERIFY(tab);
        QTRY_VERIFY(tab->isEnabled());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
            tab->mapToScene(QPointF(tab->width() / 2, tab->height() / 2)).toPoint());
        auto* pageLoader = tab->property("page").value<QObject*>();
        QVERIFY(pageLoader);
        QObject* page = nullptr;
        QTRY_VERIFY(take(page, pageLoader->property("item").value<QObject*>()));
        QVERIFY(QMetaObject::invokeMethod(page, "showSidebarTab", Q_ARG(QVariant, QVariant(false))));
        QQuickItem* table = nullptr;
        QTRY_VERIFY(take(table, find("experiments.list")));
        auto* group = table->parentItem();
        while (group && !group->property("collapsed").isValid()) group = group->parentItem();
        QVERIFY(group);
        QVERIFY(group->setProperty("collapsed", true));
        QTRY_VERIFY(group->property("collapsed").toBool());
        QTemporaryDir selected;
        QVERIFY(selected.isValid());
        const auto path = selected.filePath("pattern.xye");
        QVERIFY(QFile::copy(QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/plain_data/cwl/three_columns/pattern.xye", path));
        const auto token = assistant->beginFileSelection();
        QVERIFY2(!token.isEmpty(), qPrintable(assistant->lastError()));
        QVERIFY2(assistant->addSelectedFiles(token, {QUrl::fromLocalFile(path)}), qPrintable(assistant->lastError()));
        const auto file = assistant->selectedFiles()->text(0, "id");
        QVERIFY(!file.isEmpty());
        const QJsonObject arguments{{"purpose", "Load the selected measurements"},
            {"experiment", project->experiments()->text(0, "name")}, {"file_id", file}};
        qputenv("EDI_UI_LOAD_ARGUMENTS", QJsonDocument(arguments).toJson(QJsonDocument::Compact));
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected(), qPrintable(assistant->lastError()), 10000);
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        QStringList observed;
        QPointF pointer;
        QObject observer;
        connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&](const QPointF& point) { pointer = point; });
        connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&] {
            const auto hits = [&](QQuickItem* item) {
                return item && item->isVisible() && item->mapRectToScene(item->boundingRect()).contains(pointer);
            };
            auto* title = qobject_cast<QQuickItem*>(group->property("titleArea").value<QObject*>());
            if (hits(title)) observed << "unfold";
            else if (hits(find("experiments.loadData.0"))) observed << "load-data";
            else if (hits(find("experiments.load.dataFiles"))) observed << "local-files";
        });
        const auto loaded = [&] {
            return !project->assistantProject()->experiments[0]->calculation_only;
        };
        connect(project, &edi_app::ProjectViewModel::edited, &observer, [&] {
            if (loaded() && !observed.contains("loaded")) observed << "loaded";
        });
        assistant->send("Load the attached measurements into this experiment.");
        QTRY_VERIFY2_WITH_TIMEOUT(loaded(), qPrintable(assistant->lastError() + " cues=" + observed.join(",")), 20000);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        QVERIFY(observed.contains("loaded"));
        const QStringList expected = show ? QStringList{"unfold", "load-data", "local-files", "loaded"} : QStringList{"loaded"};
        QCOMPARE(observed, expected);
        qInfo().noquote() << "load_data" << (show ? "shown:" : "ordinary:") << observed.join(" -> ");
        // Compare the displayed measurement with the same file through the user's ordinary loader.
        auto* actual = project->currentExperiment()->pattern();
        project->createExperiment();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->viewSettled(), 10000);
        QVERIFY2(setWavelength(), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->viewSettled(), 10000);
        QVERIFY(wait_for_load_answered(*project, project->loadDataInto(project->currentExperiment(), QUrl::fromLocalFile(path))));
        auto* manual = project->currentExperiment()->pattern();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->viewSettled(), 10000);
        QTRY_COMPARE(actual->rowCount(), manual->rowCount());
        QVERIFY(actual->rowCount() > 0);
        for (int row = 0; row < actual->rowCount(); ++row)
            for (const int role : {edi_app::PatternModel::XRole, edi_app::PatternModel::IntensityMeasRole, edi_app::PatternModel::IntensityMeasSuRole})
                QCOMPARE(actual->data(actual->index(row), role), manual->data(manual->index(row), role));
        assistant->clearHistory();
    }
    // The attached file holds one structure, so the project gains one. One press on the menu's file entry is a pin of
    // today's result: the shown load points at the entry once and then reads the attached file itself.
    void loadStructureReplaysShownActions() {
        const auto previousPeer = qgetenv("EDI_CODEX_DEVELOPMENT_EXECUTABLE");
        const auto previousArguments = qgetenv("EDI_UI_LOAD_ARGUMENTS");
        const auto previousTool = qgetenv("EDI_UI_TOOL");
        const auto restore = qScopeGuard([&] {
            if (previousPeer.isNull()) qunsetenv("EDI_CODEX_DEVELOPMENT_EXECUTABLE");
            else qputenv("EDI_CODEX_DEVELOPMENT_EXECUTABLE", previousPeer);
            if (previousArguments.isNull()) qunsetenv("EDI_UI_LOAD_ARGUMENTS");
            else qputenv("EDI_UI_LOAD_ARGUMENTS", previousArguments);
            if (previousTool.isNull()) qunsetenv("EDI_UI_TOOL");
            else qputenv("EDI_UI_TOOL", previousTool);
        });
        qputenv("EDI_CODEX_DEVELOPMENT_EXECUTABLE", QCoreApplication::applicationFilePath().toUtf8());
        qputenv("EDI_UI_TOOL", "load_structure");
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        if (!session->hasProject()) QVERIFY(session->startUntitledProject());
        auto* project = session->project();
        QVERIFY(project);
        const auto before = project->assistantProject()->structures.size();
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(true);
        const auto path = QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/assistant_save_replay/lbco.cif";
        const auto token = assistant->beginFileSelection();
        QVERIFY2(!token.isEmpty(), qPrintable(assistant->lastError()));
        QVERIFY2(assistant->addSelectedFiles(token, {QUrl::fromLocalFile(path)}), qPrintable(assistant->lastError()));
        const auto file = assistant->selectedFiles()->text(0, "id");
        QVERIFY(!file.isEmpty());
        const QJsonObject arguments{{"purpose", "Load the attached structure"}, {"file_id", file}};
        qputenv("EDI_UI_LOAD_ARGUMENTS", QJsonDocument(arguments).toJson(QJsonDocument::Compact));
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected(), qPrintable(assistant->lastError()), 10000);
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        int fileCues = 0;
        QPointF pointer;
        QObject observer;
        connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&](const QPointF& point) { pointer = point; });
        connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&] {
            auto* entry = namedItem(window->contentItem(), "structures.load.file");
            if (!entry) entry = root->findChild<QQuickItem*>("structures.load.file");
            if (entry && entry->isVisible() && entry->mapRectToScene(entry->boundingRect()).contains(pointer)) ++fileCues;
        });
        const auto loaded = [&] { return project->assistantProject()->structures.size() == before + 1; };
        assistant->send("Load the attached structure.");
        QTRY_VERIFY2_WITH_TIMEOUT(loaded(), qPrintable(assistant->lastError()), 20000);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        QCOMPARE(fileCues, 1);
        assistant->clearHistory();
    }
    // A load through the assistant of a file that lacks an essential value, the wavelength here, is refused with the
    // item to set first, in both modes: the model sets it and loads again instead of guessing a value from the file.
    void loadDataLackingAValueNamesTheItem_data() {
        QTest::addColumn<bool>("show");
        QTest::newRow("shown") << true;
        QTest::newRow("ordinary") << false;
    }
    void loadDataLackingAValueNamesTheItem() {
        QFETCH(bool, show);
        QTemporaryDir home;
        QVERIFY(home.isValid());
        const QString receipt = home.filePath(QStringLiteral("receipt"));
        const auto restore = offlinePeer({}, receipt);
        const auto previousArguments = qgetenv("EDI_UI_LOAD_ARGUMENTS");
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unrecorded = qScopeGuard([previousArguments] {
            qunsetenv("EDI_UI_RECORD_RESULTS");
            if (previousArguments.isNull()) qunsetenv("EDI_UI_LOAD_ARGUMENTS");
            else qputenv("EDI_UI_LOAD_ARGUMENTS", previousArguments);
        });
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        if (!session->hasProject()) QVERIFY(session->startUntitledProject());
        auto* project = session->project();
        QVERIFY(project->loadStructure(QUrl::fromLocalFile(QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/assistant_save_replay/lbco.cif")));
        project->createExperiment();
        QTRY_VERIFY(project->currentExperiment());
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->viewSettled(), 10000);
        // The three-column fixture has no wavelength in its header, and the experiment is left without one.
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(show);
        const auto path = home.filePath(QStringLiteral("pattern.xye"));
        QVERIFY(QFile::copy(QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/plain_data/cwl/three_columns/pattern.xye", path));
        const auto token = assistant->beginFileSelection();
        QVERIFY2(!token.isEmpty(), qPrintable(assistant->lastError()));
        QVERIFY2(assistant->addSelectedFiles(token, {QUrl::fromLocalFile(path)}), qPrintable(assistant->lastError()));
        const auto file = assistant->selectedFiles()->text(0, "id");
        QVERIFY(!file.isEmpty());
        const QJsonObject arguments{{"purpose", "Load the selected measurements"},
            {"experiment", project->experiments()->text(0, "name")}, {"file_id", file}};
        qputenv("EDI_UI_LOAD_ARGUMENTS", QJsonDocument(arguments).toJson(QJsonDocument::Compact));
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected(), qPrintable(assistant->lastError()), 10000);
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        assistant->send("Load the attached measurements into this experiment.");
        QFile results(receipt + QStringLiteral(".results"));
        QTRY_VERIFY2_WITH_TIMEOUT(results.exists(), qPrintable(assistant->lastError()), 20000);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        QVERIFY(results.open(QIODevice::ReadOnly));
        const auto answer = QJsonDocument::fromJson(results.readLine()).object();
        QCOMPARE(answer.value("status").toString(), QString("refused"));
        QCOMPARE(answer.value("action_error").toString(), QString("input_required"));
        QCOMPARE(answer.value("action_field").toString(), QString("parameter"));
        QCOMPARE(answer.value("path").toString(), QString("instrument.setup_wavelength"));
        QVERIFY2(answer.value("message").toString().contains(wavelengthLabel()), qPrintable(answer.value("message").toString()));
        QVERIFY2(project->assistantProject()->experiments[0]->calculation_only, "A refused load leaves the experiment without data");
        qInfo().noquote() << "load_data lacking the wavelength" << (show ? "shown:" : "ordinary:") << answer.value("message").toString();
        assistant->clearHistory();
    }
    // Pins of today's answers: a call whose arguments are wrong is refused before its action starts, and a blank purpose
    // is named as the cause.
    void refusedArgumentsNameTheirCause_data() {
        QTest::addColumn<QJsonObject>("arguments");
        QTest::addColumn<QString>("actionError");
        QTest::addColumn<QString>("actionField");
        QTest::addColumn<QString>("message");
        QTest::newRow("blank purpose") << QJsonObject{{"purpose", "   "}} << QStringLiteral("unsupported_input")
            << QStringLiteral("purpose")
            << QStringLiteral("When supplied, purpose must be a nonempty string without control characters. "
                              "No native action was admitted.");
        QTest::newRow("unknown field") << QJsonObject{{"purpose", "Show the report"}, {"extra", 1}} << QString() << QString()
            << QStringLiteral("Native arguments are invalid or exceed scope/capacity.");
    }
    void refusedArgumentsNameTheirCause() {
        QFETCH(QJsonObject, arguments);
        QFETCH(QString, actionError);
        QFETCH(QString, actionField);
        QFETCH(QString, message);
        QTemporaryDir home;
        QVERIFY(home.isValid());
        const QString receipt = home.filePath(QStringLiteral("receipt"));
        const auto restore = offlinePeer({QJsonObject{{"tool", "show_report"}, {"arguments", arguments}}}, receipt);
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unrecorded = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        if (!session->hasProject()) QVERIFY(session->startUntitledProject());
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected(), qPrintable(assistant->lastError()), 10000);
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        assistant->send("Show the report.");
        QFile results(receipt + QStringLiteral(".results"));
        QTRY_VERIFY2_WITH_TIMEOUT(results.exists(), qPrintable(assistant->lastError()), 20000);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        QVERIFY(results.open(QIODevice::ReadOnly));
        const auto answer = QJsonDocument::fromJson(results.readLine()).object();
        QCOMPARE(answer.value("status").toString(), QString("refused"));
        QCOMPARE(answer.value("action_error").toString(), actionError);
        QCOMPARE(answer.value("action_field").toString(), actionField);
        QCOMPARE(answer.value("message").toString(), message);
        assistant->clearHistory();
    }
    // A draft sent while the assistant still connects is kept, and the panel says why nothing happened.
    void draftWaitsForTheConnectionWithAReason() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        if (!session->hasProject()) QVERIFY(session->startUntitledProject());
        auto* assistant = session->assistant();
        QVERIFY(!assistant->connected());
        assistant->noteDraftWaitsForConnection();
        QVERIFY2(assistant->lastError().contains(QStringLiteral("still connecting")), qPrintable(assistant->lastError()));
        QVERIFY2(assistant->lastError().contains(QStringLiteral("draft is kept")), qPrintable(assistant->lastError()));
    }
    // The user chose a new project in the assistant's question: create_project saves the open project in its own
    // folder, closes it and creates the new one, with no second question, with Show actions on and off. When that
    // save fails, the project stays open, nothing is created, and the model is told the save failed.
    void createProjectSavesTheOpenProject_data() {
        QTest::addColumn<bool>("show");
        QTest::addColumn<bool>("failing");
        QTest::newRow("shown") << true << false;
        QTest::newRow("ordinary") << false << false;
        QTest::newRow("shown-save-fails") << true << true;
        QTest::newRow("ordinary-save-fails") << false << true;
    }
    void createProjectSavesTheOpenProject() {
        QFETCH(bool, show);
        QFETCH(bool, failing);
        const auto previousPeer = qgetenv("EDI_CODEX_DEVELOPMENT_EXECUTABLE");
        const auto previousTool = qgetenv("EDI_UI_TOOL");
        const auto previousArguments = qgetenv("EDI_UI_LOAD_ARGUMENTS");
        const auto previousReceipt = qgetenv("EDI_UI_POLICY_RECEIPT");
        const auto restore = qScopeGuard([&] {
            for (const auto& [name, value] : {std::pair{"EDI_CODEX_DEVELOPMENT_EXECUTABLE", previousPeer},
                     std::pair{"EDI_UI_TOOL", previousTool}, std::pair{"EDI_UI_LOAD_ARGUMENTS", previousArguments},
                     std::pair{"EDI_UI_POLICY_RECEIPT", previousReceipt}}) {
                if (value.isNull()) qunsetenv(name);
                else qputenv(name, value);
            }
            qunsetenv("EDI_UI_RECORD_RESULTS");
            qunsetenv("EDI_UI_OWNED_THREADS");
        });
        qputenv("EDI_CODEX_DEVELOPMENT_EXECUTABLE", QCoreApplication::applicationFilePath().toUtf8());
        qputenv("EDI_UI_TOOL", "create_project");
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        qputenv("EDI_UI_OWNED_THREADS", "1");
        // A new project goes to Documents, beside no remembered project here; a fresh name, removed afterwards.
        const QString second = QStringLiteral("assistant-create-%1").arg(QUuid::createUuid().toString(QUuid::Id128).left(8));
        const QString created = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + '/' + second;
        const auto removeCreated = qScopeGuard([&] { QDir(created).removeRecursively(); });
        qputenv("EDI_UI_LOAD_ARGUMENTS", QJsonDocument(QJsonObject{{"purpose", "Start the new project the user chose"},
            {"name", second}, {"title", "Second project"}, {"description", "The user's new project"}}).toJson(QJsonDocument::Compact));
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const QString saved = folder.filePath("first");
        std::error_code copied;
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project", saved.toStdString(),
                              std::filesystem::copy_options::recursive, copied);
        QVERIFY2(!copied, copied.message().c_str());
        const QString receipt = folder.filePath("peer");
        qputenv("EDI_UI_POLICY_RECEIPT", receipt.toUtf8());
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(saved)), qPrintable(session->lastError()));
        auto* first = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(first->readyForEdit(), 15000);
        const QString firstName = first->name();
        first->setTitle("Changed before the new project");
        QTRY_VERIFY(first->modified());
        // A folder that takes no writes: the save of the open project fails, as on a drive gone offline.
        const auto writable = QFile::permissions(saved);
        const auto unlock = qScopeGuard([&] {
            for (const auto& entry : QDir(folder.path()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
                QFile::setPermissions(entry.absoluteFilePath(), writable);
        });
        if (failing) QVERIFY(QFile::setPermissions(saved, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        const auto result = [&] { return fileText(receipt + ".results"); };
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(show);
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected(), qPrintable(assistant->lastError()), 10000);
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        assistant->send("Create a new project.");
        if (failing) {
            QTRY_VERIFY_WITH_TIMEOUT(!result().isEmpty(), 30000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            QCOMPARE(session->project(), first);  // the open project stays open
            QVERIFY(!QFileInfo::exists(created));  // and nothing was created
            QVERIFY2(QFileInfo::exists(saved + "/project.edi"), qPrintable(QDir(folder.path()).entryList().join(", ")));
            QVERIFY2(result().contains("The open project " + firstName + " could not be saved, so it stays open and no "
                                       "project was created"), qPrintable(result()));
            QVERIFY2(!result().contains("The user kept"), qPrintable(result()));
            assistant->clearHistory();
            return;
        }
        QTRY_VERIFY2_WITH_TIMEOUT(session->project() && session->project()->name() == second,
                                  qPrintable(assistant->lastError() + " / " + session->lastError() + " / " +
                                      (session->project() ? session->project()->name() : QString("no project"))), 30000);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        QFile file(saved + "/project.edi");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY2(file.readAll().contains("Changed before the new project"), "the open project was saved in its folder");
        QTRY_VERIFY_WITH_TIMEOUT(!result().isEmpty(), 10000);
        QVERIFY2(result().contains("The open project " + firstName + " was saved in its own folder and closed"),
                 qPrintable(result()));
        // The conversation takes the title the call gave the new project.
        const auto names = [&] { return fileText(receipt + ".names").split('\n', Qt::SkipEmptyParts); };
        QTRY_VERIFY2_WITH_TIMEOUT(names().contains("Second project"), qPrintable(names().join(", ")), 10000);
        assistant->clearHistory();
    }
    // One turn of several calls, each answered for its own target. The expected values are the ones the calls ask
    // for, and the words the assistant is told to act on: the reason of a refusal and the argument it is about.
    void appActionsAnswerForTheirTarget_data() {
        QTest::addColumn<bool>("measured");
        QTest::addColumn<bool>("show");
        QTest::newRow("refused") << true << false;
        QTest::newRow("ordinary") << false << false;
        QTest::newRow("shown") << false << true;
    }
    void appActionsAnswerForTheirTarget() {
        QFETCH(bool, measured);
        QFETCH(bool, show);
        QTemporaryDir home;
        QVERIFY(home.isValid());
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        if (!session->hasProject()) QVERIFY(session->startUntitledProject());
        auto* project = session->project();
        const auto settled = [&] { return !project->calculating() && project->viewSettled(); };
        QVERIFY(project->loadStructure(QUrl::fromLocalFile(QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/assistant_save_replay/lbco.cif")));
        const auto create = [&] {
            const auto before = project->assistantProject()->experiments.size();
            project->createExperiment();
            if (project->assistantProject()->experiments.size() != before + 1) return false;
            auto& wavelength = project->assistantProject()->experiments.back()->instrument.setup_wavelength;
            return wavelength && project->assign_parameter_value(*wavelength, 1.494).isEmpty();
        };
        QVERIFY2(create(), qPrintable(project->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 10000);
        if (measured) {
            QVERIFY2(create(), qPrintable(project->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 10000);
            QVERIFY(wait_for_load_answered(*project, project->loadDataInto(project->currentExperiment(), QUrl::fromLocalFile(QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/plain_data/cwl/three_columns/pattern.xye")), false));
            auto* background = project->currentExperiment()->background();
            background->append();
            QVERIFY(background->count() > 0);
            QVERIFY(background->setId(0, "manual-anchor"));
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 10000);
            QVERIFY(project->currentExperiment()->experiment() == project->assistantProject()->experiments.at(1).get());
        }
        const QString first = project->experiments()->text(0, "name");
        const QString last = project->experiments()->text(project->experiments()->count() - 1, "name");
        const QString probe = QString::fromLatin1(edi::token(
            project->assistantProject()->experiments.front()->experiment_type.effective_radiation_probe()));
        const QString other = probe == "neutron" ? QStringLiteral("xray") : QStringLiteral("neutron");

        struct Call {
            QString tool;
            QJsonObject arguments;
            QJsonObject expected;  // what the answer holds, among other things
        };
        const auto refusal = [](const char* error, const char* field) {
            return QJsonObject{{"status", "refused"}, {"applied", false}, {"action_error", error}, {"action_field", field}};
        };
        const QJsonObject done{{"status", "completed"}, {"applied", true}};
        const QJsonObject unchanged{{"status", "no_change"}, {"applied", false}};
        const QString type = QStringLiteral("set_experiment_type");
        const QString naming = QStringLiteral("name_from_positions");
        QList<Call> calls;
        if (measured) {
            calls = {
                {"load_data", {{"experiment", "absent"}, {"file_id", "absent"}}, refusal("target_unavailable", "experiment")},
                {"load_data", {{"experiment", last}, {"file_id", "absent"}}, refusal("data_already_present", "experiment")},
                {type, {{"experiment", last}, {"axis", "beamMode"}, {"token", "time-of-flight"}}, refusal("type_locked", "experiment")},
                {type, {{"experiment", first}, {"axis", "colour"}, {"token", "red"}}, refusal("unsupported_type", "axis")},
                {type, {{"experiment", first}, {"axis", "beamMode"}, {"token", "neutron"}}, refusal("unsupported_type", "token")},
                {type, {{"experiment", first}, {"axis", "radiationProbe"}, {"token", probe}}, unchanged},
                {"load_structure", {{"file_id", "absent"}}, refusal("input_unavailable", "file_id")},
                {"edit_structure", {{"structure", "lbco"}, {"operation", "rename"}, {"value", "lbco"}}, unchanged},
                // Only the experiment on the page takes an estimate.
                {"estimate_background", {{"experiment", first}}, {{"status", "refused"}}},
                {"edit_background", {{"experiment", last}, {"operation", naming}}, {{"status", "edited"}}},
                {"edit_background", {{"experiment", last}, {"operation", naming}}, {{"status", "unchanged"}, {"steps_completed", 0}}},
            };
        } else {
            calls = {
                {"edit_structure", {{"structure", "lbco"}, {"operation", "rename"}, {"value", "perovskite"}}, done},
                {"edit_atom", {{"structure", "perovskite"}, {"operation", "text"}, {"atom", "La"}, {"field", "label"}, {"value", "La1"}}, done},
                {"edit_atom", {{"structure", "perovskite"}, {"operation", "remove"}, {"atom", "O"}}, done},
                {"edit_experiment", {{"experiment", first}, {"operation", "cutoff_widths"}, {"value", 12.5}}, done},
                {type, {{"experiment", first}, {"axis", "radiationProbe"}, {"token", other}}, done},
            };
        }
        QJsonArray sequence;
        for (const auto& call : calls) sequence.append(QJsonObject{{"tool", call.tool}, {"arguments", call.arguments}});
        if (measured) {
            // Two reads, each with its own part of the project, and a call that is not the one its item announced.
            sequence.append(QJsonObject{{"tool", "list_parameters"}, {"arguments", QJsonObject{}}});
            sequence.append(QJsonObject{{"tool", "diagnostics"}, {"arguments", QJsonObject{}}});
            sequence.append(QJsonObject{{"tool", "inspect_project"}, {"arguments", QJsonObject{}},
                                        {"called", QJsonObject{{"purpose", "Another call"}}}});
        }
        const QString receipt = home.filePath("receipt");
        const auto restore = offlinePeer(sequence, receipt);
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unrecorded = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(show);
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        assistant->send("Edit this project.");
        const auto lines = [&] { return fileText(receipt + ".results").split('\n', Qt::SkipEmptyParts); };
        QTRY_COMPARE_WITH_TIMEOUT(lines().size(), sequence.size(), 90000);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        const auto answers = lines();
        const auto answer = [&](qsizetype i) { return QJsonDocument::fromJson(answers.at(i).toUtf8()).object(); };
        for (qsizetype i = 0; i < calls.size(); ++i) {
            const QString said = calls.at(i).tool + " " + QString::number(i) + ": " + answers.at(i);
            const auto& expected = calls.at(i).expected;
            for (const auto& field : expected.keys()) QVERIFY2(answer(i).value(field) == expected.value(field), qPrintable(said));
            // With Show actions on, every click was shown.
            QVERIFY2(!answers.at(i).contains("without the visible click"), qPrintable(said));
        }
        const auto& held = *project->assistantProject();
        QStringList atoms;
        for (const auto& site : held.structures.front()->atom_sites) atoms.append(QString::fromStdString(site->id.value()));
        if (measured) {
            const auto parameters = answer(calls.size()), diagnostics = answer(calls.size() + 1), mismatch = answer(calls.size() + 2);
            QVERIFY2(parameters.contains("parameters") && !parameters.contains("diagnostics"), qPrintable(answers.at(calls.size())));
            QVERIFY2(diagnostics.contains("diagnostics") && diagnostics.contains("native_state") && !diagnostics.contains("parameters"),
                     qPrintable(answers.at(calls.size() + 1)));
            QCOMPARE(mismatch.value("code").toString(), QString("item_mismatch"));
            // Of all these calls only the naming of the background points changed the project.
            QCOMPARE(atoms, (QStringList{"La", "Ba", "Co", "O"}));
            QCOMPARE(held.experiments.size(), std::size_t{2});
            QVERIFY(held.experiments.front()->calculation_only && !held.experiments.back()->calculation_only);
            const auto expected = edi::position_point_ids(*held.experiments.back());
            QCOMPARE(held.experiments.back()->background.size(), expected.size());
            for (std::size_t i = 0; i < expected.size(); ++i) QCOMPARE(held.experiments.back()->background[i]->id.value(), expected[i]);
        } else {
            QCOMPARE(QString::fromStdString(held.structures.front()->name.value()), QString("perovskite"));
            QCOMPARE(atoms, (QStringList{"La1", "Ba", "Co"}));
            QCOMPARE(held.experiments.front()->peak.cutoff_fwhm, 12.5);
            QCOMPARE(QString::fromLatin1(edi::token(held.experiments.front()->experiment_type.effective_radiation_probe())), other);
        }
        assistant->clearHistory();
    }
    // Reset project resets the project only (the owner, 2026-12-14): the conversation keeps its history, the next
    // message continues the same thread and tells the model the project was reset, and New session starts over. A
    // project started after the Reset, at once or after more messages, does not take that conversation.
    void resetProjectKeepsTheConversation_data() {
        QTest::addColumn<QString>("flow");
        QTest::newRow("reset-continues") << "reset-continues";
        QTest::newRow("create-at-once") << "create-at-once";
        QTest::newRow("create-after-message") << "create-after-message";
        QTest::newRow("untitled-at-once") << "untitled-at-once";
        QTest::newRow("archived-then-fresh") << "archived-then-fresh";
        QTest::newRow("reset-with-files") << "reset-with-files";
        QTest::newRow("archived-with-files") << "archived-with-files";
        QTest::newRow("archived-after-remove") << "archived-after-remove";
        QTest::newRow("archived-after-add") << "archived-after-add";
        QTest::newRow("add-then-send") << "add-then-send";
        QTest::newRow("add-send-handoff-reset") << "add-send-handoff-reset";
        QTest::newRow("reset-file-moved") << "reset-file-moved";
        QTest::newRow("unsent-file-moved") << "unsent-file-moved";
    }
    void resetProjectKeepsTheConversation() {
        QFETCH(QString, flow);
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const QString saved = folder.filePath("project");
        std::error_code copied;
        std::filesystem::copy(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project", saved.toStdString(),
                              std::filesystem::copy_options::recursive, copied);
        QVERIFY2(!copied, copied.message().c_str());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        qputenv("EDI_UI_OWNED_THREADS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); qunsetenv("EDI_UI_OWNED_THREADS"); });
        const QString receipt = folder.filePath("peer");
        const auto restore = offlinePeer({QJsonObject{{"tool", "inspect_project"}, {"arguments", QJsonObject{}}}}, receipt);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(false);
        const auto lines = [&](const QString& suffix) { return fileText(receipt + suffix).split('\n', Qt::SkipEmptyParts); };
        const auto shown = [&](const QString& text) {
            for (int row = 0; row < assistant->messages()->rowCount(); ++row)
                if (assistant->messages()->text(row, "text") == text) return true;
            return false;
        };
        // The reset notice the model received with that turn's message, if any.
        const auto notice = [&](int turn) {
            for (const auto& input : QJsonDocument::fromJson(lines(".turns").at(turn).toUtf8()).object().value("input").toArray())
                if (input.toObject().value("text").toString().startsWith("The user reset the project")) return input.toObject().value("text").toString();
            return QString();
        };
        const auto told = [&](int turn) { return !notice(turn).isEmpty(); };
        const auto send = [&](const QString& text, int turns) {
            // A message to a conversation not started yet starts it and is kept; it is sent again once it is ready.
            for (int attempt = 0; attempt < 2 && lines(".turns").size() < turns; ++attempt) {
                QTRY_VERIFY2_WITH_TIMEOUT(assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
                (void)assistant->submitDraft(text);
                QTRY_VERIFY_WITH_TIMEOUT(lines(".turns").size() == turns || !assistant->lastError().isEmpty(), 20000);
            }
            QTRY_VERIFY2_WITH_TIMEOUT(lines(".turns").size() == turns, qPrintable(text + ": " + assistant->lastError()), 20000);
            QTRY_COMPARE_WITH_TIMEOUT(lines(".results").size(), turns, 30000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        };
        QSignalSpy retired(assistant, &edi_app::AssistantViewModel::conversationRetired);

        QVERIFY2(session->openProject(QUrl::fromLocalFile(saved)), qPrintable(session->lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(session->project() && !session->project()->calculating() && session->project()->viewSettled(), 30000);
        QString attached;  // the file the user attached with the first message
        const auto path = folder.filePath("pattern.xye");
        const bool archivedFiles = flow.startsWith("archived-") && flow != "archived-then-fresh";
        const bool addSend = flow.startsWith("add-");
        const auto hasFile = [&](const QString& id) {
            for (int row = 0; row < assistant->selectedFiles()->rowCount(); ++row)
                if (assistant->selectedFiles()->text(row, "id") == id) return true;
            return false;
        };
        const auto attach = [&](const QString& fixture, const QString& name) {
            const auto file = folder.filePath(name);
            if (!QFile::copy(QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/plain_data/cwl/" + fixture, file)) return QString();
            QStringList before;
            for (int row = 0; row < assistant->selectedFiles()->rowCount(); ++row) before << assistant->selectedFiles()->text(row, "id");
            const auto token = assistant->beginFileSelection();
            if (token.isEmpty() || !assistant->addSelectedFiles(token, {QUrl::fromLocalFile(file)})) return QString();
            QString added;  // the one id that was not there before
            (void)QTest::qWaitFor([&] {
                for (int row = 0; row < assistant->selectedFiles()->rowCount(); ++row)
                    if (const auto id = assistant->selectedFiles()->text(row, "id"); !before.contains(id)) added = id;
                return !added.isEmpty();
            }, 10000);
            return added;
        };
        QString second;  // a second file sent with the first message, or added after the Reset
        if (flow == "archived-after-remove") {
            second = attach("two_columns/pattern.xy", "pattern.xy");
            QVERIFY2(!second.isEmpty(), qPrintable(assistant->lastError()));
        }
        if (flow.endsWith("-with-files") || flow == "reset-file-moved" || archivedFiles || addSend) {
            QVERIFY(QFile::copy(QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/plain_data/cwl/three_columns/pattern.xye", path));
            const auto token = assistant->beginFileSelection();
            QVERIFY2(!token.isEmpty(), qPrintable(assistant->lastError()));
            QVERIFY2(assistant->addSelectedFiles(token, {QUrl::fromLocalFile(path)}), qPrintable(assistant->lastError()));
            attached = assistant->selectedFiles()->text(assistant->selectedFiles()->rowCount() - 1, "id");
            QVERIFY(!attached.isEmpty() && attached != second);
        }
        assistant->signIn();  // approves what the project and the attached file share
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        send("Read this project.", 1);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(lines(".threads").size(), 1);
        QVERIFY(!told(0));

        if (flow == "unsent-file-moved") {  // attached after the message, never sent
            QVERIFY(QFile::copy(QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/plain_data/cwl/three_columns/pattern.xye", path));
            const auto token = assistant->beginFileSelection();
            QVERIFY2(!token.isEmpty(), qPrintable(assistant->lastError()));
            QVERIFY2(assistant->addSelectedFiles(token, {QUrl::fromLocalFile(path)}), qPrintable(assistant->lastError()));
            QTRY_COMPARE_WITH_TIMEOUT(assistant->selectedFiles()->rowCount(), 1, 10000);
        }
        if (flow.endsWith("file-moved")) QVERIFY(QFile::rename(path, path + ".moved"));  // the file moved away
        session->closeProject();  // what the toolbar's Reset does
        QTRY_VERIFY2(!session->project(), qPrintable(assistant->lastError()));  // Reset closes the project in any case
        QVERIFY2(shown("Read this project."), "the history stays after Reset");
        if (flow == "unsent-file-moved") {
            // Not approved, the new file ends the conversation's sharing, so Reset does not keep it: the user is told.
            QTRY_COMPARE_WITH_TIMEOUT(assistant->selectedFiles()->rowCount(), 0, 10000);
            QVERIFY2(assistant->lastError().contains("pattern.xye changed or moved on disk"), qPrintable(assistant->lastError()));
            assistant->clearHistory();
            return;
        }
        if (flow.endsWith("file-moved")) {
            // A file that moved cannot be used for file actions: Reset drops it and the notice asks for it again.
            QTRY_COMPARE_WITH_TIMEOUT(assistant->selectedFiles()->rowCount(), 0, 10000);
            send("continue", 2);
            if (QTest::currentTestFailed()) return;
            QCOMPARE(lines(".threads").size(), 1);
            const auto text = notice(1);
            QVERIFY2(text.contains("no project is open") && text.contains("attach them again") && text.contains("pattern.xye"), qPrintable(text));
            QVERIFY2(!text.contains("still attached"), qPrintable(text));
            assistant->clearHistory();
            return;
        }
        if (addSend) {
            // Adding a file and approving it starts another sharing context: the kept file stays with the kept
            // conversation and does not reach the new one, its project, or a later Reset of it.
            QTRY_COMPARE_WITH_TIMEOUT(assistant->selectedFiles()->rowCount(), 1, 10000);
            const auto added = attach("two_columns/pattern.xy", "pattern.xy");
            QVERIFY2(!added.isEmpty(), qPrintable(assistant->lastError()));
            qputenv("EDI_UI_RESUMABLE", "1");  // approving it reopens the conversation, which reads it back first
            const auto unresumable = qScopeGuard([] { qunsetenv("EDI_UI_RESUMABLE"); });
            assistant->signIn();  // approves what the added file shares
            QTRY_VERIFY2_WITH_TIMEOUT(!assistant->contextConsentRequired() && assistant->state() == "idle", qPrintable(assistant->lastError()), 10000);
            QVERIFY2(!hasFile(attached), "the kept file left with the kept conversation");
            QVERIFY(hasFile(added));
            send("With this file.", 2);
            if (QTest::currentTestFailed()) return;
            QVERIFY2(!lines(".turns").at(1).contains(attached), "the kept file is not shared with the new conversation");
            QVERIFY2(session->createProject("b", {}, folder.filePath("b")), qPrintable(session->lastError()));
            QTRY_VERIFY(session->project());
            QVERIFY2(!hasFile(attached), "the new project does not get it");
            if (flow == "add-send-handoff-reset") {
                session->closeProject();
                QTRY_VERIFY2(!session->project(), qPrintable(assistant->lastError()));
                QVERIFY2(!hasFile(attached), "a later Reset does not bring it back");
                send("continue", 3);
                if (QTest::currentTestFailed()) return;
                QVERIFY2(!lines(".turns").at(2).contains(attached), qPrintable(lines(".turns").at(2).left(300)));
            }
            assistant->clearHistory();
            return;
        }
        if (archivedFiles) {
            // The files Reset kept belong to that conversation: archived, it takes them along, and a fresh
            // conversation and the project it then starts do not get them. Removing one of them, or adding another,
            // first does not change whose they are.
            QTRY_COMPARE_WITH_TIMEOUT(assistant->selectedFiles()->rowCount(), second.isEmpty() ? 1 : 2, 10000);
            QString kept = attached;  // the kept file that must leave with the conversation
            if (flow == "archived-after-remove") {
                QVERIFY2(assistant->removeSelectedFile(attached), qPrintable(assistant->lastError()));
                QTRY_VERIFY(!hasFile(attached));
                kept = second;
            }
            QString added;  // the user's own new file stays
            if (flow == "archived-after-add") {
                added = attach("two_columns/pattern.xy", "pattern.xy");
                QVERIFY2(!added.isEmpty(), qPrintable(assistant->lastError()));
            }
            if (flow == "archived-with-files") QVERIFY(hasFile(kept));  // Add or Remove may already have let it go
            assistant->archiveSession("load-thread");
            QTRY_VERIFY_WITH_TIMEOUT(!assistant->sessionsLoading(), 10000);
            QTRY_VERIFY2_WITH_TIMEOUT(!hasFile(kept), "the kept file leaves with its conversation", 10000);
            if (!added.isEmpty()) QVERIFY2(hasFile(added), "a file added after the Reset stays");
            assistant->signIn();
            QTRY_VERIFY_WITH_TIMEOUT(lines(".threads").size() >= 2, 10000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            send("Start here.", 2);
            if (QTest::currentTestFailed()) return;
            QVERIFY(!told(1));
            QVERIFY2(!lines(".turns").at(1).contains(kept), "the archived conversation's file is not shared");
            QVERIFY2(session->createProject("b", {}, folder.filePath("b")), qPrintable(session->lastError()));
            QTRY_VERIFY(session->project());
            QVERIFY2(!hasFile(kept), "the new project does not get it");
            assistant->clearHistory();
            return;
        }
        if (flow == "reset-with-files") {
            // Reset closes the project and opens none. The work goes on from the files the conversation had, so they
            // stay attached, and the notice says what is true: no project, earlier work gone, the files still here.
            QTRY_COMPARE_WITH_TIMEOUT(assistant->selectedFiles()->rowCount(), 1, 10000);
            QCOMPARE(assistant->selectedFiles()->text(0, "id"), attached);
            send("continue", 2);
            if (QTest::currentTestFailed()) return;
            QCOMPARE(lines(".threads").size(), 1);
            QVERIFY(!session->project());
            const auto text = notice(1);
            QVERIFY2(text.contains("no project is open"), qPrintable(text));
            QVERIFY2(text.contains("still attached"), qPrintable(text));
            assistant->clearHistory();
            return;
        }
        if (flow == "reset-continues" || flow == "create-after-message") {
            send("continue", 2);
            if (QTest::currentTestFailed()) return;
            QCOMPARE(lines(".threads").size(), 1);  // the same conversation, no new thread
            QVERIFY2(shown("Read this project.") && shown("continue"), "one conversation holds both messages");
            QVERIFY2(told(1), "the model is told the project was reset");
            QVERIFY2(notice(1).contains("no project is open"), qPrintable(notice(1)));  // as after Reset
            QVERIFY2(!notice(1).contains("still attached"), qPrintable(notice(1)));  // no file was attached
            // Reset may follow a Save: the notice says only what Reset establishes, never that work was lost.
            QVERIFY2(!notice(1).contains("without saving") && !notice(1).contains("gone"), qPrintable(notice(1)));
        }
        if (flow == "reset-continues") {
            send("And now?", 3);
            if (QTest::currentTestFailed()) return;
            QVERIFY2(!told(2), "the reset is told once");
            assistant->clearHistory();  // New session
            QTRY_VERIFY(!shown("Read this project."));
            QTRY_COMPARE_WITH_TIMEOUT(lines(".threads").size(), 2, 10000);  // a new conversation
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);  // and ready, as in archived-then-fresh
            send("Start again.", 4);
            if (QTest::currentTestFailed()) return;
            QCOMPARE(lines(".threads").size(), 2);
            QVERIFY(!told(3));
            assistant->clearHistory();
            return;
        }

        if (flow == "archived-then-fresh") {
            // Archived from the session list, the Reset conversation takes its Reset with it: a fresh conversation with
            // no project is not told of it and goes on into the project the user then starts.
            assistant->archiveSession("load-thread");  // the peer's first conversation
            QTRY_VERIFY_WITH_TIMEOUT(!assistant->sessionsLoading(), 10000);
            assistant->signIn();  // a conversation archived, the next one starts on approval
            QTRY_COMPARE_WITH_TIMEOUT(lines(".threads").size(), 2, 10000);  // a fresh conversation
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);  // and ready: a message sent while it connects is not sent
            send("Start here.", 2);
            if (QTest::currentTestFailed()) return;
            QVERIFY2(!told(1), "a fresh conversation is not told of another one's Reset");
            const auto before = retired.count();
            QVERIFY2(session->createProject("b", {}, folder.filePath("b")), qPrintable(session->lastError()));
            QTRY_VERIFY(session->project());
            QCOMPARE(retired.count(), before);  // the conversation goes on
            QVERIFY(!assistant->contextConsentRequired());
            send("Set it up.", 3);
            if (QTest::currentTestFailed()) return;
            QCOMPARE(lines(".threads").size(), 2);  // the same thread
            QVERIFY(!told(2));
            assistant->clearHistory();
            return;
        }

        // A project started now is a new context: the conversation is retired, and what the new project shares
        // waits for the user's approval (a conversation that went on would keep its approval).
        const auto before = retired.count();
        if (flow == "untitled-at-once") QVERIFY2(session->startUntitledProject({}, false), qPrintable(session->lastError()));
        else QVERIFY2(session->createProject("b", {}, folder.filePath("b")), qPrintable(session->lastError()));
        QTRY_VERIFY(session->project());
        QVERIFY2(retired.count() > before, "the conversation is retired");
        QTRY_VERIFY_WITH_TIMEOUT(assistant->contextConsentRequired(), 10000);
        assistant->clearHistory();
    }
#endif

    void aliasSearchTypesPlainNameAndSelectsDecoratedEntry() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import edi.app
            ApplicationWindow {
                width: 800; height: 600; visible: true
                SearchableComboBox {
                    objectName: "alias.parameter.0"
                    searchThreshold: 0
                    x: 40; y: 40; width: 500
                    readonly property var names: ["phase.cell.length_a", "phase.cell.length_b"]
                    model: ["cube a · phase.cell.length_a", "cube b · phase.cell.length_b"]
                    currentIndex: 0
                }
            }
        )", QUrl("qrc:/alias-search.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* target = root->findChild<QQuickItem*>("alias.parameter.0");
        QVERIFY(target);
        edi_app::AssistantWidgetInput input(*window);
        QString typed, diagnostic;
        bool done = false, delivered = false;
        edi_app::AssistantWidgetInput::Request request;
        request.kind = edi_app::AssistantWidgetInput::Kind::SearchChoice;
        request.target = target;
        request.option = 1;
        request.value = "phase.cell.length_b";
        request.current = [target, window] { return target->window() == window; };
        request.restoreCurrent = request.current;
        request.prepareCommit = [&] {
            auto* popup = target->property("popup").value<QObject*>();
            auto* content = popup ? popup->property("contentItem").value<QObject*>() : nullptr;
            auto* header = content ? content->property("headerItem").value<QObject*>() : nullptr;
            auto* search = header ? header->findChild<QObject*>("comboBox.search") : nullptr;
            typed = search ? search->property("text").toString() : QString();
            return true;
        };
        request.finishCommit = [] {};
        request.completed = [&](bool ok, const QString& message, edi_app::ControlCause) {
            delivered = ok; diagnostic = message; done = true;
        };
        input.start(std::move(request));
        QVERIFY(QTest::qWaitFor([&] { return done; }, 10000));
        QVERIFY2(delivered, qPrintable(diagnostic));
        QCOMPARE(typed, QString("phase.cell.length_b"));
        QCOMPARE(target->property("currentIndex").toInt(), 1);
    }
    // One paced click from start to completion. The callback order is the contract of AssistantWidgetInput::Request:
    // prepareCommit runs once, before the click, and finishCommit once after it. A file cue only shows the pointer.
    // A target that is hidden or no longer current stops the sequence before any press. The causes pin today's output.
    void widgetInputSequence_data() {
        QTest::addColumn<QString>("fault");
        for (const auto* fault : {"none", "cue", "prepare-refused", "hidden", "superseded"})
            QTest::newRow(fault) << QString::fromLatin1(fault);
    }
    void widgetInputSequence() {
        QFETCH(QString, fault);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            ApplicationWindow {
                id: probeWindow
                width: 800; height: 600; visible: true
                property int clicks: 0
                Button {
                    objectName: "probe.button"
                    x: 40; y: 40; width: 200; height: 40; text: "Probe"
                    onClicked: probeWindow.clicks += 1
                }
            }
        )", QUrl("qrc:/widget-input-sequence.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* target = root->findChild<QQuickItem*>("probe.button");
        QVERIFY(target);
        using Input = edi_app::AssistantWidgetInput;
        Input input(*window);
        int presses = 0, prepares = 0, finishes = 0, clicksAtPrepare = -1;
        bool alive = true, done = false, delivered = false;
        QString diagnostic;
        auto cause = edi_app::ControlCause::None;
        QObject::connect(&input, &Input::pointerPressed, &input, [&] { ++presses; });
        Input::Request request;
        request.kind = fault == QLatin1String("cue") ? Input::Kind::FileLoadCue : Input::Kind::Navigate;
        request.target = target;
        request.current = [&alive, target, window] { return alive && target->window() == window; };
        request.restoreCurrent = request.current;
        request.prepareCommit = [&] {
            ++prepares;
            clicksAtPrepare = root->property("clicks").toInt();
            return fault != QLatin1String("prepare-refused");
        };
        request.finishCommit = [&] { ++finishes; };
        request.completed = [&](bool ok, const QString& message, edi_app::ControlCause why) {
            delivered = ok; diagnostic = message; cause = why; done = true;
        };
        input.start(std::move(request));
        if (fault == QLatin1String("hidden")) target->setVisible(false);
        if (fault == QLatin1String("superseded")) alive = false;
        QVERIFY(QTest::qWaitFor([&] { return done; }, 5000));
        QVERIFY(!input.active());
        const int clicks = root->property("clicks").toInt();
        if (fault == QLatin1String("none")) {
            QVERIFY2(delivered, qPrintable(diagnostic));
            QCOMPARE(cause, edi_app::ControlCause::None);
            QCOMPARE(presses, 1); QCOMPARE(prepares, 1); QCOMPARE(clicksAtPrepare, 0);
            QCOMPARE(finishes, 1); QCOMPARE(clicks, 1);
        } else if (fault == QLatin1String("cue")) {
            QVERIFY2(delivered, qPrintable(diagnostic));
            QCOMPARE(presses, 1); QCOMPARE(prepares, 0); QCOMPARE(finishes, 0); QCOMPARE(clicks, 0);
        } else if (fault == QLatin1String("prepare-refused")) {
            // The press is out and the commit was begun, so finishCommit is still owed. Pins today's output.
            QVERIFY(!delivered);
            QCOMPARE(cause, edi_app::ControlCause::Commit);
            QCOMPARE(presses, 1); QCOMPARE(prepares, 1); QCOMPARE(finishes, 1);
        } else {
            QVERIFY(!delivered);
            QCOMPARE(cause, fault == QLatin1String("hidden") ? edi_app::ControlCause::Unavailable
                                                             : edi_app::ControlCause::Superseded);
            QCOMPARE(presses, 0); QCOMPARE(prepares, 0); QCOMPARE(finishes, 0); QCOMPARE(clicks, 0);
        }
    }
    // A request that start() refuses leaves the helper idle: no serial is used and no completion is called. An
    // identifier holds at most 256 characters, the box offers two options, and 0xD800 alone is half a surrogate pair.
    // Which exception each refusal throws pins today's output.
    void widgetInputStartRefusals() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import edi.app
            ApplicationWindow {
                width: 800; height: 600; visible: true
                SearchableComboBox {
                    objectName: "alias.parameter.0"
                    searchThreshold: 0
                    x: 40; y: 40; width: 500
                    readonly property var names: ["phase.cell.length_a", "phase.cell.length_b"]
                    model: ["cube a · phase.cell.length_a", "cube b · phase.cell.length_b"]
                    currentIndex: 0
                }
            }
        )", QUrl("qrc:/start-refusals.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* target = root->findChild<QQuickItem*>("alias.parameter.0");
        QVERIFY(target);
        using Input = edi_app::AssistantWidgetInput;
        Input input(*window);
        int completions = 0;
        const auto make = [&](Input::Kind kind, const QString& value, int option = -1) {
            Input::Request request;
            request.kind = kind; request.target = target; request.option = option; request.value = value;
            request.current = [target, window] { return target->window() == window; };
            request.restoreCurrent = request.current;
            request.prepareCommit = [] { return true; };
            request.finishCommit = [] {};
            request.completed = [&](bool, const QString&, edi_app::ControlCause) { ++completions; };
            return request;
        };
        const auto refusal = [&](Input::Request request) {
            try { input.start(std::move(request)); }
            catch (const edi_app::ControlInputRefusal& refused) { return refused.cause; }
            return edi_app::ControlCause::None;
        };
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, input.start(make(Input::Kind::Value, QStringLiteral("1.5"))));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, input.start(make(Input::Kind::Text, QStringLiteral("abc"))));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, input.start(make(Input::Kind::StagedText, QString())));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, input.start(make(Input::Kind::ParameterFilter, QString())));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, input.start(make(Input::Kind::ParameterFilter, QString(257, QLatin1Char('a')))));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, input.start(make(Input::Kind::FormText, QStringLiteral("a\nb"))));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, input.start(make(Input::Kind::FormText, QString(1, QChar(0)))));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, input.start(make(Input::Kind::FormText, QString(1, QChar(0xD800)))));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, input.start(make(Input::Kind::Scroll, QString())));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, input.start(make(Input::Kind::Choose, QString(), 2)));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, input.start(make(Input::Kind::Choose, QString(), -1)));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, input.start(make(Input::Kind::SearchChoice, QString(), 1)));
        QCOMPARE(refusal(make(Input::Kind::SearchChoice, QStringLiteral("phase.cell.length_a"), 1)), edi_app::ControlCause::Unavailable);
        auto incomplete = make(Input::Kind::Navigate, QString());
        incomplete.completed = nullptr;
        QCOMPARE(refusal(std::move(incomplete)), edi_app::ControlCause::Unavailable);
        auto cue = make(Input::Kind::Navigate, QString());
        cue.visualOnlyDisabledTarget = true;
        QCOMPARE(refusal(std::move(cue)), edi_app::ControlCause::Unavailable);
        auto stale = make(Input::Kind::Navigate, QString());
        stale.current = [] { return false; };
        QCOMPARE(refusal(std::move(stale)), edi_app::ControlCause::Superseded);
        QVERIFY(!input.active());
        QCOMPARE(input.serial(), std::uint64_t{0});
        QCOMPARE(completions, 0);
    }
    void testModelDefaultsAndExplicitChoice() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QSettings settings(edi_app::settings_file_path(), QSettings::IniFormat);
        const QString key = "Assistant/Providers/chatgpt/selection";
        settings.remove(key);
        settings.sync();
        edi_app::test::assistant_defaults();
        settings.sync();
        QCOMPARE(settings.value(key).toStringList(), (QStringList{"gpt-6-luna", "medium"}));
        const QStringList explicitChoice{"gpt-6.1-sol", "high"};
        settings.setValue(key, explicitChoice);
        settings.sync();
        edi_app::test::assistant_defaults();
        settings.sync();
        QCOMPARE(settings.value(key).toStringList(), explicitChoice);
    }
#ifndef __EMSCRIPTEN__
    void ownerlessLegacyModelPreferenceStaysUnassigned() {
        edi_app::use_fresh_settings();
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        const auto path = edi_app::settings_file_path();
        QSettings settings(path, QSettings::IniFormat);
        settings.beginGroup("Assistant");
        QVariantMap previous;
        for (const auto& key : settings.allKeys()) previous.insert(key, settings.value(key));
        settings.remove("");
        settings.endGroup();
        settings.sync();
        const auto restore = qScopeGuard([&] {
            settings.beginGroup("Assistant");
            settings.remove("");
            for (auto it = previous.cbegin(); it != previous.cend(); ++it) settings.setValue(it.key(), it.value());
            settings.endGroup();
            settings.sync();
        });
        edi_app::AssistantAccounts accounts(path, {});
        const edi_app::AssistantAccountRecord original{"original", edi_app::AssistantProviderId::ChatGpt,
                                                       {}, "original@example.invalid", {}, {}};
        const edi_app::AssistantAccountRecord first{"first", edi_app::AssistantProviderId::Copilot,
                                                    "/first", "first@example.invalid", {}, "github.com"};
        const edi_app::AssistantAccountRecord second{"second", edi_app::AssistantProviderId::Copilot,
                                                     "/second", "second@example.invalid", {}, "github.com"};
        accounts.save(original);
        accounts.save(first);
        accounts.save(second);
        const QString chatgpt = "Assistant/Providers/chatgpt/selection";
        const QString copilot = "Assistant/Providers/copilot/selection";
        const QStringList pair{"legacy-model", "high"};
        settings.setValue(chatgpt, pair);
        settings.setValue(copilot, pair);
        settings.sync();
        const auto scoped = [](const QString& provider, const QString& id) {
            return QString("Assistant/Providers/%1/Accounts/%2/selection")
                .arg(provider, QString::fromLatin1(id.toUtf8().toHex()));
        };
        { const edi_app::AssistantViewModel assistant; }
        settings.sync();
        QVERIFY(!settings.contains(scoped("chatgpt", original.id)));
        QCOMPARE(settings.value(chatgpt).toStringList(), pair);
        QVERIFY(!settings.contains(scoped("copilot", first.id)));
        accounts.remove(second.provider, second.id);
        { const edi_app::AssistantViewModel assistant; }
        settings.sync();
        QVERIFY(!settings.contains(scoped("copilot", first.id)));
        QCOMPARE(settings.value(copilot).toStringList(), pair);
        const QStringList attributed{"account-model", "medium"};
        settings.setValue(scoped("copilot", first.id), attributed);
        settings.sync();
        { const edi_app::AssistantViewModel assistant; }
        settings.sync();
        QCOMPARE(settings.value(scoped("copilot", first.id)).toStringList(), attributed);
        QCOMPARE(settings.value(copilot).toStringList(), pair);
    }
#endif
    void downloadLinkMatchesOrdinaryStyle_data() {
        QTest::addColumn<bool>("dark");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }
    void downloadLinkMatchesOrdinaryStyle() {
        QFETCH(bool, dark);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import edi.app
            import EasyApplication.Gui.Style as EaStyle
            Item {
                width: 800; height: 180
                function useDarkTheme(dark) { EaStyle.Colors.theme = dark ? EaStyle.Colors.DarkTheme : EaStyle.Colors.LightTheme }
                readonly property color linkColor: download.foregroundColor()
                readonly property color referenceColor: reference.foregroundColor()
                readonly property bool linkHovered: download.hovered
                AssistantDownloadLink { id: download; x: 20; y: 20 }
                IconLink { id: reference; x: 20; y: 100; text: "Ordinary About-style link" }
            }
        )", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        QVERIFY(QMetaObject::invokeMethod(root.data(), "useDarkTheme", Q_ARG(QVariant, dark)));
        auto* link = root->findChild<QQuickItem*>("assistant.desktopOnly.download");
        QVERIFY(link);
        QCOMPARE(link->property("fontIcon").toString(), QString("ed:external-link"));
        QCOMPARE(link->property("text").toString(), QString("Open the desktop download page"));
        QCOMPARE(root->property("linkColor"), root->property("referenceColor"));
        const auto normal = root->property("linkColor");
        QQuickWindow window;
        window.resize(800, 180);
        auto* item = qobject_cast<QQuickItem*>(root.data());
        item->setParentItem(window.contentItem());
        const auto detach = qScopeGuard([item] { item->setParentItem(nullptr); });
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QTest::mouseMove(&window, QPoint(790, 170));
        QTest::mouseMove(&window, link->mapToScene(QPointF(link->width() / 2, link->height() / 2)).toPoint());
        QTRY_VERIFY2(root->property("linkHovered").toBool(), qPrintable(QString("size=%1x%2 visible=%3 enabled=%4 hover=%5 active=%6").arg(link->width()).arg(link->height()).arg(link->isVisible()).arg(link->isEnabled()).arg(link->property("hoverEnabled").toBool()).arg(window.isActive())));
        QTRY_VERIFY(root->property("linkColor") != normal);
    }
    void exampleOpeningCoversDownloadAndPageBuild() {
        QTemporaryDir source;
        QVERIFY(source.isValid());
        const QString archive = source.filePath("project.zip");
        QVERIFY(QFile::copy(QString::fromUtf8(EDI_SOURCE_DIR)
            + "/tests/fixtures/project_archive/pd-neut-cwl_cosio-d20_scan-3f.zip", archive));
        QFile bytesFile(archive);
        QVERIFY(bytesFile.open(QIODevice::ReadOnly));
        const auto bytes = bytesFile.readAll();
        bytesFile.close();
        const QJsonObject file{{"path", "project.zip"}, {"format", "zip"},
            {"bytes", bytes.size()}, {"sha256", QString::fromLatin1(
                QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex())}};
        const QJsonObject entry{{"id", "pd-neut-cwl_cosio-d20_scan-213f"}, {"kind", "project"},
            {"name", "A scan example"}, {"files", QJsonArray{file}}};
        QFile index(source.filePath("index.json"));
        QVERIFY(index.open(QIODevice::WriteOnly));
        index.write(QJsonDocument(QJsonObject{{"schema", "edi-data-index/1"},
            {"entries", QJsonArray{entry}}}).toJson());
        index.close();
        const QByteArray oldSources = qgetenv("EDI_ONLINE_SOURCES");
        const auto restoreSources = qScopeGuard([&] { qputenv("EDI_ONLINE_SOURCES", oldSources); });
        const auto cod = QUrl::fromLocalFile(QString::fromUtf8(EDI_SOURCE_DIR)
            + "/tests/fixtures/online_sources/cod/").toString();
        qputenv("EDI_ONLINE_SOURCES", ("cod=" + cod + ";easydiffraction="
            + QUrl::fromLocalFile(source.path()).toString() + "/").toUtf8());
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import edi.app
            ApplicationWindow {
                width: 1400; height: 900; visible: true
                footer: StatusBar { id: bar; objectName: "openingStatusBar" }
                Connections {
                    target: Session
                    function onProjectChanged() {
                        bar.pagesWanted = Session.hasProject ? 5 : 0;
                        bar.pagesBuilt = 0;
                    }
                }
            }
        )", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        auto* bar = root->findChild<QObject*>("openingStatusBar");
        auto* opening = root->findChild<QObject*>("statusBar.opening");
        auto* fitting = root->findChild<QObject*>("statusBar.fit.progress");
        QVERIFY(bar && opening && fitting);
        QSignalSpy finished(session, &edi_app::Session::exampleOpenFinished);
        QSignalSpy transferred(session, &edi_app::Session::exampleDownloadProgressChanged);
        QVERIFY(session->openExample("pd-neut-cwl_cosio-d20_scan-213f"));
        QVERIFY(bar->property("opening").toBool());
        QVERIFY(opening->property("indeterminate").toBool());
        QVERIFY(opening->property("text").toString().contains("Loading"));
        QCOMPARE(opening->property("height"), fitting->property("height"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
        QVERIFY(finished.at(0).at(1).toBool());
        QVERIFY(session->hasProject());
        QVERIFY(transferred.count() >= 3);
        QCOMPARE(session->exampleDownloadReceived(), bytes.size());
        QCOMPARE(session->exampleDownloadTotal(), bytes.size());
        QVERIFY(!opening->property("indeterminate").toBool());
        QTRY_VERIFY(qAbs(opening->property("fraction").toDouble() - 1.0 / 3.0) < 0.001);
        QVERIFY(opening->property("text").toString().contains("Opening"));
        QVERIFY(bar->setProperty("pagesBuilt", 2));
        QTRY_VERIFY(qAbs(opening->property("fraction").toDouble() - 0.6) < 0.001);
        QVERIFY(bar->setProperty("pagesBuilt", 5));
        QTRY_VERIFY(!opening->property("visible").toBool());
        QVERIFY(QFile::remove(archive));
        QVERIFY(session->openExample("pd-neut-cwl_cosio-d20_scan-213f"));
        QVERIFY(bar->property("opening").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 10000);
        QVERIFY(!finished.at(1).at(1).toBool());
        QTRY_VERIFY(!opening->property("visible").toBool());
        QVERIFY(session->openExample("pd-neut-cwl_cosio-d20_scan-213f"));
        session->closeProject();
        QVERIFY(!session->openingExample());
        QTest::qWait(50);
        QVERIFY(!session->hasProject());
        QVERIFY(!bar->property("opening").toBool());
    }
    void archiveScanRunsWithoutSave_data() {
        QTest::addColumn<bool>("unsaved");
        QTest::addColumn<QString>("mode");
        QTest::newRow("unsaved-sequential") << true << QString("sequential");
        QTest::newRow("folder-sequential") << false << QString("sequential");
        QTest::newRow("unsaved-independent") << true << QString("independent");
        QTest::newRow("folder-independent") << false << QString("independent");
    }
    void archiveScanRunsWithoutSave() {
        QFETCH(bool, unsaved);
        QFETCH(QString, mode);
        const QString archive = QString::fromUtf8(EDI_SOURCE_DIR)
            + "/tests/fixtures/project_archive/pd-neut-cwl_cosio-d20_scan-3f.zip";
        QFile original(archive);
        QVERIFY(original.open(QIODevice::ReadOnly));
        const QByteArray originalBytes = original.readAll();
        original.close();
        edi::Project project = edi::load_project(archive.toStdString());
        QVERIFY(project.path.empty());
        const QString working = QString::fromStdString(project.scan_data_root);
        QVERIFY(!working.isEmpty());
        if (!unsaved) {
            project.path = project.scan_data_root;
            project.metadata.path = project.path;
        }
        project.fitting_mode = mode.toStdString();
        project.minimizer_max_iterations = 1;
        {
            edi_app::ProjectViewModel model(std::move(project), nullptr);
            QVERIFY(model.scan());
            QSignalSpy refused(&model, &edi_app::ProjectViewModel::refused);
            model.setCurrentExperimentIndex(0);
            QTRY_VERIFY_WITH_TIMEOUT(!model.calculating() && model.viewSettled(), 10000);
            QVERIFY(model.fit()->available());
            model.fit()->start();
            QTRY_VERIFY_WITH_TIMEOUT(!model.fit()->running(), 10000);
            QTRY_COMPARE_WITH_TIMEOUT(model.fit()->scanFitted(), 3, 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!model.calculating() && model.viewSettled(), 10000);
            QCOMPARE(refused.count(), 0);
            QCOMPARE(model.lastError(), QString());
            QCOMPARE(model.path().isEmpty(), unsaved);
            QVERIFY(QFile::exists(working + "/analysis/results.csv"));
            QVERIFY(QFile::exists(working + "/analysis/scan-run.json"));
            model.setTitle("Edited after scan completion");
            QCOMPARE(model.title(), QString("Edited after scan completion"));
            QCOMPARE(refused.count(), 0);
        }
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), originalBytes);
        QVERIFY(QDir(working).removeRecursively());
    }
#ifndef __EMSCRIPTEN__
    // The shipped Co2SiO4 2 K example, its background in auto mode, with nothing selected: the standard fit refines the
    // background points, and the project takes them as its background, so the fit is adopted and the next calculation
    // runs. A failure never shows the user an internal error.
    static std::string shippedCosio(const QTemporaryDir& storage) {
        auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_cosio-d20_2k/project");
        const std::string dir = storage.filePath("cosio").toStdString();
        for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
        edi::save_project_as(project, dir);
        return dir;
    }

    void autoFitAdoptsAnAutoBackground() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        auto project = edi::load_project(shippedCosio(storage));
        QCOMPARE(edi::background_estimate_mode(project.experiment()), std::string("auto"));
        edi_app::ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 30000);
        auto* fit = model.fit();
        QVERIFY(fit->autoFitOffered());
        QSignalSpy refused(fit, &edi_app::FitViewModel::refused);
        QSignalSpy running(fit, &edi_app::FitViewModel::runningChanged);
        fit->startAuto();
        QTRY_VERIFY_WITH_TIMEOUT(running.count() >= 2 && !fit->running(), 300000);
        QStringList said;
        for (const auto& args : refused) said << args.value(0).toString();
        for (const auto& text : said) QVERIFY2(!text.contains("internal_error"), qPrintable(text));
        QVERIFY2(refused.isEmpty(), qPrintable(said.join(" | ")));
        QCOMPARE(fit->outcome(), QString("success"));
        // The adopted points are the background: a calculation on the live project runs, nothing is read as a hand edit.
        edi::Project after = model.project();
        after.calculate();
    }

    void assistantSequenceAdoptsAnAutoBackground_data() {
        QTest::addColumn<bool>("shown");
        QTest::newRow("Show actions off") << false;
        QTest::newRow("Show actions on") << true;
    }

    void assistantSequenceAdoptsAnAutoBackground() {
        QFETCH(bool, shown);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const std::string dir = shippedCosio(storage);
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QString receipt = storage.filePath("receipt");
        const auto restore = offlinePeer({QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{}}}}, receipt);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY2(session && session->openProject(QUrl::fromLocalFile(QString::fromStdString(dir))),
                 session ? qPrintable(session->lastError()) : "no session");
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating() && session->project()->viewSettled(), 30000);
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(shown);
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        assistant->send("Fit this project.");
        const auto lines = [&] { return fileText(receipt + ".results").split('\n', Qt::SkipEmptyParts); };
        QTRY_COMPARE_WITH_TIMEOUT(lines().size(), 1, 300000);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        const auto answer = QJsonDocument::fromJson(lines().at(0).toUtf8()).object();
        const auto report = answer.value("report").toObject();
        const auto said = QJsonDocument(answer).toJson(QJsonDocument::Compact);
        QVERIFY2(!said.contains("internal_error"), said.constData());
        QVERIFY2(report.value("status").toString() == "completed", said.constData());
        // The fit is the project's now, and its next calculation runs.
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating(), 30000);
        edi::Project after = session->project()->project();
        after.calculate();
    }

    // The shipped Y2O3 example with nothing selected: the user's Auto fit runs the standard sequence past its
    // displacement stage, a tensor that is not positive definite being held, never handing the whole fit back. It
    // converges, and the O1 coordinates and the Y1 and Y2 tensors are fitted.
    void autoFitOnY2o3FitsCoordinatesAndTensors() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_y2o3-spodi/project");
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        project.path = storage.path().toStdString();
        project.metadata.path = project.path;
        for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
        std::map<std::string, double> start;
        for (const auto& entry : edi::parameter_entries(project))
            if (entry.parameter) start[entry.path] = entry.parameter->value.get();
        edi_app::ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 30000);
        auto* fit = model.fit();
        QVERIFY(fit->autoFitOffered());
        QSignalSpy refused(fit, &edi_app::FitViewModel::refused);
        QSignalSpy running(fit, &edi_app::FitViewModel::runningChanged);
        fit->startAuto();
        QTRY_VERIFY_WITH_TIMEOUT(running.count() >= 2 && !fit->running(), 300000);
        QVERIFY2(refused.isEmpty(), qPrintable(refused.value(0).value(0).toString()));
        QCOMPARE(fit->outcome(), QString("success"));
        edi::Project after = model.project();
        QVERIFY(after.fit_result.success);
        QStringList unfitted;
        for (const auto& entry : edi::parameter_entries(after)) {
            if (!entry.parameter) continue;
            const bool wanted = entry.path.starts_with("structure.atom_sites[O1].fract_") ||
                                entry.path == "structure.atom_site_aniso[Y2].adp_11" ||
                                entry.path == "structure.atom_site_aniso[Y2].adp_12";
            if (wanted && (!entry.parameter->free.get() || entry.parameter->value.get() == start[entry.path]))
                unfitted << QString::fromStdString(entry.path);
        }
        QVERIFY2(unfitted.isEmpty(), qPrintable(unfitted.join(", ")));
        // Y1's tensor passes its check when O1's is held again at the end, so it is fitted too.
        bool y1_fitted = false;
        for (const auto& entry : edi::parameter_entries(after))
            if (entry.parameter && entry.path.starts_with("structure.atom_site_aniso[Y1].adp_") &&
                entry.parameter->free.get() && entry.parameter->value.get() != start[entry.path])
                y1_fitted = true;
        QVERIFY(y1_fitted);
    }

    // The owner's Co2SiO4 2 K case (the collection's magnetic-mode CIF, the 2 K D20 points, 1.87 Å, 0-5.395°
    // excluded, every mode at 0) with an FCJ profile whose S/L and D/L start at 0: the standard fit's asymmetry stage
    // cannot fit them before the magnetic peaks are, so it is undone with its reason and the magnetic stage still
    // runs and is accepted, with Show actions on and off.
    void fitSequenceGoesOnPastFcjFromZero_data() {
        QTest::addColumn<bool>("shown");
        QTest::newRow("Show actions off") << false;
        QTest::newRow("Show actions on") << true;
    }
    void fitSequenceGoesOnPastFcjFromZero() {
        QFETCH(bool, shown);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const std::string dir = storage.filePath("cosio").toStdString();
        {
            auto project = edi::empty_project("cosio", "");
            project.path = dir;
            project.metadata.path = dir;
            edi::Edit::add_structure(project, edi::load_structure_file(EDI_SOURCE_DIR "/data/collection/structures/cosio-magnetic.cif"))();
            const std::string id(project.structures.back()->name.value());
            auto loaded = edi::experiment_with_plain_data(edi::simulation_experiment("d20", {}, id),
                                                          EDI_SOURCE_DIR "/tests/fixtures/cosio_intake/d20_2K.xye", false);
            loaded.experiment.instrument.setup_wavelength->value = 1.87;
            loaded.experiment.excluded_regions = edi::excluded_region_rows({{0.0, 5.395}});
            edi::Edit::create_experiment(project, std::move(loaded.experiment))();
            for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
            for (auto& entry : edi::parameter_entries(project))
                if (entry.category == "iso_magneticmode" && entry.parameter) entry.parameter->value = 0.0;
            edi::save_project_as(project, dir);
        }
        // The FCJ profile, S/L and D/L at 0, as the project file spells it.
        const QString file = QString::fromStdString(dir) + "/experiments/d20.edi";
        QString text = fileText(file);
        QVERIFY(text.contains("_peak_profile.function cwl_tch_pseudo_voigt\n"));
        QVERIFY(text.contains("_instrument_profile.broad_lorentz_y 0\n"));
        text.replace("_peak_profile.function cwl_tch_pseudo_voigt\n", "_peak_profile.function cwl_tch_pseudo_voigt_fcj\n");
        text.replace("_instrument_profile.broad_lorentz_y 0\n",
                     "_instrument_profile.broad_lorentz_y 0\n_instrument_profile.asym_fcj_sl 0\n_instrument_profile.asym_fcj_dl 0\n");
        QFile out(file);
        QVERIFY(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
        out.write(text.toUtf8());
        out.close();

        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QString receipt = storage.filePath("receipt");
        const auto restore = offlinePeer({QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{}}}}, receipt);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY2(session && session->openProject(QUrl::fromLocalFile(QString::fromStdString(dir))),
                 session ? qPrintable(session->lastError()) : "no session");
        QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating() && session->project()->viewSettled(), 30000);
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(shown);
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        assistant->send("Read and fit this project.");
        const auto lines = [&] { return fileText(receipt + ".results").split('\n', Qt::SkipEmptyParts); };
        QTRY_COMPARE_WITH_TIMEOUT(lines().size(), 1, 300000);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        const auto answer = QJsonDocument::fromJson(lines().at(0).toUtf8()).object();
        const auto report = answer.value("report").toObject();
        QVERIFY2(!report.isEmpty(), QJsonDocument(answer).toJson().constData());
        QJsonObject asymmetry, magnetic;
        for (const auto& value : report.value("stages").toArray()) {
            const auto stage = value.toObject();
            if (stage.value("name").toString() == "asymmetry") asymmetry = stage;
            if (stage.value("name").toString() == "magnetic") magnetic = stage;
        }
        const auto said = QJsonDocument(report.value("stages").toArray()).toJson(QJsonDocument::Compact);
        // The asymmetry stage is undone, saying why, not handed back.
        QCOMPARE(asymmetry.value("status").toString(), QString("rejected"));
        const auto why = asymmetry.value("reason").toString();
        QVERIFY2(why == "missing_covariance" || why == "objective_rose", qPrintable(why));
        // The magnetic stage runs and is accepted.
        QVERIFY2(!magnetic.isEmpty(), said.constData());
        const auto status = magnetic.value("status").toString();
        QVERIFY2(status == "accepted" || status == "reduced", said.constData());
        QVERIFY2(report.value("status").toString() == "completed", qPrintable(report.value("status").toString()));
        // S/L and D/L are back at their start; the modes moved.
        bool moved = false;
        for (auto& entry : edi::parameter_entries(*session->project()->assistantProject())) {
            if (!entry.parameter) continue;
            if (entry.path.find("asym_fcj") != std::string::npos) QCOMPARE(double(entry.parameter->value), 0.0);
            if (entry.category == "iso_magneticmode") moved = moved || entry.parameter->value.get() != 0.0;
        }
        QVERIFY2(moved, "The magnetic stage moved the mode amplitudes from 0");
    }
    // The shipped Co2SiO4 2 K example with its magnetic site Co1 given anisotropic U displacements. The fit follows such
    // a tensor as the cell changes, so a plain Fit with the cell free fits it, and the Auto fit frees the cell too.
    static edi::Project magneticTensorProject(const QTemporaryDir& storage) {
        auto project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_cosio-d20_2k/project");
        project.path = storage.path().toStdString();
        project.metadata.path = project.path;
        auto& structure = *project.structures.front();
        for (const auto& site : structure.atom_sites)
            if (site->id.value() == "Co1") edi::change_adp_type(structure, *site, "Uani");
        for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
        return project;
    }

    void plainFitFitsTheCellOfAMagneticTensorSite() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        auto project = magneticTensorProject(storage);
        const double length_a = project.structures.front()->cell.length_a.value.get();
        project.structures.front()->cell.length_a.free = true;
        project.experiments.front()->linked_structures.front()->scale.free = true;
        edi_app::ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 30000);
        auto* fit = model.fit();
        QSignalSpy refused(fit, &edi_app::FitViewModel::refused);
        QSignalSpy running(fit, &edi_app::FitViewModel::runningChanged);
        fit->start();
        QTRY_VERIFY_WITH_TIMEOUT(!refused.isEmpty() || (running.count() >= 2 && !fit->running()), 120000);
        QVERIFY2(refused.isEmpty(), qPrintable(refused.value(0).value(0).toString()));
        QCOMPARE(fit->outcome(), QString("success"));
        QVERIFY(model.project().structures.front()->cell.length_a.value.get() != length_a);
    }

    void autoFitFitsTheCellOfAMagneticTensorSite() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        auto project = magneticTensorProject(storage);
        const double length_a = project.structures.front()->cell.length_a.value.get();
        {
            edi::Project planned = project;
            const auto plan = edi::plan_fit_sequence(planned, edi::FitSequenceOptions{});
            for (const auto& row : plan.held)
                QVERIFY2(!QString::fromStdString(row.path).contains(".cell."), (row.path + " " + row.rule).c_str());
            bool cell_planned = false;
            for (const auto& stage : plan.stages)
                for (const auto& path : stage.paths)
                    if (path == "structure.cell.length_a") cell_planned = true;
            QVERIFY(cell_planned);
        }
        edi_app::ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 30000);
        auto* fit = model.fit();
        QVERIFY(fit->autoFitOffered());
        QSignalSpy refused(fit, &edi_app::FitViewModel::refused);
        QSignalSpy running(fit, &edi_app::FitViewModel::runningChanged);
        fit->startAuto();
        QTRY_VERIFY_WITH_TIMEOUT(running.count() >= 2 && !fit->running(), 300000);
        QVERIFY2(refused.isEmpty(), qPrintable(refused.value(0).value(0).toString()));
        QCOMPARE(fit->outcome(), QString("success"));
        QVERIFY(model.project().structures.front()->cell.length_a.value.get() != length_a);
    }

    // What the provider receives, read at its end of the transport: the scan's counts with a skipped file, how many
    // held background anchors the context leaves out, and an exact page of them.
    void providerReceivesScanCountsAndBackgroundAnchors_data() {
        QTest::addColumn<bool>("shown");
        QTest::newRow("normal") << false;
        QTest::newRow("shown") << true;
    }
    void providerReceivesScanCountsAndBackgroundAnchors() {
        QFETCH(bool, shown);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        // Each of the tools' answers, after `project` was opened and one message sent. A question the project asks is
        // answered with `agreed`, and its name kept.
        bool agreed = false;
        QList<bool> replies;  // when given, the answers in turn, before `agreed`
        QStringList asked;
        const auto answers = [&](const QString& project, const QString& receipt, const QJsonArray& tools, QList<QJsonObject>& out) {
            const auto restore = offlinePeer(tools, receipt);
            QQmlApplicationEngine engine;
            edi_app::configure_engine(engine);
            edi_app::test::assistant_defaults();
            QQmlComponent component(&engine);
            component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
            QScopedPointer<QObject> root(component.create());
            QVERIFY2(root, qPrintable(component.errorString()));
            auto* window = qobject_cast<QQuickWindow*>(root.data());
            QVERIFY(window);
            window->requestActivate();
            QVERIFY(QTest::qWaitForWindowActive(window));
            auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
            QVERIFY2(session && session->openProject(QUrl::fromLocalFile(project)), session ? qPrintable(session->lastError()) : "no session");
            QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating() && session->project()->viewSettled(), 30000);
            auto* model = session->project();
            QObject::connect(model, &edi_app::ProjectViewModel::oneWayAsked, model, [&, model](int question, const QString& name) {
                asked.append(name);
                const bool yes = replies.isEmpty() ? agreed : replies.takeFirst();
                QMetaObject::invokeMethod(model, [model, question, yes] { model->answerOneWay(question, yes); },
                                          Qt::QueuedConnection);
            });
            auto* assistant = session->assistant();
            assistant->setActionWindow(window);
            assistant->setShowActions(shown);
            assistant->signIn();
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
            assistant->send("Read and fit this project.");
            const auto lines = [&] { return fileText(receipt + ".results").split('\n', Qt::SkipEmptyParts); };
            QTRY_COMPARE_WITH_TIMEOUT(lines().size(), tools.size(), 90000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            for (const auto& line : lines()) out.append(QJsonDocument::fromJson(line.toUtf8()).object());
        };

        const QString dense = QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lab6-echidna_fcj-asymmetry/project");
        const edi::Project reference = edi::load_project(dense.toStdString());
        const auto& anchors = reference.experiment().background;
        const QString dataset = QString::fromStdString(reference.experiment().name.value());
        QList<QJsonObject> read;
        answers(dense, storage.filePath("dense"),
                {QJsonObject{{"tool", "inspect_project"}, {"arguments", QJsonObject{}}},
                 QJsonObject{{"tool", "inspect_data"}, {"arguments", QJsonObject{{"dataset_id", dataset}, {"source", "background"},
                                                                                 {"view", "rows"}, {"start", 3192}, {"count", 2}}}}}, read);
        if (QTest::currentTestFailed()) return;
        const auto omitted = [](const QJsonObject& context) {
            return context.value("datasets").toArray().at(0).toObject().value("background").toObject().value("fixed_anchors_omitted").toInt(-1);
        };
        QCOMPARE(omitted(read.at(0)), 3194);
        // The groups the pages show, as the assistant is told them (ADR-0118).
        const auto native = read.at(0).value("native_state").toObject();
        QCOMPARE(native.value("calculations").toArray().size(), 1);
        const auto groups = native.value("interface_groups").toArray();
        QVERIFY2(!groups.isEmpty(), "The opened project shows a structure or an experiment");
        for (const auto& value : groups) {
            const auto group = value.toObject();
            const auto page = group.value("page").toString();
            const auto category = group.value("category_id").toString();
            const auto tier = group.value("tier").toString();
            QVERIFY2(page == "structure" || page == "experiment", qPrintable(page));
            QVERIFY2(tier == "Basic" || tier == "Extras" || tier == "Info", qPrintable(tier));
            QCOMPARE(group.value("member_id").toString(), native.value("selected_" + page + "_id").toString());
            QVERIFY(group.value("admitted").isBool());
            // The project has one experiment, so Extra shows no Phase ratios.
            QVERIFY2(page != "experiment" || category != "linked_structure" || tier != "Extras", "Phase ratios on Extra");
            // A powder pattern's reflections are on Info only.
            if (page == "experiment" && category == "refln") QCOMPARE(tier, QString("Info"));
        }
        bool sent = false;  // the first message's own context
        const auto turn = QJsonDocument::fromJson(fileText(storage.filePath("dense.turn")).toUtf8()).object();
        for (const auto& input : turn.value("input").toArray())
            sent = sent || input.toObject().value("text").toString().contains("\"fixed_anchors_omitted\":3194");
        for (const auto& value : turn.value("additionalContext").toObject())
            sent = sent || value.toObject().value("value").toString().contains("\"fixed_anchors_omitted\":3194");
        QVERIFY2(sent, qPrintable(turn.keys().join(", ")));
        const auto page = read.at(1).value("data").toObject();
        QCOMPARE(page.value("total").toInt(), 3194);
        const auto rows = page.value("rows").toArray();
        QCOMPARE(rows.size(), 2);
        for (int i = 0; i < 2; ++i) {
            const auto row = rows.at(i).toObject();
            const auto& anchor = *anchors[std::size_t{3192} + static_cast<std::size_t>(i)];
            QCOMPARE(row.value("id").toString(), QString::fromStdString(anchor.id.value()));
            QCOMPARE(row.value("position").toDouble(), anchor.position.get());
            QCOMPARE(row.value("intensity").toDouble(), anchor.intensity.value.get());
            QVERIFY(row.contains("uncertainty"));
            QCOMPARE(row.value("free"), QJsonValue(false));
        }

        // A calculation-only project (no measured data): both fit tools refuse with the cause and offer the calculated
        // pattern, naming how the assistant reads it.
        QList<QJsonObject> calculationOnly;
        answers(QStringLiteral(EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco_simulation/project"), storage.filePath("simulation"),
                {QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{}}},
                 QJsonObject{{"tool", "run_fit"}, {"arguments", QJsonObject{}}}}, calculationOnly);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(calculationOnly.size(), 2);
        for (const auto& refusal : calculationOnly) {
            const auto said = QJsonDocument(refusal).toJson(QJsonDocument::Compact);
            QCOMPARE(refusal.value("status").toString(), QString("unavailable"));
            QCOMPARE(refusal.value("reason").toString(), QString("no_measured_data"));
            const auto message = refusal.value("message").toString();
            QVERIFY2(message.contains("no measured data") && message.contains("calculates its pattern") &&
                         message.contains("inspect_data"), said.constData());
        }

        // Three files, the second with no intensity above zero: the scan skips it.
        const edi::Project archived = edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/project_archive/pd-neut-cwl_cosio-d20_scan-3f.zip");
        const QString scan = QString::fromStdString(archived.scan_data_root);
        const auto removeScan = qScopeGuard([&] { QDir(scan).removeRecursively(); });
        QFile empty(scan + "/experiments/d20_scan/all594791.dat");
        QVERIFY(empty.open(QIODevice::ReadOnly));
        QStringList text = QString::fromLatin1(empty.readAll()).split('\n');
        empty.close();
        int zeroed = 0;
        for (QString& line : text) {
            const QStringList cells = line.simplified().split(' ');
            bool number = false;
            if (cells.size() == 3) (void)cells.at(0).toDouble(&number);
            if (!number) continue;
            line = cells.at(0) + " 0.0 " + cells.at(2);
            ++zeroed;
        }
        QVERIFY(zeroed > 1000);
        QVERIFY(empty.open(QIODevice::WriteOnly | QIODevice::Truncate));
        empty.write(text.join('\n').toLatin1());
        empty.close();
        QList<QJsonObject> fitted;
        answers(scan, storage.filePath("scan"), {QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{}}}}, fitted);
        if (QTest::currentTestFailed()) return;
        const auto counts = fitted.at(0).value("scan").toObject();
        QVERIFY2(!counts.isEmpty(), QJsonDocument(fitted.at(0)).toJson().constData());
        QCOMPARE(counts.value("files").toInt(), 3);
        QCOMPARE(counts.value("fitted").toInt(), 2);
        QCOMPARE(counts.value("skipped").toInt(), 1);
        QCOMPARE(counts.value("converged").toInt() + counts.value("failed").toInt(), 2);
        QVERIFY(!counts.value("outcome").toString().isEmpty());

        // A second fit starts over these results: the user is asked, and the assistant told when they are kept.
        QVERIFY2(asked.isEmpty(), qPrintable(asked.join(", ")));
        const auto results = [&scan] {
            QFile file(scan + "/analysis/results.csv");
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const QByteArray held = results();
        QVERIFY(!held.isEmpty());
        for (const bool yes : {false, true}) {
            agreed = yes;
            asked.clear();
            QList<QJsonObject> again;
            answers(scan, storage.filePath(yes ? "again" : "kept"),
                    {QJsonObject{{"tool", "run_fit"}, {"arguments", QJsonObject{}}}}, again);
            if (QTest::currentTestFailed()) return;
            const auto said = QJsonDocument(again.at(0)).toJson(QJsonDocument::Compact);
            QCOMPARE(asked, QStringList{"statusBar.fit.againDialog"});
            if (yes) {
                QCOMPARE(again.at(0).value("scan").toObject().value("fitted").toInt(), 2);
            } else {
                QVERIFY2(again.at(0).value("status").toString() == "refused" &&
                             again.at(0).value("message").toString().contains("kept the scan's fit results"), said.constData());
                QCOMPARE(results(), held);
            }
        }

        // A fit refused before it starts leaves the assistant's open trial as it is: after an accepted fit and an edit
        // of the assistant's, keeping the scan's results restores nothing (edi ADR-0055).
        replies = {true, false};
        asked.clear();
        QList<QJsonObject> trial;
        const QJsonArray edit{QJsonObject{{"path", "structure.cell.length_a"},
                                          {"value", archived.structures[0]->cell.length_a.value.get() + 0.001}}};
        answers(scan, storage.filePath("trial"),
                {QJsonObject{{"tool", "run_fit"}, {"arguments", QJsonObject{}}},
                 QJsonObject{{"tool", "set_parameters"}, {"arguments", QJsonObject{{"values", edit}}}},
                 QJsonObject{{"tool", "run_fit"}, {"arguments", QJsonObject{}}}},
                trial);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(trial.size(), 3);
        QCOMPARE(trial.at(0).value("scan").toObject().value("fitted").toInt(), 2);
        const auto kept = QJsonDocument(trial.at(2)).toJson(QJsonDocument::Compact);
        QVERIFY2(trial.at(2).value("status").toString() == "refused", kept.constData());
        QVERIFY2(!trial.at(2).contains("accepted_restored"), kept.constData());
        replies.clear();
    }
    // Each reply that opens the connection, refused or of the wrong kind: Connecting ends with the reason. The texts
    // are pins of what edi shows today, except the runtime's own reason, which is the one the peer sent.
    void wrongReplyEndsConnecting_data() {
        QTest::addColumn<QJsonObject>("replies");
        QTest::addColumn<QString>("error");
        const auto refused = [](const QString& reason) {
            return QJsonObject{{"error", QJsonObject{{"code", -32603}, {"message", reason}}}};
        };
        const auto result = [](const QJsonValue& value) { return QJsonObject{{"result", value}}; };
        const QJsonObject text{{"result", "not an object"}};
        const QString starting("ChatGPT could not connect while starting.");
        QTest::newRow("initialize-kind") << QJsonObject{{"initialize", text}} << starting;
        QTest::newRow("initialize-refused") << QJsonObject{{"initialize", refused("closed")}} << starting;
        const QString unchecked("The account could not be checked.");
        const QString unread("The account details could not be read.");
        QTest::newRow("account-kind") << QJsonObject{{"account/read", text}} << unchecked;
        QTest::newRow("account-refused") << QJsonObject{{"account/read", refused("closed")}} << unchecked;
        QTest::newRow("account-number") << QJsonObject{{"account/read", result(QJsonObject{{"account", 1}})}} << unread;
        QTest::newRow("account-email-number")
            << QJsonObject{{"account/read", result(QJsonObject{{"account", QJsonObject{{"type", "chatgpt"}, {"email", 7}}}})}} << unread;
        QTest::newRow("account-other-type")
            << QJsonObject{{"account/read", result(QJsonObject{{"account", QJsonObject{{"type", "another"}}}})}}
            << QString("This kind of sign-in is not supported. Sign in with a ChatGPT account.");
        // No account yet, so edi asks for a sign-in page.
        const auto signIn = [&](const QJsonObject& reply) {
            return QJsonObject{{"account/read", result(QJsonObject{{"account", QJsonValue::Null}})}, {"account/login/start", reply}};
        };
        const auto page = [&](const QString& type, const QJsonValue& id, const QString& url) {
            return signIn(result(QJsonObject{{"type", type}, {"loginId", id}, {"authUrl", url}}));
        };
        const QString address("https://auth.openai.com/authorize");
        QTest::newRow("login-kind") << signIn(text) << QString("Agent reply result is invalid");
        QTest::newRow("login-refused") << signIn(refused("The sign-in service is closed.")) << QString("The sign-in service is closed.");
        QTest::newRow("login-other-type") << page("another", "login", address) << QString("Sign in with a ChatGPT account.");
        QTest::newRow("login-without-id") << page("chatgpt", QJsonValue::Null, address)
                                          << QString("Agent protocol identifier is unavailable");
        QTest::newRow("login-other-host") << page("chatgpt", "login", "https://example.invalid/authorize")
                                          << QString("Agent login URL is unavailable");
        const QString models("ChatGPT could not connect while loading the models.");
        QTest::newRow("models-kind") << QJsonObject{{"model/list", text}} << models;
        QTest::newRow("models-refused") << QJsonObject{{"model/list", refused("closed")}} << models;
        QTest::newRow("models-without-list") << QJsonObject{{"model/list", result(QJsonObject{{"data", 1}})}} << models;
        // A dedicated runtime gets edi's skills with the conversation and is not asked for their list.
        if (edi_app::CodexAgent::policyPatch().isEmpty()) {
            const QString skills("ChatGPT could not connect while checking edi's skills.");
            QTest::newRow("skills-kind") << QJsonObject{{"skills/list", text}} << skills;
            QTest::newRow("skills-refused") << QJsonObject{{"skills/list", refused("closed")}} << skills;
            QTest::newRow("skills-without-list") << QJsonObject{{"skills/list", result(QJsonObject{{"data", 1}})}} << skills;
            QTest::newRow("skills-missing") << QJsonObject{{"skills/list", result(QJsonObject{{"data", QJsonArray{}}})}} << skills;
        }
        const QString conversation("ChatGPT could not connect while opening the conversation.");
        QTest::newRow("thread-kind") << QJsonObject{{"thread/start", text}} << conversation;
        QTest::newRow("thread-refused") << QJsonObject{{"thread/start", refused("closed")}} << conversation;
        QTest::newRow("thread-without-settings") << QJsonObject{{"thread/start", result(QJsonObject{})}} << conversation;
    }
    void wrongReplyEndsConnecting() {
        QFETCH(QJsonObject, replies);
        QFETCH(QString, error);
        const auto restore = offlinePeer({});
        qputenv("EDI_UI_REPLIES", QJsonDocument(replies).toJson(QJsonDocument::Compact));
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_REPLIES"); });
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session && (session->hasProject() || session->startUntitledProject()));
        auto* assistant = session->assistant();
        assistant->signIn();
        QTRY_COMPARE_WITH_TIMEOUT(assistant->lastError(), error, 10000);
        QVERIFY(!assistant->connected());
        QVERIFY(assistant->state() != "connecting");
    }
    // The runtime names the sign-in page's address: edi opens that page once, or leaves it to a runtime that says it
    // opened the page itself, and offers the address while it waits.
    void signInOpensTheRuntimesPage_data() {
        QTest::addColumn<bool>("opened");
        QTest::newRow("edi-opens") << false;
        QTest::newRow("runtime-opened") << true;
    }
    void signInOpensTheRuntimesPage() {
        QFETCH(bool, opened);
        const QString address("https://auth.openai.com/authorize?client=edi-test");
        const QJsonObject page{{"type", "chatgpt"}, {"loginId", "login"}, {"authUrl", address}, {"browserOpened", opened}};
        const QJsonObject replies{{"account/read", QJsonObject{{"result", QJsonObject{{"account", QJsonValue::Null}}}}},
                                  {"account/login/start", QJsonObject{{"result", page}}}};
        const auto restore = offlinePeer({});
        qputenv("EDI_UI_REPLIES", QJsonDocument(replies).toJson(QJsonDocument::Compact));
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_REPLIES"); });
        SignInUrlCatcher pages;
        QDesktopServices::setUrlHandler("https", &pages, "openUrl");
        const auto restoreUrlHandler = qScopeGuard([] { QDesktopServices::unsetUrlHandler("https"); });
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session && (session->hasProject() || session->startUntitledProject()));
        auto* assistant = session->assistant();
        assistant->signIn();
        QTRY_COMPARE_WITH_TIMEOUT(assistant->signInDetails().url, address, 10000);
        QCOMPARE(assistant->signInDetails().browserOpened, opened);
        QCOMPARE(pages.urls, opened ? QList<QUrl>{} : QList<QUrl>{QUrl(address)});
        QCOMPARE(assistant->state(), QString("connecting"));
        QCOMPARE(assistant->lastError(), QString());
    }
    // How a message ends: its refusal by the runtime, or the end of the reply. Only a refusal that proves the message
    // never ran keeps the connection. The texts are pins of what edi shows today, except the runtime's own reason.
    void messageOutcomeIsShown_data() {
        QTest::addColumn<QJsonObject>("reply");
        QTest::addColumn<QJsonObject>("end");
        QTest::addColumn<QString>("error");
        QTest::addColumn<bool>("connected");
        const auto refused = [](const QJsonValue& code, const QString& reason) {
            return QJsonObject{{"error", QJsonObject{{"code", code}, {"message", reason}}}};
        };
        const QString unreadable("The assistant sent a reply edi could not read.");
        QTest::newRow("not-started")
            << refused(-32600, "turn/start.additionalContext requires experimentalApi capability") << QJsonObject{}
            << QString("The assistant did not take this message: it needs a feature this assistant does not offer. "
                       "Your message is kept.") << true;
        QTest::newRow("refused") << refused(-32603, "busy") << QJsonObject{}
            << QString("The assistant did not take this message: the reason was not recognised. Your message is kept.") << false;
        QTest::newRow("refused-code-text") << refused("busy", "busy") << QJsonObject{} << unreadable << false;
        QTest::newRow("reply-kind") << QJsonObject{{"result", "not an object"}} << QJsonObject{} << unreadable << false;
        QTest::newRow("completed") << QJsonObject{} << QJsonObject{{"status", "completed"}} << QString() << true;
        QTest::newRow("interrupted") << QJsonObject{} << QJsonObject{{"status", "interrupted"}}
            << QString("The reply was interrupted. Your work is kept.") << true;
        QTest::newRow("failed") << QJsonObject{} << QJsonObject{{"status", "failed"}, {"error", QJsonValue::Null}}
            << QString("The reply failed without a reason. Your work is kept.") << true;
        QTest::newRow("failed-with-reason") << QJsonObject{}
            << QJsonObject{{"status", "failed"}, {"error", QJsonObject{{"message", "The model is overloaded."}}}}
            << QString("The model is overloaded.") << true;
        QTest::newRow("unknown-end") << QJsonObject{} << QJsonObject{{"status", "paused"}}
            << QString("edi could not read a message from the assistant. Your work is kept and you are still signed in.") << false;
    }
    void messageOutcomeIsShown() {
        QFETCH(QJsonObject, reply);
        QFETCH(QJsonObject, end);
        QFETCH(QString, error);
        QFETCH(bool, connected);
        const auto restore = offlinePeer({});
        if (!reply.isEmpty()) qputenv("EDI_UI_REPLIES", QJsonDocument(QJsonObject{{"turn/start", reply}}).toJson(QJsonDocument::Compact));
        if (!end.isEmpty()) qputenv("EDI_UI_TURN_END", QJsonDocument(end).toJson(QJsonDocument::Compact));
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_REPLIES"); qunsetenv("EDI_UI_TURN_END"); });
        // Every error as it was shown: after a lost connection edi reopens the conversation, which replaces the text.
        QStringList shown;
        const auto entry = [](const QString& text, bool online) { return text + (online ? " | connected" : " | not connected"); };
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session && (session->hasProject() || session->startUntitledProject()));
        auto* assistant = session->assistant();
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        QObject::connect(assistant, &edi_app::AssistantViewModel::lastErrorChanged, assistant,
                         [&shown, entry, assistant] { shown.append(entry(assistant->lastError(), assistant->connected())); });
        assistant->send("Describe this project.");
        if (error.isEmpty()) {
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            QCOMPARE(assistant->lastError(), QString());
        } else {
            QTRY_VERIFY2_WITH_TIMEOUT(shown.contains(entry(error, connected)), qPrintable(shown.join(" / ")), 10000);
        }
        if (!connected) return;
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        QVERIFY(assistant->connected());
        assistant->clearHistory();
    }
#endif
    void sessionTitlesUseAvailableColumnWidth() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        WorkingAssistant assistant;
        engine.rootContext()->setContextProperty("testAssistant", &assistant);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import edi.app
            ApplicationWindow {
                width: 1400; height: 900; visible: true
                Item { id: toggle }
                AssistantPanel { assistant: testAssistant; toggleControl: toggle; shown: true }
            }
        )", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* dialog = root->findChild<QObject*>("assistant.sessionsDialog");
        auto* table = root->findChild<QQuickItem*>("assistant.sessions.list");
        QVERIFY(dialog);
        QVERIFY(table);
        QStandardItemModel model;
        model.setItemRoleNames({{Qt::UserRole + 1, "id"}, {Qt::UserRole + 2, "name"},
                               {Qt::UserRole + 3, "modified"}, {Qt::UserRole + 4, "canArchive"}});
        const QString title = "Neutron powder fit with a shared La/Ba displacement";
        auto* item = new QStandardItem;
        item->setData("session-1", Qt::UserRole + 1);
        item->setData(title, Qt::UserRole + 2);
        item->setData("04 Nov 2026 at 21:01", Qt::UserRole + 3);
        item->setData(false, Qt::UserRole + 4);
        model.appendRow(item);
        QVERIFY(table->setProperty("sourceModel", QVariant::fromValue<QObject*>(&model)));
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_COMPARE(table->property("count").toInt(), 1);
        QTRY_VERIFY(dialog->property("visible").toBool());
        QTRY_VERIFY(table->isVisible());
        QQuickItem* titleCell = nullptr;
        const auto findTitle = [&](QQuickItem* start, auto&& self) -> QQuickItem* {
            if (start->isVisible() && start->property("text").toString() == title) return start;
            for (auto* child : start->childItems())
                if (auto* found = self(child, self)) return found;
            return nullptr;
        };
        QTRY_VERIFY(take(titleCell, findTitle(table, findTitle)));  // NOLINT(bugprone-assignment-in-if-condition): polled until found.
        QTRY_VERIFY(table->property("onScreen").toBool());
        QTRY_VERIFY(!table->property("refitting").toBool());
        QTRY_VERIFY(titleCell->width() > 0);
        const auto textRoom = [&] {
            return titleCell->width() - titleCell->property("leftPadding").toDouble()
                - titleCell->property("rightPadding").toDouble();
        };
        QTRY_VERIFY(textRoom() > table->width() / 2);
        QVERIFY(!titleCell->property("truncated").toBool());
        if (const auto capture = qEnvironmentVariable("EDI_SESSION_LAYOUT_CAPTURE"); !capture.isEmpty())
            QVERIFY(window->grabWindow().save(capture));
        const double wide = titleCell->width();
        QVERIFY(window->setProperty("width", 850));
        QTRY_VERIFY(titleCell->width() < wide);
        QVERIFY(titleCell->width() > 0);
        const QString longTitle = title.repeated(8);
        item->setData(longTitle, Qt::UserRole + 2);
        QTRY_COMPARE(titleCell->property("text").toString(), longTitle);
        QTRY_VERIFY(titleCell->property("truncated").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QVERIFY(table->setProperty("sourceModel", QVariant{}));
    }
    // The status-bar Fit with nothing free (the owner, 2026-12-14): a popup offers the fit in auto mode and frees nothing.
    // Cancel leaves the project as it was; Auto fit runs the standard fit sequence, which moves the values; with a
    // parameter free, Fit fits at once, without the popup.
    void fitWithNothingFreeOffersAutoFit() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const auto write = [&](const QString& name, bool none_free,
                               const char* source = EDI_SOURCE_DIR "/docs/user/cli/pd-neut-cwl_lbco-hrpt/project") {
            auto project = edi::load_project(source);
            if (name != QStringLiteral("independent")) project.fitting_mode.clear();
            if (none_free)
                for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
            else
                project.minimizer_max_iterations = 1;
            const QString directory = storage.filePath(name);
            edi::save_project_as(project, directory.toStdString());
            return directory;
        };
        const auto values = [](edi::Project from) {
            std::map<std::string, std::pair<double, bool>> found;
            for (const edi::NamedSlot& slot : edi::named_slots(from))
                found[slot.unique_name] = {slot.parameter->value.get(), slot.parameter->free};
            return found;
        };
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 900; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        const auto open = [&](const QString& directory) {
            QVERIFY2(session->openProject(QUrl::fromLocalFile(directory)), qPrintable(session->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating() && session->project()->viewSettled(), 30000);
        };
        const auto click = [&](const QString& name) {
            const auto ready = [&] {
                const QQuickItem* item = namedItem(window->contentItem(), name);
                return item && item->isVisible() && item->isEnabled() && item->width() > 0;
            };
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 10000);
            const QQuickItem* item = namedItem(window->contentItem(), name);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, sceneBox(*item).center().toPoint());
        };
        auto* dialog = root->findChild<QObject*>("statusBar.fit.autoDialog");
        QVERIFY(dialog);

        open(write("none-free", true));
        // The status bar is never shown on Home.
        click("appBar.tab.analysis");
        auto* fit = session->project()->fit();
        QVERIFY(!fit->available() && fit->nothingSelected() && fit->autoFitOffered());
        const auto before = values(session->project()->project());
        QSignalSpy running(fit, &edi_app::FitViewModel::runningChanged);
        click("statusBar.fit.button");
        QTRY_VERIFY(dialog->property("opened").toBool());
        click("statusBar.fit.autoDialog.cancel");
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTest::qWait(100);
        QCOMPARE(running.count(), 0);
        QCOMPARE(values(session->project()->project()), before);

        click("statusBar.fit.button");
        QTRY_VERIFY(dialog->property("opened").toBool());
        click("statusBar.fit.autoDialog.auto");
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(running.count() >= 2 && !fit->running(), 180000);
        const auto after = values(session->project()->project());
        int moved = 0;
        for (const auto& [name, value] : after)
            if (before.contains(name) && value.first != before.at(name).first) ++moved;
        QVERIFY2(moved > 0, "Auto fit moved no value");

        open(write("some-free", false));
        click("appBar.tab.analysis");
        auto* plain = session->project()->fit();
        QVERIFY(plain->available() && !plain->autoFitOffered());
        QSignalSpy plain_running(plain, &edi_app::FitViewModel::runningChanged);
        click("statusBar.fit.button");
        QTRY_VERIFY_WITH_TIMEOUT(plain_running.count() >= 1, 10000);
        QVERIFY(!dialog->property("opened").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!plain->running(), 60000);

        // ADR-0124 stages each independent experiment alone and offers the same Auto fit.
        open(write("independent", true, EDI_SOURCE_DIR "/docs/user/cli/sc-neut-cwl_cosio-heidi/project"));
        click("appBar.tab.analysis");
        QCOMPARE(QString::fromStdString(session->project()->project().fitting_mode),
                 QStringLiteral("independent"));
        auto* independent = session->project()->fit();
        QVERIFY(!independent->available() && independent->nothingSelected() &&
                independent->autoFitOffered());
        const auto independentBefore = values(session->project()->project());
        QSignalSpy independentRunning(independent, &edi_app::FitViewModel::runningChanged);
        click("statusBar.fit.button");
        QTRY_VERIFY(dialog->property("opened").toBool());
        const QQuickItem* autoButton = namedItem(window->contentItem(), QStringLiteral("statusBar.fit.autoDialog.auto"));
        QVERIFY(autoButton && autoButton->isVisible() && autoButton->isEnabled());
        click("statusBar.fit.autoDialog.cancel");
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(!independent->running());
        QCOMPARE(independentRunning.size(), 0);
        QCOMPARE(values(session->project()->project()), independentBefore);
    }
    void shownActionsKeepWorkingIndicator() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        WorkingAssistant assistant;
        assistant.setShowActions(true);
        engine.rootContext()->setContextProperty("testAssistant", &assistant);
        QQmlComponent component(&engine);
        // The status bar is never shown on Home (owner, 2026-11-17), so the window starts on the next page.
        component.setData("import QtQuick\nimport QtQuick.Controls\nimport EasyApplication.Gui.Globals as EaGlobals\nimport edi.app\nApplicationWindow { width: 1200; height: 200; visible: true; footer: StatusBar { assistantChatShown: true } Component.onCompleted: EaGlobals.Vars.appBarCurrentIndex = 1 }", QUrl());
        QScopedPointer<QObject> bar(component.create());
        QVERIFY2(bar, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(bar.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* area = bar->findChild<QObject*>("statusBar.assistant.working");
        QVERIFY(area);
        area->setProperty("assistant", QVariant::fromValue(static_cast<edi_app::AssistantViewModel*>(&assistant)));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        session->assistant()->setShowActions(true);
        assistant.setFixtureState("agent_active");
        QTRY_VERIFY(area->property("working").toBool());
        QTRY_VERIFY2(area->property("visible").toBool(), qPrintable(QString("presented=%1 showActions=%2").arg(area->property("presented").toBool()).arg(session->assistant()->showActions())));
        QVERIFY(area->property("text").toString().contains("working", Qt::CaseInsensitive));
        auto* rotation = area->findChild<QObject*>("assistant.working.rotation");
        QVERIFY(rotation);
        QTRY_VERIFY(rotation->property("running").toBool());
        QTest::qWait(30);
        QVERIFY(area->property("visible").toBool());
        QVERIFY(rotation->property("running").toBool());
        assistant.setFixtureState("idle");
        QTRY_VERIFY(!area->property("visible").toBool());
        QTRY_VERIFY(!rotation->property("running").toBool());
    }
    // The chat's working cue and the status bar's show the same glyph at the same angle, even when the chat opened
    // later (the owner, 2026-12-14: at 26 s one showed the ring while the other showed the dots).
    void chatAndStatusBarWorkingShowOneFrame() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        WorkingAssistant assistant;
        engine.rootContext()->setContextProperty("testAssistant", &assistant);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import EasyApplication.Gui.Globals as EaGlobals
            import EasyApplication.Gui.Style as EaStyle
            import edi.app
            ApplicationWindow {
                width: 900; height: 260; visible: true
                color: EaStyle.Colors.contentBackground
                property alias chatOpen: chat.active
                property alias composerShown: composer.active
                Item { id: toggle }
                Loader {
                    id: composer
                    active: false
                    x: 20; y: 80; width: 860
                    sourceComponent: AssistantComposer { width: 860; assistant: testAssistant; toggleControl: toggle }
                }
                Loader {
                    id: chat
                    active: false
                    x: 20; y: 30; width: 400
                    sourceComponent: AssistantWorking { objectName: "chat.working"; width: 400; assistant: testAssistant }
                }
                StatusBar { y: 200; width: parent.width; height: 40; assistantChatShown: false }
                Component.onCompleted: EaGlobals.Vars.appBarCurrentIndex = 1
            }
        )", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto* bar = qobject_cast<QQuickItem*>(root->findChild<QObject*>("statusBar.assistant.working"));
        QVERIFY(bar);
        bar->setProperty("assistant", QVariant::fromValue(static_cast<edi_app::AssistantViewModel*>(&assistant)));
        assistant.setFixtureState("agent_active");
        QTRY_VERIFY(bar->isVisible());
        QTest::qWait(700);
        root->setProperty("chatOpen", true);
        QQuickItem* chat = nullptr;
        QTRY_VERIFY([&] {
            chat = qobject_cast<QQuickItem*>(root->findChild<QObject*>("chat.working"));
            return chat != nullptr && chat->isVisible();
        }());
        const auto glyph = [](const QImage& shot, QQuickItem* item, qreal ratio) {
            const qreal extent = item->property("rotationExtent").toReal();
            const QPointF corner = item->mapToScene(QPointF(0, item->property("textInkCenter").toReal() - extent / 2));
            return shot.copy(QRectF(corner * ratio, QSizeF(extent, extent) * ratio).toAlignedRect());
        };
        // The two sit on different backgrounds and at different sub-pixel offsets, so compare where the ink is:
        // pixels far from the crop's corner colour, each with ink within one pixel in the other, bar a few edges.
        const auto sameInk = [](const QImage& a, const QImage& b) {
            const auto ink = [](const QImage& image, int x, int y) {
                if (x < 0 || y < 0 || x >= image.width() || y >= image.height()) return false;
                const QColor corner = image.pixelColor(0, 0), pixel = image.pixelColor(x, y);
                return std::abs(pixel.red() - corner.red()) + std::abs(pixel.green() - corner.green()) + std::abs(pixel.blue() - corner.blue()) > 120;
            };
            const auto near = [&ink](const QImage& image, int x, int y) {
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        if (ink(image, x + dx, y + dy)) return true;
                return false;
            };
            int inked = 0, alone = 0;
            for (int y = 0; y < std::min(a.height(), b.height()); ++y)
                for (int x = 0; x < std::min(a.width(), b.width()); ++x) {
                    if (ink(a, x, y)) { ++inked; alone += !near(b, x, y); }
                    if (ink(b, x, y)) { ++inked; alone += !near(a, x, y); }
                }
            return inked > 0 && alone * 20 < inked;
        };
        // EDI_WORKING_SHOTS names a folder for a screenshot per theme, with the composer row beside the chat cue;
        // its Stop and microphone are shown by hand, since this assistant can neither cancel nor listen.
        const QString shots = qEnvironmentVariable("EDI_WORKING_SHOTS");
        if (!shots.isEmpty()) {
            root->setProperty("composerShown", true);
            for (const char* name : {"assistant.stop", "assistant.voice"}) {
                QObject* button = nullptr;
                QTRY_VERIFY([&] {
                    button = root->findChild<QObject*>(name);
                    return button != nullptr;
                }());
                button->setProperty("visible", true);
            }
        }
        QObject* colors = engine.singletonInstance<QObject*>("EasyApplication.Gui.Style", "Colors");
        QVERIFY(colors);
        const std::pair<int, const char*> themes[] = {{0, "light"}, {1, "dark"}};
        for (const auto& [theme, name] : themes) {
            if (shots.isEmpty()) break;
            QVERIFY(colors->setProperty("theme", theme));
            QTest::qWait(300);
            QVERIFY(window->grabWindow().save(QDir(shots).filePath(QString("working-%1.png").arg(name))));
        }
        for (const auto& [theme, name] : themes) {
            QVERIFY(colors->setProperty("theme", theme));
            for (int sample = 0; sample < 6; ++sample) {
                QTest::qWait(173);
                const QImage shot = window->grabWindow();
                const qreal ratio = window->devicePixelRatio();
                QCOMPARE(chat->property("variant").toInt(), bar->property("variant").toInt());
                QVERIFY2(sameInk(glyph(shot, chat, ratio), glyph(shot, bar, ratio)), qPrintable(QString("%1 sample %2").arg(name).arg(sample)));
            }
        }
        assistant.setFixtureState("idle");
        QTRY_VERIFY(!bar->isVisible());
    }
    // The Preferences number boxes step by their minus and plus: a click on either reaches the spin box, never the
    // text field beside it (the owner, 2026-11-11: the Tooltip delay buttons only selected the text).
    void testPreferencesSpinBoxSteps() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import edi.app
            ApplicationWindow {
                width: 1400; height: 900; visible: true
                AppPreferencesDialog { id: preferences }
                Component.onCompleted: preferences.open()
            }
        )", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        const auto click = [window](QQuickItem* item) {
            QTRY_VERIFY(item->isVisible() && item->width() > 0);
            const QPointF centre = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
            QTest::mouseClick(window, Qt::LeftButton, {}, centre.toPoint());
        };
        auto* tab = root->findChild<QQuickItem*>("preferences.tab.interface");
        QVERIFY(tab);
        click(tab);
        auto* spin = root->findChild<QQuickItem*>("preferences.toolTipDelay");
        QVERIFY(spin);
        QTRY_VERIFY(spin->isVisible());
        auto* up = qvariant_cast<QQuickItem*>(qvariant_cast<QObject*>(spin->property("up"))->property("indicator"));
        auto* down = qvariant_cast<QQuickItem*>(qvariant_cast<QObject*>(spin->property("down"))->property("indicator"));
        QVERIFY(up && down);
        const int start = spin->property("value").toInt();
        const int step = spin->property("stepSize").toInt();
        click(up);
        QTRY_COMPARE(spin->property("value").toInt(), start + step);
        click(down);
        click(down);
        QTRY_COMPARE(spin->property("value").toInt(), start - step);
    }
    // The microphone is always in the message box (the owner, 2026-11-27). Without the voice input component a press
    // opens the same note as the assistant's button, on adding it in Updates; with it a press starts voice input.
    void microphoneWithAndWithoutVoiceInput_data() {
        QTest::addColumn<bool>("installed");
        QTest::newRow("not installed") << false;
        QTest::newRow("installed") << true;
    }
    void microphoneWithAndWithoutVoiceInput() {
        QFETCH(bool, installed);
        if (installed && !edi_app::SpeechRecogniser::cpu_supported())
            QSKIP("This processor cannot run the speech engine");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString model = dir.filePath("model.bin");
        if (installed) {
            QFile file(model);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("model");
        }
        if (installed)
            QVERIFY2(QFileInfo(stagedDetector()).isFile(), qPrintable("Run pixi run voice-models --test for " + stagedDetector()));
        // The app's test microphone (voice_input.cpp), which reports no device: a press never reaches a real one.
        const QList<QPair<QByteArray, QByteArray>> values{
            {"PYTEST_CURRENT_TEST", "assistant_ui_tests"},
            {"EDI_TEST_ASSISTANT_VOICE_CAPTURE", "no-device"},
            {"EDI_TEST_ASSISTANT_VOICE_MODEL", model.toUtf8()},
            {"EDI_TEST_ASSISTANT_VOICE_DETECTOR", stagedDetector().toUtf8()},
        };
        QList<QPair<QByteArray, QByteArray>> originals;
        for (const auto& [name, value] : values) {
            originals.append(qMakePair(name, qgetenv(name.constData())));
            qputenv(name.constData(), value);
        }
        const auto restore = qScopeGuard([originals] {
            for (const auto& [name, value] : originals) {
                if (value.isNull()) qunsetenv(name.constData());
                else qputenv(name.constData(), value);
            }
        });
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        WorkingAssistant assistant;
        engine.rootContext()->setContextProperty("testAssistant", &assistant);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import edi.app
            ApplicationWindow {
                width: 900; height: 500; visible: true
                Item { id: toggle }
                AssistantComposer { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; assistant: testAssistant; toggleControl: toggle }
            }
        )", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* voice = engine.singletonInstance<edi_app::VoiceInput*>("edi.app", "VoiceInput");
        QVERIFY(voice);
        QCOMPARE(voice->available(), installed);
        auto* button = root->findChild<QQuickItem*>("assistant.voice");
        auto* dialog = root->findChild<QObject*>("assistant.voiceMissing");
        QVERIFY(button);
        QVERIFY(dialog);
        QTRY_VERIFY(button->isVisible());
        // The dots alone show a recording: no status text exists (the owner, 2026-11-28).
        QVERIFY(!root->findChild<QObject*>("assistant.voiceStatus"));
        auto* indicator = root->findChild<QQuickItem*>("assistant.voiceIndicator");
        QVERIFY(indicator);
        QVERIFY(!indicator->isVisible());
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        if (!installed) {
            QTRY_VERIFY(dialog->property("visible").toBool());
            QCOMPARE(dialog->property("title").toString(), QString("Voice input"));
            auto* message = root->findChild<QObject*>("assistant.voiceMissing.message");
            auto* updates = root->findChild<QObject*>("assistant.voiceMissing.updates");
            QVERIFY(message);
            QVERIFY(updates);
            // A test run is not a managed installation, so its route is the offline installer: the note names it
            // and leads to the download page, never to Updates (voice_install_route, ADR-0107 §3, §8).
            QCOMPARE(message->property("text").toString(),
                     QString("The voice input component is not installed. For now it comes only with the offline "
                             "installer: tick Voice input when you install EasyDiffraction with it."));
            QVERIFY(!updates->property("visible").toBool());
            const auto links = root->findChildren<QObject*>("assistant.desktopOnly.download");
            QVERIFY2(std::any_of(links.cbegin(), links.cend(), [](QObject* link) { return link->property("visible").toBool(); }),
                     "The note leads to the offline installer's download");
            QCOMPARE(voice->state(), edi_app::VoiceInput::State::Idle);
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(!dialog->property("visible").toBool());
        } else {
            // The press starts the test microphone, which finds no device: no note, and the message box says why.
            QTRY_VERIFY(!voice->message().isEmpty());
            QVERIFY2(voice->message().contains("microphone", Qt::CaseInsensitive), qPrintable(voice->message()));
            QCOMPARE(voice->state(), edi_app::VoiceInput::State::Idle);
            QVERIFY(!dialog->property("visible").toBool());
        }
    }
    // The note names a route this installation has: Maintenance Tool only on a managed stable installation, whose
    // repository carries voice input; the offline installer on a testing installation (its repository withholds it)
    // and on an unmanaged copy (no tool) (ADR-0107 §3, ADR-0071).
    void voiceRouteNamesWhatThisInstallationHas() {
        using edi_app::VoiceRoute;
        QCOMPARE(edi_app::voice_install_route(true, false), VoiceRoute::MaintenanceTool);
        QCOMPARE(edi_app::voice_install_route(true, true), VoiceRoute::OfflineInstaller);
        QCOMPARE(edi_app::voice_install_route(false, false), VoiceRoute::OfflineInstaller);
        QCOMPARE(edi_app::voice_install_route(false, true), VoiceRoute::OfflineInstaller);
        QCOMPARE(edi_app::voice_missing_text(VoiceRoute::MaintenanceTool),
                 QString("The voice input component is not installed. Add it with Maintenance Tool: open Updates in "
                         "Preferences, choose Add or remove components and tick Voice input."));
        QCOMPARE(edi_app::voice_missing_text(VoiceRoute::OfflineInstaller),
                 QString("The voice input component is not installed. For now it comes only with the offline "
                         "installer: tick Voice input when you install EasyDiffraction with it."));
    }
    // While the speech is recognised the microphone shows no spinner, and neither it nor its tooltip on hover says the
    // state in words; only the accessible description does (the owner, 2026-11-28; ADR-0107 §8).
    void voiceButtonShowsNoStateWords() {
        if (!edi_app::SpeechRecogniser::cpu_supported())
            QSKIP("This processor cannot run the speech engine");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString model = dir.filePath("model.bin");
        {
            QFile file(model);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("model");
        }
        QVERIFY2(QFileInfo(stagedDetector()).isFile(), qPrintable("Run pixi run voice-models --test for " + stagedDetector()));
        // The app's test microphone plays the fixture, then silence, which stops the recording.
        const QList<QPair<QByteArray, QByteArray>> values{
            {"PYTEST_CURRENT_TEST", "assistant_ui_tests"},
            {"EDI_TEST_ASSISTANT_VOICE_CAPTURE", "available"},
            {"EDI_TEST_ASSISTANT_VOICE_WAV", EDI_SOURCE_DIR "/tests/fixtures/assistant_voice/inaugural.wav"},
            {"EDI_TEST_ASSISTANT_VOICE_MODEL", model.toUtf8()},
            {"EDI_TEST_ASSISTANT_VOICE_DETECTOR", stagedDetector().toUtf8()},
        };
        QList<QPair<QByteArray, QByteArray>> originals;
        for (const auto& [name, value] : values) {
            originals.append(qMakePair(name, qgetenv(name.constData())));
            qputenv(name.constData(), value);
        }
        const auto restore = qScopeGuard([originals] {
            for (const auto& [name, value] : originals) {
                if (value.isNull()) qunsetenv(name.constData());
                else qputenv(name.constData(), value);
            }
        });
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        WorkingAssistant assistant;
        engine.rootContext()->setContextProperty("testAssistant", &assistant);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import edi.app
            ApplicationWindow {
                width: 900; height: 500; visible: true
                Item { id: toggle }
                AssistantComposer { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; assistant: testAssistant; toggleControl: toggle }
            }
        )", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* voice = engine.singletonInstance<edi_app::VoiceInput*>("edi.app", "VoiceInput");
        auto* button = root->findChild<QQuickItem*>("assistant.voice");
        auto* spinner = root->findChild<QQuickItem*>("assistant.voiceSpinner");
        QVERIFY(voice && button && spinner);
        QVERIFY(voice->available());
        auto* tip = hoverToolTip(button);
        auto* accessible = accessibleOf(button);
        QVERIFY(tip && accessible);
        // Hold the recognition thread, so the recording stays in Recognising while it is looked at.
        auto gate = std::make_shared<QSemaphore>();
        voice->workers().start([gate] { gate->acquire(); });
        const auto open = qScopeGuard([gate, voice] {
            gate->release();
            voice->cancel();
            voice->workers().waitForDone();
        });
        const auto statedInWords = [&] {
            for (const auto& shown : {button->property("text").toString(), tip->property("text").toString()}) {
                if (shown.contains("Listening", Qt::CaseInsensitive) || shown.contains("Recognis", Qt::CaseInsensitive))
                    return shown;
            }
            return QString();
        };
        QCOMPARE(tip->property("text").toString(), QString("Voice input"));
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QTRY_COMPARE(voice->state(), edi_app::VoiceInput::State::Listening);
        QCOMPARE(statedInWords(), QString());
        QCOMPARE(accessible->property("description").toString(), QString("Listening"));
        QTRY_COMPARE_WITH_TIMEOUT(voice->state(), edi_app::VoiceInput::State::Recognising, 15000);
        // The pointer rests on the button after the press, as with a mouse.
        QTest::mouseMove(window, QPoint(5, 5));
        QTest::mouseMove(window, button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint());
        QTRY_VERIFY(tip->property("requested").toBool());
        QVERIFY(button->isVisible());
        QVERIFY(!spinner->isVisible());
        QCOMPARE(statedInWords(), QString());
        QCOMPARE(tip->property("text").toString(), QString("Voice input"));
        QCOMPARE(accessible->property("description").toString(), QString("Recognising speech"));
    }
    // The voice dots (ADR-0107 §8): a ripple from right to left even in silence, bars with the voice, a smaller ripple
    // while recognising; with animations off they stay still and light from the left with the level.
    void voiceDotsRippleAndRiseWithTheVoice() {
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import edi.app
            ApplicationWindow {
                width: 400; height: 200; visible: true
                AssistantVoiceMeter { objectName: "meter"; anchors.centerIn: parent }
            }
        )", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* meter = root->findChild<QQuickItem*>("meter");
        QVERIFY(meter);
        QList<QQuickItem*> dots;
        namedItems(meter, "voiceDot", dots);
        std::sort(dots.begin(), dots.end(), [](QQuickItem* a, QQuickItem* b) { return a->x() < b->x(); });
        QCOMPARE(dots.size(), 16);
        const qreal height = meter->height();
        const qreal dot = meter->property("dot").toReal();
        QVERIFY(height > 4 * dot);
        const auto heights = [&dots] {
            QList<qreal> values;
            for (auto* item : dots)
                values.append(item->height());
            return values;
        };
        const auto highest = [&heights] {
            const auto values = heights();
            return *std::max_element(values.begin(), values.end());
        };
        // Where the ripple is highest, from the meter's own values (pixel heights round neighbours together).
        const auto crest = [meter] {
            QList<qreal> values;
            for (int i = 0; i < 16; ++i) {
                QVariant value;
                QMetaObject::invokeMethod(meter, "ripple", Q_RETURN_ARG(QVariant, value), Q_ARG(QVariant, i));
                values.append(value.toReal());
            }
            return int(std::max_element(values.begin(), values.end()) - values.begin());
        };
        if (!meter->property("animated").toBool()) {
            meter->setProperty("running", true);
            meter->setProperty("level", 0.5);
            const auto values = heights();
            for (int i = 0; i < 16; ++i)
                QCOMPARE(values[i], i < 8 ? qreal(qRound(0.6 * height)) : dot);
            QTest::qWait(200);
            QCOMPARE(heights(), values);
            return;
        }
        // Silence: the dots move, between about 0.12 and 0.28 of the height.
        meter->setProperty("running", true);
        meter->setProperty("level", 0.0);
        const qreal start = meter->property("phase").toReal();
        QTRY_VERIFY(!qFuzzyCompare(meter->property("phase").toReal(), start));
        meter->setProperty("phase", 0.0);
        const auto still = heights();
        QVERIFY(*std::min_element(still.begin(), still.end()) < *std::max_element(still.begin(), still.end()));
        QVERIFY(*std::min_element(still.begin(), still.end()) >= std::max(dot, std::floor(0.12 * height)));
        QVERIFY(highest() <= std::ceil(0.28 * height));
        // The crest moves towards the first dot as the phase grows.
        constexpr double quarter = std::numbers::pi / 2.0;
        meter->setProperty("phase", quarter - 8 * 0.55 + 2 * std::numbers::pi);
        QCOMPARE(crest(), 8);
        meter->setProperty("phase", quarter - 4 * 0.55 + 2 * std::numbers::pi);
        QCOMPARE(crest(), 4);
        // The voice raises the newest dot into a bar above the ripple.
        meter->setProperty("level", 1.0);
        QTRY_COMPARE(dots.last()->height(), height);
        // Recognising takes no level: the bars run out and a smaller ripple stays.
        meter->setProperty("recognising", true);
        QTRY_VERIFY(highest() <= std::ceil(0.22 * height));
        QVERIFY(highest() >= std::floor(0.12 * height));
        meter->setProperty("running", false);
        QCOMPARE(highest(), dot);
    }
#if defined(Q_OS_UNIX)
    // An attached file stays the same input when only its metadata changes: macOS writes the last-used date as an
    // extended attribute after a file dialog opens a file, which moves its change time but not its bytes.
    void testMetadataChangeKeepsTheSelectedInput() {
        // Beside the test binary: /tmp is often a tmpfs that takes no user attributes.
        QTemporaryDir dir(QCoreApplication::applicationDirPath() + "/selected-input-XXXXXX");
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("hrpt.xye");
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("10.0 100 10\n");
        }
        const QByteArray name = QFile::encodeName(path);
        struct stat before{}, after{};
        QCOMPARE(::stat(name.constData(), &before), 0);
        QTest::qWait(20);
#if defined(Q_OS_MACOS)
        const int set = ::setxattr(name.constData(), "com.apple.lastuseddate#PS", "0123456789abcdef", 16, 0, 0);
#else
        const int set = ::setxattr(name.constData(), "user.edi.lastused", "1", 1, 0);
#endif
        if (set != 0) QSKIP("This file system takes no extended attributes");
        QCOMPARE(::stat(name.constData(), &after), 0);
        QVERIFY(edi_app::assistant_files::same_file_bytes(before, after));
        QCOMPARE(::chmod(name.constData(), 0400), 0);
        QCOMPARE(::stat(name.constData(), &after), 0);
        QVERIFY(edi_app::assistant_files::same_file_bytes(before, after));
        // New bytes are a different input.
        QCOMPARE(::chmod(name.constData(), 0600), 0);
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::Append));
            file.write("10.1 101 10\n");
        }
        QCOMPARE(::stat(name.constData(), &after), 0);
        QVERIFY(!edi_app::assistant_files::same_file_bytes(before, after));
    }
#endif
};
int main(int argc, char** argv) {
    try {
        edi_app::finish_each_garbage_collection();
#ifndef __EMSCRIPTEN__
        if (argc > 1 && QByteArray(argv[1]) == "--listen") return assistantToolPeer();
#endif
        QStandardPaths::setTestModeEnabled(true);
        QGuiApplication app(argc, argv);
        edi_app::use_neutral_formats();
        app.setAttribute(Qt::AA_Use96Dpi, true);
#ifndef __EMSCRIPTEN__
        if (qEnvironmentVariableIsSet("EDI_PROVIDER_TEST_CASE")) {
            AssistantProviderProbe probe;
            return QTest::qExec(&probe, argc, argv);
        }
#endif
        AssistantUiTests tests;
        QTEST_SET_MAIN_SOURCE_PATH  // cppcheck-suppress unknownMacro ; Qt Test's own macro
        return QTest::qExec(&tests, argc, argv);
    } catch (const std::exception& error) {
        qCritical("assistant UI tests stopped: %s", error.what());
    } catch (...) {
        qCritical("assistant UI tests stopped");
    }
    return 1;
}
#include "assistant_ui_tests.moc"

