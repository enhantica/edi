// SPDX-License-Identifier: BSD-3-Clause
#include "../../tests/fixtures/projects/example_roots.hpp"

#include "edi/research.hpp"
#include "edi/version.hpp"
#include <filesystem>
#include <format>
#include <QAbstractEventDispatcher>
#include <QtTest/QtTest>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickTextDocument>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalMapper>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QDesktopServices>
#include <QMetaMethod>
#include <QProcess>
#include <QProcessEnvironment>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextTable>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QCryptographicHash>
#include <QClipboard>
#include <QGuiApplication>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QThreadPool>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <array>
#include <cmath>
#include <csignal>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>
#include "edi/display.hpp"
#include "edi/project_archive.hpp"
#ifndef __EMSCRIPTEN__
#include "codex_agent.hpp"
#include "claude_session.hpp"
#include "assistant_step_folds.hpp"
#include "assistant_native_tools.hpp"
#include "assistant_outgoing.hpp"
#include "assistant_accounts.hpp"
#include "assistant_providers.hpp"
#include "copilot_session.hpp"
#include "assistant_runtime_config.hpp"
#endif
#include "edi/categories.hpp"
#include "edi/fit_notes.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"
#include "edi/selectors.hpp"
#include "edi/symmetry.hpp"
#include "fit_view_model.hpp"
#include "fit_results_test_controls.hpp"
#include <QtQml/qqmlextensionplugin.h>
#include "assistant_history.hpp"
#include "assistant_markdown.hpp"
#include "assistant_view_model.hpp"
#include "engine_setup.hpp"
#include "neutral_formats.hpp"
#include "recovery_copy.hpp"
#include "session.hpp"
#include "assistant_test_settings.hpp"
#include "combined_suites.hpp"
#include "assistant_widget_input.hpp"
#include "row_table_model.hpp"
#include "analysis_view_model.hpp"
#include "project_view_model.hpp"
#include "block_text.hpp"
#include "load_wait.hpp"
#include "run_log.hpp"
#include "online_search.hpp"
#include "speech_recogniser.hpp"
#include "voice_input.hpp"
#include "parameter_item.hpp"
#include "../../tests/fixtures/assistant_sequence/by_stages.hpp"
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

static bool orderedFitStep(std::string_view kind, bool sharedFirstStep, bool sameStage, int number, int previous) {
    if (sharedFirstStep) return sameStage && number == previous;
    if (kind != "first" && number == previous) return sameStage;
    return number == previous + 1;
}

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
    Object policy, item, late;
    // What a marker of the test says, empty without it.
    const auto marked = [](const QString& suffix) {
        QFile file(qEnvironmentVariable("EDI_UI_POLICY_RECEIPT") + suffix);
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    };
    bool confirming = false;  // the account changed as far as edi knows, and its next account/read waits for the test
    bool held = false;  // the last card's answers were read and are held unacknowledged
    const auto sequence = QJsonDocument::fromJson(qgetenv("EDI_UI_TOOL_SEQUENCE")).array();
    const auto wireReceipt = qEnvironmentVariable("EDI_UI_TOOL_WIRE_RECEIPT");
    // EDI_UI_REPLIES: whole replies by method, {"result": ...} or {"error": ...}, sent in place of this peer's own.
    const auto replies = QJsonDocument::fromJson(qgetenv("EDI_UI_REPLIES")).object();
    // EDI_UI_TURN_END: every turn ends at once with this status and error, without a tool call.
    const auto turnEnd = QJsonDocument::fromJson(qgetenv("EDI_UI_TURN_END")).object();
    qsizetype step = 0;
    int turnCount = 0;  // a later turn of the same conversation gets ids of its own, as a real provider's
    QString turnId = QStringLiteral("load-turn");
    int threadCount = 0;  // and a later conversation an id of its own
    const auto firstThread = qEnvironmentVariable("EDI_UI_THREAD_ID", "load-thread");
    QString threadId = firstThread;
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
            // Observe replies before matching the current step, so a duplicate of a finished call is visible too.
            if (!wireReceipt.isEmpty() && request.value("id").toString().startsWith("load-call")) {
                QFile received(wireReceipt);
                if (!received.open(QIODevice::Append)) return 1;
                received.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
            }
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
            confirming = QFile::remove(qEnvironmentVariable("EDI_UI_POLICY_RECEIPT") + ".confirm-account");
            if (confirming) event("account/updated", {{"authMode", "chatgpt"}});
            continue;
        }
        if (!request.contains("id")) continue;
        // With EDI_UI_RECORD_RESULTS, the number of the last request, as edi counts them.
        if (qEnvironmentVariableIsSet("EDI_UI_RECORD_RESULTS")) {
            QFile numbers(qEnvironmentVariable("EDI_UI_POLICY_RECEIPT") + ".numbers");
            if (!numbers.open(QIODevice::Append)) return 1;
            numbers.write((request.value("id").toString() + ' ' + method + '\n').toUtf8());
        }
        if (replies.contains(method)) {
            auto reply = replies.value(method).toObject();
            reply["id"] = request.value("id");
            write(reply);
            continue;
        }
        Object result;
        // While the account is asked again, the conversation the marker names is archived elsewhere, once the test wrote it.
        if (method == "account/read" && confirming) {
            for (int wait = 0; wait < 2000 && marked(".archived-in-confirmation").isEmpty(); ++wait) QThread::msleep(5);
            event("thread/archived", {{"threadId", marked(".archived-in-confirmation")}});
            confirming = false;
        }
        if (method == "account/read")
            // With this marker the account names nobody, so it cannot be confirmed.
            result = {{"account", Object{{"type", "chatgpt"}, {"email", marked(".account-unnamed").isEmpty() ? QJsonValue("ui@example.invalid") : QJsonValue()},
                {"planType", "plus"}}}, {"requiresOpenaiAuth", false}};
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
            // The read of the conversation this marker names stays unanswered.
            if (marked(".unread") == params.value("threadId").toString()) continue;
            // The conversation this marker names is archived elsewhere during the read, whose answer about it does not come
            // before the third turn begins.
            QFile archived(qEnvironmentVariable("EDI_UI_POLICY_RECEIPT") + ".archived-in-read");
            if (archived.open(QIODevice::ReadOnly)) {
                const auto gone = QString::fromUtf8(archived.readAll());
                archived.close();
                if (!archived.remove()) return 1;
                event("thread/archived", {{"threadId", gone}});
                if (gone == params.value("threadId").toString()) {
                    late = {{"id", request.value("id")}, {"result", Object{{"thread", Object{{"id", gone}, {"originator", "edi"},
                        {"updatedAt", 1764000000}, {"status", Object{{"type", "idle"}}}}}}}};
                    continue;
                }
            }
            result = {{"thread", Object{{"id", params.value("threadId")}, {"originator", "edi"}, {"updatedAt", 1764000000},
                {"status", Object{{"type", "idle"}}}}}};
        } else if (method == "thread/start" || method == "thread/resume") {
            if (method == "thread/start" && ++threadCount > 1) threadId = QStringLiteral("%1-%2").arg(firstThread).arg(threadCount);
            if (method == "thread/resume") threadId = params.value("threadId").toString(threadId);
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
            // And what each conversation taken up again was sent, one line of JSON each.
            if (qEnvironmentVariableIsSet("EDI_UI_RECORD_RESULTS") && method == "thread/resume") {
                QFile resumed(receipt + ".resumed");
                if (!resumed.open(QIODevice::Append)) return 1;
                resumed.write(QJsonDocument(params).toJson(QJsonDocument::Compact) + '\n');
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
            if (turnCount == 3 && !late.isEmpty()) write(std::exchange(late, {}));
            turnId = turnCount > 1 ? QStringLiteral("load-turn-t%1").arg(turnCount) : QStringLiteral("load-turn");
            policy["turnId"] = turnId;
            result = {{"turn", Object{{"id", turnId}, {"status", "inProgress"}}}, {"ediPolicy", policy}};
        } else if (method == "thread/list") {
            // While the test keeps this marker, the list of conversations is no valid one.
            if (QFileInfo::exists(qEnvironmentVariable("EDI_UI_POLICY_RECEIPT") + ".list-fails")) result = {{"data", QJsonValue::Null}};
            // The conversation this marker names is listed.
            else if (const auto listed = marked(".listed"); !listed.isEmpty())
                result = {{"data", QJsonArray{Object{{"id", listed}, {"originator", "edi"}, {"updatedAt", 1764000000}, {"status", Object{{"type", "idle"}}}}}},
                    {"nextCursor", QJsonValue::Null}};
            else result = {{"data", QJsonArray{}}, {"nextCursor", QJsonValue::Null}};
        }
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

QStringList takeVisibleEditRefusals(QQuickWindow& window) {
    QStringList messages;
    for (const QString& name : {QStringLiteral("refusal.dialog"), QStringLiteral("change.error")}) {
        auto* popup = window.findChild<QObject*>(name);
        if (!popup || !popup->property("visible").toBool()) continue;
        if (auto* label = namedItem(window.contentItem(), name + ".message"); label && label->isVisible())
            messages.append(label->property("text").toString());
        QMetaObject::invokeMethod(popup, "close");
    }
    return messages;
}

template <typename Action>
QString shownFitRefusalFailure(QQuickWindow& window, edi_app::Session& session, const Action& act) {
    QSignalSpy projectNotices(session.project(), &edi_app::ProjectViewModel::refused);
    QSignalSpy pageNotices(&session, &edi_app::Session::refused);
    act();
    const auto messages = takeVisibleEditRefusals(window);
    const auto deliveries = projectNotices.size() + pageNotices.size();
    if (deliveries == 1 && messages.size() == 1 && messages.front().contains("Stop")) return {};
    return QStringLiteral("Expected one visible reason naming Stop, got %1 deliveries and %2 messages [%3]")
        .arg(deliveries).arg(messages.size()).arg(messages.join(" | "));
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

// The chat is a sheet over the sidebar, even while the underlying controls are visible.
bool closeAssistantPanel(QQuickWindow& window) {
    std::unique_ptr<QSignalSpy> closed;
    if (window.property("assistantPanelShown").toBool()) {
        QQuickItem* toggle = nullptr;
        if (!QTest::qWaitFor([&] {
                toggle = namedItem(window.contentItem(), "assistant.toggle");
                return toggle && toggle->isVisible() && toggle->isEnabled();
            }, 10000)) return false;
        if (window.property("assistantPanelVisible").toBool()) {
            auto* panel = window.property("assistantPanel").value<QObject*>();
            if (!panel) return false;
            closed = std::make_unique<QSignalSpy>(panel, SIGNAL(closed()));
            if (!closed->isValid()) return false;
        }
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, sceneBox(*toggle).center().toPoint());
    }
    return QTest::qWaitFor([&] {
        return !window.property("assistantPanelShown").toBool() &&
               !window.property("assistantPanelVisible").toBool() && (!closed || !closed->isEmpty());
    }, 10000);
}

// Whether a swiped page lies exactly in its view: a click before that can miss a control still sliding in.
bool swipedIntoPlace(const QQuickItem* page) {
    if (!page) return false;
    for (const auto* view = page->parentItem(); view; view = view->parentItem())
        if (view->inherits("QQuickFlickable"))
            return QLineF(sceneBox(*view).topLeft(), sceneBox(*page).topLeft()).length() < 0.5;
    return false;
}

// Wait for the loaded workflow page to own the window, at rest, before looking for its controls.
bool openWorkflowTab(QQuickWindow& window, const QString& name, bool basicSidebar = false) {
    constexpr int openingLimit = 20000;
    QQuickItem* content = window.contentItem();
    QPointer<QQuickItem> tab;
    if (!QTest::qWaitFor([&] {
            tab = namedItem(content, "appBar.tab." + name);
            return tab && tab->isVisible() && tab->isEnabled();
        }, openingLimit)) return false;
    if (!tab->property("checked").toBool())
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, sceneBox(*tab).center().toPoint());
    QPointer<QQuickItem> page;
    if (!QTest::qWaitFor([&] {
            const auto* loader = tab ? tab->property("page").value<QObject*>() : nullptr;
            page = loader ? qobject_cast<QQuickItem*>(loader->property("item").value<QObject*>()) : nullptr;
            return page && page->property("current").toBool() && content->boundingRect().contains(sceneBox(*page).center()) &&
                   swipedIntoPlace(qobject_cast<const QQuickItem*>(loader));
        }, openingLimit)) return false;
    if (!basicSidebar) return true;
    const auto basicAtRest = [&] {
        return page && page->property("basicShown").toBool() &&
               swipedIntoPlace(page->property("displayedSidebarItem").value<QQuickItem*>());
    };
    if (page->property("basicShown").toBool()) return QTest::qWaitFor(basicAtRest, openingLimit);
    QList<QQuickItem*> candidates;
    namedItems(page, "sideBar.tab.basic", candidates);
    for (auto* sidebar : candidates) {
        if (!sidebar->isVisible() || !sidebar->isEnabled()) continue;
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, sceneBox(*sidebar).center().toPoint());
        return QTest::qWaitFor(basicAtRest, openingLimit);
    }
    return false;
}

// Send ordinary window input without draining the fit worker's queued completion between press and release.
void clickWindowAt(QQuickWindow& window, const QPointF& point, quint64& stamp) {
    stamp += 600;
    for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, point, window.mapToGlobal(point), Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        event.setTimestamp(stamp++);
        QCoreApplication::sendEvent(&window, &event);
    }
}

// Close the results window a finished fit opens, with a click on its OK as a user does.
void closeFitResults(QQuickWindow& window) {
    const QPointer<QObject> results = window.findChild<QObject*>("fit.results");
    QVERIFY2(results, "The app has a window for the results of a fit");
    QTRY_VERIFY2_WITH_TIMEOUT(results->property("opened").toBool(), "A finished fit opens its results", 10000);
    QQuickItem* ok = nullptr;
    QTRY_VERIFY2_WITH_TIMEOUT(take(ok, namedItem(window.contentItem(), "fit.results.ok")) && ok->isVisible() && ok->isEnabled(),
                              "The results offer their OK button", 5000);
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, sceneBox(*ok).center().toPoint());
    QTRY_VERIFY2_WITH_TIMEOUT(!results || !results->property("visible").toBool(), "OK closes the results", 5000);
}

// While the sidebar or the chat slides, no press is taken (ADR-0103 W7): a user waits until it stands.
bool takesPresses(QQuickWindow& window) {
    auto* engine = qmlEngine(&window);
    auto* state = engine ? engine->singletonInstance<QObject*>("edi.app", "AppState") : nullptr;
    return state && !state->property("moving").toBool() && !state->property("sideMoving").toBool() && !state->property("sheetMoving").toBool();
}

// Answer the open question `name` as a user does, with a click on its OK or Cancel button, once `after` ms have passed.
void answerWithAClick(QQuickWindow& window, const QString& name, bool yes, QObject* scope, int after = 0,
                      const std::function<void()>& answered = {}) {
    auto* look = new QTimer(scope);
    QElapsedTimer open;
    open.start();
    QObject::connect(look, &QTimer::timeout, scope, [look, open, name, yes, after, answered, window = QPointer<QQuickWindow>(&window)] {
        if (!window || open.elapsed() < after) return;
        for (auto* dialog : window->findChildren<QObject*>(name)) {
            if (!dialog->property("opened").toBool()) continue;
            QQmlExpression ask(qmlContext(dialog), dialog, yes ? "standardButton(Dialog.Ok)" : "standardButton(Dialog.Cancel)");
            auto* button = qobject_cast<QQuickItem*>(ask.evaluate().value<QObject*>());
            if (!button || !button->isVisible() || !button->isEnabled()) continue;
            if (!takesPresses(*window)) return;  // a click while something slides is not taken, so look again
            look->stop();
            look->deleteLater();
            if (answered) answered();
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, sceneBox(*button).center().toPoint());
            return;
        }
    });
    look->start(50);
}

const QString linkedScanFailure = QStringLiteral("the data server did not answer");
// One call of run_fit on a linked scan whose files are not here yet, and what came of it.
struct LinkedScanRun {
    QJsonObject answer, next;  // the call's answer, and a second call's once the files are here
    QStringList clicks, nextClicks, asked;
    QString editRefusal;  // why an edit was not taken while the fit waited
    QByteArray resultsBefore, resultsAfter;
    QDateTime writtenBefore, writtenAfter;
    bool pending = false, ran = false, here = false, consents = false, userFitted = false;
};

// Owner's limits for a stuck control and all controls of one shown item.
constexpr int shownControlLimit = 10000;
constexpr int shownItemLimit = 45000;
constexpr int shownWatchdogLook = 500;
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

#if defined(Q_OS_LINUX)
// Ends this program's local peer (offlinePeer) as a crash would.
bool endLocalPeer() {
    bool ended = false;
    const QDir tasks(QStringLiteral("/proc/self/task"));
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
}
#endif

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

// The scale of every linked structure, by its parameter.
std::map<const edi::Parameter*, double> linkedScales(edi::Project& project) {
    std::map<const edi::Parameter*, double> values;
    for (const auto& entry : edi::parameter_entries(project))
        if (entry.parameter && entry.path.ends_with(".scale") && entry.path.find("linked_structures[") != std::string::npos)
            values.emplace(entry.parameter, entry.parameter->value.get());
    return values;
}

// The scales a shown fit holds are set together in the open field of the first of them. Each look finds the field that is
// open and notes the look that saw them change.
struct ScalesSetTogether {
    struct Open {
        const edi::Parameter* parameter = nullptr;
        QQuickItem* editor = nullptr;
        bool reads = false;  // the editor shows the project's value
    };
    QQuickItem* content;
    std::map<const edi::Parameter*, double> last;
    QSignalSpy presses;  // clicks on Fit
    qsizetype pressed = 0;  // of them before the values were set
    int together = 0;  // the values that changed in one open field
    const edi::Parameter* first = nullptr;  // that field
    std::map<const edi::Parameter*, double> written;  // the values then
    bool later = false;  // another one has opened since

    ScalesSetTogether(QQuickItem& root, QQuickItem& button, edi::Project& project)
        : content(&root), last(linkedScales(project)), presses(&button, SIGNAL(clicked())) {}
    qsizetype clicks() const { return presses.count() - pressed; }
    Open look(edi::Project& project) {
        const auto now = linkedScales(project);
        const auto was = std::exchange(last, now);
        Open open;
        QList<QQuickItem*> items{content};
        while (!items.isEmpty() && !open.parameter) {
            auto* item = items.takeLast();
            if (!item->isVisible()) continue;
            const auto* shown = item->objectName().endsWith(".popup.value") ? qobject_cast<edi_app::ParameterItem*>(item->property("item").value<QObject*>()) : nullptr;
            if (shown && now.contains(shown->parameter())) {
                bool number = false;
                const double text = item->property("text").toString().toDouble(&number), value = now.at(shown->parameter());
                open = {shown->parameter(), item, number && std::abs(text - value) <= 1e-4 * std::abs(value)};
            }
            items += item->childItems();
        }
        if (open.parameter && together == 0) {
            for (const auto& [parameter, value] : now) together += was.contains(parameter) && was.at(parameter) != value;
            if (together > 0) {
                first = open.parameter;
                written = now;
                pressed = presses.count();
            }
        }
        later = later || (together > 0 && open.parameter && open.parameter != first);
        return open;
    }
};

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

// Each of the tools' answers, after `project` was opened and one message sent; EDI_UI_RECORD_RESULTS must be set.
// `opening` runs before the project opens, `watch` before the message is sent and `settled` once the assistant is idle
// again, with the app still open.
using ToolRunHook = std::function<void(QQuickWindow&, edi_app::Session&)>;

// These fixtures intentionally leave work untitled. Mark its recovery copy for deletion at session teardown.
auto discardUntitledRecoveryOnExit(edi_app::Session& session) {
    return qScopeGuard([&session] {
        if (session.untitled()) session.discardKeptChanges();
    });
}

// The LBCO start-2 example without its relation of La and Ba, each with its own free displacement: a project without
// aliases and constraints, whose mixed site the standard fit ties by itself. One copy serves every test of a run;
// nothing is returned when the example no longer holds the relation.
QString untied_lbco() {
    static const QTemporaryDir storage;
    const QDir source(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt_start-2/project"));
    const QDir copy(storage.filePath("untied"));
    static bool relation = false, displacement = false;
    if (relation && displacement) return copy.path();
    for (QDirIterator it(source.path(), QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
        QFile from(it.next());
        const QString name = source.relativeFilePath(from.fileName());
        const QString target = copy.filePath(name);
        if (!from.open(QIODevice::ReadOnly) || !QDir().mkpath(QFileInfo(target).absolutePath())) return {};
        QByteArray text = from.readAll();
        if (name == "analysis/analysis.edi") {
            const auto at = text.indexOf("\nloop_\n_alias.id\n");
            relation = at >= 0;
            if (relation) text.truncate(at);
        } else if (name == "structures/lbco.edi") {
            const QByteArray tied = "Ba Ba 0. 0. 0. a 1 0.5 0.5 Biso";
            displacement = text.count(tied) == 1;
            text.replace(tied, "Ba Ba 0. 0. 0. a 1 0.5 0.5() Biso");
        }
        QFile to(target);
        if (!to.open(QIODevice::WriteOnly) || to.write(text) != text.size()) return {};
    }
    return relation && displacement ? copy.path() : QString();
}

// ADR-0124 frees La and ties Ba to it. Resolve their parameter references independently of the generated IDs.
bool hasMixedSiteTie(const edi::Project& model) {
    if (model.aliases.size() != 2 || model.constraints.size() != 1) return false;
    const auto aliasFor = [&](std::string_view parameter) {
        for (const auto& alias : model.aliases)
            if (alias->parameter_unique_name.value() == parameter) return alias->id.value();
        return std::string{};
    };
    const auto la = aliasFor("lbco.atom_site.La.adp_iso");
    const auto ba = aliasFor("lbco.atom_site.Ba.adp_iso");
    const auto& rule = *model.constraints.front();
    return !la.empty() && !ba.empty() && rule.enabled.get() && rule.expression.value() == ba + " = " + la;
}

// The arguments that make the assistant's standard fit run its stages. With a parameter marked free or named it begins
// with one fit of all of them, and no stage follows a good one. So `project` is saved at `copy` with nothing marked, and
// everything is held but what it marked, or what `named` lists.
QJsonObject staged_call(const QString& project, const QString& copy, const QJsonArray& named = {}) {
    auto source = edi::load_project(project.toStdString());
    edi::FitSequenceOptions options;
    for (const auto& path : named) options.subset.push_back(path.toString().toStdString());
    options = byStages(source, options);
    edi::save_project_as(source, copy.toStdString());
    QJsonArray held;
    for (const auto& path : options.fixed) held << QString::fromStdString(path);
    return {{"purpose", "Fit the model with Auto fit"}, {"givens", QJsonObject{{"fixed", held}}}};
}

void toolAnswers(const QString& project, const QString& receipt, const QJsonArray& tools, bool shown, QList<QJsonObject>& out,
                 const ToolRunHook& watch = {}, const ToolRunHook& settled = {}, int timeout = 90000,
                 const QStringList& ends = {QStringLiteral("idle")}, const std::function<bool()>& closed = {},
                 const std::function<void(edi_app::Session&)>& opening = {}) {
    QVERIFY2(qEnvironmentVariableIsSet("EDI_UI_RECORD_RESULTS"), "Set EDI_UI_RECORD_RESULTS: without it no answer is written");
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
    if (session && opening) opening(*session);
    QVERIFY2(session && session->openProject(QUrl::fromLocalFile(project)), session ? qPrintable(session->lastError()) : "no session");
    QTRY_VERIFY_WITH_TIMEOUT(!session->project()->calculating() && session->project()->viewSettled(), 30000);
    auto* assistant = session->assistant();
    assistant->setActionWindow(window);
    assistant->setShowActions(shown);
    assistant->signIn();
    QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
    if (watch) watch(*window, *session);
    assistant->send("Read and fit this project.");
    const auto lines = [&] { return fileText(receipt + ".results").split('\n', Qt::SkipEmptyParts); };
    if (closed) {
        QTRY_VERIFY2_WITH_TIMEOUT(closed(), "The active project or window must close while a dialog holds playback", timeout);
    } else {
        QTRY_COMPARE_WITH_TIMEOUT(lines().size(), tools.size(), timeout);
        QTRY_VERIFY2_WITH_TIMEOUT(ends.contains(assistant->state()), qPrintable(assistant->state()), 10000);
    }
    for (const auto& line : lines()) out.append(QJsonDocument::fromJson(line.toUtf8()).object());
    if (settled) settled(*window, *session);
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

// Qt can forward copies of one press to several items. A device stamp identifies the single delivered press.
class AssistantPressDeliveries : public QObject {
public:
    QPointer<QQuickWindow> window;
    QPointer<QQuickItem> target;
    std::set<quint64> stamps;
    std::set<quint64> windowStamps;

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() != QEvent::MouseButtonPress) return false;
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->pointingDevice()->name() != QStringLiteral("EDI assistant input")) return false;
        if (watched == window) windowStamps.insert(mouse->timestamp());
        const auto* item = qobject_cast<QQuickItem*>(watched);
        if (target && item && item->window() == window && (item == target || target->isAncestorOf(item)))
            stamps.insert(mouse->timestamp());
        return false;
    }
};
}  // namespace

#endif

// Holds the first pause of the given length that runs out: its timer comes again until it is let through.
class HeldPause : public QObject {
public:
    const std::chrono::milliseconds length{500};  // between two shown steps
    QPointer<QObject> pause;

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() != QEvent::Timer || !watched->inherits("QSingleShotTimer")) return false;
        if (pause) return watched == pause;
        const auto timers = QAbstractEventDispatcher::instance()->timersForObject(watched);
        if (std::ranges::none_of(timers, [this](const auto& timer) { return timer.interval == length; })) return false;
        pause = watched;
        return true;
    }
};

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
    QString applicationName_;
    QString caseData_;
    QProcessEnvironment caseEnvironment_;

    void verifyStartupRecovery() {
#ifdef __EMSCRIPTEN__
        QSKIP("Startup recovery copies belong to the desktop app");
#else
        QString copyId;
        {
            const auto copy = edi_app::RecoveryEntry::create();
            QVERIFY2(copy, "The case must create a real recovery entry in its own folder");
            copy->write(edi::empty_project("Startup recovery", {}));
            copy->join();
            QVERIFY2(QFileInfo::exists(QDir(copy->project()).filePath("project.edi")),
                     "The entry must contain a persisted project before startup");
            copyId = copy->id();
        }  // Releasing the lock leaves the persisted copy for the next Session.

        for (const bool firstStart : {true, false}) {
            QQmlApplicationEngine engine;
            edi_app::configure_engine(engine);
            edi_app::test::assistant_defaults();
            QQmlComponent component(&engine);
            component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
            QScopedPointer<QObject> root(component.create());
            QVERIFY2(root, qPrintable(component.errorString()));
            auto* window = qobject_cast<QQuickWindow*>(root.data());
            QVERIFY2(window, "The recovery offer needs the actual startup window");
            auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
            QVERIFY2(session, "Each startup window needs its own Session");
            QVERIFY2(session->recoveryOffers().size() == 1 && session->recoveryOffers().front().id == copyId,
                     "Each Session must offer the same saved copy exactly once");

            auto* dialog = window->findChild<QObject*>("recovery");
            QVERIFY2(dialog, "The startup window exposes its recovery dialog");
            QTRY_VERIFY2_WITH_TIMEOUT(dialog->property("opened").toBool() &&
                                          dialog->property("offerId").toString() == copyId &&
                                          dialog->property("modal").toBool() && !dialog->property("notice").toBool(),
                                      "The window must show a modal offer for the saved copy", 10000);
            if (!firstStart) break;

            window->requestActivate();
            QVERIFY2(QTest::qWaitForWindowActive(window), "The recovery window must accept pointer input");
            QQuickItem* later = nullptr;
            QTRY_VERIFY2_WITH_TIMEOUT(take(later, dialog->findChild<QQuickItem*>("recovery.later")) &&
                                          later->isVisible() && later->isEnabled(),
                                      "Not now must be a visible, enabled recovery button", 5000);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, sceneBox(*later).center().toPoint());
            QTRY_VERIFY2_WITH_TIMEOUT(!dialog->property("visible").toBool() && session->recoveryOffers().isEmpty(),
                                      "Not now must release the offer and dismiss its modal", 5000);

            auto* preferences = namedItem(window->contentItem(), "appBar.button.preferences");
            QVERIFY2(preferences && preferences->isVisible() && preferences->isEnabled(),
                     "The underlying window exposes its Preferences button");
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, sceneBox(*preferences).center().toPoint());
            auto* panel = window->findChild<QObject*>("preferences");
            QVERIFY2(panel, "The startup window owns the Preferences dialog");
            QTRY_VERIFY2_WITH_TIMEOUT(panel->property("opened").toBool(),
                                      "Not now must free the window for a real Preferences click", 5000);
        }
#endif
    }

private slots:
    void initTestCase() {
        edi_app::Session::trashFile = [](const QString&) { return false; };
        qputenv("QT_QUICK_CONTROLS_HOVER_ENABLED", "1");
        edi_app::use_fresh_settings();
        applicationName_ = QCoreApplication::applicationName();
        caseEnvironment_ = QProcessEnvironment::systemEnvironment();
        const auto root = QString::fromUtf8(EDI_SOURCE_DIR);
        const auto cod = QUrl::fromLocalFile(root + "/tests/fixtures/online_sources/cod/").toString();
        const auto edb = QUrl::fromLocalFile(root + "/tests/fixtures/online_sources/easydiffraction/").toString();
        qputenv("EDI_ONLINE_SOURCES", ("cod=" + cod + ";easydiffraction=" + edb).toUtf8());
    }

    void init() {
        // A retired project can still be writing its last selection to the shared INI file.
#if EDI_WORKER_OWNER_THREAD
        QCoreApplication::sendPostedEvents(QCoreApplication::instance(), QEvent::MetaCall);
#else
        QVERIFY2(QThreadPool::globalInstance()->waitForDone(10000), "Finish pending settings writes before clearing the store");
#endif
        // A restart inside this row keeps its settings. The next row starts without an account, project or history.
        QSettings settings(edi_app::settings_store_path(), QSettings::IniFormat);
        settings.clear();
        settings.sync();
        QVERIFY2(settings.status() == QSettings::NoError, "Each assistant case needs a fresh settings store");
        const auto caseName = applicationName_ + '-' + QUuid::createUuid().toString(QUuid::Id128);
        QCoreApplication::setApplicationName(caseName);
        const auto path = edi_app::app_local_data_location();
        QVERIFY2(QFileInfo(path).fileName() == caseName && QDir().mkpath(path), "Each assistant case needs its own local data folder");
        caseData_ = path;
        // Recovery otherwise uses the shared fresh-settings directory, even with separate assistant local data.
        QVERIFY2(qputenv("EDI_APP_DATA_DIR", QFile::encodeName(caseData_)), "Each assistant case needs its own recovery folder");
    }

    void cleanup() {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        const auto isCaseSetting = [](const QString& name) {
            return name == QLatin1String("EDI_APP_DATA_DIR") || name.startsWith(QLatin1String("EDI_UI_")) ||
                   name == QLatin1String("EDI_CODEX_DEVELOPMENT_EXECUTABLE") ||
                   name == QLatin1String("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE") || name == QLatin1String("EDI_COPILOT_DEVELOPMENT_EXECUTABLE");
        };
        for (const auto& name : QProcessEnvironment::systemEnvironment().keys()) {
            if (isCaseSetting(name) && !caseEnvironment_.contains(name)) qunsetenv(name.toLatin1());
        }
        for (const auto& name : caseEnvironment_.keys()) {
            if (isCaseSetting(name)) qputenv(name.toLatin1(), caseEnvironment_.value(name).toLocal8Bit());
        }
        QCoreApplication::setApplicationName(applicationName_);
        const auto path = std::exchange(caseData_, {});
        QVERIFY2(path.isEmpty() || QDir(path).removeRecursively(), "An assistant case must remove its own local data");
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
                readonly property bool chooserVisible: address.visible || online.visible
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
            QPointer<QObject> dialog;
            const auto shown = [&] {
                for (QObject* each : window->property("overlay").value<QObject*>()->findChildren<QObject*>())
                    if (each->property("patterns").toInt() == 3 && each->property("visible").toBool()) dialog = each;
                return !dialog.isNull();
            };
            QTRY_VERIFY(shown());
            QVERIFY(QMetaObject::invokeMethod(dialog, "reject"));
            QTRY_VERIFY2_WITH_TIMEOUT(!dialog || !dialog->property("visible").toBool(), "The rejected chooser closes", 10000);
        } else {
            const bool opened = way == "address" || way == "online";
            QVERIFY2(window->property("chooserVisible").toBool() == opened, "Only an address or online chooser opens here");
            QVERIFY(QMetaObject::invokeMethod(window.data(), "finish", Q_ARG(QVariant, way)));
            QTRY_VERIFY2_WITH_TIMEOUT(!window->property("chooserVisible").toBool(), "The chooser closes", 10000);
        }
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
    void stepsAreNumberedWithinTheirGroup() {
        // A message, a group of three, a step that failed, a lone step, a reply, a group of two.
        const QStringList kinds{"user", "activity", "activity", "activity", "activity", "activity", "assistant", "activity", "activity"};
        const QList<bool> finished{false, true, true, true, false, true, false, true, true};
        QJsonArray rows;
        for (const auto& kind : kinds) rows.append(QJsonObject{{"id", QString::number(rows.size())}, {"kind", kind}});
        edi_app::assistant_presentation::numberSteps(rows, finished);
        QStringList numbers;
        for (const auto& row : rows) numbers << QString::number(row.toObject().value("number").toInt());
        QCOMPARE(numbers.join(' '), QStringLiteral("0 1 2 3 1 2 0 1 2"));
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
        // A finished fit's stages are drawn as tables, and a click on the link after them is passed on.
        card->setProperty("payload", QVariantMap{{"type", "fitSequenceReport"},
                                                 {"report_tables", "| Stage | Outcome |\n| --- | --- |\n| scale | accepted |\n"}});
        // No result of the project's own to open: no link.
        QVERIFY(!card->property("linked").toBool());
        QVERIFY(card->property("shown").toBool());
        QVERIFY(card->property("table").toString().isEmpty());
        QQuickTextDocument* drawn = nullptr;
        QQuickItem* body = nullptr;
        QList<QQuickItem*> items{qobject_cast<QQuickItem*>(card.data())};
        for (qsizetype i = 0; i < items.size(); ++i) {
            items += items.at(i)->childItems();
            if (items.at(i)->inherits("QQuickTextEdit") && items.at(i)->property("text").toString().contains("Scale")) {
                body = items.at(i);
                drawn = body->property("textDocument").value<QQuickTextDocument*>();
            }
        }
        QVERIFY(drawn && drawn->textDocument());
        const auto frames = drawn->textDocument()->rootFrame()->childFrames();
        QTRY_VERIFY(std::any_of(frames.begin(), frames.end(), [](QTextFrame* frame) { return qobject_cast<QTextTable*>(frame); }));
        QSignalSpy asked(card.data(), SIGNAL(reportRequested(QString)));
        QVERIFY(asked.isValid() && QMetaObject::invokeMethod(body, "linkActivated", Q_ARG(QString, QStringLiteral("edi:report"))));
        QCOMPARE(asked.size(), 0);
        // Tables an earlier version saved with every value, its own stage names and a link: shown without them.
        card->setProperty("payload", QVariantMap{{"type", "fitSequenceReport"},
            {"report_tables", "| Stage | Kept |\n| --- | --- |\n| scale | 3 of 3 |\n| 2: Background | 1 of 1 |\n| one fit | 4 of 4 |\n\n| Agreement | Rwp |\n| --- | --- |\n"
                              "| Final fit | 4.2 % |\n\n| Parameter | Value |\n| --- | --- |\n| a | 3.89 |\n\n[Open Report page](edi:report)\n"}});
        QCOMPARE(card->property("tables").toString(),
                 QString("| Step | Kept |\n| --- | --- |\n| Step 1: Scale | 3 of 3 |\n| Step 2: Background | 1 of 1 |\n| Step 3: All parameters at once | 4 of 4 |\n\n"
                         "| Agreement | Rwp |\n| --- | --- |\n| Final fit | 4.2 % |\n"));
    }
    void formattingLongFitReportPublishesOneDocumentChange() {
        QQmlApplicationEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit { width: 560; height: 360; wrapMode: TextEdit.Wrap }", QUrl());
        QScopedPointer<QObject> editorObject(component.create());
        auto* editor = qobject_cast<QQuickItem*>(editorObject.data());
        QVERIFY2(editor, qPrintable(component.errorString()));
        QQuickWindow window;
        editor->setParentItem(window.contentItem());
        window.resize(600, 400);
        window.show();
        auto* target = editor->property("textDocument").value<QQuickTextDocument*>();
        QVERIFY2(target && target->textDocument(), "The real TextEdit must expose its live document");

        constexpr int reportRows = 60;
        QString source = "| Step | Kept | Outcome |\n| --- | --- | --- |\n";
        for (int step = 1; step <= reportRows; ++step)
            source += QStringLiteral("| Step %1 | 2 of 3 | accepted |\n").arg(step);
        const QColor original("#dce8f1"), changed("#a5c2d8"), base("#f8f6f0");
        edi_app::AssistantMarkdown markdown(editor);
        markdown.setEditor(editor);
        markdown.setDocument(target);
        markdown.setMarkdown(true);
        markdown.setTableBaseColor(base);
        markdown.setTableShadeColor(original);
        markdown.setSource(source);

        auto* document = target->textDocument();
        const auto frames = document->rootFrame()->childFrames();
        QCOMPARE(frames.size(), 1);
        auto* table = qobject_cast<QTextTable*>(frames.first());
        QVERIFY2(table, "The fit steps must be rendered as a native text table");
        QCOMPARE(table->rows(), reportRows + 1);
        QCOMPARE(table->columns(), 3);
        QCOMPARE(table->cellAt(2, 0).format().background().color(), original);
        QCOMPARE(table->cellAt(reportRows, 2).format().background().color(), original);
        QCOMPARE(table->cellAt(1, 0).format().background().color(), base);

        QSignalSpy changes(document, &QTextDocument::contentsChange);
        QVERIFY2(changes.isValid(), "Observe the live document's layout change notification");
        markdown.setTableShadeColor(changed);
        QCOMPARE(table->cellAt(2, 0).format().background().color(), changed);
        QCOMPARE(table->cellAt(reportRows, 2).format().background().color(), changed);
        QCOMPARE(table->cellAt(1, 0).format().background().color(), base);
        QCOMPARE(changes.size(), 1);
    }
    // As for a shown message: the field took seconds to lay out a pasted run, and again at each key.
    void aPastedLongRunKeepsTheMessageFieldQuick() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const auto restore = offlinePeer(QJsonArray{}, storage.filePath("instructions.txt"));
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
        const auto discardRecovery = discardUntitledRecoveryOnExit(*session);
        QVERIFY(session->hasProject() || session->startUntitledProject());
        QVERIFY(openWorkflowTab(*window, "project", true));
        auto* assistant = session->assistant();
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        const auto named = [&](const char* name) { return namedItem(window->contentItem(), QString::fromLatin1(name)); };
        QQuickItem *toggle = nullptr, *message = nullptr;
        QTRY_VERIFY(take(toggle, named("assistant.toggle")) && toggle->isVisible() && toggle->isEnabled());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, sceneBox(*toggle).center().toPoint());
        const auto* popup = window->findChild<QObject*>("assistant.popup");
        QTRY_VERIFY(popup && popup->property("opened").toBool() && take(message, named("assistant.composer")) && message->isEnabled());
        message->forceActiveFocus();
        const QString pasted = "Some words " + QString(512 * 1024, u'x');
        QGuiApplication::clipboard()->setText(pasted);
        const int words = message->property("wrapMode").toInt();
        QElapsedTimer clock;
        clock.start();
        QTest::keyClick(window, Qt::Key_V, Qt::ControlModifier);
        const auto paste = clock.restart();
        QCOMPARE(message->property("text").toString(), pasted);
        QCOMPARE(message->property("cursorPosition").toInt(), pasted.size());
        clock.restart();
        QTest::keyClick(window, 'y');
        const auto key = clock.restart();
        QCOMPARE(message->property("text").toString(), pasted + "y");
        QVERIFY2(paste < 5000 && key < 5000, qPrintable(QString("paste %1 ms, key %2 ms").arg(paste).arg(key)));
        // A key within the run goes in where the cursor stands.
        const int middle = static_cast<int>(pasted.size()) / 2;
        QVERIFY(message->setProperty("cursorPosition", middle));
        QTest::keyClick(window, 'm');
        const QString typed = pasted.left(middle) + "m" + pasted.mid(middle) + "y";
        QCOMPARE(message->property("text").toString(), typed);
        QCOMPARE(message->property("cursorPosition").toInt(), middle + 1);
        // With the run gone the words are whole again, and Undo brings the run back.
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(window, 'z');
        QCOMPARE(message->property("wrapMode").toInt(), words);
        clock.restart();
        QVERIFY(QMetaObject::invokeMethod(message, "undo"));
        const auto undone = clock.restart();
        QCOMPARE(message->property("text").toString(), typed);
        QVERIFY2(undone < 5000, qPrintable(QString("undo %1 ms").arg(undone)));
        QVERIFY(message->property("wrapMode").toInt() != words);
        QVERIFY(QMetaObject::invokeMethod(message, "clear"));
    }
    // Qt reads a run without a possible break to its end for each of its lines: 256 KB took about ten seconds.
    void aLongRunWithoutABreakIsLaidOutAtOnce_data() {
        QTest::addColumn<bool>("markdown");
        QTest::addColumn<QString>("source");
        QTest::addColumn<bool>("anywhere");
        const QString run(256 * 1024, u'x');
        for (const bool markdown : {true, false}) {
            const QString kind = markdown ? "reply, " : "user's message, ";
            QTest::newRow(qPrintable(kind + "a long run")) << markdown << run << true;
            QTest::newRow(qPrintable(kind + "a long run between words")) << markdown << "Some words " + run + " and more" << true;
            QTest::newRow(qPrintable(kind + "a long address")) << markdown << "See https://example.org/" + QString(8000, u'a') << false;
            QTest::newRow(qPrintable(kind + "the longest run kept with the words")) << markdown << QString(8192, u'x') << false;
            QTest::newRow(qPrintable(kind + "one more letter")) << markdown << QString(8193, u'x') << true;
            QTest::newRow(qPrintable(kind + "many words")) << markdown << QString("word ").repeated(50000).trimmed() << false;
            QTest::newRow(qPrintable(kind + "Chinese")) << markdown << QString(20000, QChar(0x4e2d)) << false;
        }
    }
    void aLongRunWithoutABreakIsLaidOutAtOnce() {
        QFETCH(bool, markdown);
        QFETCH(QString, source);
        QFETCH(bool, anywhere);
        QQmlApplicationEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit { width: 560; readOnly: true; wrapMode: TextEdit.Wrap }", QUrl());
        QScopedPointer<QObject> object(component.create());
        auto* editor = qobject_cast<QQuickItem*>(object.data());
        QVERIFY2(editor, qPrintable(component.errorString()));
        auto* target = editor->property("textDocument").value<QQuickTextDocument*>();
        edi_app::AssistantMarkdown shown(editor);
        shown.setEditor(editor);
        shown.setDocument(target);
        shown.setMarkdown(markdown);
        QElapsedTimer clock;
        clock.start();
        shown.setSource(source);
        QVERIFY(target->textDocument()->size().height() > 0);
        QVERIFY2(clock.elapsed() < 3000, qPrintable(QString::number(clock.elapsed())));
        QCOMPARE(target->textDocument()->toPlainText(), source);
        QCOMPARE(shown.selectedSource(3, 40), source.mid(3, 37));
        QCOMPARE(target->textDocument()->defaultTextOption().wrapMode() == QTextOption::WrapAnywhere, anywhere);
        // The next message in the same row has its words whole again, and the one before is not laid out for it once more.
        clock.restart();
        shown.setSource("Short words");
        QVERIFY(target->textDocument()->size().height() > 0);
        QVERIFY2(clock.elapsed() < 3000, qPrintable(QString::number(clock.elapsed())));
        QCOMPARE(target->textDocument()->defaultTextOption().wrapMode(), QTextOption::WrapAtWordBoundaryOrAnywhere);
    }
    // Reports older conversations saved as plain text, each with every parameter's value.
    void savedFitReportIsShownAsTables_data() {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QString>("word");  // what the report calls its steps: earlier versions said Stage
        const QDir folder(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/assistant_sequence"));
        for (const auto& name : folder.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (const auto file = folder.filePath(name + "/chatgpt.json"); QFile::exists(file)) {
                QTest::newRow(qPrintable(name)) << file << QStringLiteral("Step");
                QTest::newRow(qPrintable(name + ", with stages")) << file << QStringLiteral("Stage");
            }
    }
    void savedFitReportIsShownAsTables() {
        QFETCH(QString, file);
        QFETCH(QString, word);
        QFile recorded(file);
        QVERIFY(recorded.open(QIODevice::ReadOnly));
        QString table;
        QList<QJsonValue> values{QJsonDocument::fromJson(recorded.readAll()).object()};
        while (!values.isEmpty() && table.isEmpty()) {
            const auto value = values.takeLast();
            if (value.isObject()) {
                table = value.toObject().value("report_table").toString();
                for (const auto& member : value.toObject()) values << member;
            } else if (value.isArray()) {
                for (const auto& member : value.toArray()) values << member;
            } else if (value.toString().contains("report_table")) values << QJsonDocument::fromJson(value.toString().toUtf8()).object();
        }
        if (table.isEmpty()) QSKIP("This recording keeps no report text");
        static const QRegularExpression parameters("(\nParameter \\| Start \\| Value \\| Unit \\| )(?:Stage|Step)\n"), steps("\n(?:Stage|Step)( \\| Status \\| )");
        table.replace(parameters, "\\1" + word + "\n").replace(steps, "\n" + word + "\\1");
        QVERIFY(table.contains("\nParameter | Start | Value | Unit | " + word + "\n") && table.contains("\n" + word + " | Status | "));
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import edi.app\nAssistantFitReport { width: 400 }", QUrl());
        QScopedPointer<QObject> card(component.create());
        QVERIFY2(card, qPrintable(component.errorString()));
        card->setProperty("payload", QVariantMap{{"tool", "run_fit_sequence"},
                                                 {"nativeOutcome", QVariantMap{{"status", "done"}, {"report_table", table}}}});
        const auto tables = card->property("tables").toString();
        qInfo().noquote() << tables;
        QVERIFY(tables.contains("| Step | ") && !tables.contains("| Stage"));  // today's word, whatever the report says
        QVERIFY(card->property("table").toString().isEmpty() && !card->property("linked").toBool());
        // Its stages in their order, numbered, with the final figures and what was held; no parameter's value or path.
        QStringList rows;
        for (const auto& line : tables.split('\n')) if (line.startsWith("| Step ") && !line.startsWith("| Step |")) rows << line;
        qsizetype ran = 0;
        for (const auto& line : table.split('\n')) ran += !line.startsWith(' ') && line.contains(QString::fromUtf8(" → ")) && !line.contains(" | skipped | ") && !line.startsWith(word + " | Status |");
        const auto undone = table.count("\n  Undid trial ");  // said in its stage's row, which is still one
        QCOMPARE(rows.size(), ran);
        static const QRegularExpression numbered("^\\| Step (\\d+): ");
        QCOMPARE(numbered.match(rows.first()).captured(1), QString("1"));
        QCOMPARE(numbered.match(rows.last()).captured(1).toInt(), ran);
        QVERIFY(rows.filter(QString::fromUtf8(" · retry")).isEmpty());
        QCOMPARE(rows.filter(", undone trial ").size(), undone);
        QCOMPARE(rows.filter(", held: ").size(), undone);
        // The cell's length that was held, not only that it was the cell.
        if (QByteArray(QTest::currentDataTag()) == "pd-xray-cwl_pbso4-lab") QVERIFY2(rows.first().contains(", held: c, undone trial 91.4"), qPrintable(rows.first()));
        QVERIFY(!tables.contains("| Parameter") && !QString(tables).remove("\\_").contains("_") && !tables.contains(" 0 of 0 "));
        const auto rwp = QRegularExpression(QString::fromUtf8("\\n(?:Rp|R\\(F²\\)) ([0-9.]+) %")).match(table).captured(1);
        QVERIFY2(!rwp.isEmpty() && tables.contains(rwp + " %"), qPrintable(rwp));
        QCOMPARE(tables.contains("| Held | At | Why |"), table.contains("Held by a rule | Rule"));
    }
    // A report of several datasets says first how they were fitted, then has its table, live and from a saved conversation.
    void severalDatasetsSayHowTheyWereFitted_data() {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<QString>("said");
        QTest::newRow("joint") << "joint" << "The datasets were fitted jointly: ";
        QTest::newRow("independent") << "independent" << "The datasets were fitted independently: ";
    }
    void severalDatasetsSayHowTheyWereFitted() {
        QFETCH(QString, mode);
        QFETCH(QString, said);
        edi::FitSequenceStageOutcome scales;
        scales.name = "structure.scale";
        scales.status = "accepted";
        scales.chi_square_before = 4.0;
        scales.chi_square_after = 1.5;
        scales.fits = {{.kind = "first", .chi_square = 1.5}};
        edi::FitSequenceReport report;
        report.experiments = {"bank1", "bank2"};
        report.mode = mode.toStdString();
        report.stages = {scales};
        const auto live = edi_app::FitViewModel::stagedTables(report, {});
        QVERIFY2(live.startsWith(said) && live.contains("\n\n| Step | ") && live.contains("\n| Step 1: "), qPrintable(live));
        QCOMPARE(edi_app::FitViewModel::savedTables(live, {}), live);
        // The plain text says the same, and names the two halves of a group apart, also for one dataset.
        const auto name = live.section("| Step 1: ", 1).section(" |", 0, 0);
        QVERIFY(!name.isEmpty());
        scales.part = 1;
        scales.scope = "bank1";
        report.stages = {scales, scales};
        report.stages.back().part = 2;
        const auto saved = edi_app::FitViewModel::savedTables(QString::fromStdString(edi::fit_sequence_report_text(report)), {});
        for (const auto& tables : {edi_app::FitViewModel::stagedTables(report, {}), saved})
            QVERIFY2(tables.startsWith(said) && tables.contains("| Step 1: " + name + ", part 1 |") && tables.contains("| Step 2: " + name + ", part 2 |"), qPrintable(tables));
        // One dataset has no mode to tell.
        report.experiments = {"bank1"};
        QVERIFY(edi_app::FitViewModel::stagedTables(report, {}).startsWith("| Step | "));
    }
    void closingClickNamesItsOwnSubset() {
        // The last fit begins with everything and is tried again without a width: only the second click has a subset.
        edi::FitSequenceStageOutcome outcome;
        outcome.name = "everything";
        outcome.status = "accepted";
        const std::string scale = "experiment.linked_structures[lbco].scale", y = "experiment.instrument_profile.broad_lorentz_y";
        outcome.fits = {{.kind = "first", .reason = "check_failed:width:hrpt", .chi_square = 2.0}, {.kind = "retry", .chi_square = 1.5, .held = {y}}};
        outcome.retry_removed = {y};
        outcome.subsets = {{}, {scale}};
        const auto clicks = edi_app::FitViewModel::stagedClicks(9, outcome, {});
        QCOMPARE(clicks.size(), 2);
        QCOMPARE(clicks.at(0).name, QString("Step 9: All parameters at once"));
        QCOMPARE(clicks.at(0).ended, QString("rejected: hrpt: peak width not above zero"));
        QCOMPARE(clicks.at(1).name, QString::fromUtf8("Step 9: All parameters at once · retry, Y held · scale"));
        // Weak terms it kept have a row in the report and are no step: they are named with it, and the next step follows it.
        edi::FitSequenceStageOutcome weak, last;
        weak.name = "weak_terms";
        weak.kept_weak = true;
        weak.status = last.status = "accepted";
        weak.tried = weak.accepted = {y};
        weak.chi_square_after = last.chi_square_after = 1.5;
        weak.chi_square_before = 1.75;
        weak.rwp = 0.05;
        last.name = "structure.scale";
        last.fits = {{.kind = "first", .chi_square = 1.5}};
        edi::FitSequenceReport report;
        report.stages = {outcome, weak, last};
        const auto rows = edi_app::FitViewModel::stagedTables(report, {}).split('\n').filter("| Step ").mid(1);
        QCOMPARE(rows.size(), 3);
        QVERIFY2(rows.at(1).startsWith("| Step 1: ") && rows.at(1).contains("; weak, but needed: "), qPrintable(rows.at(1)));
        QVERIFY2(rows.at(2).startsWith("| Step 2: ") && !rows.at(2).contains("weak"), qPrintable(rows.at(2)));
        const auto steps = edi::fit_steps(edi::Project(), report);
        QCOMPARE(steps.size(), std::size_t(2));
        QCOMPARE(steps.back().number, 2);
        // Two notes to a step that was taken back, then two steps the limit of fits refused: the same numbers in the card,
        // in the table and in the saved report, each note with its own comparison, and the hand-back at the first refused.
        auto other = weak;
        other.tried = {scale};
        other.chi_square_before = 1.95;
        for (auto* row : {&outcome, &weak, &other}) {
            row->status = "undone";
            row->accepted.clear();
        }
        outcome.reason = "higher_end";
        edi::FitSequenceStageOutcome refused;
        refused.name = "structure.cell";
        refused.status = "undone";
        refused.reason = "too_many_fits";
        report.stages = {outcome, weak, other, last, refused, refused};
        report.status = "handed_back";
        report.reason = "too_many_fits";
        const auto again = edi::fit_steps(edi::Project(), report);
        QCOMPARE(again.size(), std::size_t(4));
        QCOMPARE(again.back().number, 4);
        const auto text = QString::fromStdString(edi::fit_sequence_report_text(report));
        for (const auto& tables : {edi_app::FitViewModel::stagedTables(report, {}), edi_app::FitViewModel::savedTables(text, {})}) {
            const auto shown = tables.split('\n').filter("| Step ").mid(1);
            QVERIFY2(!shown.isEmpty() && shown.last().startsWith("| Step 4: "), qPrintable(tables));
            QVERIFY2(tables.contains("1.75 without") && tables.contains("1.95 without") && tables.count("weak, but needed: ") == 2, qPrintable(tables));
        }
        QCOMPARE(report.handed_back_at(), &report.stages.at(4));
        report.stages.resize(3);
        report.stages.back().reason = report.reason;
        QVERIFY(!report.handed_back_at());  // never at a note
        // With the project given back whole, no step is named.
        report.stages = {last, refused};
        QCOMPARE(report.handed_back_at(), &report.stages.at(1));
        report.project_restored = true;
        QVERIFY(!report.handed_back_at());
        // A single crystal's note has its own factor, also from the saved text.
        edi::FitSequenceReport crystal;
        crystal.family = edi::FitSequenceFamily::SingleCrystalCw;
        crystal.status = "completed";
        crystal.rp = 0.04;
        crystal.rwp = 0.05;
        crystal.stages = {last, weak};
        const auto written = QString::fromStdString(edi::fit_sequence_report_text(crystal));
        const auto powder = QString::fromStdString(edi::label("fit_result.prof_wr_factor"));
        for (const auto& tables : {edi_app::FitViewModel::stagedTables(crystal, {}), edi_app::FitViewModel::savedTables(written, {})})
            QVERIFY2(tables.contains(QString::fromUtf8("1.50 with, wR(F²) 5")) && !tables.contains(powder), qPrintable(tables));
        const auto card = edi::fit_steps(edi::Project(), crystal);
        QVERIFY(card.size() == 1 && card.front().reason.find("wR(F²) 5") != std::string::npos);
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
        for (const auto* fault : {"absent", "covered", "disabled", "late", "mute", "working", "startup-recovery", "unrelated-motion"})
            QTest::newRow(fault) << QString::fromLatin1(fault);
    }
    void shownStepFallback() {
        QFETCH(QString, fault);
        if (fault == "startup-recovery") {
            verifyStartupRecovery();
            return;
        }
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
        QVERIFY2(session, "The fallback window owns a project session");
        QVERIFY2(session->recoveryOffers().isEmpty(), "The fallback row must start without recovery offers");
        const auto closeProject = qScopeGuard([session] {
            if (!session->hasProject()) return;
            session->closeProject();
            QVERIFY2(!session->hasProject(), "Closing the row's project retires its recovery copy");
        });
        QVERIFY2((session->hasProject() || session->startUntitledProject()) && session->untitled(),
                 "The fallback actor must use untitled work without a saved fixture directory");
        auto* project = session->project();
        QVERIFY2(project, "Tool effects are counted on the original project owner");
        QVERIFY2(project->loadStructure(QUrl::fromLocalFile(QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/assistant_save_replay/lbco.cif")),
                 "The saved independent structure enables the ordinary Experiment page");
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(true);
        const auto find = [window](const QString& name) { return namedItem(window->contentItem(), name); };
        QVERIFY2(openWorkflowTab(*window, "experiment", true), "The Experiment page and its Main sidebar must open before fault setup");
        QQuickItem* target = nullptr;
        QTRY_VERIFY2_WITH_TIMEOUT(take(target, find(control)) && target->isVisible() && target->isEnabled() &&
                                      window->contentItem()->boundingRect().contains(sceneBox(*target)),
                                  "Create experiment is exposed on the selected Experiment page", 20000);
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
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
        // These effects are timed from reveal through ordinary fallback. Allow one watchdog
        // sampling interval on that wall clock, with the logged wait checked separately.
        const bool observesWatchdogFallback = fault == "late" || fault == "unrelated-motion";
        const bool waitForOwnControl = fault == "absent" || fault == "mute";
        const int firstEffectLimit =
            fault == "working" || waitForOwnControl
                ? shownItemLimit + shownObservationMargin
                : loggedWaitLimit + (observesWatchdogFallback ? shownWatchdogLook : 0);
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
        bool intactMoved = false;
        QObject observer;
        connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&](const QPointF& position) {
            pointer = position;
            if (intact && intact->isVisible() && sceneBox(*intact).contains(pointer)) intactMoved = true;
            if (lostCues != 0 || !lost || !sceneBox(*lost).contains(pointer)) return;
            ++lostCues;
            // Lose the visual target after movement starts while the underlying Save/Report action remains valid.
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
        QVERIFY2(intactMoved, "The other action still shows movement to its control");
        QCOMPARE(intactPresses, 0);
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
        QTest::addRow("assistant-file") << QStringLiteral("assistant") << QStringLiteral("file");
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
        } else if (there == QLatin1String("file")) {
            QFile file(target);
            QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::NewOnly) &&
                     file.write("the only copy\n") == 14, "The assistant's requested name holds an unrelated regular file");
        }

        // A report's first save starts from a catalogue example with no place of its own.
        const bool first = route == QLatin1String("report");
        const QString example = QStringLiteral("pd-neut-cwl_y2o3-spodi");
        const QByteArray oldSources = qgetenv("EDI_ONLINE_SOURCES");
        const auto restoreSources = qScopeGuard([&] { qputenv("EDI_ONLINE_SOURCES", oldSources); });
        QTemporaryDir source;
        if (first) {
            QVERIFY(source.isValid());
            const QString archive = source.filePath("example.zip");
            edi::write_project_archive(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_y2o3-spodi/project",
                                       archive.toStdString());
            QFile archived(archive);
            QVERIFY2(archived.open(QIODevice::ReadOnly), "The local catalogue serves the fixed project archive");
            const auto payload = archived.readAll();
            QVERIFY(!payload.isEmpty());
            const QJsonObject file{{"path", "example.zip"}, {"format", "zip"}, {"bytes", payload.size()},
                {"sha256", QString::fromLatin1(QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex())}};
            const QJsonObject entry{{"id", example}, {"kind", "project"}, {"name", "Y2O3"},
                {"files", QJsonArray{file}}};
            QFile index(source.filePath("index.json"));
            QVERIFY(index.open(QIODevice::WriteOnly));
            const auto document = QJsonDocument(QJsonObject{{"schema", "edi-data-index/1"},
                {"entries", QJsonArray{entry}}}).toJson();
            QCOMPARE(index.write(document), document.size());
            const auto cod = QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_sources/cod/")).toString();
            qputenv("EDI_ONLINE_SOURCES", ("cod=" + cod + ";easydiffraction=" +
                    QUrl::fromLocalFile(source.path()).toString() + "/").toUtf8());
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
        if (first) {
            QSignalSpy opened(session, &edi_app::Session::exampleOpenFinished);
            QVERIFY2(session->openExample(example), qPrintable(session->lastError()));
            QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 15000);
            QVERIFY2(opened.constFirst().at(1).toBool(), qPrintable(session->lastError()));
            QCOMPARE(session->openedExample(), example);
        } else {
            // The assistant suggests a place beside the open archive.
            const QString folder = places.filePath(QStringLiteral("folder"));
            const QString archive = places.filePath(QStringLiteral("open.zip"));
            QVERIFY(copyEditableProject(QDir(folder)));
            edi::write_project_archive(folder.toStdString(), archive.toStdString());
            QVERIFY2(session->openProject(QUrl::fromLocalFile(archive)), qPrintable(session->lastError()));
        }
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
        const bool regular = there == QLatin1String("file");
        if (regular) {
            QVERIFY2(QFileInfo(target).isFile() && !QFileInfo(target).isSymLink(),
                     "The assistant's automatic Save As leaves the old regular file in place");
        } else {
            QCOMPARE(QDir(target).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot),
                     QStringList{QStringLiteral("notes.txt")});
        }
        QFile file(regular ? target : notes);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("the only copy\n"));
        if (route == QLatin1String("report")) QVERIFY2(session->lastError().endsWith(QStringLiteral("Choose a new name.")), qPrintable(session->lastError()));
    }

    void aClickIntoTheChatOutlastsADialog_data() {
        QTest::addColumn<QString>("way");
        for (const char* way : {"Escape", "OK", "Cancel", "cross", "outside"}) QTest::newRow(way) << QString(way);
    }
    // A dialog gave the focus back at the end of its fade, and what was typed into the chat from then on was lost.
    void aClickIntoTheChatOutlastsADialog() {
        QFETCH(QString, way);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const auto restore = offlinePeer(QJsonArray{}, storage.filePath("instructions.txt"));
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
        const auto discardRecovery = discardUntitledRecoveryOnExit(*session);
        QVERIFY(session->hasProject() || session->startUntitledProject());
        QVERIFY(openWorkflowTab(*window, "project", true));
        auto* assistant = session->assistant();
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        const auto click = [&](const QQuickItem* item) { QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, sceneBox(*item).center().toPoint()); };
        const auto type = [&](const char* text) { for (; *text; ++text) QTest::keyClick(window, *text); };
        const auto named = [&](const char* name) { return namedItem(window->contentItem(), QString::fromLatin1(name)); };
        QQuickItem *toggle = nullptr, *message = nullptr;
        QTRY_VERIFY(take(toggle, named("assistant.toggle")) && toggle->isVisible() && toggle->isEnabled());
        click(toggle);
        const auto* popup = window->findChild<QObject*>("assistant.popup");
        QTRY_VERIFY(popup && popup->property("opened").toBool() && take(message, named("assistant.composer")) && message->isEnabled());
        toggle->forceActiveFocus();  // opened from elsewhere in the window
        QQmlComponent maker(&engine);
        // Its fade is longer than edi's own, so that the typing surely starts within it.
        maker.setData(R"(import QtQuick
import QtQuick.Controls
import edi.app
AppDialog {
    readonly property Item cross: closes
    readonly property Item ok: opened ? standardButton(Dialog.Ok) : null
    readonly property Item cancel: opened ? standardButton(Dialog.Cancel) : null
    x: 50; width: 400; height: 250; focus: true
    standardButtons: Dialog.Ok | Dialog.Cancel
    exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: 1000 } }
    Button { id: closes; onClicked: close() }
})", QUrl());
        QScopedPointer<QObject> dialog(maker.createWithInitialProperties({{"parent", QVariant::fromValue(window->contentItem())}}));
        QVERIFY2(dialog, qPrintable(maker.errorString()));
        QVERIFY(QMetaObject::invokeMethod(dialog.data(), "open"));
        QTRY_VERIFY(dialog->property("opened").toBool() && dialog->property("activeFocus").toBool());
        if (way == "Escape") QTest::keyClick(window, Qt::Key_Escape);
        else if (way == "outside") QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, QPoint(5, window->height() / 2));
        else click(dialog->property(way.toLower().toLatin1().constData()).value<QQuickItem*>());
        QTRY_VERIFY(!dialog->property("opened").toBool());
        click(message);
        QVERIFY(message->hasActiveFocus());
        type("ab");
        QVERIFY(dialog->property("visible").toBool());
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTest::qWait(50);
        type("cd");
        QCOMPARE(message->property("text").toString(), QString("abcd"));
    }
    // The chat opens by itself for an answer or a question. A cell value the user is typing then keeps the keyboard and is
    // not entered half typed; with no field in use, or opened by the user, the chat takes the keyboard.
    void chatLeavesTheKeyboard_data() {
        QTest::addColumn<bool>("asks");
        QTest::addColumn<QString>("use");
        QTest::newRow("answer, a value half typed") << false << QString("typing");
        QTest::newRow("question, a value half typed") << true << QString("typing");
        QTest::newRow("question in the open chat, a value half typed") << true << QString("open");
        QTest::newRow("question reached with Tab") << true << QString("tab");
        QTest::newRow("a field the chat comes to cover") << false << QString("covered");
        QTest::newRow("the chat hides by itself") << false << QString("hides");
        QTest::newRow("answer, no field in use") << false << QString();
        QTest::newRow("question, no field in use") << true << QString();
        QTest::newRow("opened by the user") << false << QString("user");
    }
    void chatLeavesTheKeyboard() {
        QFETCH(bool, asks);
        QFETCH(QString, use);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const QJsonArray questions{QJsonObject{{"id", "probe"}, {"header", "Probe"}, {"question", "Which probe?"}, {"isOther", true},
            {"isSecret", false}, {"options", QJsonArray{QJsonObject{{"label", "Neutrons"}, {"description", "Use neutrons."}}}}}};
        const auto restore = offlinePeer(asks ? QJsonArray{QJsonObject{{"tool", "request_user_input"}, {"arguments", QJsonObject{{"questions", questions}}}}}
                                              : QJsonArray{}, storage.filePath("instructions.txt"));
        if (!asks) qputenv("EDI_UI_TURN_END", R"({"status":"completed","error":null})");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_TURN_END"); });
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
        const auto discardRecovery = discardUntitledRecoveryOnExit(*session);
        QVERIFY(session->hasProject() || session->startUntitledProject());
        auto* project = session->project();
        QVERIFY(project->loadStructure(QUrl::fromLocalFile(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/assistant_save_replay/lbco.cif"))));
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->viewSettled(), 10000);
        QVERIFY(openWorkflowTab(*window, "structure", true));
        const auto click = [&](const QQuickItem* item) { QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, sceneBox(*item).center().toPoint()); };
        const auto type = [&](const char* text) { for (; *text; ++text) QTest::keyClick(window, *text); };
        const auto named = [&](const char* name) { return namedItem(window->contentItem(), QString::fromLatin1(name)); };
        const auto* popup = window->findChild<QObject*>("assistant.popup");
        QVERIFY(popup);
        const auto opened = [&] { return popup->property("opened").toBool(); };
        const auto inChat = [&] {
            const auto* panel = popup->property("contentItem").value<QQuickItem*>();
            return window->activeFocusItem() && panel->isAncestorOf(window->activeFocusItem());
        };
        auto* assistant = session->assistant();
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        QQuickItem *group = nullptr, *field = nullptr, *toggle = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(take(group, named("group.cell")) && group->isVisible(), 20000);
        QVERIFY(group->setProperty("collapsed", false));
        QRectF box;
        const auto still = [&] {  // the group has unfolded
            const auto last = std::exchange(box, sceneBox(*field));
            return last == box && window->contentItem()->boundingRect().contains(box);
        };
        QTRY_VERIFY(take(field, named("cell.length_a")) && field->isVisible() && field->isEnabled() && !group->property("folding").toBool() && still());
        QTRY_VERIFY(take(toggle, named("assistant.toggle")) && toggle->isVisible() && toggle->isEnabled());
        QVERIFY(!opened());
        const auto* length = project->parameterNamed("lbco.cell.length_a");
        QVERIFY(length);
        const double before = length->value();
        if (!use.isEmpty()) {
            click(field);  // it opens the value's editor, which has the keyboard
            QTRY_VERIFY(take(field, window->activeFocusItem()) && field->property("cursorPosition").isValid());
        }
        if (use == "user") {
            click(toggle);
            QTRY_VERIFY(opened());
            QTRY_VERIFY(inChat());
            return;
        }
        const bool beside = use == "tab" || use == "covered" || use == "hides";
        if (use == "open" || beside) {
            click(toggle);
            QTRY_VERIFY(opened() && inChat());
            // The open chat covers the sidebar's fields, so this one lies beside it.
            QQmlComponent text(&engine);
            text.setData("import QtQuick\nTextInput { x: 300; y: 300; z: 1000; width: 100; height: 30 }", QUrl());
            field = qobject_cast<QQuickItem*>(text.create());
            QVERIFY2(field, qPrintable(text.errorString()));
            field->setParent(window->contentItem());
            field->setParentItem(beside ? window->property("assistantCurrentPage").value<QQuickItem*>() : window->contentItem());
            const auto* panel = popup->property("contentItem").value<QQuickItem*>();
            if (beside) field->setX(field->parentItem()->mapFromScene(sceneBox(*panel).topLeft()).x() - 110);
            click(field);
            QTRY_VERIFY(field->hasActiveFocus());
        }
        if (!use.isEmpty()) {
            QVERIFY(QMetaObject::invokeMethod(field, "selectAll"));
            type("4.");
            QCOMPARE(field->property("text").toString(), QString("4."));
        }
        if (use == "covered" || use == "hides") {
            if (use == "covered") {
                window->resize(window->width() - 200, window->height());
                QTRY_VERIFY(window->property("assistantHomeFocusCovered").toBool());
            } else {
                engine.singletonInstance<QObject*>("edi.app", "Preferences")->setProperty("assistantShown", false);
                QTRY_VERIFY(!popup->property("visible").toBool());
            }
            QTest::qWait(300);
            type("1");
            QVERIFY(field->hasActiveFocus());
            QCOMPARE(field->property("text").toString(), QString("4.1"));
            return;
        }
        assistant->send("Look at the project.");
        QTRY_VERIFY2_WITH_TIMEOUT(opened(), qPrintable(assistant->lastError()), 10000);
        QQuickItem* answer = nullptr;
        if (asks) QTRY_VERIFY(take(answer, named("assistant.question.answer")) && answer->isVisible());
        QTest::qWait(300);  // the chat's own steps after it opened
        if (use.isEmpty()) {
            QVERIFY(inChat());
            return;
        }
        QCOMPARE(length->value(), before);
        type("1");
        QCOMPARE(field->property("text").toString(), QString("4.1"));
        if (use == "typing") {
            QVERIFY(!asks || answer->isVisible());
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_COMPARE(length->value(), 4.1);
            return;  // a question about the project before this change is withdrawn
        }
        if (use == "tab") {
            QQuickItem *option = nullptr, *message = nullptr;
            QVERIFY(take(option, named("assistant.question.option.0")) && take(message, named("assistant.composer")));
            toggle->forceActiveFocus(Qt::TabFocusReason);
            const auto on = [&](const QQuickItem* item) { return window->activeFocusItem() == item; };
            for (int i = 0; i < 6 && !on(option); ++i) QTest::keyClick(window, Qt::Key_Tab);
            QVERIFY(on(option));
            QTest::keyClick(window, Qt::Key_Tab);
            QVERIFY(on(answer));
            QTest::keyClick(window, Qt::Key_Tab);
            QVERIFY(on(message));
            QTest::keyClick(window, Qt::Key_Backtab, Qt::ShiftModifier);
            QVERIFY(on(answer));
            QTest::keyClick(window, Qt::Key_Backtab, Qt::ShiftModifier);
            QVERIFY(on(option));
            QTest::keyClick(window, Qt::Key_Backtab, Qt::ShiftModifier);
            QVERIFY(!on(option) && inChat());
            QCOMPARE(field->property("text").toString(), QString("4.1"));
            return;
        }
        click(answer);
        type("n");
        QCOMPARE(answer->property("text").toString(), QString("n"));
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
        QVERIFY2(endLocalPeer(), "The local ChatGPT peer must be found and ended");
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
        // 1. The transport fails with the card's text in the composer; the peer confirms the conversation, so edi's
        // automatic reopen succeeds and the notice ends with it.
        cardSending("typed before the reopen");
        QVERIFY2(endLocalPeer(), "The local ChatGPT peer must be found and ended");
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
        QVERIFY2(endLocalPeer(), "The local ChatGPT peer of the new session must be found and ended");
        QTRY_VERIFY2_WITH_TIMEOUT(!assistant->connected() && !assistant->lastError().isEmpty(), qPrintable(seen()), 10000);
        QVERIFY2(!assistant->lastError().contains(notice), qPrintable(seen()));
        // 3. Again a card's text goes to the composer, and the reopen fails while it starts (the agent can no longer be
        // launched): its reason and the notice both show.
        cardSending("typed before the failed reopen");
        qputenv("EDI_CODEX_DEVELOPMENT_EXECUTABLE", "/nonexistent/edi-ui-peer");
        QVERIFY2(endLocalPeer(), "The local ChatGPT peer must be found and ended again");
        QTRY_VERIFY2_WITH_TIMEOUT(!assistant->connected() && assistant->lastError().contains("could not reconnect") &&
                                      assistant->lastError().contains(notice),
                                  qPrintable(seen()), 10000);
    }

    // After a connection that stays lost the message box still belongs to its conversation: Quit and every hand-over
    // save the text in it there, and nowhere else. An empty box leaves the saved draft as it was.
    void lostConversationKeepsItsUnsentText_data() {
        QTest::addColumn<QString>("then");
        for (const char* row : {"quit", "quit with an empty box", "account switched", "New session", "second conversation",
                                "second program"})
            QTest::newRow(row) << QString::fromLatin1(row);
    }
    void lostConversationKeepsItsUnsentText() {
        QFETCH(QString, then);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const auto threadId = QStringLiteral("draft-%1").arg(QUuid::createUuid().toString(QUuid::Id128));
        qputenv("EDI_UI_OWNED_THREADS", "1");
        qputenv("EDI_UI_THREAD_ID", threadId.toUtf8());
        qputenv("EDI_UI_TURN_END", R"({"status":"completed","error":null})");
        const auto unset = qScopeGuard([] {
            for (const char* name : {"EDI_UI_OWNED_THREADS", "EDI_UI_THREAD_ID", "EDI_UI_TURN_END"}) qunsetenv(name);
        });
        const auto restore = offlinePeer({}, storage.filePath("peer"));
        auto engine = std::make_unique<QQmlApplicationEngine>();
        edi_app::configure_engine(*engine);  // publishes the settings path the store writes to
        // A second account of this test only, for the row that switches to it.
        edi_app::AssistantAccounts store(edi_app::settings_file_path(), edi_app::AssistantAccounts::defaultAccountsRoot());
        const auto previousActive = QSettings(edi_app::settings_file_path(), QSettings::IniFormat).value("Assistant/activeAccount");
        std::optional<edi_app::AssistantAccountRecord> other;
        const auto forget = qScopeGuard([&] {
            if (!other) return;
            store.remove(edi_app::AssistantProviderId::ChatGpt, other->id);
            (void)store.removeHome(other->home);
            QSettings settings(edi_app::settings_file_path(), QSettings::IniFormat);
            if (previousActive.isValid()) settings.setValue("Assistant/activeAccount", previousActive);
            else settings.remove("Assistant/activeAccount");
        });
        edi_app::test::assistant_defaults();
        std::unique_ptr<QObject> root;
        {
            QQmlComponent component(engine.get());
            component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
            root.reset(component.create());
            QVERIFY2(root, qPrintable(component.errorString()));
        }
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine->singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session && (session->hasProject() || session->startUntitledProject()));
        auto discard = std::make_optional(discardUntitledRecoveryOnExit(*session));
        QQuickItem* projectTab = nullptr;
        QTRY_VERIFY(take(projectTab, namedItem(window->contentItem(), "appBar.tab.project")) && projectTab->isEnabled());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, projectTab->mapToScene(projectTab->boundingRect().center()).toPoint());
        const QPointer<edi_app::AssistantViewModel> assistant(session->assistant());
        const auto shown = [&](const char* name) {
            auto* item = namedItem(window->contentItem(), name);
            return item && item->isVisible() && item->isEnabled() ? item : nullptr;
        };
        const auto savedDraft = [&](const QString& conversation) {
            const auto index = QSettings(edi_app::settings_file_path(), QSettings::IniFormat).value("Assistant/Providers/chatgpt/sessions").toByteArray();
            return QJsonDocument::fromJson(index).object().value("threads").toObject().value(conversation).toObject().value("draft").toString("no record");
        };
        if (!shown("assistant.connection")) {
            QQuickItem* toggle = nullptr;
            QTRY_VERIFY(take(toggle, namedItem(window->contentItem(), "assistant.toggle")) && toggle->isEnabled());
            QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
        }
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        QQuickItem* composer = nullptr;
        QTRY_VERIFY(take(composer, shown("assistant.composer")));
        const auto type = [&](const char* text) { QVERIFY(composer->setProperty("text", QString::fromLatin1(text))); };
        const auto boxIs = [&](const char* text) { return composer->property("text").toString() == QLatin1StringView(text); };
        type("the message sent");
        QTRY_VERIFY(shown("assistant.send"));
        QVERIFY(QMetaObject::invokeMethod(shown("assistant.send"), "clicked"));
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->state() == "idle" && boxIs(""), qPrintable(assistant->lastError()), 10000);
        QString current = threadId;
        if (then == "second conversation") {
            type("for the first");
            assistant->clearHistory();
            current += "-2";
            QTRY_VERIFY2_WITH_TIMEOUT(savedDraft(current) != "no record" && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        }
        type("typed before the loss");
        QVERIFY2(endLocalPeer(), "The local ChatGPT peer must be found and ended");
        // edi reopens a conversation with messages once by itself; this peer does not confirm it, so it stays lost.
        // The second conversation has no message yet and is not reopened.
        const auto cause = current == threadId ? "could not read the conversation" : "could not continue (crashed";
        QTRY_VERIFY2_WITH_TIMEOUT(!assistant->connected() && assistant->state() != "connecting" && assistant->lastError().contains(cause),
                                  qPrintable(assistant->lastError()), 10000);
        QVERIFY(boxIs("typed before the loss"));
        type(then == "quit with an empty box" ? "" : "typed before the loss and after it");
        if (then == "account switched") {
            other = store.create(edi_app::AssistantProviderId::ChatGpt, {});
            other->email = "other@example.invalid";
            store.save(*other);
            assistant->switchAccount("chatgpt", other->id);
            const auto accounts = assistant->accounts();
            QVERIFY2(std::any_of(accounts.cbegin(), accounts.cend(), [&](const auto& entry) { return entry.id == other->id && entry.active; }),
                     qPrintable(assistant->lastError()));
            type("for the other account");
        }
        if (then == "New session") {
            assistant->clearHistory();
            QTRY_VERIFY(boxIs(""));
            type("after New session");
        }
        if (then == "second program") {
            // Another edi with the same conversation saves its own draft.
            QSettings settings(edi_app::settings_file_path(), QSettings::IniFormat);
            const auto key = QStringLiteral("Assistant/Providers/chatgpt/sessions");
            auto index = QJsonDocument::fromJson(settings.value(key).toByteArray()).object();
            auto threads = index.value("threads").toObject();
            auto record = threads.value(threadId).toObject();
            record["draft"] = "from the second program";
            threads[threadId] = record;
            index["threads"] = threads;
            settings.setValue(key, QJsonDocument(index).toJson(QJsonDocument::Compact));
        }
        QCoreApplication::processEvents();
        discard.reset();
        root.reset();
        engine.reset();
        QVERIFY(!assistant);
        QCOMPARE(savedDraft(current), QString(then == "quit with an empty box" ? "the message sent"
                                              : then == "second program" ? "from the second program\n\ntyped before the loss and after it"
                                                                         : "typed before the loss and after it"));
        if (current != threadId) QCOMPARE(savedDraft(threadId), QString("for the first"));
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
        QVERIFY2(endLocalPeer(), "The local ChatGPT peer must be found and ended");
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
        QVERIFY2(openWorkflowTab(*window, "structure", true), "The Structure page and its Main sidebar must open before fault setup");
        QQuickItem* group = nullptr;
        QTRY_VERIFY2_WITH_TIMEOUT(take(group, find("group.cell")) && group->isVisible() &&
                                      window->contentItem()->boundingRect().contains(sceneBox(*group).topLeft()),
                                  "The cell group is exposed on the selected Structure page", 20000);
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
        const auto onEditor = [&] {
            auto* editor = find("atomSiteAdp.iso.0.popup.value");
            return editorRestored && editor && editor->isVisible() && editor->isEnabled() &&
                   sceneBox(*editor).contains(point);
        };
        int editorPresses = 0;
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
        connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&](const QPointF& position) {
            point = position;
            if (firstEffect < 0 || b->value() == adp) return;
            if (editorShown < 0 && onEditor()) editorShown = elapsed.elapsed();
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
        });
        connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&] {
            if (firstEffect < 0 || b->value() == adp) return;
            // Observe delivered presses separately from placing the fault before the cell's press.
            auto* title = heldGroup ? heldGroup->property("titleArea").value<QQuickItem*>() : nullptr;
            if (groupShown < 0 && title && title->isVisible() && sceneBox(*title).contains(point))
                groupShown = elapsed.elapsed();
            if (onEditor()) ++editorPresses;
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
        QCOMPARE(editorPresses, 0);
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

    // The user takes over with a click on another field right after a shown value is set, before
    // and after the step is counted, or takes the step back with Undo before the next: the answer
    // names every step that was done.
    void aTakenOverChainCountsItsSteps_data() {
        QTest::addColumn<int>("wait");
        for (const int wait : {0, 30, 300}) QTest::addRow("%d ms after the first value", wait) << wait;
        QTest::newRow("Undo before the second value") << -1;
    }
    void aTakenOverChainCountsItsSteps() {
        QFETCH(int, wait);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QJsonArray values{QJsonObject{{"path", "structure.cell.length_a"}, {"value", 3.9}},
                                QJsonObject{{"path", "structure.atom_sites[La].adp_iso"}, {"value", 0.7}}};
        QPointer<edi_app::ParameterItem> a, b;
        double a_before = 0, b_before = 0;
        int done = -1;
        bool clicked = false;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            a = model->parameterNamed("lbco.cell.length_a");
            b = model->parameterNamed("lbco.atom_site.La.adp_iso");
            QVERIFY(a && b);
            a_before = a->value();
            b_before = b->value();
            // The next press of the assistant is for the second value, so the first is done and
            // counted.
            connect(session.assistant(), &edi_app::AssistantViewModel::actionPointerPressed,
                    &observer, [&, view = &window] {
                        if (wait >= 0 || clicked || !a || a->value() == a_before) return;
                        clicked = true;
                        QTimer::singleShot(0, &observer, [view] {
                            if (auto* undo = namedItem(view->contentItem(), "appBar.button.undo"))
                                QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier,
                                                  sceneBox(*undo).center().toPoint());
                        });
                    });
            connect(model, &edi_app::ProjectViewModel::edited, &observer, [&, view = &window] {
                if (wait < 0 || clicked || !a || a->value() == a_before) return;
                clicked = true;
                QTimer::singleShot(wait, &observer, [view] {
                    if (auto* field = namedItem(view->contentItem(), "cell.length_b"))
                        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneBox(*field).center().toPoint());
                });
            });
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session&) {
            QVERIFY(a && b);
            done = (a->value() != a_before) + (b->value() != b_before);
        };
        QList<QJsonObject> answers;
        toolAnswers(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project"), storage.filePath("receipt"),
                    {QJsonObject{{"tool", "set_parameters"}, {"arguments", QJsonObject{{"values", values}}}}}, true, answers, watch, settled);
        if (QTest::currentTestFailed()) return;
        QVERIFY2(clicked, "The user clicked in time");
        QCOMPARE(done, wait < 0 ? 0 : 1);  // the click ended the chain
        QCOMPARE(answers.size(), 1);
        const auto answer = answers.front().contains("steps_completed") ? answers.front() : answers.front().value("result").toObject();
        QVERIFY2(answer.value("steps_completed").toInt(-1) == 1,
                 qPrintable(QString::number(done) + " done, " +
                            QJsonDocument(answers.front()).toJson(QJsonDocument::Compact)));
        // First, so that a long reason cannot cut it off.
        QVERIFY2(answer.value("message").toString().startsWith(
                     "The user may have taken the last step back: read the present value"),
                 qPrintable(answer.value("message").toString()));
    }

    // The Free title's menu can take its time to appear on a busy computer: its choice is waited for, then clicked.
    void aSlowFreeMenuIsWaitedFor() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        // The whole background, every point fixed: one choice in the menu frees it.
        const auto project = storage.filePath("project");
        auto source = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        for (edi::NamedSlot& slot : edi::named_slots(source)) slot.parameter->free = false;
        edi::save_project_as(source, project.toStdString());
        QJsonArray flags;
        for (const auto& entry : edi::parameter_entries(source))
            if (entry.path.find(".background[") != std::string::npos)
                flags << QJsonObject{{"path", QString::fromStdString(entry.path)}, {"free", true}};
        QVERIFY(flags.size() > 1);
        int freed = 0, clicked = 0;
        bool early = false;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            QQuickItem *tab = nullptr, *table = nullptr, *header = nullptr;
            QTRY_VERIFY(take(tab, namedItem(window.contentItem(), "appBar.tab.analysis")) && tab->isEnabled());
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, sceneBox(*tab).center().toPoint());
            QTRY_VERIFY(take(table, namedItem(window.contentItem(), "parameters.list")) && table->isVisible() &&
                        take(header, namedItem(window.contentItem(), "parameters.freeHeader")));
            auto* filter = qobject_cast<edi_app::ParameterFilterModel*>(table->property("sourceModel").value<QObject*>());
            QVERIFY(filter);
            const edi_app::ParameterItem* point = nullptr;
            for (int row = 0; row < filter->rowCount() && !point; ++row)
                if (const auto* item = filter->parameterAt(row); item && item->path().contains(".background[")) point = item;
            QVERIFY(point);
            filter->setCategoryFilter(filter->categoryFor(point));
            QCOMPARE(filter->rowCount(), static_cast<int>(flags.size()));
            auto* menu = header->property("menu").value<QObject*>();
            auto* content = menu ? menu->property("contentItem").value<QQuickItem*>() : nullptr;
            auto* choice = content ? namedItem(content, "parameters.freeHeader.free") : nullptr;
            QVERIFY(choice);
            content->setOpacity(0);
            auto* look = new QTimer(&observer);
            look->setInterval(20);
            connect(look, &QTimer::timeout, &observer, [&, look, menu, content, model = session.project()] {
                if (!menu->property("visible").toBool()) return;
                look->stop();
                QTimer::singleShot(1500, &observer, [&, content, model] {
                    early = std::ranges::any_of(edi::named_slots(*model->assistantProject()), [](const auto& slot) { return slot.parameter->free.get(); });
                    content->setOpacity(1);
                });
            });
            look->start();
            connect(session.assistant(), &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&, choice, content] {
                clicked += content->opacity() > 0 && choice->isVisible() && choice->property("pressed").toBool();
            });
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            for (const auto& slot : edi::named_slots(*session.project()->assistantProject())) freed += slot.parameter->free.get();
        };
        QList<QJsonObject> out;
        toolAnswers(project, storage.filePath("slow"), {QJsonObject{{"tool", "set_free"}, {"arguments", QJsonObject{{"flags", flags}}}}},
                    true, out, watch, settled);
        if (QTest::currentTestFailed()) return;
        QVERIFY2(!early, "Nothing is freed before the menu can be seen");
        QCOMPARE(clicked, 1);
        QCOMPARE(freed, static_cast<int>(flags.size()));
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
        // What the user types in the shown search: "click" after a click into it as soon as the list is seen, "opening" once
        // it has the focus, "shown" once the name is typed there. "there", "shorter" and "other": an input aid writes it,
        // without a key, as the list opens or once the name is typed there, and the alias was there before.
        QTest::addColumn<QString>("when");
        QTest::addColumn<QList<int>>("keys");
        QTest::newRow("background-position-button") << false << QString() << QList<int>{};
        QTest::newRow("keyed-atom-alias") << true << QString() << QList<int>{};
        QTest::newRow("letter as the list opens") << true << QString("opening") << QList<int>{Qt::Key_X};
        QTest::newRow("letter typed and deleted") << true << QString("opening") << QList<int>{Qt::Key_X, Qt::Key_Backspace};
        QTest::newRow("click and letter") << true << QString("click") << QList<int>{Qt::Key_X};
        QTest::newRow("letter of an input aid, an alias that was there") << true << QString("there") << QList<int>{Qt::Key_X};
        QTest::newRow("name shortened by an input aid") << true << QString("shorter") << QList<int>{Qt::Key_Backspace};
        QTest::newRow("name replaced by an input aid") << true << QString("other") << QList<int>{Qt::Key_X};
        QTest::newRow("letter in another alias's list") << true << QString("another") << QList<int>{Qt::Key_X};
        QTest::newRow("letter in the shown search") << true << QString("shown") << QList<int>{Qt::Key_X};
        QTest::newRow("backspace in the shown search") << true << QString("shown") << QList<int>{Qt::Key_Backspace};
    }
    void keyedAliasAndBackgroundNamingShown() {
        QFETCH(bool, alias);
        QFETCH(QString, when);
        QFETCH(QList<int>, keys);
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
        const bool aid = when == "there" || when == "shorter" || when == "other", named = when == "shown" || when == "shorter" || when == "other";
        qputenv("EDI_UI_TOOL", aid ? "edit_relation" : alias ? "add_relations" : "edit_background");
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
        const auto discardRecovery = discardUntitledRecoveryOnExit(*session);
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
        if (aid || when == "another") {
            project->analysis()->aliases()->append();
            QVERIFY(project->analysis()->aliases()->setText(0, "id", aid ? "la_adp" : "users"));
            QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->viewSettled(), 10000);
        }
        const QJsonObject arguments = aid
            ? QJsonObject{{"purpose", "Point the alias at the La isotropic displacement"}, {"operation", "alias_target"}, {"id", "la_adp"}, {"value", path}}
            : alias ? QJsonObject{{"purpose", "Alias the La isotropic displacement"},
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
        QPointer<QQuickItem> userSearch;
        QString userText, targetBefore;
        connect(&searchObserver, &QTimer::timeout, &observer, [&] {
            const bool click = when == "click";
            auto* field = window->activeFocusItem();
            if (when.isEmpty() || userSearch) return;
            if (when == "another") {  // the user opens the first alias's list once the assistant has added its own row
                auto* combo = project->assistantProject()->aliases.size() == 2 ? find("alias.parameter.0") : nullptr;
                auto* popup = combo ? combo->property("popup").value<QObject*>() : nullptr;
                if (!popup) return;
                if (!popup->property("visible").toBool()) { QMetaObject::invokeMethod(popup, "open"); return; }
                auto* list = popup->property("contentItem").value<QQuickItem*>();
                if (!field || !list->isAncestorOf(field)) return;
            }
            if (click) {
                auto* combo = find("alias.parameter.0");
                auto* list = combo ? combo->property("popup").value<QObject*>()->property("contentItem").value<QQuickItem*>() : nullptr;
                auto* header = list && list->isVisible() ? list->property("headerItem").value<QQuickItem*>() : nullptr;
                field = header ? header->findChild<QQuickItem*>("comboBox.search") : nullptr;
            }
            if (!field || field->objectName() != QLatin1String("comboBox.search") ||
                named == field->property("text").toString().isEmpty()) return;
            userSearch = field;
            targetBefore = QString::fromStdString(project->assistantProject()->aliases.front()->parameter_unique_name.value());
            if (click) QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, field->mapToScene(QPointF(field->width() / 2, field->height() / 2)).toPoint());
            // Straight to the window: the turn may end meanwhile, and the chat it then opens takes the focus.
            if (aid) field->setProperty("text", when == "shorter" ? uniqueName.chopped(1) : QString("x"));
            else for (const int key : keys) {
                const QString text = key == Qt::Key_X ? QString("x") : QString();
                QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, text), release(QEvent::KeyRelease, key, Qt::NoModifier, text);
                QCoreApplication::sendEvent(window, &press);
                QCoreApplication::sendEvent(window, &release);
            }
            userText = userSearch ? userSearch->property("text").toString() : QString("the search is gone");
        });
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
        if (!when.isEmpty()) {
            const QString expected = when == "shown" || when == "shorter" ? (keys.front() == Qt::Key_X ? uniqueName + "x" : uniqueName.chopped(1))
                                                     : keys.size() == 1 ? QString("x") : QString();
            const auto& aliases = project->assistantProject()->aliases;
            QCOMPARE(aliases.size(), std::size_t(when == "another" ? 2 : 1));
            // The user is in another alias's list: the assistant's own row still gets its parameter.
            if (when == "another") QCOMPARE(QString::fromStdString(aliases[1]->parameter_unique_name.value()), uniqueName);
            QCOMPARE(QString::fromStdString(aliases[0]->parameter_unique_name.value()), targetBefore);
            QVERIFY(targetBefore != uniqueName);
            QCOMPARE(userText, expected);
            QVERIFY(userSearch && userSearch->isVisible());
            QCOMPARE(userSearch->property("text").toString(), expected);
            QVERIFY(!selectedEntryPressed);
        } else if (alias) {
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
    // The user types in the list of parameters the assistant opened for an alias: the assistant's request ends there, says
    // why, and leaves the text and the row as they are.
    void typingInTheAliasListEndsTheRequest_data() {
        // "letter": a key once the search has the focus; "aid": text without a key; "named": a key after the assistant's own text.
        QTest::addColumn<QString>("typing");
        QTest::newRow("a letter") << QString("letter");
        QTest::newRow("an input aid") << QString("aid");
        QTest::newRow("after the name") << QString("named");
    }
    void typingInTheAliasListEndsTheRequest() {
        QFETCH(QString, typing);
        const QString la = "structure.atom_sites[La].adp_iso", ba = "structure.atom_sites[Ba].adp_iso", wanted = "lbco.atom_site.La.adp_iso";
        const QJsonObject relations{{"purpose", "Tie the mixed site"},
            {"aliases", QJsonArray{QJsonObject{{"id", "la_adp"}, {"path", la}}, QJsonObject{{"id", "ba_adp"}, {"path", ba}}}},
            {"constraints", QJsonArray{QJsonObject{{"id", "tie"}, {"expression", "ba_adp = la_adp"}, {"enabled", true}}}}};
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        QPointer<QQuickItem> search;
        QString expected, before;
        const auto watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* look = new QTimer(&window);
            connect(look, &QTimer::timeout, &window, [&, look] {
                auto* combo = namedItem(window.contentItem(), "alias.parameter.0");
                auto* popup = combo ? combo->property("popup").value<QObject*>() : nullptr;
                auto* list = popup && popup->property("visible").toBool() ? popup->property("contentItem").value<QQuickItem*>() : nullptr;
                auto* field = window.activeFocusItem();
                if (!list || !field || !list->isAncestorOf(field) || field->objectName() != QLatin1String("comboBox.search")) return;
                const QString text = field->property("text").toString();
                if (text != (typing == "named" ? wanted : QString())) return;
                look->stop();
                search = field;
                expected = text + "x";
                before = QString::fromStdString(session.project()->assistantProject()->aliases.front()->parameter_unique_name.value());
                if (typing == "aid") {
                    field->setProperty("text", expected);
                    return;
                }
                QKeyEvent press(QEvent::KeyPress, Qt::Key_X, Qt::NoModifier, "x"), release(QEvent::KeyRelease, Qt::Key_X, Qt::NoModifier, "x");
                QCoreApplication::sendEvent(&window, &press);
                QCoreApplication::sendEvent(&window, &release);
            });
            look->start(10);
        };
        const auto settled = [&](QQuickWindow&, edi_app::Session& session) {
            const auto& project = *session.project()->assistantProject();
            QVERIFY2(!expected.isEmpty(), "The user typed in the open list");
            QVERIFY2(search && search->isVisible(), "The list stays open");
            QCOMPARE(search->property("text").toString(), expected);
            QVERIFY(project.constraints.empty());
            QCOMPARE(project.aliases.size(), std::size_t(1));
            QVERIFY(before != wanted);
            QCOMPARE(QString::fromStdString(project.aliases.front()->parameter_unique_name.value()), before);
        };
        QList<QJsonObject> answers;
        toolAnswers(untied_lbco(), storage.filePath("typing"), {QJsonObject{{"tool", "add_relations"}, {"arguments", relations}}}, true, answers,
                    watch, settled);
        if (QTest::currentTestFailed()) return;
        const auto answer = answers.constFirst();
        QCOMPARE(answer.value("complete"), QJsonValue(false));
        QCOMPARE(answer.value("status").toString(), QString("partial"));
        // Once that an Undo may follow, then why it ended, and the two steps that were done: the
        // row added and named.
        QCOMPARE(
            answer.value("message").toString(),
            QString(
                "The user may have taken the last step back: read the present value before saying "
                "what was kept. The request ended because the row of alias la_adp is in use. The "
                "row stays and still points at %1.")
                .arg(before));
        QCOMPARE(answer.value("steps_completed").toInt(), 2);
    }
    // The measured HRPT pattern lets the shared displacement improve the fit. Replay its relation on the Constraints
    // page with Show actions, or keep it through the ordinary sequence. The loading sample exercises the hand-back.
    void sequenceRelationAddedOnConstraintsPage_data() {
        QTest::addColumn<bool>("show");
        QTest::addColumn<bool>("handBack");
        QTest::newRow("shown") << true << false;
        QTest::newRow("ordinary") << false << false;
        QTest::newRow("handed-back-stage") << true << true;
    }
    void sequenceRelationAddedOnConstraintsPage() {
        QFETCH(bool, show);
        QFETCH(bool, handBack);
        QTemporaryDir storage;
        QVERIFY2(storage.isValid(), "Keep the tool answer for this input and sequence");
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
        const auto discardRecovery = discardUntitledRecoveryOnExit(*session);
        if (handBack) {
            if (!session->hasProject()) QVERIFY(session->startUntitledProject());
            auto* tiny = session->project();
            QVERIFY(tiny->loadStructure(QUrl::fromLocalFile(EDI_SOURCE_DIR "/tests/fixtures/assistant_save_replay/lbco.cif")));
            tiny->createExperiment();
            QTRY_VERIFY(tiny->currentExperiment());
            QVERIFY(wait_for_load_answered(*tiny, tiny->loadDataInto(tiny->currentExperiment(),
                QUrl::fromLocalFile(EDI_SOURCE_DIR "/tests/fixtures/plain_data/cwl/three_columns/pattern.xye"))));
        } else {
            QVERIFY2(session->openProject(QUrl::fromLocalFile(untied_lbco())), qPrintable(session->lastError()));
        }
        auto* project = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->viewSettled(), 30000);
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(show);
        auto& live = *project->assistantProject();
        QVERIFY2(live.aliases.empty() && live.constraints.empty(), "The fixture starts without a mixed-site relation");
        const auto before = stagedState(live);
        const auto& pattern = live.experiment().data;
        if (!pattern) QFAIL("The selected pattern must be loaded before running the displacement stage");
        const auto measured = pattern->intensity_meas.get().size();
        QVERIFY2(handBack ? measured == 3 : measured > 3, "The loading sample and measured HRPT pattern are distinct inputs");
        const QJsonArray subset{"structure.atom_sites[La].adp_iso", "structure.atom_sites[Ba].adp_iso"};
        const QJsonObject sequence{{"purpose", "Run Auto fit on the mixed site"},
                                  {"givens", QJsonObject{{"subset", subset}}}};
        const bool replayRelation = show && !handBack;
        QJsonObject batch;
        // Keep the accepted relation replay independent of the assistant's ordinary sequence route.
        edi::FitSequenceOptions options;
        options.subset = {"structure.atom_sites[La].adp_iso", "structure.atom_sites[Ba].adp_iso"};
        edi::Project copy = live;
        edi::FitSequenceRun run(copy, options);
        while (!run.finished() && run.next_stage() < run.plan().stages.size()) run.run_stage(copy, run.next_stage());
        const auto& stages = run.report().stages;
        const auto adp = std::ranges::find_if(stages, [](const auto& stage) { return stage.name == "structure.displacements" || stage.name == "first_fit"; });
        QVERIFY2(adp != stages.end() && !adp->tried.empty(), "The selected mixed-site displacement stage must try a fit");
        if (handBack) {
            // ADR-0124 distinguishes an undone stage from a run that gives the project back.
            QVERIFY2(adp->status == "undone", adp->status.c_str());
            QVERIFY2(adp->accepted.empty() && run.report().relations_added.empty() && run.accepted().aliases.empty() &&
                         run.accepted().constraints.empty(),
                     "An undone stage keeps neither fitted directions nor its provisional tie");
            const auto& finished = run.finish(copy);
            QVERIFY2(finished.status == "handed_back" && finished.project_restored,
                     "A whole run that keeps nothing hands the project back");
            QVERIFY2(stagedState(copy) == before, "The core hand-back preserves the starting values, free marks and relations");
        } else {
            QCOMPARE(adp->status, std::string("accepted"));
            QVERIFY2(adp->chi_square_after < adp->chi_square_before && hasMixedSiteTie(run.accepted()),
                     "The measured pattern improves and keeps the original mixed-site ADP tie");
            QCOMPARE(run.report().relations_added.size(), std::size_t(1));
            batch = edi_app::assistant_sequence_relations(run.accepted(), live);
            QCOMPARE(batch.value("aliases").toArray().size(), qsizetype(2));
            const auto constraints = batch.value("constraints").toArray();
            QCOMPARE(constraints.size(), qsizetype(1));
            QCOMPARE(constraints.at(0).toObject().value("expression").toString(),
                     QString::fromStdString(run.report().relations_added.front()));
        }
        QCOMPARE(stagedState(live), before);
        const QString receipt = storage.filePath("mixed-site");
        const auto peer = offlinePeer(QJsonArray{QJsonObject{{"tool", replayRelation ? "add_relations" : "run_fit_sequence"},
                                                            {"arguments", replayRelation ? batch : sequence}}}, receipt);
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unsetResults = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected(), qPrintable(assistant->lastError()), 10000);
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        QPointF pointer;
        int presses = 0;
        bool appendPressed = false, fittedWithTie = false;
        QObject observer;
        connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&](const QPointF& point) { pointer = point; });
        connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&] {
            ++presses;
            auto* button = namedItem(window->contentItem(), "constraints.append");
            if (button && button->isVisible() &&
                QLineF(pointer, button->mapToScene(QPointF(button->width() / 2, button->height() / 2))).length() < 1)
                appendPressed = true;
        });
        connect(project->fit(), &edi_app::FitViewModel::runningChanged, &observer, [&] {
            if (project->fit()->running() && hasMixedSiteTie(live)) fittedWithTie = true;
        });
        assistant->send(replayRelation ? "Add the relation Auto fit tied." : "Run Auto fit on the mixed site.");
        const auto answers = [&] { return fileText(receipt + ".results").split('\n', Qt::SkipEmptyParts); };
        QTRY_COMPARE_WITH_TIMEOUT(answers().size(), 1, 120000);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!project->fitHoldsProject() && !project->calculating(), 30000);
        const auto answer = QJsonDocument::fromJson(answers().front().toUtf8()).object();
        const auto report = answer.value("report").toObject();
        if (handBack) {
            QVERIFY2(appendPressed && fittedWithTie, "The real Constraints page supplied the tie to the trial fit");
            QVERIFY2(report.value("status").toString() == "handed_back", QJsonDocument(answer).toJson().constData());
            QVERIFY2(report.value("project_restored").toBool() && !answer.value("adopted").toBool(),
                     "The unsuccessful displacement trial must leave the starting project in place");
            QVERIFY2(live.aliases.empty() && live.constraints.empty(), "Hand-back takes the shown aliases and constraint back");
            QVERIFY2(stagedState(live) == before, "Hand-back restores the starting values, free marks and relations");
            QCOMPARE(project->fit()->status(), QString("Failed"));
        } else if (replayRelation) {
            QCOMPARE(answer.value("status").toString(), QString("edited"));
            QVERIFY2(hasMixedSiteTie(live), "The shown relation editor must keep the actual mixed-site tie");
            QVERIFY2(appendPressed, qPrintable(assistant->lastError()));
            auto* list = namedItem(window->contentItem(), "constraints.list");
            QVERIFY(list && list->isVisible());
        } else {
            QCOMPARE(presses, 0);
            QCOMPARE(report.value("status").toString(), QString("completed"));
            QVERIFY2(answer.value("adopted").toBool() && hasMixedSiteTie(live),
                     "The ordinary sequence adopts and retains the measured pattern's mixed-site tie");
        }
        assistant->clearHistory();
    }
    // The user works in the search of an alias a shown Auto fit adds, once its name is typed there: the fit waits there,
    // changes nothing, and goes on with the same step when the list is closed. Stop ends each row once it has.
    void userTypesInAShownFitsAlias_data() {
        QTest::addColumn<int>("key");  // 0: a click, -1: an input aid's text, without a key
        QTest::newRow("key") << int(Qt::Key_Backspace);
        QTest::newRow("click") << 0;
        QTest::newRow("input aid") << -1;
        QTest::newRow("input aid before the assistant wrote") << -2;
    }
    void userTypesInAShownFitsAlias() {
        QFETCH(int, key);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        QObject observer;
        QPointer<QQuickItem> search;
        QElapsedTimer since;
        QString name, text, kept, found, then;  // the search as the user left it, and the aliases then and 3 s later
        bool left = false, plays = false;
        const auto aliases = [](const edi::Project& model) {
            QStringList rows;
            for (const auto& row : model.aliases)
                rows << QString::fromStdString(std::string(row->id.value()) + " " + std::string(row->parameter_unique_name.value()));
            return rows.join(", ");
        };
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* sample = new QTimer(&observer);
            connect(sample, &QTimer::timeout, &observer, [&, sample, root = &window, project = session.project(), assistant = session.assistant()] {
                auto* field = root->activeFocusItem();
                const bool searches = field && field->objectName() == QLatin1String("comboBox.search");
                if (left) {
                    if (const auto query = searches ? field->property("text").toString() : QString(); key == -2 && !query.isEmpty() && query != text) name = query;
                    if (name.isEmpty()) return;
                    then = aliases(*project->assistantProject());
                    if (!then.endsWith(" " + name)) return;
                    plays = project->fitHoldsProject();
                    sample->stop();
                    assistant->cancel();
                } else if (since.isValid()) {
                    if (since.elapsed() < 3000) return;
                    kept = search && search->isVisible() ? search->property("text").toString() : QString("the search is gone");
                    found += " | " + aliases(*project->assistantProject());
                    left = true;
                    if (kept != text) { sample->stop(); assistant->cancel(); return; }
                    QTest::keyClick(root, Qt::Key_Escape);
                } else if (searches && field->property("text").toString().isEmpty() == (key == -2) &&
                           (key != -2 || !project->assistantProject()->aliases.empty())) {
                    search = field;
                    name = field->property("text").toString();
                    found = aliases(*project->assistantProject());
                    text = key == -2 ? QString("x") : key == 0 ? name : name.chopped(1);
                    since.start();
                    if (key > 0) QTest::keyClick(root, Qt::Key(key));
                    else if (key == 0) QTest::mouseClick(root, Qt::LeftButton, Qt::NoModifier, sceneBox(*field).center().toPoint());
                    else field->setProperty("text", text);
                }
            });
            sample->start(5);
        };
        QList<QJsonObject> out;
        toolAnswers(untied_lbco(), storage.filePath("fit"),
                    {QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}},
                    true, out, watch, {}, 120000, {"idle", "ready", "cancelled", "failed"});
        if (QTest::currentTestFailed()) return;
        QVERIFY(!text.isEmpty());
        QCOMPARE(kept, text);
        const auto states = found.split(" | ");
        QCOMPARE(states.size(), 2);
        QCOMPARE(states[1], states[0]);  // nothing changed and nothing went back while the user was there
        QVERIFY2(then.endsWith(" " + name) && plays, qPrintable(then));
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
        const auto discardRecovery = discardUntitledRecoveryOnExit(*session);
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
        const auto hits = [&](QQuickItem* item) {
            return item && item->isVisible() && sceneBox(*item).contains(pointer);
        };
        connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&](const QPointF& point) {
            pointer = point;
            if (observed.contains("load-data") && !observed.contains("local-files") &&
                hits(find("experiments.load.dataFiles"))) observed << "local-files";
        });
        connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&] {
            auto* title = qobject_cast<QQuickItem*>(group->property("titleArea").value<QObject*>());
            if (hits(title)) observed << "unfold";
            else if (hits(find("experiments.loadData.0"))) observed << "load-data";
            else if (hits(find("experiments.load.dataFiles"))) observed << "local-files-press";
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
        bool fileCued = false, filePressed = false;
        QPointF pointer;
        QObject observer;
        const auto pointsToFile = [&] {
            auto* entry = namedItem(window->contentItem(), "structures.load.file");
            if (!entry) entry = root->findChild<QQuickItem*>("structures.load.file");
            return entry && entry->isVisible() && entry->mapRectToScene(entry->boundingRect()).contains(pointer);
        };
        connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&](const QPointF& point) {
            pointer = point;
            fileCued |= pointsToFile();
        });
        connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&] {
            filePressed |= pointsToFile();
        });
        const auto loaded = [&] { return project->assistantProject()->structures.size() == before + 1; };
        assistant->send("Load the attached structure.");
        QTRY_VERIFY2_WITH_TIMEOUT(loaded(), qPrintable(assistant->lastError()), 20000);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        QVERIFY2(fileCued, "Show actions must point to the chooser for an attached structure");
        QVERIFY2(!filePressed, "An attached structure uses the file cue without pressing the chooser");
        assistant->clearHistory();
    }
    // With Show actions on, the experiment is made by the Create experiment window (ADR-0149), whatever type was last
    // chosen there. The project ends as with Show actions off, and the window is closed.
    void aShownExperimentIsMadeAsAnOrdinaryOne_data() {
        QTest::addColumn<bool>("setUp");
        QTest::addColumn<bool>("open");  // whether a project is open before
        QTest::addColumn<QString>("beam");
        QTest::addColumn<QString>("probe");
        QTest::newRow("set-up") << true << true << "constant wavelength" << "neutron";
        QTest::newRow("set-up after time-of-flight") << true << true << "time-of-flight" << "neutron";
        QTest::newRow("set-up after X-rays") << true << true << "constant wavelength" << "xray";
        QTest::newRow("experiment") << false << true << "constant wavelength" << "neutron";
        QTest::newRow("time-of-flight experiment") << false << true << "time-of-flight" << "neutron";
        QTest::newRow("X-ray experiment") << false << true << "constant wavelength" << "xray";
        QTest::newRow("set-up after a single crystal") << true << true << "single crystal" << "neutron";
        QTest::newRow("set-up with no project open") << true << false << "constant wavelength" << "neutron";
        QTest::newRow("single crystal experiment") << false << true << "single crystal" << "neutron";
    }
    void aShownExperimentIsMadeAsAnOrdinaryOne() {
        QFETCH(bool, setUp);
        QFETCH(bool, open);
        QFETCH(QString, beam);
        QFETCH(QString, probe);
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unrecorded = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const auto fixtures = QString::fromUtf8(EDI_SOURCE_DIR) + "/tests/fixtures/";
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        edi_app::RunLog log({storage.path(), {}, 3, 5'000'000, false});
        auto* previous = edi_app::RunLog::instance();
        edi_app::RunLog::install(&log);
        const auto restoreLog = qScopeGuard([&] { edi_app::RunLog::install(previous); });
        QVERIFY(log.start({}));
        log.setLevel("Info");
        const auto made = [&](bool shown, QString& text) {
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
            const auto discardRecovery = discardUntitledRecoveryOnExit(*session);
            if (session->hasProject()) session->closeProject();
            if (open) QVERIFY(session->startUntitledProject());
            else {
                // The Project page as Start opens it, with its Create form and no project.
                auto* start = namedItem(window->contentItem(), "home.start");
                QVERIFY(start);
                QVERIFY(QMetaObject::invokeMethod(start, "clicked"));
                QTRY_VERIFY(namedItem(window->contentItem(), "group.getStarted"));
                QVERIFY(!session->project());
            }
            auto* project = session->project();
            const bool crystal = beam == "single crystal";  // of a constant wavelength
            if (open) {
                QVERIFY(project->setNewExperimentType(crystal ? "sampleForm" : "beamMode", beam));
                QVERIFY(project->setNewExperimentType("radiationProbe", probe));
            }
            const auto structure = fixtures + "assistant_save_replay/lbco.cif";
            if (!setUp) QVERIFY(project->loadStructure(QUrl::fromLocalFile(structure)));
            auto* assistant = session->assistant();
            assistant->setActionWindow(window);
            assistant->setShowActions(shown);
            const auto token = assistant->beginFileSelection();
            QVERIFY2(!token.isEmpty(), qPrintable(assistant->lastError()));
            QVERIFY2(assistant->addSelectedFiles(token, {QUrl::fromLocalFile(structure),
                         QUrl::fromLocalFile(fixtures + "background_estimate/meas-lbco-hrpt.xye")}), qPrintable(assistant->lastError()));
            QCOMPARE(assistant->selectedFiles()->rowCount(), 2);
            const QJsonObject recipe{{"project_name", "lbco"}, {"description", ""}, {"experiment_name", "hrpt"},
                {"sample_form", "powder"}, {"beam_mode", "constant wavelength"}, {"radiation_probe", "neutron"},
                {"scattering_type", "bragg"}, {"peak_profile", "cwl_pseudo_voigt"}, {"wavelength", 1.494}, {"zero_offset", 0.1},
                {"phase_scale", 2}, {"exclusions", QJsonArray{}}, {"initial_parameters", QJsonArray{}}};
            const QJsonObject mapped{{"name", "lbco"}, {"space_group", QJsonObject{{"name_h_m", "P m -3 m"}, {"coord_system_code", ""}}},
                {"cell", QJsonObject{{"length_a", 3.88}, {"length_b", 3.88}, {"length_c", 3.88},
                                     {"angle_alpha", 90}, {"angle_beta", 90}, {"angle_gamma", 90}}},
                {"atom_sites", QJsonArray{QJsonObject{{"id", "Co"}, {"type_symbol", "Co"}, {"fract_x", 0.5}, {"fract_y", 0.5},
                                                     {"fract_z", 0.5}, {"occupancy", 1}}}},
                {"atom_site_adps", QJsonArray{QJsonObject{{"id", "Co"}, {"adp_type", "Biso"}, {"adp_iso", 0.4}}}}};
            QJsonObject arguments{{"purpose", "Set up the attached data"}};
            if (setUp) {
                arguments["mapped_structure"] = mapped;
                arguments["data_file_id"] = assistant->selectedFiles()->text(1, "id");
                arguments["recipe"] = recipe;
            }
            QTemporaryDir answers;
            QVERIFY(answers.isValid());
            const auto receipt = answers.filePath("receipt");
            const auto restore = offlinePeer(QJsonArray{QJsonObject{
                {"tool", setUp ? "create_cwl_project" : "create_experiment"}, {"arguments", arguments}}}, receipt);
            assistant->signIn();
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
            QString entered;  // the wavelength the window shows when its Create is pressed
            QObject observer;
            const auto observe = [&] {
                if (session->project()) connect(session->project(), &edi_app::ProjectViewModel::newExperimentClosed, &observer, [&](bool) {
                    for (auto* field : root->findChildren<QQuickItem*>("experiments.createDialog.value.instrument.setup_wavelength"))
                        entered = field->property("text").toString();
                    if (entered.isEmpty())
                        if (auto* field = namedItem(window->contentItem(), "experiments.createDialog.value.instrument.setup_wavelength"))
                            entered = field->property("text").toString();
                });
            };
            observe();
            connect(session, &edi_app::Session::projectChanged, &observer, observe);
            assistant->send("Set up an experiment.");
            QTRY_VERIFY_WITH_TIMEOUT(!fileText(receipt + ".results").isEmpty(), 80000);
            const auto answer = fileText(receipt + ".results");
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            project = session->project();
            QVERIFY2(project, qPrintable((shown ? "shown: " : "not shown: ") + answer));
            const auto& model = *project->assistantProject();
            QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->viewSettled(), 10000);
            QVERIFY2(model.structures.size() == 1 && model.experiments.size() == 1, qPrintable(answer));
            QVERIFY2(!answer.contains("\"refused\"") && !answer.contains("unconfirmed"), qPrintable(answer));
            if (shown) {
                const auto errors = assistantErrors(log);
                QVERIFY2(errors.isEmpty(), qPrintable(errors.join('\n')));
                if (setUp) QCOMPARE(entered, QString("1.494"));
            }
            QVERIFY2(!project->newExperimentTarget(), "The Create experiment window is closed");
            for (const auto* dialog : root->findChildren<QObject*>("experiments.createDialog"))
                QTRY_VERIFY(!dialog->property("visible").toBool());
            const auto& experiment = *model.experiments.front();
            QCOMPARE(QString::fromLatin1(edi::token(experiment.effective_beam_mode())), setUp || crystal ? QString("constant wavelength") : beam);
            QCOMPARE(QString::fromLatin1(edi::token(experiment.experiment_type.effective_sample_form())),
                     crystal && !setUp ? QString("single crystal") : QString("powder"));
            QCOMPARE(QString::fromLatin1(edi::token(experiment.experiment_type.effective_radiation_probe())), setUp ? QString("neutron") : probe);
            QCOMPARE(experiment.calculation_only, !setUp);
            if (setUp) {
                QVERIFY(experiment.instrument.setup_wavelength);
                QCOMPARE(experiment.instrument.setup_wavelength->value.get(), 1.494);
            }
            text = QString::fromStdString(edi::block_edi_text(model, edi::BlockKind::STRUCTURE, model.structures.front()->name.value()) +
                                          edi::block_edi_text(model, edi::BlockKind::EXPERIMENT, experiment.name.value()));
            // An ordinary set-up reads the assistant's own copy of the file, which has another name.
            text.remove(QRegularExpression("_data_source\\.file_name [^\n]*"));
            assistant->clearHistory();
        };
        QString ordinary, shown;
        made(false, ordinary);
        if (QTest::currentTestFailed()) return;
        made(true, shown);
        if (QTest::currentTestFailed()) return;
        // For the authored cubic angles and Co occupancy, the shown editor can retain
        // an explicit decimal point on the integer. All other fields compare as written.
        const auto written = [](QString text) {
            static const QRegularExpression rightAngle(R"((?m)^(_cell\.angle_(?:alpha|beta|gamma) 90)\.$)");
            static const QRegularExpression fullOccupancy(R"((?m)^(Co Co \S+ \S+ \S+ \S+ \S+ 1)\.( \S+ Biso)$)");
            text.replace(rightAngle, QStringLiteral("\\1"));
            text.replace(fullOccupancy, QStringLiteral("\\1\\2"));
            return text.split('\n');
        };
        const auto on = written(shown), off = written(ordinary);
        QCOMPARE(on.size(), off.size());
        QStringList differences;
        for (qsizetype line = 0; line < on.size(); ++line) {
            if (on.at(line) != off.at(line))
                differences << QStringLiteral("Line %1: shown [%2], ordinary [%3]").arg(line + 1).arg(on.at(line), off.at(line));
        }
        QVERIFY2(differences.isEmpty(), qPrintable(differences.join(u'\n')));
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
        const auto discardRecovery = discardUntitledRecoveryOnExit(*session);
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
        QTest::addColumn<bool>("changed");
        QTest::newRow("shown") << true << false << true;
        QTest::newRow("ordinary") << false << false << true;
        QTest::newRow("shown-unchanged") << true << false << false;
        QTest::newRow("ordinary-unchanged") << false << false << false;
        QTest::newRow("shown-save-fails") << true << true << true;
        QTest::newRow("ordinary-save-fails") << false << true << true;
    }
    void createProjectSavesTheOpenProject() {
        QFETCH(bool, show);
        QFETCH(bool, failing);
        QFETCH(bool, changed);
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
        std::filesystem::copy(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project", saved.toStdString(),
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
        if (changed) first->setTitle("Changed before the new project");
        QTRY_COMPARE(first->modified(), changed);
        // Each page is built for one project (edi ADR-0052): the open one's are let go before the new one shows.
        const auto* const structure = [&]() -> QQuickItem* {
            const auto loaders = window->property("pageLoaders").value<QJSValue>().toVariant().toList();
            return loaders.size() == 5 ? qobject_cast<QQuickItem*>(loaders.at(1).value<QObject*>()) : nullptr;
        }();
        QVERIFY(structure);
        const auto page = [structure] { return structure->property("item").value<QObject*>(); };
        QTRY_VERIFY_WITH_TIMEOUT(page(), 60000);
        const QPointer<QObject> firstPage = page();
        int changes = 0;
        int letGo = 0;
        connect(session, &edi_app::Session::projectChanged, window, [&, structure] {
            ++changes;
            if (!structure->property("active").toBool()) ++letGo;
        });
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
            QCOMPARE(page(), firstPage.data());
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
        QVERIFY(changes > 0);
        QCOMPARE(letGo, changes);
        QTRY_VERIFY_WITH_TIMEOUT(page() && !firstPage, 60000);
        QFile file(saved + "/project.edi");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll().contains("Changed before the new project"), changed);  // saved in its folder
        QTRY_VERIFY_WITH_TIMEOUT(!result().isEmpty(), 10000);
        // The answer names the project that the new one replaced.
        const QString end = changed ? " was saved and closed" : " had no unsaved changes and was closed";
        QVERIFY2(result().contains("The open project " + firstName + end), qPrintable(result()));
        // The conversation takes the title the call gave the new project.
        const auto names = [&] { return fileText(receipt + ".names").split('\n', Qt::SkipEmptyParts); };
        QTRY_VERIFY2_WITH_TIMEOUT(names().contains("Second project"), qPrintable(names().join(", ")), 10000);
        assistant->clearHistory();
    }
    // While a long description is typed into the shown Create, the user closes the window: nothing
    // is created and the reply says so. Only a step that takes longer than its limit goes on
    // without showing.
    void closingTheShownCreateCreatesNothing_data() {
        QTest::addColumn<QString>("way");
        for (const auto* way :
             {"press outside", "Escape", "closed without a rejection", "time limit"})
            QTest::newRow(way) << QString::fromLatin1(way);
    }
    void closingTheShownCreateCreatesNothing() {
        QFETCH(QString, way);
        const bool limit = way == "time limit";
        const QString name = QStringLiteral("assistant-create-%1")
                                 .arg(QUuid::createUuid().toString(QUuid::Id128).left(8));
        const QString created =
            QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + '/' + name;
        const auto removeCreated = qScopeGuard([&] { QDir(created).removeRecursively(); });
        const QString description =
            QStringLiteral("A description of many words. ").repeated(120).trimmed();
        QTemporaryDir folder;
        const QString receipt = folder.filePath("peer");
        const QString saved = folder.filePath("first");
        std::error_code copied;
        std::filesystem::copy(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project",
                              saved.toStdString(), std::filesystem::copy_options::recursive,
                              copied);
        QVERIFY2(!copied, copied.message().c_str());
        const auto restore = offlinePeer(QJsonArray{QJsonObject {
                                             {"tool", "create_project"},
                                             { "arguments",
                                               QJsonObject {
                                                   {"purpose", "Start a project"},
                                                   {"name", name},
                                                   {"title", "Long"},
                                                   { "description",
                                                     description }
                                               } }
                                         }},
                                         receipt);
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto silent = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }",
                          QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY(session);
        QVERIFY2(session->openProject(QUrl::fromLocalFile(saved)),
                 qPrintable(session->lastError()));
        const QPointer<edi_app::ProjectViewModel> first(session->project());
        QTRY_VERIFY_WITH_TIMEOUT(first->readyForEdit(), 15000);
        QVERIFY(openWorkflowTab(*window, "project", true));
        auto* assistant = session->assistant();
        assistant->setActionWindow(window);
        assistant->setShowActions(true);
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(),
                                  qPrintable(assistant->lastError()), 10000);
        assistant->send("Create a new project.");
        const auto form = [window]() -> QObject* {
            for (auto* dialog : window->findChildren<QObject*>("createProject.dialog"))
                if (dialog->property("opened").toBool()) return dialog;
            return nullptr;
        };
        QTRY_VERIFY_WITH_TIMEOUT(form(), 30000);
        const QPointer<QObject> dialog(form());
        // Every character takes a while here, so the text is long in coming on any computer.
        SignalTap slow;
        slow.onHit = [] { QThread::msleep(25); };
        QVERIFY(connect(dialog, SIGNAL(projectDescriptionChanged()), &slow, SLOT(hit())));
        const auto typed = [&] {
            return dialog ? dialog->property("projectDescription").toString().size()
                          : qsizetype{0};
        };
        QTRY_VERIFY_WITH_TIMEOUT(typed() > 50, 30000);
        QVERIFY(typed() < description.size() / 2);
        if (way == "press outside")
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, QPoint(20, 500));
        else if (way == "Escape")
            QTest::keyClick(window, Qt::Key_Escape);
        else if (!limit)
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        const auto result = [&] { return fileText(receipt + ".results"); };
        QTRY_VERIFY_WITH_TIMEOUT(!result().isEmpty(), limit ? 90000 : 15000);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 20000);
        QCOMPARE(session->project() == first.data(), !limit);  // the open project stays
        QCOMPARE(QFileInfo::exists(created), limit);
        if (limit) {
            QCOMPARE(session->project()->name(), name);
            QCOMPARE(session->project()->description(), description);
            QVERIFY2(result().contains("\"complete\":true"), qPrintable(result()));
        } else {
            QVERIFY2(
                result().contains("closed the Create project window, so no project was created"),
                qPrintable(result()));
            QVERIFY(!form());
        }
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
            QVERIFY(project->currentExperiment()->experiment() == project->assistantProject()->experiments[1].get());
        }
        const QString first = project->experiments()->text(0, "name");
        const QString last = project->experiments()->text(project->experiments()->count() - 1, "name");
        const QString probe = QString::fromLatin1(edi::token(
            project->assistantProject()->experiments.front()->experiment_type.effective_radiation_probe()));
        const QString other = probe == "neutron" ? QStringLiteral("xray") : QStringLiteral("neutron");
        std::optional<double> cutoffBeforeProbe;
        QObject cutoffObserver;
        if (!measured) {
            auto* original = project->currentExperiment();
            QVERIFY2(original, "The cutoff belongs to the original experiment");
            connect(original, &edi_app::ExperimentViewModel::cutoffFwhmChanged, &cutoffObserver, [&, original] {
                cutoffBeforeProbe = original->cutoffFwhm();
            });
        }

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
            // The new probe replaces the experiment with its defaults (ADR-0057). Read the cutoff on the original.
            QVERIFY2(cutoffBeforeProbe.has_value(), "The original experiment must publish its cutoff edit before changing probe");
            QCOMPARE(*cutoffBeforeProbe, 12.5);
            QCOMPARE(QString::fromLatin1(edi::token(held.experiments.front()->experiment_type.effective_radiation_probe())), other);
        }
        assistant->clearHistory();
    }
    // A conversation keeps the project it was held with, whatever is opened after it: chosen again, it offers that
    // project. One held with none, or shown beside another project, never takes the name of that one.
    void conversationKeepsItsProject_data() {
        QTest::addColumn<QString>("then");
        QTest::addColumn<QString>("expected");
        QTest::newRow("open") << "open" << "first";
        QTest::newRow("reset-untitled") << "reset untitled" << "first";
        QTest::newRow("new") << "new" << "first";
        QTest::newRow("reset") << "reset" << "first";
        QTest::newRow("reset-message-open") << "reset message open" << "first";
        QTest::newRow("saved-as-open") << "saveas open" << "copy";
        QTest::newRow("assistant-open") << "assistant open" << "created";
        QTest::newRow("assistant-open-beside-recent") << "assistant open recent" << "created";
        QTest::newRow("without-project") << "none open" << "";
        QTest::newRow("start-again") << "start" << "first";
        QTest::newRow("reset-start-again") << "reset start" << "first";
        QTest::newRow("unsent-text-start-again") << "type start" << "first";
    }
    void conversationKeepsItsProject() {
        QFETCH(QString, then);
        QFETCH(QString, expected);
        const auto steps = then.split(' ');
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        for (const char* name : {"first", "other"}) {
            std::error_code copied;
            std::filesystem::copy(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project", folder.filePath(name).toStdString(),
                                  std::filesystem::copy_options::recursive, copied);
            QVERIFY2(!copied, copied.message().c_str());
        }
        const auto identity = QUuid::createUuid().toString(QUuid::Id128);
        const QString second = QStringLiteral("assistant-create-%1").arg(identity.left(8));
        const QString threadId = QStringLiteral("conversation-%1").arg(identity);
        // The ordinary Create form uses the last project's parent, with Documents for a fresh recent list.
        const bool recent = steps.contains("recent");
        if (recent) {
            QSettings settings(edi_app::settings_store_path(), QSettings::IniFormat);
            settings.setValue("Projects/last", folder.filePath("first"));
            settings.sync();
            QVERIFY2(settings.status() == QSettings::NoError, "The recent project must be saved before opening the window");
        }
        const auto parent = recent ? folder.path() : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        const QString created = QDir(parent).filePath(second);
        const auto removeCreated = qScopeGuard([&] { QDir(created).removeRecursively(); });
        const QStringList environment{"EDI_UI_RECORD_RESULTS", "EDI_UI_OWNED_THREADS", "EDI_UI_RESUMABLE"};
        for (const auto& name : environment) qputenv(name.toLatin1(), "1");
        qputenv("EDI_UI_THREAD_ID", threadId.toUtf8());
        const auto unset = qScopeGuard([&] {
            qunsetenv("EDI_UI_THREAD_ID");
            for (const auto& name : environment) qunsetenv(name.toLatin1());
        });
        const QString receipt = folder.filePath("peer");
        const auto tool = steps.contains("assistant")
            ? QJsonObject{{"tool", "create_project"}, {"arguments", QJsonObject{{"purpose", "Start the new project the user chose"},
                  {"name", second}, {"title", "Second project"}, {"description", "The user's new project"}}}}
            : QJsonObject{{"tool", "inspect_project"}, {"arguments", QJsonObject{}}};
        const auto restore = offlinePeer({tool}, receipt);
        std::unique_ptr<QQmlApplicationEngine> engine;
        std::unique_ptr<QObject> root;
        edi_app::Session* session = nullptr;
        edi_app::AssistantViewModel* assistant = nullptr;
        const auto start = [&] {
            root.reset();
            engine = std::make_unique<QQmlApplicationEngine>();
            edi_app::configure_engine(*engine);
            if (!session) edi_app::test::assistant_defaults();  // the second start keeps what the first saved
            QQmlComponent component(engine.get());
            component.setData("import edi.app\nMain { width: 1400; height: 1000; visible: true }", QUrl());
            root.reset(component.create());
            auto* window = qobject_cast<QQuickWindow*>(root.get());
            QVERIFY2(window, qPrintable(component.errorString()));
            window->requestActivate();
            QVERIFY(QTest::qWaitForWindowActive(window));
            session = engine->singletonInstance<edi_app::Session*>("edi.app", "Session");
            QVERIFY(session);
            assistant = session->assistant();
            assistant->setActionWindow(window);
            assistant->setShowActions(false);
        };
        start();
        if (QTest::currentTestFailed()) return;
        const auto lines = [&](const QString& suffix) { return fileText(receipt + suffix).split('\n', Qt::SkipEmptyParts); };
        const auto send = [&](const QString& text, int turns) {
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
            (void)assistant->submitDraft(text);
            QTRY_VERIFY2_WITH_TIMEOUT(lines(".results").size() == turns, qPrintable(text + ": " + assistant->lastError()), 30000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        };
        const auto open = [&](const QString& name) {
            return session->openProject(QUrl::fromLocalFile(folder.filePath(name))) &&
                   QTest::qWaitFor([&] { return session->project() && session->project()->readyForEdit(); }, 30000);
        };
        // The project in the saved record of the conversation.
        const auto record = [&] {
            const auto index = QSettings(edi_app::settings_file_path(), QSettings::IniFormat).value("Assistant/Providers/chatgpt/sessions").toByteArray();
            return QJsonDocument::fromJson(index).object().value("threads").toObject().value(threadId).toObject();
        };
        const auto recorded = [&] { return record().value("project").toObject().value("location").toString(); };
        if (!steps.contains("none")) QVERIFY2(open("first"), qPrintable(session->lastError()));
        assistant->signIn();
        QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
        send("Read this project.", 1);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(lines(".threads").size(), 1);
        for (const auto& step : steps) {
            if (step == "open") QVERIFY2(open("other"), qPrintable(session->lastError()));
            if (step == "untitled") QVERIFY2(session->startUntitledProject({}, false), qPrintable(session->lastError()));
            if (step == "new") QVERIFY2(session->createProject("b", {}, folder.filePath("b")), qPrintable(session->lastError()));
            if (step == "reset") session->closeProject();
            if (step == "message") send("continue", 2);
            if (step == "type") assistant->setSessionDraft("typed and not sent");
            if (step == "saveas") QVERIFY2(session->saveProjectAs(QUrl::fromLocalFile(folder.filePath("copy")), false, false), qPrintable(session->lastError()));
            if (step == "saveas") QTRY_COMPARE_WITH_TIMEOUT(QFileInfo(session->projectLocation()).fileName(), QString("copy"), 30000);
            if (QTest::currentTestFailed()) return;
        }
        // Taking the conversation up again sends its id, the model, the settings and the fixed instructions, and
        // nothing of the project: that waits for the user's consent and message.
        const auto resumedWithoutProject = [&] {
            const auto sent = lines(".resumed");
            QVERIFY(!sent.isEmpty());
            const QSet<QString> settings{"threadId", "excludeTurns", "cwd", "sandbox", "approvalPolicy", "approvalsReviewer",
                                         "modelProvider", "model", "config", "baseInstructions", "developerInstructions"};
            for (const auto& line : sent) {
                const auto params = QJsonDocument::fromJson(line.toUtf8()).object();
                QCOMPARE(params.value("threadId").toString(), threadId);
                for (const auto& key : params.keys()) QVERIFY2(settings.contains(key), qPrintable(key));
                for (const QString& part : {folder.path(), QString("lbco"), QString("hrpt")})
                    QVERIFY2(!line.contains(part, Qt::CaseInsensitive), qPrintable(part));
            }
        };
        const QString location = expected.isEmpty() ? QString() : expected == "created" ? created : folder.filePath(expected);
        const auto same = [&](const QString& path) {
            if (location.isEmpty()) return path.isEmpty();
            const auto actual = QFileInfo(path).canonicalFilePath();
            return !actual.isEmpty() && actual == QFileInfo(location).canonicalFilePath();
        };
        QCOMPARE(record().value("thread").toString(), threadId);
        QVERIFY2(same(recorded()), qPrintable("recorded: " + recorded()));
        if (steps.contains("start")) {
            // The conversation comes back by itself; its project comes with it unless a Reset had closed it.
            QVERIFY(!QFileInfo::exists(receipt + ".history"));
            start();
            if (QTest::currentTestFailed()) return;
            QTRY_VERIFY2_WITH_TIMEOUT(QFileInfo::exists(receipt + ".history"), qPrintable("not back: " + assistant->lastError()), 20000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            QCOMPARE(session->project() != nullptr, !steps.contains("reset"));
            if (session->project()) QVERIFY(same(session->projectLocation()));
            QVERIFY2(same(recorded()), qPrintable("recorded: " + recorded()));
            if (steps.contains("type")) QTRY_COMPARE_WITH_TIMEOUT(assistant->sessionDraft(), QString("typed and not sent"), 10000);
            resumedWithoutProject();
            assistant->clearHistory();
            return;
        }
        QSignalSpy asked(assistant, &edi_app::AssistantViewModel::sessionProjectRequested);
        const auto choose = [&] {
            QTRY_VERIFY_WITH_TIMEOUT(!assistant->sessionsLoading(), 10000);
            assistant->selectSession(threadId);
        };
        choose();
        if (location.isEmpty()) {
            // Shown beside one project and then chosen beside another, it asks for neither.
            QTRY_VERIFY2_WITH_TIMEOUT(QFileInfo::exists(receipt + ".history"), qPrintable("not back: " + assistant->lastError()), 20000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!assistant->sessionsLoading(), 10000);
            assistant->selectSession(threadId);  // the choice saves its record once more
            QCOMPARE(recorded(), QString());
            QTRY_VERIFY_WITH_TIMEOUT(!assistant->sessionsLoading(), 10000);
            QVERIFY2(open("first"), qPrintable(session->lastError()));
            QCOMPARE(recorded(), QString());
            QCOMPARE(asked.count(), 0);
        } else if (then == "reset") {
            // It is still the current conversation and goes on without a project.
            QTRY_VERIFY_WITH_TIMEOUT(!assistant->sessionsLoading(), 10000);
            QCOMPARE(asked.count(), 0);
        } else {
            QTRY_VERIFY2_WITH_TIMEOUT(asked.count() == 1, qPrintable("not asked: " + assistant->lastError()), 10000);
            QVERIFY(same(asked.at(0).at(1).toUrl().toLocalFile()));
        }
        assistant->clearHistory();
    }

    // The same words stand where a conversation was not saved and where the chat cache was not cleared: they name no
    // save, and no name of a stage inside the program is shown.
    void historyFailuresReadPlainly() {
        const QString start = "writing to the disk could not start", file = "the file could not be written";
        const std::vector<std::pair<const char*, QString>> wanted = {
            {"directory", "the folder could not be made"}, {"launch", start}, {"retain", start},
            {"load_or_worker", "writing to the disk stopped early"}, {"open", file}, {"permissions", file},
            {"write", file}, {"commit", file}, {"encode_or_write", file}};
        for (const auto& [stage, words] : wanted) QCOMPARE(edi_app::history_failure_text(stage), words);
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
        QTest::newRow("send-after-archive") << "send-after-archive";
        QTest::newRow("send-after-archive-list-fails") << "send-after-archive-list-fails";
        QTest::newRow("send-after-archive-while-read") << "send-after-archive-while-read";
        QTest::newRow("another-chosen-while-archived") << "another-chosen-while-archived";
        QTest::newRow("another-chosen-in-confirmation-while-archived") << "another-chosen-in-confirmation-while-archived";
        QTest::newRow("another-chosen-after-reconnect-while-archived") << "another-chosen-after-reconnect-while-archived";
        QTest::newRow("account-switched-while-archived") << "account-switched-while-archived";
        QTest::newRow("archived-held-back") << "archived-held-back";
        QTest::newRow("listed-in-confirmation") << "listed-in-confirmation";
        QTest::newRow("listed-without-confirmation") << "listed-without-confirmation";
        QTest::newRow("listed-after-other-work") << "listed-after-other-work";
        QTest::newRow("opened-with-its-account") << "opened-with-its-account";
        QTest::newRow("reset-with-files") << "reset-with-files";
        QTest::newRow("archived-with-files") << "archived-with-files";
        QTest::newRow("archived-after-remove") << "archived-after-remove";
        QTest::newRow("archived-after-add") << "archived-after-add";
        QTest::newRow("add-then-send") << "add-then-send";
        QTest::newRow("add-send-handoff-reset") << "add-send-handoff-reset";
        QTest::newRow("reset-file-moved") << "reset-file-moved";
        QTest::newRow("unsent-file-moved") << "unsent-file-moved";
        QTest::newRow("unsaved-then-new") << "unsaved-then-new";
        QTest::newRow("two-unsaved") << "two-unsaved";
    }
    void resetProjectKeepsTheConversation() {
        QFETCH(QString, flow);
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const QString saved = folder.filePath("project");
        std::error_code copied;
        std::filesystem::copy(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project", saved.toStdString(),
                              std::filesystem::copy_options::recursive, copied);
        QVERIFY2(!copied, copied.message().c_str());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        qputenv("EDI_UI_OWNED_THREADS", "1");
        if (flow == "unsaved-then-new" || flow == "opened-with-its-account" || flow.endsWith("-while-read") || flow.endsWith("-while-archived")) qputenv("EDI_UI_RESUMABLE", "1");
        const auto unset = qScopeGuard([] {
            for (const char* name : {"EDI_UI_RECORD_RESULTS", "EDI_UI_OWNED_THREADS", "EDI_UI_RESUMABLE"}) qunsetenv(name);
        });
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

        if (flow == "archived-held-back") {
            // The file chooser was open when the archive ended, so no conversation was started. Another project, or
            // signing out, ends that wait: a list read later starts none by itself.
            assistant->archiveSession("load-thread");
            const auto token = assistant->beginFileSelection();
            QVERIFY(!token.isEmpty());
            QTRY_VERIFY_WITH_TIMEOUT(!assistant->sessionsLoading(), 10000);
            assistant->cancelFileSelection(token);
            const auto listed = [&] {
                assistant->refreshSessions();
                if (!QTest::qWaitFor([&] { return !assistant->sessionsLoading() && assistant->state() != "connecting"; }, 10000)) return false;
                QTest::qWait(500);
                return lines(".threads").size() == 1;
            };
            session->closeProject();
            QTRY_VERIFY(!session->project());
            QVERIFY(listed());
            QVERIFY2(session->openProject(QUrl::fromLocalFile(saved)), qPrintable(session->lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(session->project() && session->project()->readyForEdit(), 30000);
            QVERIFY(listed());
            assistant->signOut();
            // Connecting starts the one conversation; it is refused until the signed-out runtime has ended.
            const auto connected = [&] {
                if (!assistant->connected() && !assistant->canCancel()) assistant->signIn();
                return assistant->connected() && assistant->draftAdmissionReady();
            };
            QTRY_VERIFY2_WITH_TIMEOUT(connected(), qPrintable(assistant->lastError()), 15000);
            QTRY_COMPARE_WITH_TIMEOUT(lines(".threads").size(), 2, 10000);
            assistant->refreshSessions();
            QTRY_VERIFY_WITH_TIMEOUT(!assistant->sessionsLoading(), 10000);
            QTest::qWait(500);
            QCOMPARE(lines(".threads").size(), 2);
            assistant->clearHistory();
            return;
        }
        if (flow == "two-unsaved") {
            // The open conversation's own failure stands beside the word about the one left before it, and two left
            // conversations are counted.
            const auto refuse = [&](const QByteArray& thread) {  // an open conversation: a folder takes its file's name
                const QString file = edi_app::app_local_data_location() + "/assistant/history/" +
                    QString::fromLatin1(QCryptographicHash::hash(thread, QCryptographicHash::Sha256).toHex()) + ".json";
                QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(file).isFile(), 10000);
                QVERIFY(QFile::remove(file) && QDir().mkpath(file));
            };
            const auto says = [&](const QString& text) { return assistant->lastError().contains(text); };
            refuse("load-thread");
            if (QTest::currentTestFailed()) return;
            assistant->clearHistory();
            QTRY_VERIFY2_WITH_TIMEOUT(says("The previous conversation could not be saved to disk"), qPrintable(assistant->lastError()), 10000);
            QTRY_COMPARE_WITH_TIMEOUT(lines(".threads").size(), 2, 10000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);  // a message sent while it connects is not sent
            // The second one fails for another reason: a file takes the name of the folder.
            const QString history = edi_app::app_local_data_location() + "/assistant/history";
            QVERIFY(QDir().rename(history, history + ".away"));
            {
                QFile taken(history);
                QVERIFY(taken.open(QIODevice::WriteOnly));
            }
            QVERIFY2(!assistant->submitDraft("Read it again.").isEmpty(), qPrintable(assistant->lastError()));
            QTRY_COMPARE_WITH_TIMEOUT(lines(".results").size(), 2, 30000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            QTRY_VERIFY2_WITH_TIMEOUT(says("The conversation is kept for now, but it could not be saved to disk"), qPrintable(assistant->lastError()), 10000);
            QVERIFY2(says("The previous conversation could not be saved to disk"), qPrintable(assistant->lastError()));
            assistant->clearHistory();
            // Each reason is named, in plain words.
            QTRY_VERIFY2_WITH_TIMEOUT(says("2 earlier conversations could not be saved to disk (the file could not be written, the folder could not be made)"),
                                      qPrintable(assistant->lastError()), 10000);
            // The third fails for the second's reason, which is still named once.
            QTRY_COMPARE_WITH_TIMEOUT(lines(".threads").size(), 3, 10000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            QVERIFY2(!assistant->submitDraft("And again.").isEmpty(), qPrintable(assistant->lastError()));
            QTRY_COMPARE_WITH_TIMEOUT(lines(".results").size(), 3, 30000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            assistant->clearHistory();
            QTRY_VERIFY2_WITH_TIMEOUT(says("3 earlier conversations could not be saved to disk (the file could not be written, the folder could not be made)"),
                                      qPrintable(assistant->lastError()), 10000);
            QVERIFY(QFile::remove(history) && QDir().rename(history + ".away", history));
            return;
        }
        if (flow == "unsaved-then-new") {
            // The conversation cannot be written when New session leaves it: the user is told, and once it can be
            // written it is saved when it is opened again.
            const QString file = edi_app::app_local_data_location() + "/assistant/history/" +
                QString::fromLatin1(QCryptographicHash::hash("load-thread", QCryptographicHash::Sha256).toHex()) + ".json";
            QTRY_VERIFY_WITH_TIMEOUT(fileText(file).contains("Read this project."), 10000);
            QVERIFY(QFile::remove(file) && QDir().mkpath(file));  // a folder of its name refuses the write
            assistant->clearHistory();
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->lastError().startsWith("The previous conversation could not be saved to disk"),
                                      qPrintable(assistant->lastError()), 10000);
            QVERIFY(!shown("Read this project."));
            QVERIFY(QDir().rmdir(file));
            // The choice is taken once the new conversation is ready.
            QTRY_VERIFY2_WITH_TIMEOUT((assistant->selectSession("load-thread"), assistant->sessionsLoading()),
                                      qPrintable("not taken: " + assistant->state() + " " + assistant->sessionsError()), 15000);
            QTRY_VERIFY2_WITH_TIMEOUT(fileText(file).contains("Read this project."),
                                      qPrintable(assistant->state() + " " + assistant->lastError() + " " + assistant->sessionsError()), 15000);
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->lastError().isEmpty(), qPrintable(assistant->lastError()), 10000);
            return;
        }
        const auto archivedInRead = [&](const QByteArray& thread) {
            QFile marker(receipt + ".archived-in-read");
            QVERIFY(marker.open(QIODevice::WriteOnly) && marker.write(thread) == thread.size());
        };
        // A marker of the peer, complete as soon as it is there.
        const auto mark = [&](const QString& suffix, const QByteArray& text) {
            QFile marker(receipt + suffix + ".new");
            return marker.open(QIODevice::WriteOnly) && marker.write(text) == text.size() && (marker.close(), marker.rename(receipt + suffix));
        };
        // The conversation and the user's own words a turn was sent with.
        const auto turnThread = [&](int turn) { return QJsonDocument::fromJson(lines(".turns").at(turn).toUtf8()).object().value("threadId").toString(); };
        const auto turnSays = [&](int turn, const QString& text) {
            const auto input = QJsonDocument::fromJson(lines(".turns").at(turn).toUtf8()).object().value("input").toArray();
            return std::ranges::count_if(input, [&](const auto& part) { return part.toObject().value("text").toString() == text; }) == 1;
        };
        const auto sendOnce = [&](const QString& text, const QString& thread) {
            const auto before = lines(".turns").size();
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
            (void)assistant->submitDraft(text);
            QTRY_VERIFY2_WITH_TIMEOUT(lines(".turns").size() == before + 1, qPrintable("not sent: " + assistant->lastError()), 10000);
            QVERIFY2(turnSays(int(before), text), qPrintable(lines(".turns").at(before)));
            QCOMPARE(turnThread(int(before)), thread);
            QTRY_COMPARE_WITH_TIMEOUT(lines(".results").size(), before + 1, 30000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        };
        // The list of conversations, as the user opens it.
        const auto openSessions = [&] {
            const auto named = [&](const char* name) { return namedItem(window->contentItem(), QString::fromLatin1(name)); };
            QQuickItem *toggle = nullptr, *button = nullptr;
            QVERIFY(openWorkflowTab(*window, "project", true));
            QTRY_VERIFY(take(toggle, named("assistant.toggle")) && toggle->isVisible() && toggle->isEnabled());
            if (!toggle->property("assistantSelected").toBool()) QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, sceneBox(*toggle).center().toPoint());
            const auto* popup = window->findChild<QObject*>("assistant.popup");
            QTRY_VERIFY(popup && popup->property("opened").toBool());
            QTRY_VERIFY(take(button, named("assistant.sessions")) && button->isVisible() && button->isEnabled());
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, sceneBox(*button).center().toPoint());
            const auto* dialog = window->findChild<QObject*>("assistant.sessionsDialog");
            QTRY_VERIFY(dialog && dialog->property("opened").toBool());
        };
        const auto emptyWords = [&] { return window->findChild<QObject*>("assistant.sessions.list")->property("defaultInfoText").toString(); };
        if (flow.startsWith("listed-")) {
            QVERIFY(mark(".listed", "load-thread-9"));
            const bool other = flow == "listed-after-other-work";
            if (!other) {
                QVERIFY(mark(".confirm-account", "1"));
                sendOnce("Look again.", "load-thread");
                if (QTest::currentTestFailed()) return;
                QTRY_VERIFY_WITH_TIMEOUT(!assistant->draftAdmissionReady(), 10000);
                openSessions();
                if (QTest::currentTestFailed()) return;
                QVERIFY2(assistant->sessionsLoading(), "the list is neither loaded nor refused in words");
                QCOMPARE(emptyWords(), QString("Loading sessions…"));
            }
            if (flow == "listed-without-confirmation") {
                QVERIFY(mark(".account-unnamed", "1") && mark(".archived-in-confirmation", "nobody"));
                QTRY_VERIFY2_WITH_TIMEOUT(!assistant->sessionsLoading(), "the list stays busy", 10000);
                QVERIFY2(assistant->sessionsError().contains("could not be confirmed"), qPrintable(assistant->sessionsError()));
                QCOMPARE(emptyWords(), QString("Sessions could not be listed"));
                assistant->refreshSessions();
                QVERIFY(!assistant->sessionsLoading());
                QVERIFY2(assistant->sessionsError().contains("could not be confirmed"), qPrintable(assistant->sessionsError()));
                return;
            }
            if (other) {
                const auto token = assistant->beginFileSelection();
                QVERIFY(!token.isEmpty());
                assistant->refreshSessions();
                QVERIFY2(assistant->sessionsLoading(), "the list is neither loaded nor refused in words");
                assistant->cancelFileSelection(token);
            } else QVERIFY(mark(".archived-in-confirmation", "nobody"));
            QTRY_VERIFY2_WITH_TIMEOUT(!assistant->sessionsLoading() && assistant->sessions()->rowCount() == 1, qPrintable(assistant->sessionsError()), 10000);
            QVERIFY2(assistant->sessionsError().isEmpty(), qPrintable(assistant->sessionsError()));
            QCOMPARE(assistant->sessions()->text(0, "id"), QString("load-thread-9"));
            if (other) {
                // Opening or archiving one meanwhile is refused in words.
                const auto token = assistant->beginFileSelection();
                assistant->archiveSession("load-thread-9");
                QVERIFY2(assistant->sessionsError().contains("still working"), qPrintable(assistant->sessionsError()));
                assistant->refreshSessions();
                assistant->cancelFileSelection(token);
                QTRY_VERIFY_WITH_TIMEOUT(!assistant->sessionsLoading() && assistant->sessionsError().isEmpty(), 10000);
                QCOMPARE(assistant->sessions()->rowCount(), 1);
            }
            assistant->clearHistory();
            return;
        }
        if (flow == "another-chosen-in-confirmation-while-archived") {
            assistant->clearHistory();
            QTRY_COMPARE_WITH_TIMEOUT(lines(".threads").size(), 2, 10000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            QVERIFY(mark(".confirm-account", "1"));
            sendOnce("The second one.", "load-thread-2");
            if (QTest::currentTestFailed()) return;
            QTRY_VERIFY_WITH_TIMEOUT(!assistant->draftAdmissionReady(), 10000);
            assistant->selectSession("load-thread");
            QVERIFY2(assistant->sessionsLoading(), qPrintable(assistant->sessionsError()));
            QVERIFY(mark(".archived-in-confirmation", "load-thread-2"));
            QTRY_VERIFY2_WITH_TIMEOUT(shown("Read this project."), qPrintable(assistant->sessionsError() + " " + assistant->lastError()), 10000);
            QVERIFY2(assistant->sessionsError().isEmpty(), qPrintable(assistant->sessionsError()));
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            sendOnce("Go on.", "load-thread");
            if (QTest::currentTestFailed()) return;
            QCOMPARE(lines(".threads").size(), 2);
            assistant->clearHistory();
            return;
        }
        if (flow == "another-chosen-after-reconnect-while-archived") {
            // The read of the second conversation ends the connection by its time limit. After connecting again the user
            // opens the first one, and an archive of the second during that read ends nothing.
            assistant->clearHistory();
            QTRY_COMPARE_WITH_TIMEOUT(lines(".threads").size(), 2, 10000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            sendOnce("The second one.", "load-thread-2");
            if (QTest::currentTestFailed()) return;
            QVERIFY(mark(".unread", "load-thread-2"));
            {
                const auto limit = qScopeGuard([usual = std::exchange(edi_app::CodexAgent::answer_ms, 200)] { edi_app::CodexAgent::answer_ms = usual; });
                assistant->selectSession("load-thread-2");
                QVERIFY(assistant->sessionsLoading());
            }
            QTRY_VERIFY_WITH_TIMEOUT(!assistant->connected(), 10000);
            QVERIFY(QFile::remove(receipt + ".unread"));
            const auto connected = [&] {
                if (!assistant->connected() && !assistant->canCancel()) assistant->signIn();
                return assistant->connected() && assistant->draftAdmissionReady();
            };
            QTRY_VERIFY2_WITH_TIMEOUT(connected(), qPrintable(assistant->lastError()), 15000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            archivedInRead("load-thread-2");
            if (QTest::currentTestFailed()) return;
            QString said;
            connect(assistant, &edi_app::AssistantViewModel::sessionsChanged, window, [&] { said += assistant->sessionsError(); });
            QTRY_VERIFY_WITH_TIMEOUT((assistant->selectSession("load-thread"), assistant->sessionsLoading()), 15000);
            QTRY_VERIFY2_WITH_TIMEOUT(!QFileInfo::exists(receipt + ".archived-in-read") && !assistant->sessionsLoading(), "the list stays busy", 10000);
            QTRY_VERIFY2_WITH_TIMEOUT(shown("Read this project."), qPrintable(said + " " + assistant->lastError()), 10000);
            QVERIFY2(said.isEmpty(), qPrintable(said));
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            sendOnce("Go on.", "load-thread");
            if (QTest::currentTestFailed()) return;
            assistant->clearHistory();
            return;
        }
        if (flow == "account-switched-while-archived" || flow == "opened-with-its-account") {
            // The open conversation is archived during its read, which is never answered. The next account's requests are
            // counted from the start again, and its answer to the read of the same number is its own.
            edi_app::AssistantAccounts store(edi_app::settings_file_path(), edi_app::AssistantAccounts::defaultAccountsRoot());
            const auto previous = QSettings(edi_app::settings_file_path(), QSettings::IniFormat).value("Assistant/activeAccount");
            // Both are switched to, so that their connections are counted alike.
            std::array accounts{store.create(edi_app::AssistantProviderId::ChatGpt, {}), store.create(edi_app::AssistantProviderId::ChatGpt, {})};
            for (auto& account : accounts) {
                account.email = "ui@example.invalid";  // as the peer answers
                store.save(account);
            }
            const auto forget = qScopeGuard([&] {
                qunsetenv("EDI_UI_THREAD_ID");
                for (const auto& account : accounts) {
                    store.remove(edi_app::AssistantProviderId::ChatGpt, account.id);
                    (void)store.removeHome(account.home);
                }
                QSettings settings(edi_app::settings_file_path(), QSettings::IniFormat);
                if (previous.isValid()) settings.setValue("Assistant/activeAccount", previous);
                else settings.remove("Assistant/activeAccount");
            });
            // edi-<connection>-<number>, both counted by the account's own provider.
            const auto reads = [&] { return lines(".numbers").filter(" thread/read"); };
            const auto number = [&] { return lines(".numbers").constLast().section(' ', 0, 0).section('-', 2, 2).toInt(); };
            // Each refresh asks for the list; the account's limits may be asked for after it. Ends when nothing more is asked.
            const auto refresh = [&] {
                auto asked = lines(".numbers").size();
                assistant->refreshSessions();
                if (!QTest::qWaitFor([&] { return lines(".numbers").size() > asked && !assistant->sessionsLoading(); }, 10000)) return false;
                do {
                    asked = lines(".numbers").size();
                    QTest::qWait(100);
                } while (lines(".numbers").size() != asked);
                return true;
            };
            const auto connected = [&] {
                if (!assistant->connected() && !assistant->canCancel()) assistant->signIn();
                return assistant->connected() && assistant->draftAdmissionReady() && assistant->state() == "idle" && !assistant->sessionsLoading();
            };
            qputenv("EDI_UI_THREAD_ID", "first-thread");
            assistant->switchAccount("chatgpt", accounts[0].id);
            QTRY_VERIFY2_WITH_TIMEOUT(connected(), qPrintable(assistant->lastError()), 15000);
            if (flow == "opened-with-its-account") {
                // A conversation of the first account, chosen while the second is connected: after the change of the account
                // it is opened, or the user is told why not.
                sendOnce("Mine.", "first-thread");
                if (QTest::currentTestFailed()) return;
                qputenv("EDI_UI_THREAD_ID", "other-thread");
                assistant->switchAccount("chatgpt", accounts[1].id);
                QTRY_VERIFY2_WITH_TIMEOUT(connected(), qPrintable(assistant->lastError()), 15000);
                QVERIFY(mark(".listed", "first-thread"));
                openSessions();
                if (QTest::currentTestFailed()) return;
                QTRY_COMPARE_WITH_TIMEOUT(assistant->sessions()->rowCount(), 1, 10000);
                QTRY_VERIFY(!assistant->sessionsLoading());
                assistant->selectSession("first-thread");
                const auto* question = window->findChild<QObject*>("assistant.sessionAccountSwitch");
                QTRY_VERIFY2_WITH_TIMEOUT(question && question->property("opened").toBool(), qPrintable(assistant->sessionsError()), 10000);
                QVERIFY(!shown("Mine."));
                QQuickItem* change = nullptr;
                QTRY_VERIFY(take(change, namedItem(window->contentItem(), "assistant.sessionAccountSwitch.switch")) && change->isVisible());
                QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, sceneBox(*change).center().toPoint());
                QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && (shown("Mine.") || !assistant->sessionsError().isEmpty()),
                                          "neither opened nor a word why", 15000);
                QVERIFY2(shown("Mine."), qPrintable(assistant->sessionsError()));
                QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
                assistant->clearHistory();
                return;
            }
            while (number() < 20) QVERIFY(refresh());
            QVERIFY(mark(".listed", "load-thread"));
            QVERIFY(refresh());
            archivedInRead("load-thread");
            if (QTest::currentTestFailed()) return;
            assistant->selectSession("load-thread");
            QTRY_VERIFY_WITH_TIMEOUT(!assistant->sessionsLoading() && assistant->state() == "idle", 10000);
            QVERIFY(!reads().isEmpty());
            const QString ended = reads().constLast().section(' ', 0, 0);
            qputenv("EDI_UI_THREAD_ID", "other-thread");
            QVERIFY(QFile::remove(receipt + ".listed") && mark(".listed", "other-thread"));
            assistant->switchAccount("chatgpt", accounts[1].id);
            QTRY_VERIFY2_WITH_TIMEOUT(connected(), qPrintable(assistant->lastError()), 15000);
            while (number() < ended.section('-', 2, 2).toInt() - 1) QVERIFY(refresh());
            const auto readBefore = reads().size();
            assistant->selectSession("other-thread");
            QVERIFY2(assistant->sessionsLoading(), qPrintable(assistant->sessionsError()));
            QTRY_COMPARE_WITH_TIMEOUT(reads().size(), readBefore + 1, 10000);
            QCOMPARE(reads().constLast().section(' ', 0, 0), ended);  // the same number, or the row proves nothing
            QTRY_VERIFY2_WITH_TIMEOUT(!assistant->sessionsLoading(), "the list stays busy", 10000);
            QVERIFY2(assistant->sessionsError().isEmpty(), qPrintable(assistant->sessionsError()));
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            QVERIFY(assistant->connected());
            QCOMPARE(assistant->sessions()->text(0, "id"), QString("other-thread"));
            assistant->clearHistory();
            return;
        }
        if (flow == "another-chosen-while-archived") {
            // The open conversation is archived elsewhere while the user opens an earlier one: that one opens.
            assistant->clearHistory();
            QTRY_COMPARE_WITH_TIMEOUT(lines(".threads").size(), 2, 10000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            QVERIFY(!shown("Read this project."));
            archivedInRead("load-thread-2");
            if (QTest::currentTestFailed()) return;
            QTRY_VERIFY_WITH_TIMEOUT((assistant->selectSession("load-thread"), assistant->sessionsLoading()), 15000);
            QTRY_VERIFY2_WITH_TIMEOUT(!assistant->sessionsLoading(), "the list stays busy", 10000);
            QTRY_VERIFY2_WITH_TIMEOUT(shown("Read this project."), qPrintable(assistant->sessionsError() + " " + assistant->lastError()), 10000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            sendOnce("Go on.", "load-thread");
            if (QTest::currentTestFailed()) return;
            QCOMPARE(lines(".threads").size(), 2);  // no third conversation
            assistant->clearHistory();
            return;
        }
        if (flow.startsWith("send-after-archive")) {
            // Without a Reset: after the open conversation was archived, the next message is sent at the first Send.
            QFile fails(receipt + ".list-fails");
            if (flow == "send-after-archive-list-fails") QVERIFY(fails.open(QIODevice::WriteOnly));
            constexpr qint64 limit = 2000;
            QElapsedTimer asked;
            if (flow == "send-after-archive-while-read") {
                archivedInRead("load-thread");
                if (QTest::currentTestFailed()) return;
                const auto usual = std::exchange(edi_app::CodexAgent::answer_ms, limit);
                const auto put_back = qScopeGuard([usual] { edi_app::CodexAgent::answer_ms = usual; });
                asked.start();
                assistant->selectSession("load-thread");
                QVERIFY(assistant->sessionsLoading());
            } else assistant->archiveSession("load-thread");
            QTRY_VERIFY_WITH_TIMEOUT(!assistant->sessionsLoading(), 10000);
            QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
            QVERIFY(!assistant->contextConsentRequired());
            sendOnce("Start here.", "load-thread-2");
            if (QTest::currentTestFailed()) return;
            if (flow == "send-after-archive-while-read") {
                // The connection outlives the limit of the read nobody waits for, and its answer, which comes as the next
                // turn begins, changes nothing.
                QTRY_VERIFY_WITH_TIMEOUT(asked.hasExpired(limit + 500), 10000);
                QVERIFY2(assistant->connected(), qPrintable(assistant->lastError()));
                const auto said = assistant->lastError() + assistant->sessionsError();
                sendOnce("And on.", "load-thread-2");
                if (QTest::currentTestFailed()) return;
                sendOnce("And further.", "load-thread-2");
                if (QTest::currentTestFailed()) return;
                QVERIFY(assistant->connected());
                QCOMPARE(assistant->lastError() + assistant->sessionsError(), said);
            }
            QCOMPARE(lines(".threads").size(), 2);  // one new conversation
            assistant->clearHistory();
            return;
        }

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
            assistant->signIn();  // the next one is already being started: nothing more to do, and nothing to say
            QVERIFY2(assistant->lastError().isEmpty(), qPrintable(assistant->lastError()));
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

    // A letter typed as the list opens stays in its search, and the assistant's step ends without a choice.
    void aliasSearchTypesPlainNameAndSelectsDecoratedEntry_data() {
        QTest::addColumn<bool>("letter");
        QTest::newRow("untouched") << false;
        QTest::newRow("the user types a letter") << true;
    }
    void aliasSearchTypesPlainNameAndSelectsDecoratedEntry() {
        QFETCH(bool, letter);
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
        auto cause = edi_app::ControlCause::None;
        request.completed = [&](bool ok, const QString& message, edi_app::ControlCause why) {
            delivered = ok; diagnostic = message; cause = why; done = true;
        };
        input.start(std::move(request));
        if (letter) {
            const auto search = [window] {
                auto* item = window->activeFocusItem();
                return item && item->objectName() == QLatin1String("comboBox.search") ? item : nullptr;
            };
            QTRY_VERIFY_WITH_TIMEOUT(search(), 10000);
            const QPointer<QQuickItem> field(search());
            QTest::keyClick(window, Qt::Key_X);
            QCOMPARE(field->property("text").toString(), QString("x"));
            QVERIFY(QTest::qWaitFor([&] { return done; }, 10000));
            QVERIFY(field);
            QCOMPARE(field->property("text").toString(), QString("x"));
            QVERIFY(!delivered);
            QCOMPARE(cause, edi_app::ControlCause::ManualInput);
            QCOMPARE(target->property("currentIndex").toInt(), 0);
            return;
        }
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
        bool pointedAtTarget = false;
        bool alive = true, done = false, delivered = false;
        QString diagnostic;
        auto cause = edi_app::ControlCause::None;
        QObject::connect(&input, &Input::pointerPressed, &input, [&] { ++presses; });
        QObject::connect(&input, &Input::pointerMoved, &input, [&](const QPointF& point) {
            pointedAtTarget |= target->mapRectToScene(target->boundingRect()).contains(point);
        });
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
            QVERIFY2(pointedAtTarget, "A file cue moves the visible pointer to the target");
            QCOMPARE(presses, 0); QCOMPARE(prepares, 0); QCOMPARE(finishes, 0); QCOMPARE(clicks, 0);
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
    // A page goes while its dialog is open in a window that is not active: closed under the user's text field, or
    // behind another window. The dialog's destructor tells its last changes while Qt empties the page's list of
    // children, and the input that watches the window's dialogs looks through the window at that moment. The offscreen
    // platform is what the rows are made for: another one may keep the window active, and the rows then fail by name.
    void aPageGoesWithItsDialogOpen_data() {
        QTest::addColumn<bool>("closed");
        QTest::newRow("window-closed") << true;
        QTest::newRow("window-behind") << false;
    }
    void aPageGoesWithItsDialogOpen() {
        QFETCH(bool, closed);
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            ApplicationWindow {
                width: 400; height: 300; visible: true
                property alias pageShown: page.active
                readonly property var pageItem: page.item
                readonly property var dialog: page.item ? page.item.dialog : null
                readonly property var field: page.item ? page.item.field : null
                Loader {
                    id: page
                    anchors.fill: parent
                    sourceComponent: Item {
                        property alias dialog: pageDialog
                        property alias field: nameField
                        QtObject {}
                        Item {}
                        GroupBox {
                            Item {}
                            Dialog {
                                id: pageDialog
                                parent: Overlay.overlay
                                popupType: Popup.Item
                                focus: true
                                TextField { id: nameField }
                            }
                        }
                    }
                }
            }
        )", QUrl("qrc:/page-goes-with-its-dialog.qml"));
        const QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        const edi_app::AssistantWidgetInput input(*window);
        const QPointer<QObject> dialog = root->property("dialog").value<QObject*>();
        const QPointer<QQuickItem> field = root->property("field").value<QQuickItem*>();
        QVERIFY(dialog && field);
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        field->forceActiveFocus();
        QTRY_VERIFY(field->hasActiveFocus());
        QVERIFY2(input.dialogToClose(), "The input sees the page's open dialog");
        QWindow front;
        if (closed) {
            window->close();
        } else {
            front.show();
            front.requestActivate();
        }
        QTRY_VERIFY2(!window->isActive(), "The page goes in a window that is not active");
        QVERIFY2(dialog->property("visible").toBool(), "The dialog is still open when the page goes");
        if (closed) QVERIFY2(field->hasActiveFocus(), "The closed window's field still holds the focus");
        // The page says it goes right before its children do; what is told until the next event is told meanwhile.
        bool going = false;
        int looks = 0;
        auto* pageItem = root->property("pageItem").value<QObject*>();
        QVERIFY(pageItem);
        QObject::connect(pageItem, &QObject::destroyed, window, [&] {
            going = true;
            QMetaObject::invokeMethod(window, [&going] { going = false; }, Qt::QueuedConnection);
        });
        QObject::connect(&input, &edi_app::AssistantWidgetInput::holdChanged, window, [&] { looks += going ? 1 : 0; });
        QVERIFY(root->setProperty("pageShown", false));
        QTRY_VERIFY2(!dialog && !field, "The page takes its dialog with it");
        QVERIFY2(looks > 0, "The input looked through the window while the page went");
        QCoreApplication::processEvents();
        QVERIFY2(!input.dialogToClose(), "No dialog is left to close");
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
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_2k/project");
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
        QTRY_COMPARE_WITH_TIMEOUT(lines().size(), 1, shown ? 330000 : 300000);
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

    void quietAssistantStopKeepsTheOutdatedFitNumbers() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        auto authored = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        edi::clear_fit_result(authored);
        auto& scale = authored.experiment().linked_structure().scale;
        QString scale_name;
        for (auto& slot : edi::named_slots(authored)) {
            slot.parameter->free = slot.parameter == &scale;
            if (slot.parameter == &scale) scale_name = QString::fromStdString(slot.unique_name);
        }
        QVERIFY(!scale_name.isEmpty());
        scale.value = 1.2 * scale.value.get();
        const auto directory = storage.filePath(QStringLiteral("project"));
        edi::save_project_as(authored, directory.toStdString());

        const auto format_chi = [](double value) {
            return QString::fromStdString(edi::shown_text("fit_result.reduced_chi_square", value));
        };
        const auto check_result = [&](QQuickWindow& window, const QString& status, const QString& chi, int count) {
            auto* outcome = window.findChild<QQuickItem*>(QStringLiteral("statusBar.fit.outcome"));
            const auto* readout = edi_app::test::status_chi_readout(window);
            auto* dialog = window.findChild<QObject*>(QStringLiteral("statusBar.fitResults"));
            const auto* other = window.findChild<QObject*>(QStringLiteral("fit.results"));
            if (!outcome || !readout || !dialog || !other)
                QFAIL("The status bar's outcome and readout and both result views exist");
            QVERIFY(outcome->isVisible() && readout->isVisible());
            QCOMPARE(outcome->property("valueText").toString(), QStringLiteral("Outdated"));
            QCOMPARE(readout->property("text").toString(), status);
            QVERIFY(!dialog->property("visible").toBool() && !other->property("visible").toBool());
            // The chat slides in after an assistant's fit, and takes no press until it stands (ADR-0103 W7).
            QTRY_VERIFY2_WITH_TIMEOUT(takesPresses(window), "The chat has slid in before the user presses", 2000);
            QVERIFY2(edi_app::test::click_drawn_control(window, outcome, QDeadlineTimer{10000, Qt::PreciseTimer},
                                                        [&] { return outcome->property("clickable").toBool() && takesPresses(window); }),
                     "The Outdated outcome settles and can be clicked");
            QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(), 10000);
            QVERIFY(!other->property("visible").toBool());
            QVERIFY(dialog->property("outdated").toBool());
            const auto* table = edi_app::test::visible_result_item(*dialog, QStringLiteral("fit.results.list"));
            QVERIFY(table);
            QCOMPARE(table->property("count").toInt(), count);
            QTRY_VERIFY2_WITH_TIMEOUT(edi_app::test::result_chi_cell(*dialog, count) != nullptr,
                                      "Outdated Fit Results shows the earlier chi-square", 10000);
            const QQuickItem* chi_cell = edi_app::test::result_chi_cell(*dialog, count);
            if (!chi_cell) QFAIL("The earlier chi-square stays shown in the outdated Fit Results");
            QCOMPARE(chi_cell->property("text").toString(), chi);
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("visible").toBool(), 10000);
        };

        QObject stop_observer;
        bool stopped = false;
        QString fit_chi, fit_status_bar;
        QStringList accepted_state;
        int fit_rows = 0;
        const ToolRunHook prepare = [&](QQuickWindow& window, edi_app::Session& session) {
            QVERIFY(!session.assistant()->showActions());
            QVERIFY(openWorkflowTab(window, QStringLiteral("analysis")));
            auto* model = session.project();
            auto* fit = model->fit();
            const auto ready = [&] { return !model->calculating() && model->readyForEdit() && !fit->running() && !fit->finishing(); };
            QSignalSpy finished(fit, &edi_app::FitViewModel::finished);
            QVERIFY(fit->available());
            fit->start();
            QTRY_VERIFY_WITH_TIMEOUT(finished.count() == 1 && ready(), 120000);
            const auto record = edi::recorded_fit(model->project());
            QVERIFY(record.held() && record.reduced_chi_square);
            fit_chi = format_chi(*record.reduced_chi_square);
            const auto* readout = edi_app::test::status_chi_readout(window);
            QVERIFY(readout && readout->isVisible());
            fit_status_bar = readout->property("text").toString();
            QVERIFY2(fit_status_bar.contains(QChar(u'→')), "The just-finished fit shows both chi-square values");
            QCOMPARE(fit_status_bar.section(QChar(u'→'), -1), fit_chi);
            fit_rows = fit->results()->count();
            QVERIFY(fit_rows > 0);
            auto* results = window.findChild<QObject*>(QStringLiteral("fit.results"));
            QVERIFY(results);
            QTRY_VERIFY_WITH_TIMEOUT(results->property("opened").toBool(), 10000);
            QVERIFY(QMetaObject::invokeMethod(results, "close"));
            QTRY_VERIFY_WITH_TIMEOUT(!results->property("visible").toBool(), 10000);

            auto* scale_item = model->parameterNamed(scale_name);
            QVERIFY(scale_item && scale_item->isFree());
            scale_item->setValue(1.8 * scale_item->value());
            QTRY_VERIFY_WITH_TIMEOUT(ready() && model->modified() && !fit->changedSinceFit().isEmpty(), 60000);
            QSignalSpy saved(&session, &edi_app::Session::localProjectSaved);
            QVERIFY2(session.save(), qPrintable(session.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(saved.count() == 1 && ready() && !model->saving() && !model->modified(), 60000);
            accepted_state = stagedState(*model->assistantProject());
            edi::Project edited = model->project();
            edited.calculate(edi::DueEstimates::Defer);
            QVERIFY(edited.experiment().data);
            const auto& pattern = *edited.experiment().data;
            QCOMPARE(pattern.intensity_calc.size(), pattern.intensity_meas.size());
            QCOMPARE(pattern.intensity_meas_su.size(), pattern.intensity_meas.size());
            QCOMPARE(pattern.calc_status.size(), pattern.intensity_meas.size());
            double chi_squared = 0.0;
            int points = 0;
            for (std::size_t i = 0; i < pattern.intensity_meas.size(); ++i) {
                if (pattern.calc_status[i] != "incl") continue;
                const double sigma = pattern.intensity_meas_su[i];
                QVERIFY(std::isfinite(sigma) && sigma > 0.0);
                const double residual = (pattern.intensity_meas[i] - pattern.intensity_calc[i]) / sigma;
                chi_squared += residual * residual;
                ++points;
            }
            QVERIFY(record.n_data_points && record.n_free_parameters);
            QCOMPARE(points, *record.n_data_points);
            const int degrees_of_freedom = points - *record.n_free_parameters;
            QVERIFY(degrees_of_freedom > 0 && std::isfinite(chi_squared));
            const double edited_chi = chi_squared / degrees_of_freedom;
            QVERIFY2(format_chi(edited_chi) != fit_chi,
                     "The edited model's calculated chi-square differs from the earlier fit at the displayed precision");
            check_result(window, fit_status_bar, fit_chi, fit_rows);
            if (QTest::currentTestFailed()) return;

            // Stop the admitted native job while the owner is still delivering its start, before it can take a result.
            connect(fit, &edi_app::FitViewModel::runningChanged, &stop_observer, [fit, &stopped] {
                if (!fit->running() || !fit->nativeRunning() || std::exchange(stopped, true)) return;
                fit->cancel();
            });
        };
        const ToolRunHook settled = [&](QQuickWindow& window, edi_app::Session& session) {
            QVERIFY2(stopped, "The assistant's Auto fit was admitted and stopped");
            QTRY_VERIFY_WITH_TIMEOUT(!session.project()->fitHoldsProject() && !session.project()->calculating(), 60000);
            QCOMPARE(stagedState(*session.project()->assistantProject()), accepted_state);
            // Rollback shows the previous saved fit record, which has only the final chi-square.
            check_result(window, fit_chi, fit_chi, fit_rows);
        };
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        QList<QJsonObject> answers;
        const QJsonObject args{{"givens", QJsonObject{{"subset", QJsonArray{scale_name}}}}};
        toolAnswers(directory, storage.filePath(QStringLiteral("receipt")),
                    {QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", args}}}, false, answers, prepare, settled);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(answers.size(), 1);
        QCOMPARE(answers.front().value("status").toString(), QStringLiteral("cancelled"));
        QVERIFY(!answers.front().value("adopted").toBool());
        QCOMPARE(answers.front().value("accepted_restored"), QJsonValue(true));
    }

    // ADR-0171 holds or frees a displacement tensor as a whole. FullProf fits both independent Y2 terms (SPODI
    // reference, codes 28 and 29), even though the off-diagonal term is below two standard uncertainties.
    void autoFitOnY2o3FitsCoordinatesAndTensors() {
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_y2o3-spodi/project");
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
                                entry.path == "structure.atom_site_aniso[Y2].adp_11";
            if (wanted && (!entry.parameter->free.get() || entry.parameter->value.get() == start[entry.path]))
                unfitted << QString::fromStdString(entry.path);
        }
        QVERIFY2(unfitted.isEmpty(), qPrintable(unfitted.join(", ")));
        auto varied = edi::varied_by_fit(after);
        std::erase_if(varied, [](const auto& name) { return !name.starts_with("y2o3.atom_site_aniso.Y2.adp_"); });
        const std::set<std::string> independentY2{"y2o3.atom_site_aniso.Y2.adp_11", "y2o3.atom_site_aniso.Y2.adp_12"};
        QVERIFY2(varied == independentY2, "The retained fit varied both independent Y2 tensor terms together");
        for (const auto& slot : edi::named_slots(after)) {
            if (independentY2.contains(slot.unique_name))
                QVERIFY2(slot.parameter->free.get(), slot.unique_name.c_str());
        }
        bool y1_fitted = false;
        for (const auto& entry : edi::parameter_entries(after))
            if (entry.parameter && entry.path.starts_with("structure.atom_site_aniso[Y1].adp_") &&
                entry.parameter->free.get() && entry.parameter->value.get() != start[entry.path])
                y1_fitted = true;
        QVERIFY(y1_fitted);
    }

    static QMap<QString, double> fitValues(edi::Project& project, bool includeDependent = false) {
        QMap<QString, double> rows;
        for (const auto& entry : edi::parameter_entries(project))
            if (entry.parameter && (includeDependent || entry.parameter->dependence == edi::Dependence::Independent))
                rows.insert(QString::fromStdString(entry.path), entry.parameter->value.get());
        return rows;
    }

    // The Co2SiO4 2 K fixture starts with FCJ S/L, D/L and the magnetic modes at zero. A reduced or undone shape
    // step gives its reason and the moment step is kept. A continuing retry keeps the preceding fit's values.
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
                if (entry.parameter && (entry.category == "iso_magneticmode" || entry.path.ends_with(".broad_lorentz_y")))
                    entry.parameter->value = 0.0;
            edi::save_project_as(project, dir);
        }
        // The FCJ profile, S/L and D/L at 0, as the project file spells it.
        const QString file = QString::fromStdString(dir) + "/experiments/d20.edi";
        QString text = fileText(file);
        QVERIFY(text.contains("_peak_profile.function cwl_tch_pseudo_voigt\n"));
        // Found by its name: how the file writes the number is no part of this case.
        const auto lorentz = QRegularExpression(R"(^_instrument_profile\.broad_lorentz_y[ \t]+(\S+)\n)", QRegularExpression::MultilineOption)
                                 .match(text);
        QVERIFY2(lorentz.hasMatch(), "The project names its Lorentzian width");
        QCOMPARE(lorentz.captured(1).section('(', 0, 0).toDouble(), 0.0);
        text.replace("_peak_profile.function cwl_tch_pseudo_voigt\n", "_peak_profile.function cwl_tch_pseudo_voigt_fcj\n");
        text.replace(lorentz.captured(), lorentz.captured() + "_instrument_profile.asym_fcj_sl 0\n_instrument_profile.asym_fcj_dl 0\n");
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
        // The project holds no background: the one the fit estimates is on it from the first press, and a trial that is
        // not kept is taken back by a click on Undo before the next one.
        QPointF pointer;
        QStringList clicks;
        QList<qsizetype> points;
        QStringList results;
        QList<qsizetype> resultPresses;
        QMap<qsizetype, QMap<QString, double>> continuedFrom, retryStarts;
        QMap<qsizetype, QSet<QString>> heldAtRetry;
        QObject observer;
        connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&](const QPointF& point) { pointer = point; });
        connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&, session, contentItem = window->contentItem()] {
            const auto on = [&](const char* name) {
                auto* button = namedItem(contentItem, name);
                return button && button->isVisible() && sceneBox(*button).contains(pointer);
            };
            if (on("appBar.button.undo")) clicks << "undo";
            if (!on("statusBar.fit.button")) return;
            const auto inputs = session->project()->fit()->stagedInputs();
            clicks << (inputs ? QString::fromStdString(inputs->kind) : QString());
            points << qsizetype(session->project()->assistantProject()->experiments.front()->background.size());
            if (inputs && inputs->kind == "retry") {
                const auto press = clicks.size() - 1;
                retryStarts.insert(press, fitValues(*session->project()->assistantProject()));
                for (const auto& path : inputs->held) heldAtRetry[press].insert(QString::fromStdString(path));
            }
        });
        auto* fit = session->project()->fit();
        connect(fit, &edi_app::FitViewModel::stepTextChanged, &observer, [&, fit] {
            if (fit->running() || fit->stagedText().isEmpty() || fit->stepText() == fit->stagedText()) return;
            const auto press = clicks.size() - 1;
            results << fit->stepText();
            resultPresses << press;
            if (fit->stepText().endsWith(" · continues"))
                // The trial's values are published immediately after its status.
                QTimer::singleShot(0, &observer, [&, press] {
                    continuedFrom.insert(press, fitValues(*session->project()->assistantProject()));
                });
        });
        assistant->send("Read and fit this project.");
        const auto lines = [&] { return fileText(receipt + ".results").split('\n', Qt::SkipEmptyParts); };
        QTRY_COMPARE_WITH_TIMEOUT(lines().size(), 1, shown ? 450000 : 300000);
        QTRY_COMPARE_WITH_TIMEOUT(assistant->state(), QString("idle"), 10000);
        const auto answer = QJsonDocument::fromJson(lines().at(0).toUtf8()).object();
        const auto report = answer.value("report").toObject();
        QVERIFY2(!report.isEmpty(), QJsonDocument(answer).toJson().constData());
        QJsonObject asymmetry, magnetic;
        for (const auto& value : report.value("stages").toArray()) {
            const auto stage = value.toObject();
            if (stage.value("name").toString() == "profile.shape") asymmetry = stage;
            if (stage.value("name").toString() == "structure.moments") magnetic = stage;
        }
        const auto said = QJsonDocument(report.value("stages").toArray()).toJson(QJsonDocument::Compact);
        if (shown) {
            qInfo().noquote() << "clicks:" << clicks.join(", ");
            QVERIFY2(!points.isEmpty() && points.front() >= 2 && points.count(points.front()) == points.size(), "The estimated background is shown");
            QVERIFY2(clicks.contains("retry"), qPrintable(clicks.join(", ")));
            bool continued = false, rejected = false;
            for (qsizetype i = 0; i < results.size(); ++i) {
                const auto press = resultPresses.at(i);
                const bool undoes = clicks.value(press + 1) == "undo";
                if (results.at(i).endsWith(" · rejected")) {
                    rejected = true;
                    QVERIFY2(undoes && clicks.value(press + 2) != "undo", "A rejected FCJ trial has exactly one Undo");
                } else if (results.at(i).endsWith(" · continues")) {
                    continued = true;
                    QVERIFY2(!undoes && clicks.value(press + 1) == "retry", "An FCJ continuation retries without Undo");
                    QVERIFY2(continuedFrom.contains(press) && retryStarts.contains(press + 1),
                             "The finished trial and its retry both supply visible values");
                    const auto from = continuedFrom.value(press);
                    const auto next = retryStarts.value(press + 1);
                    const auto held = heldAtRetry.value(press + 1);
                    for (auto it = from.cbegin(); it != from.cend(); ++it)
                        if (next.contains(it.key()) && !held.contains(it.key()))
                            QVERIFY2(next.value(it.key()) == it.value(),
                                     qPrintable("A continuing retry keeps the preceding FCJ result for " + it.key()));
                }
            }
            QVERIFY2(continued && rejected, "This FCJ fixture exercises both continuation and rejection");
        }
        // Whatever the group of the peak shape does not keep has its reason.
        QVERIFY2(!asymmetry.isEmpty(), said.constData());
        const auto shape = asymmetry.value("status").toString();
        QVERIFY2(QStringList({"accepted", "reduced", "undone"}).contains(shape), said.constData());
        QVERIFY2(shape == "accepted" || !asymmetry.value("reason").toString().isEmpty(), said.constData());
        // The group of the moments runs and is kept.
        QVERIFY2(!magnetic.isEmpty(), said.constData());
        const auto status = magnetic.value("status").toString();
        QVERIFY2(status == "accepted" || status == "reduced", said.constData());
        QVERIFY2(report.value("status").toString() == "completed", qPrintable(report.value("status").toString()));
        // S/L and D/L are back at their start unless a later fit determined them; the modes moved.
        QStringList fitted;
        for (const auto& row : report.value("parameters").toArray()) fitted << row.toObject().value("path").toString();
        const bool kept = std::any_of(fitted.begin(), fitted.end(), [](const auto& path) { return path.contains("asym_fcj"); });
        bool moved = false;
        for (auto& entry : edi::parameter_entries(*session->project()->assistantProject())) {
            if (!entry.parameter) continue;
            if (entry.path.find("asym_fcj") != std::string::npos) QVERIFY(kept ? entry.parameter->value.get() > 0 : entry.parameter->value.get() == 0);
            if (entry.category == "iso_magneticmode") moved = moved || entry.parameter->value.get() != 0.0;
        }
        QVERIFY2(moved, "The magnetic stage moved the mode amplitudes from 0");
    }
    // The shipped Co2SiO4 2 K example with its magnetic site Co1 given anisotropic U displacements. The fit follows such
    // a tensor as the cell changes, so a plain Fit with the cell free fits it, and the Auto fit frees the cell too.
    static edi::Project magneticTensorProject(const QTemporaryDir& storage) {
        auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_2k/project");
        project.path = storage.path().toStdString();
        project.metadata.path = project.path;
        // The source ties two isotropic displacements. The tensor witness uses Co1 as Uani,
        // so keep the authored Co2 value and disable just that incompatible source constraint.
        const auto tie = std::ranges::find_if(project.constraints, [](const auto& constraint) {
            return constraint->id.value() == "biso_Co2";
        });
        if (tie == project.constraints.end() || !(*tie)->enabled)
            throw std::runtime_error("The source fixture must provide the enabled Co2-to-Co1 isotropic constraint");
        (*tie)->enabled = false;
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
            const auto answering = [&](QQuickWindow& window, edi_app::Session& session) {
                auto* model = session.project();
                QObject::connect(model, &edi_app::ProjectViewModel::oneWayAsked, model, [&, model](int, const QString& name) {
                    asked.append(name);
                    answerWithAClick(window, name, replies.isEmpty() ? agreed : replies.takeFirst(), model);
                });
            };
            toolAnswers(project, receipt, tools, shown, out, answering);
        };

        const QString dense = QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lab6-echidna_fcj-asymmetry/project");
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
        answers(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco_simulation/project"), storage.filePath("simulation"),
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

        // A fit refused before it starts brings the accepted fit back, which only a single or joint fit leaves: after a
        // scan and an edit of the assistant's, keeping the scan's results restores nothing (edi ADR-0055).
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
    // The standard fit asked of the assistant on a scan that has results: the user is asked before they are replaced.
    // No keeps every file of them and the assistant hears that; Yes fits the scan again. A user may take their time: an
    // answer after more than the 10 s a shown step has counts the same.
    void standardFitAsksBeforeItReplacesAScansResults_data() {
        QTest::addColumn<bool>("shown");
        QTest::addColumn<bool>("agreed");
        QTest::addColumn<int>("after");
        QTest::newRow("normal, no") << false << false << 0;
        QTest::newRow("normal, yes") << false << true << 0;
        QTest::newRow("shown, no") << true << false << 0;
        QTest::newRow("shown, yes") << true << true << 0;
        QTest::newRow("normal, no after 12 s") << false << false << 12000;
        QTest::newRow("normal, yes after 12 s") << false << true << 12000;
        QTest::newRow("shown, no after 12 s") << true << false << 12000;
        QTest::newRow("shown, yes after 12 s") << true << true << 12000;
    }
    void standardFitAsksBeforeItReplacesAScansResults() {
        QFETCH(bool, shown);
        QFETCH(bool, agreed);
        QFETCH(int, after);
        QTemporaryDir storage;
        QVERIFY2(storage.isValid(), "The answers need a folder");
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const edi::Project archived = edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/project_archive/pd-neut-cwl_cosio-d20_scan-3f.zip");
        const QString scan = QString::fromStdString(archived.scan_data_root);
        const auto removeScan = qScopeGuard([&] { QDir(scan).removeRecursively(); });
        QStringList asked;
        bool answered = false;
        const ToolRunHook answering = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            connect(model, &edi_app::ProjectViewModel::oneWayAsked, model, [&, model](int, const QString& name) {
                asked.append(name);
                answerWithAClick(window, name, agreed, model, after, [&] { answered = true; });
            });
        };
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{}}}};
        // Every file a fit of the scan leaves, by its path: its bytes and when it was written.
        const auto results = [&scan] {
            QMap<QString, QPair<QByteArray, QDateTime>> files;
            for (QDirIterator it(scan + "/analysis", QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
                QFile file(it.next());
                if (file.open(QIODevice::ReadOnly)) files.insert(file.fileName(), {file.readAll(), QFileInfo(file).lastModified()});
            }
            return files;
        };
        QList<QJsonObject> first;
        toolAnswers(scan, storage.filePath("first"), tools, shown, first, answering);
        if (QTest::currentTestFailed()) return;
        QVERIFY2(asked.isEmpty(), "A scan without results is fitted without a question");
        const auto counts = first.at(0).value("scan").toObject();
        QVERIFY2(counts.value("files").toInt() == 3 && counts.value("fitted").toInt() > 0,
                 QJsonDocument(first.at(0)).toJson(QJsonDocument::Compact).constData());
        const auto held = results();
        const QString table = scan + "/analysis/results.csv";
        QVERIFY2(held.contains(table) && !held.value(table).first.isEmpty(), "The first fit leaves the scan's results");

        QList<QJsonObject> again;
        toolAnswers(scan, storage.filePath("again"), tools, shown, again, answering);
        if (QTest::currentTestFailed()) return;
        const auto said = QJsonDocument(again.at(0)).toJson(QJsonDocument::Compact);
        QVERIFY2(asked == QStringList{"statusBar.fit.againDialog"},
                 qPrintable("The user is asked once before the results are replaced; asked: " + asked.join(", ") + "; answer: " + said));
        QVERIFY2(answered, qPrintable("The assistant's call waits for the user's answer; it ended before with: " + said));
        if (agreed) {
            QVERIFY2(again.at(0).value("status").toString() == "done" && again.at(0).value("scan").toObject() == counts, said.constData());
            QVERIFY2(results().value(table).second > held.value(table).second, "The agreed fit writes the scan's results again");
        } else {
            QVERIFY2(again.at(0).value("status").toString() == "refused" &&
                         again.at(0).value("message").toString().contains("kept the scan's fit results"), said.constData());
            QVERIFY2(results() == held, "Every file of the earlier results stays as it was");
        }
    }
    // A scan fitted from another model than the one it has now: the assistant is told its result is not current, as the
    // status bar says Outdated.
    void scanFittedFromAnotherModelIsNotCurrent() {
        QTemporaryDir storage;
        QVERIFY2(storage.isValid(), "The answers need a folder");
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const edi::Project archived = edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/project_archive/pd-neut-cwl_cosio-d20_scan-3f.zip");
        const QString scan = QString::fromStdString(archived.scan_data_root);
        const auto removeScan = qScopeGuard([&] { QDir(scan).removeRecursively(); });
        const auto current = [](const QJsonObject& answer) { return answer.value("native_state").toObject().value("fit_result_current"); };
        const QJsonObject look{{"tool", "inspect_project"}, {"arguments", QJsonObject{}}};
        QList<QJsonObject> fitted;
        toolAnswers(scan, storage.filePath("fitted"), {QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{}}}, look}, false, fitted);
        if (QTest::currentTestFailed()) return;
        QVERIFY(fitted.at(0).value("scan").toObject().value("fitted").toInt() > 0);
        QCOMPARE(current(fitted.at(1)), QJsonValue(true));

        QList<QJsonObject> changed;
        const ToolRunHook changeTheModel = [](QQuickWindow&, edi_app::Session& session) {
            auto* project = session.project();
            auto* cell = project->parameterNamed(QStringLiteral("cosio.cell.length_a"));
            QVERIFY(cell);
            QVERIFY(!project->fit()->outOfDate());
            cell->setFree(false);
            QTRY_VERIFY_WITH_TIMEOUT(project->readyForEdit() && !project->calculating(), 30000);
            QVERIFY(project->fit()->outOfDate());
        };
        toolAnswers(scan, storage.filePath("changed"), {look}, false, changed, changeTheModel);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(current(changed.at(0)), QJsonValue(false));
    }
    // Show actions plays each Fit with the group's Free boxes and starting values, and names it in the status bar,
    // chat and closing table. The ordinary run takes one chat step. Both end at the same parameters.
    void fitSequenceShownStageByStage() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        struct FitClick {
            QString group, kind, title;
            int number = 0;
            QSet<QString> boxes, inputBoxes;
            std::optional<QSet<QString>> accepted;  // the free terms kept, where the fit was accepted
            QStringList staleValues;
            std::optional<double> cell, keptCell;
            bool mixedSiteTie = false;
        };
        struct Seen {
            int presses = 0;
            int starts = 0;
            int steps = 0;
            QStringList titles;  // the title each stage's chat step is drawn with
            QStringList tables;  // the closing tables' lines
            bool last = false;   // whether nothing but the answer follows them
            QStringList chis;  // every chi2 the status bar showed, in order
            QJsonObject result;  // the tool's sequence report
            QList<FitClick> fits;
        };
        // The marked terms in the HRPT fixture, grouped by the neutron CW diagram in ADR-0171.
        QVERIFY(!untied_lbco().isEmpty());
        auto fixture = edi::load_project(untied_lbco().toStdString());
        QString cellPath;
        double initialCell = 0.0;
        QSet<QString> marked, scale, background;
        QMap<QString, QSet<QString>> groups;
        for (const auto& entry : edi::parameter_entries(fixture)) {
            if (!entry.parameter || !entry.parameter->free.get() || entry.parameter->dependence != edi::Dependence::Independent) continue;
            const auto path = QString::fromStdString(entry.path);
            marked.insert(path);
            if (entry.category == "linked_structure" && entry.name == "scale") scale.insert(path);
            if (entry.category == "background" && entry.name == "intensity") background.insert(path);
            if (entry.category == "cell" || entry.name == "calib_twotheta_offset" ||
                (entry.category == "instrument_profile" && entry.name.starts_with("broad_gauss_")))
                groups["profile.cell"].insert(path);
            if (entry.category == "instrument_profile" && entry.name.starts_with("broad_lorentz_"))
                groups["profile.shape"].insert(path);
            if (entry.category == "preferred_orientation" && entry.name == "march_r")
                groups["structure.effects"].insert(path);
            if (entry.category == "atom_site" && entry.name == "adp_iso" && entry.row_label != "Ba")
                groups["structure.displacements"].insert(path);
            if (entry.category == "cell" && entry.name == "length_a") {
                cellPath = path;
                initialCell = entry.parameter->value.get();
            }
        }
        QVERIFY2(!cellPath.isEmpty() && !scale.isEmpty() && !background.isEmpty() &&
                     !groups.value("profile.shape").isEmpty() && !groups.value("structure.effects").isEmpty() &&
                     !groups.value("structure.displacements").isEmpty(),
                 "The authored HRPT input exercises separate profile and structure groups");
        // Every fit of the run in order, from the fixture's own terms and ADR-0171. The profile's groups come first, each
        // beside what the profile kept, then the structure's with the profile fixed, each with the scale and background.
        // This pattern does not determine the orientation's r beside the displacements, so their retry holds it (rule 12)
        // and everything together is fitted without it. The term held is then asked again, and as it stays held,
        // everything is fitted once more from the project's own values. La leads the mixed-site tie.
        struct FitStep {
            QString group, kind;
            QSet<QString> own;   // the terms the report gives the group
            QSet<QString> free;  // the boxes ticked at its Fit click, and kept free when the fit is accepted
            bool accepted = true;
            QSet<QString> held{};
        };
        const auto cell = groups.value("profile.cell") | scale | background, shape = groups.value("profile.shape");
        const auto orientation = groups.value("structure.effects"), displacements = groups.value("structure.displacements");
        const auto intensity = scale | background, everything = cell | shape | orientation | displacements;
        QCOMPARE(orientation.size(), 1);
        QVERIFY2((marked - everything) == QSet<QString>{QStringLiteral("structure.atom_sites[Ba].adp_iso")},
                 "The fixture's only marked follower is the Ba displacement");
        const QList<FitStep> steps{
            {"profile.cell", "first", cell, cell},
            {"profile.shape", "first", shape, cell | shape},
            {"structure.scale", "first", scale, intensity},
            {"structure.effects", "first", orientation, intensity | orientation},
            {"structure.displacements", "first", displacements, intensity | orientation | displacements, false},
            {"structure.displacements", "retry", displacements, intensity | displacements, true, orientation},
            {"everything", "first", everything - orientation, everything - orientation},
            {"weak_terms", "first", orientation, everything, false},
            {"everything", "first", everything, everything, false},
        };
        const auto described = [](const QString& group, const QString& kind, const QSet<QString>& terms, const QString& held = {}) {
            QStringList names(terms.cbegin(), terms.cend());
            names.sort();
            return group + " " + kind + ": " + names.join(", ") + (held.isEmpty() ? QString() : "; holds " + held);
        };
        QStringList reported, ticked, kept;
        for (const auto& step : steps) {
            QStringList held;
            for (const auto& path : step.held) held << path + " as undetermined:" + path;
            reported << described(step.group, step.kind, step.own, held.join(", "));
            ticked << described(step.group, step.kind, step.free);
            if (step.accepted) kept << ticked.last();
        }
        // Where a run leaves the list, or nothing.
        const auto difference = [](const QStringList& actual, const QStringList& expected) {
            for (qsizetype i = 0; i < std::max(actual.size(), expected.size()); ++i)
                if (actual.value(i) != expected.value(i))
                    return QStringLiteral("fit %1 is\n  %2\nand not\n  %3").arg(i + 1).arg(actual.value(i, "none"), expected.value(i, "none"));
            return QString();
        };
        const QString project = storage.filePath("project");
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", staged_call(untied_lbco(), project)}}};
        const auto run = [&](bool shown, Seen& seen) {
            QPointF pointer;
            QObject observer;
            const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
                auto* assistant = session.assistant();
                auto* model = session.project();
                auto* fit = model->fit();
                connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer,
                        [&](const QPointF& point) { pointer = point; });
                connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&, fit, model, contentItem = window.contentItem()] {
                    auto* button = namedItem(contentItem, "statusBar.fit.button");
                    if (!button || !button->isVisible() || !sceneBox(*button).contains(pointer)) return;
                    ++seen.presses;
                    const auto inputs = fit->stagedInputs();
                    if (!inputs || !inputs->project) return;
                    FitClick click{.group = QString::fromStdString(inputs->name), .kind = QString::fromStdString(inputs->kind),
                                   .title = fit->stepText(), .number = inputs->number, .boxes = {}, .inputBoxes = {},
                                   .accepted = {}, .staleValues = {}, .cell = {}, .keptCell = {},
                                   .mixedSiteTie = hasMixedSiteTie(*model->assistantProject())};
                    const auto* table = model->parameters();
                    QMap<QString, double> values;
                    for (int row = 0; row < table->rowCount(); ++row) {
                        const auto* item = qobject_cast<edi_app::ParameterItem*>(table->item(row, "parameter"));
                        if (!item) continue;
                        values.insert(item->path(), item->value());
                        if (item->isFree()) click.boxes.insert(item->path());
                        if (item->path() == cellPath) click.cell = item->value();
                    }
                    for (const auto& path : marked)
                        if (!values.contains(path)) click.staleValues << path;
                    for (const auto& path : inputs->free) click.inputBoxes.insert(QString::fromStdString(path));
                    for (const auto& entry : edi::parameter_entries(*inputs->project)) {
                        if (!entry.parameter || entry.parameter->dependence != edi::Dependence::Independent) continue;
                        const auto path = QString::fromStdString(entry.path);
                        const auto shownValue = values.constFind(path);
                        if (shownValue != values.cend() && *shownValue != entry.parameter->value.get())
                            click.staleValues << path;
                    }
                    seen.fits << std::move(click);
                });
                connect(fit, &edi_app::FitViewModel::stepTextChanged, &observer, [&, fit] {
                    if (seen.fits.isEmpty() || fit->running()) return;
                    auto& click = seen.fits.last();
                    if (fit->stepText() != click.title + QStringLiteral(" · accepted")) return;
                    if (const auto* accepted = fit->stagedAccepted(); accepted && !accepted->structures.empty())
                        click.keptCell = accepted->structures.front()->cell.length_a.value.get();
                    if (const auto* free = fit->stagedFree()) {
                        click.accepted.emplace();
                        for (const auto& path : *free) click.accepted->insert(QString::fromStdString(path));
                    }
                });
                connect(fit, &edi_app::FitViewModel::goodnessOfFitChanged, &observer, [&, fit] {
                    const auto text = fit->goodnessOfFit();
                    if (!text.isEmpty() && (seen.chis.isEmpty() || seen.chis.last() != text)) seen.chis << text;
                });
                connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, fit] {
                    if (fit->running() && fit->stagedSequenceOpen()) ++seen.starts;
                });
            };
            const ToolRunHook settled = [&](QQuickWindow& window, edi_app::Session& session) {
                // EDI_WORKING_SHOTS names a folder for a screenshot of the closing tables in every theme and icon style.
                if (const QString shots = qEnvironmentVariable("EDI_WORKING_SHOTS"); shown && !shots.isEmpty()) {
                    auto* engine = qmlEngine(&window);
                    auto* colors = engine->singletonInstance<QObject*>("EasyApplication.Gui.Style", "Colors");
                    auto* fonts = engine->singletonInstance<QObject*>("EasyApplication.Gui.Style", "Fonts");
                    QTest::qWait(2000);  // the panel is still sliding in
                    for (int theme = 0; theme < 2; ++theme)
                        for (const QString& style : fonts->property("iconStyles").toStringList()) {
                            QVERIFY(colors->setProperty("theme", theme) && fonts->setProperty("iconStyle", style));
                            QTest::qWait(600);
                            QVERIFY(window.grabWindow().save(QDir(shots).filePath(
                                QStringLiteral("report-%1-%2.png").arg(theme == 0 ? "light" : "dark", style).replace(' ', '_'))));
                        }
                }
                // The steps after this run's own message; the home may hold earlier runs' history before it.
                auto* rows = session.assistant()->messages();
                int sent = rows->rowCount();
                while (sent > 0 && !(rows->text(sent - 1, "kind") == "user" && rows->text(sent - 1, "text") == "Read and fit this project.")) --sent;
                QVERIFY2(sent > 0, "The run's own message is in the chat");
                QStringList kinds;
                for (int row = sent; row < rows->rowCount(); ++row) {
                    kinds << rows->text(row, "kind");
                    const auto payload = rows->data(rows->index(row, 0), rows->roleNames().key("payload")).toJsonObject();
                    if (payload.value("type") == "fitSequenceReport") {
                        seen.tables << payload.value("report_tables").toString().split('\n', Qt::SkipEmptyParts);
                        seen.last = true;
                        continue;
                    }
                    if (rows->text(row, "kind") == "activity") {
                        ++seen.steps;
                        seen.last = false;
                    }
                    if (payload.value("type") == "fitSequenceStage") seen.titles << payload.value("caption").toString();
                }
                qInfo().noquote() << "run_fit_sequence" << (shown ? "shown" : "ordinary") << "rows:" << kinds.join(",");
                if (!shown) return;
                // The link the report ends with opens the Report page by a click.
                const auto reportPage = [&] {
                    QList<QQuickItem*> items{window.contentItem()};
                    while (!items.isEmpty()) {
                        auto* item = items.takeLast();
                        items += item->childItems();
                        if (QByteArrayView(item->metaObject()->className()).startsWith("ReportPage")) return item->property("current").toBool();
                    }
                    return false;
                };
                const auto linkPoint = [&]() -> std::optional<QPointF> {
                    QList<QQuickItem*> items{window.contentItem()};
                    while (!items.isEmpty()) {
                        auto* item = items.takeLast();
                        items += item->childItems();
                        if (!item->isVisible() || !item->inherits("QQuickTextEdit") || !item->property("text").toString().contains("Open Report page")) continue;
                        const int width = qCeil(item->width());
                        for (int up = 4; up < item->height(); up += 4)
                            for (int x = 4; x < width; x += 12) {
                                const qreal y = item->height() - up;
                                QString link;
                                QMetaObject::invokeMethod(item, "linkAt", Q_RETURN_ARG(QString, link), Q_ARG(qreal, qreal(x)), Q_ARG(qreal, y));
                                const auto point = item->mapToScene({qreal(x), y});
                                if (link == "edi:report" && window.contentItem()->contains(point)) return point;
                            }
                    }
                    return std::nullopt;
                };
                QVERIFY(!reportPage());
                std::optional<QPointF> at;
                QTRY_VERIFY2_WITH_TIMEOUT(takesPresses(window), "The chat has slid back before the user presses", 2000);
                QTRY_VERIFY([&] { at = linkPoint(); return at.has_value(); }());
                QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, at->toPoint());
                QTRY_VERIFY(reportPage());
                // While another fit's result is on that page this report does not link to it. Undo of that fit brings this
                // report's own result back, and the link with it (edi ADR-0149).
                auto* fit = session.project()->fit();
                const auto own = fit->resultKey();
                // The same after the project is saved and opened again.
                QTemporaryDir folder;
                edi::save_project(*session.project()->assistantProject(), folder.filePath("saved").toStdString());
                QVERIFY(!own.isEmpty());
                QCOMPARE(edi_app::FitViewModel::resultKeyOf(edi::load_project(folder.filePath("saved").toStdString()).fit_result), own);
                fit->start();
                QTRY_VERIFY_WITH_TIMEOUT(!fit->running() && fit->resultKey() != own, 120000);
                QTRY_VERIFY(!linkPoint());
                QVERIFY(session.project()->assistantProject()->fit_result.held());
                session.project()->undo();
                QTRY_COMPARE(fit->resultKey(), own);
                QTRY_VERIFY(linkPoint().has_value());
            };
            QList<QJsonObject> out;
            toolAnswers(project, storage.filePath(shown ? "shown" : "ordinary"), tools, shown, out,
                        watch, settled, 300000);
            if (QTest::currentTestFailed()) return;
            QCOMPARE(out.size(), 1);
            seen.result = out.at(0).value("report").toObject();
            QVERIFY2(!seen.result.isEmpty(), QJsonDocument(out.at(0)).toJson().constData());
            qInfo().noquote() << "run_fit_sequence" << (shown ? "shown:" : "ordinary:") << seen.presses << "presses,"
                              << seen.steps << "steps, chi2" << seen.chis.join(" | ");
        };
        Seen ordinary, shown;
        run(false, ordinary);
        if (QTest::currentTestFailed()) return;
        run(true, shown);
        if (QTest::currentTestFailed()) return;

        const auto stages = ordinary.result.value("stages").toArray();
        QStringList played;  // the stages that fit something, each with its chi2 as the status bar writes it
        for (const auto& value : stages) {
            const auto stage = value.toObject();
            if (stage.value("status").toString() == "skipped") continue;
            const auto chi = [](const QJsonValue& v) {
                return QString::fromStdString(edi::shown_text("fit_result.reduced_chi_square", v.toDouble()));
            };
            const auto status = stage.value("status").toString();
            played << ((status == "accepted" || status == "reduced" ? QStringLiteral("%1→%2") : QStringLiteral("%1kept,trial%2"))
                           .arg(chi(stage.value("chi_square_before")), chi(stage.value("chi_square_after"))));
        }
        QVERIFY2(played.size() >= 2, QJsonDocument(ordinary.result).toJson().constData());

        // Show actions OFF: unchanged, one tool step and nothing pressed.
        QCOMPARE(ordinary.presses, 0);
        QCOMPARE(ordinary.steps, 1);
        // Either way the fit closes with a table of its stages, and a link to the Report page has the fitted values' place.
        for (const auto* seen : {&ordinary, &shown}) {
            qInfo().noquote() << "tables:\n" + seen->tables.join('\n');
            const auto end = seen->tables.size();
            QVERIFY2(seen->last && end > 0 && seen->tables.first() == QString::fromUtf8("| Step | Kept | χ² before → after | Rwp | Iterations | Outcome |"),
                     qPrintable(seen->tables.join('\n')));
            QVERIFY(!seen->tables.contains("| Parameter | Value |") && !seen->tables.contains("| Step | 0 of 0 |"));
            // Before it, what was held and why, when something was.
            const auto held = seen->tables.indexOf("| Held | At | Why |");
            QCOMPARE(held > 0 ? end - held - 2 : 0, seen->result.value("held").toArray().size());
            // And every agreement factor of what was kept.
            const auto agreement = std::find_if(seen->tables.begin(), seen->tables.end(), [](const auto& line) { return line.startsWith("| Agreement "); }) - seen->tables.begin();
            QVERIFY2(agreement < end && seen->tables.at(agreement).count('|') == 6, qPrintable(seen->tables.join('\n')));
            QCOMPARE(seen->tables.at(agreement + 2).count('%'), 3);
            const auto fitted = seen->tables.mid(2, agreement - 2);
            QVERIFY(fitted.size() >= played.size());
            QCOMPARE(fitted.size(), seen->result.value("fits").toArray().size());  // one for each click
            // Reasons name parameters as the other tables do, never by their paths.
            for (const auto& line : fitted)
                QVERIFY2(!line.contains("experiment.") && !line.contains("structure.") && !line.contains("undetermined"), qPrintable(line));
            for (qsizetype i = 0; i < played.size(); ++i)
                QVERIFY2(!fitted.filter("| Step " + QString::number(i + 1) + ": ").isEmpty() &&
                             fitted.filter("| Step " + QString::number(i + 1) + ": ").last().remove(' ').contains(played.at(i)),
                         qPrintable(played.at(i) + " / " + fitted.join('\n')));
        }

        // Each report on its own names every fit of the list, and nothing else.
        for (const auto* seen : {&ordinary, &shown}) {
            const QString which = seen == &shown ? "shown report: " : "ordinary report: ";
            const auto ran = seen->result.value("stages").toArray();
            QStringList actual;
            for (const auto& value : seen->result.value("fits").toArray()) {
                const auto row = value.toObject();
                const int index = row.value("stage_index").toInt(-1);
                QVERIFY2(index >= 0 && index < ran.size(), qPrintable(which + "a fit names no step"));
                const auto step = ran.at(index).toObject();
                QSet<QString> own;
                for (const auto& path : step.value("tried").toArray()) own.insert(path.toString());
                QStringList held;
                for (const auto& path : row.value("held").toArray()) held << path.toString() + " as " + step.value("reason").toString();
                actual << described(row.value("stage").toString(), row.value("kind").toString(), own, held.join(", "));
            }
            const auto other = difference(actual, reported);
            QVERIFY2(other.isEmpty(), qPrintable(which + other));
            const auto held = seen->result.value("held").toArray();
            QVERIFY2(held.size() == 1 && held.at(0).toObject().value("path").toString() == *orientation.cbegin() &&
                         held.at(0).toObject().value("rule").toString() == "undetermined",
                     qPrintable(which + QJsonDocument(held).toJson(QJsonDocument::Compact)));
        }
        // And so do the boxes on screen at each Fit click, and the terms kept free after each accepted fit.
        QStringList clicked, accepted;
        QSet<QString> profile, structure;  // what each pass keeps for the first joint Fit
        for (const auto& click : std::as_const(shown.fits)) {
            clicked << described(click.group, click.kind, click.boxes);
            if (!click.accepted) continue;
            accepted << described(click.group, click.kind, *click.accepted);
            if (click.group.startsWith("profile.")) profile = *click.accepted;
            if (click.group.startsWith("structure.")) structure = *click.accepted;
        }
        auto other = difference(clicked, ticked);
        QVERIFY2(other.isEmpty(), qPrintable("Fit clicks: " + other));
        other = difference(accepted, kept);
        QVERIFY2(other.isEmpty(), qPrintable("accepted: " + other));
        QCOMPARE(profile | structure, everything - orientation);

        // Show actions ON: each actual fit, including a retry or a restart, has its own click and chat entry.
        const auto shownStages = shown.result.value("stages").toArray();
        const auto shownFits = shown.result.value("fits").toArray();
        QCOMPARE(shownStages.size(), stages.size());
        QVERIFY2(shown.result.value("fits_indexed").toBool(), "Each visible Fit points to its own report step");
        QVERIFY2(shown.fits.size() > 2 && shown.fits.size() == shown.presses && shown.fits.size() == shown.starts &&
                     shown.fits.size() == shownFits.size(),
                 "Each actual fit starts once, on its own staged Fit click");
        QVERIFY2(ordinary.starts == 0, "The ordinary sequence starts no staged fits in the app");
        QVERIFY2(shown.fits.first().cell == initialCell, "The first Fit shows the HRPT fixture's starting cell");
        QVERIFY2(shown.steps >= shown.titles.size() && shown.steps <= shown.titles.size() + 2,
                 qPrintable(QStringLiteral("%1 chat steps for %2 clicks").arg(shown.steps).arg(shown.titles.size())));
        QCOMPARE(shown.titles.size(), shown.presses);
        // Each says its number and what it frees, the same in the chat and in the closing table (the owner, 2026-12-21).
        QStringList rowNames;
        for (const auto& line : shown.tables.mid(2)) {
            if (!line.startsWith("| Step ")) break;
            rowNames << line.section('|', 1, 1).trimmed();
        }
        QCOMPARE(rowNames.size(), shown.titles.size());
        qInfo().noquote() << "Step names:" << rowNames.join(" / ");
        int previous = -1, number = 0;
        std::optional<double> profileCell;
        for (qsizetype i = 0; i < shownFits.size(); ++i) {
            const auto row = shownFits.at(i).toObject();
            const auto& click = shown.fits.at(i);
            const int index = row.value("stage_index").toInt(-1);
            QVERIFY2(index >= 0 && index >= previous && index < shownStages.size(), "Fit indices follow the report order");
            const auto stage = shownStages.at(index).toObject();
            QVERIFY2(stage.value("status").toString() != "skipped" && stage.value("name").toString() == click.group &&
                         row.value("stage").toString() == click.group && row.value("kind").toString() == click.kind,
                     qPrintable(rowNames.at(i)));
            if (index != previous) ++number;
            previous = index;
            const auto& title = rowNames.at(i);
            QVERIFY2(click.number == number && title.startsWith(QStringLiteral("Step %1: ").arg(number)) &&
                         click.title.startsWith(title) && shown.titles.at(i).startsWith(title + " "),
                     qPrintable(click.title + " / " + shown.titles.at(i) + " / " + title));
            QVERIFY2(shown.titles.at(i).contains(QChar(0x2192)) || shown.titles.at(i).contains("trial"), qPrintable(shown.titles.at(i)));
            QVERIFY2(click.boxes == click.inputBoxes,
                     qPrintable(title + ": extra " + QStringList((click.boxes - click.inputBoxes).values()).join(", ") +
                                "; missing " + QStringList((click.inputBoxes - click.boxes).values()).join(", ")));
            QVERIFY2(click.staleValues.isEmpty() && click.cell.has_value(),
                     qPrintable(title + ": missing or different parameter values: " + click.staleValues.join(", ")));

            QCOMPARE(title.contains("second attempt"), i == shownFits.size() - 1);
            if (click.group.startsWith("profile.")) {
                if (click.keptCell) profileCell = click.keptCell;
            } else if (click.group.startsWith("structure.")) {
                QVERIFY2(profileCell.has_value() && *profileCell != initialCell && click.cell == profileCell,
                         qPrintable(title + ": the fixed cell still shows the changed value kept by the profile"));
            }
            if (click.group == "structure.displacements")
                QVERIFY2(click.mixedSiteTie, "The La and Ba displacement relation is enabled before the displacement Fits");
        }
        // The displacements are named by the dictionary's title.
        const auto displacement = QString::fromStdString(edi::category_label("atom_site_aniso"));
        for (const auto& name : {QStringLiteral("Preferred orientations r"), displacement, QStringLiteral("All parameters at once")})
            QVERIFY2(!rowNames.filter(QRegularExpression("^Step \\d+: " + QRegularExpression::escape(name))).isEmpty(), qPrintable(rowNames.join(" / ")));
        QStringList statusBar;
        for (const auto& text : shown.chis) statusBar << QString(text).remove(QRegularExpression("\\s"));
        for (const auto& expected : played)
            QVERIFY2(statusBar.contains(expected), qPrintable(expected + " not among " + statusBar.join(" | ")));

        // The same fit either way, to the fit's own uncertainty.
        const auto byPath = [](const QJsonObject& result) {
            QHash<QString, QJsonObject> rows;
            for (const auto& value : result.value("parameters").toArray()) rows.insert(value.toObject().value("path").toString(), value.toObject());
            return rows;
        };
        const auto before = byPath(ordinary.result), after = byPath(shown.result);
        QVERIFY(!before.isEmpty());
        QCOMPARE(QSet<QString>(after.keyBegin(), after.keyEnd()), QSet<QString>(before.keyBegin(), before.keyEnd()));
        for (auto it = before.cbegin(); it != before.cend(); ++it) {
            const double a = it->value("value").toDouble(), b = after.value(it.key()).value("value").toDouble();
            const double su = it->value("su").toDouble(0.0);
            const double tolerance = std::isfinite(su) && su > 0 ? su : 1e-6 * std::max(1.0, std::abs(a));
            QVERIFY2(std::abs(a - b) <= tolerance, qPrintable(QStringLiteral("%1: %2 vs %3 (su %4)").arg(it.key()).arg(a).arg(b).arg(su)));
        }
        const double chiOff = ordinary.result.value("reduced_chi_square").toDouble();
        const double chiOn = shown.result.value("reduced_chi_square").toDouble();
        QVERIFY2(std::abs(chiOff - chiOn) <= 1e-6 * std::max(1.0, chiOff), qPrintable(QStringLiteral("%1 vs %2").arg(chiOff).arg(chiOn)));
    }

    // Nothing ticked and a term held at the end: shown or not, Auto fit gives the reason, the rows and the held terms that
    // the same run of the command line gives.
    void aTermHeldAtTheEndGivesTheSameRowsAsTheCommandLine_data() {
        QTest::addColumn<bool>("shown");
        QTest::newRow("Show actions off") << false;
        QTest::newRow("Show actions on") << true;
    }
    void aTermHeldAtTheEndGivesTheSameRowsAsTheCommandLine() {
        QFETCH(bool, shown);
        const auto recording = qgetenv("EDI_UI_RECORD_RESULTS");
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto restoreRecording = qScopeGuard([recording] {
            if (recording.isNull()) qunsetenv("EDI_UI_RECORD_RESULTS");
            else qputenv("EDI_UI_RECORD_RESULTS", recording);
        });
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const auto project = storage.filePath("project");
        auto source = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_hs-hrpt/project");
        for (edi::NamedSlot& slot : edi::named_slots(source)) slot.parameter->free = false;
        edi::save_project_as(source, project.toStdString());
        auto plain = edi::load_project(project.toStdString());
        const auto expected = edi::run_fit_sequence(plain, {});
        QVERIFY2(!expected.held.empty(), "The command line holds a term at the end");
        QStringList rows, held;
        for (const auto* row : expected.in_order())
            rows << QString::fromStdString(row->name + " " + row->status + " " + row->reason);
        for (const auto& row : expected.held) held << QString::fromStdString(row.path + " " + row.rule);
        // The fit of everything is kept, and the second one from the project's own values ends no lower.
        const QStringList everything{QStringLiteral("everything accepted "), QStringLiteral("everything undone higher_end")};
        QCOMPARE(rows.filter(QRegularExpression("^everything ")), everything);
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"},
                                           {"arguments", QJsonObject{{"purpose", "Fit the model"}, {"givens", QJsonObject{}}}}}};
        QList<QJsonObject> out;
        toolAnswers(project, storage.filePath("receipt"), tools, shown, out, {}, {}, shown ? 330000 : 240000);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(out.size(), 1);
        const auto report = out.at(0).value("report").toObject();
        QStringList seen, kept;
        for (const auto& value : report.value("stages").toArray()) {
            const auto row = value.toObject();
            seen << row.value("name").toString() + ' ' + row.value("status").toString() + ' ' + row.value("reason").toString();
        }
        for (const auto& value : report.value("held").toArray())
            kept << value.toObject().value("path").toString() + ' ' + value.toObject().value("rule").toString();
        QCOMPARE(report.value("status").toString(), QString::fromStdString(expected.status));
        QCOMPARE(report.value("reason").toString(), QString::fromStdString(expected.reason));
        QCOMPARE(seen, rows);
        QCOMPARE(kept, held);
    }
    // With Show actions every fit the assistant runs is a click on Fit, of a series and of several datasets too, and a
    // trial the standard fit does not keep is taken back by a click on Undo: the values shown before it are back, then
    // the next fit's boxes are set and Fit is clicked again.
    void everyAssistantFitIsAClick_data() {
        QTest::addColumn<QString>("project");
        QTest::addColumn<QString>("tool");
        QTest::addColumn<bool>("undo");
        const QString cli = QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/");
        QTest::newRow("series") << QString() << "run_fit" << false;
        QTest::newRow("series, standard fit asked") << QString() << "run_fit_sequence" << false;
        QTest::newRow("two datasets") << cli + "pd-neut-tof_ferrite-austenite-beer_joint/project" << "run_fit_sequence" << false;
        QTest::newRow("LBCO keeps its trials") << cli + "pd-neut-cwl_lbco-hrpt/project" << "run_fit_sequence" << false;
        QTest::newRow("held width term") << cli + "pd-neut-cwl_cosio-d20_2k/project" << "run_fit_sequence" << true;
        QTest::newRow("out of iterations") << QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/auto_fit_cell/angle-not-ended")
                                          << "run_fit_sequence" << true;
        // ADR-0171 starts with all the ticked boxes; the two magnetic fixtures exercise the shown path from that start.
        QTest::newRow("ticked, Co2SiO4") << cli + "pd-neut-cwl_cosio-d20_2k/project" << "run_fit_sequence" << true;
        QTest::newRow("ticked, a term kept") << cli + "sc-neut-cwl_tb2ti2o7-heidi/project" << "run_fit_sequence" << true;
    }
    void everyAssistantFitIsAClick() {
        QFETCH(QString, project);
        QFETCH(QString, tool);
        QFETCH(bool, undo);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        QString scan;
        if (project.isEmpty())
            project = scan = QString::fromStdString(
                edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/project_archive/pd-neut-cwl_cosio-d20_scan-3f.zip").scan_data_root);
        const auto removeScan = qScopeGuard([&] { if (!scan.isEmpty()) QDir(scan).removeRecursively(); });
        const QString fixture = QString::fromUtf8(QTest::currentDataTag());
        const bool tickedCo2 = fixture == "ticked, Co2SiO4";
        const bool tickedHeidi = fixture == "ticked, a term kept";
        const bool ticked = tickedCo2 || tickedHeidi;
        const bool exhausted = fixture == "out of iterations";
        // Fit ordinals start at one. The target zero denotes the project before the assistant acts.
        // Co2SiO4 restarts after Fit 2, refuses its second attempt at Fit 4, and takes back the final trial.
        // HEiDi takes back two trials with costly holds, restarts after Fit 3, and takes back the final trial.
        struct UndoTarget {
            qsizetype fit;
            QStringList setToOpening;
        };
        const QString radius = QStringLiteral("experiment.extinction.domain_radius");
        const QMap<qsizetype, UndoTarget> undoTargets = tickedCo2
            ? QMap<qsizetype, UndoTarget>{{2, {0, {}}}, {4, {2, {}}}, {6, {5, {}}}}
            : tickedHeidi ? QMap<qsizetype, UndoTarget>{{2, {1, {radius}}}, {3, {0, {}}}, {6, {5, {radius}}}, {7, {5, {}}}}
                          : QMap<qsizetype, UndoTarget>{};
        QPointF pointer;
        QStringList clicks, unclicked;  // in order: "fit" and "undo"; fits begun with no click
        QStringList hidden;           // fits whose ticked boxes are not the fit's
        QStringList unseen, unnamed;
        QStringList fitGroups;
        QStringList lingering;        // moves away from Fit that left it hovered
        QStringList ends;             // what the status bar says of each fit's result
        QList<qsizetype> endClicks;    // position of the Fit press when each result was shown
        int named = 0, lastNumber = 0;
        QString lastStage, lastGroup;
        std::string lastKind;
        QList<qsizetype> sharedFirstSteps;
        QStringList barTexts, steps, tableRows;  // what the status bar, the chat's steps and its table say of each click
        // Each button the pointer pressed, how often, and how often its own clicked() followed.
        struct Pressed {
            QPointer<QQuickItem> item;
            QString name;
            int presses = 0;
            std::unique_ptr<QSignalSpy> clicked;
        };
        std::vector<Pressed> pressed;
        QPointer<edi_app::ParameterFilterModel> filter;  // of the Analysis table
        QStringList refiltered;                          // changes of its filters that no choice of a category made
        bool watched = false;                            // the table was on screen
        bool opened = false, chosen = false;             // the last press was on the category picker, or on its choice
        using FitValues = QMap<QString, double>;
        struct EditorWrite {
            QString path;
            double value;
            QPointer<QQuickItem> editor;
            bool shown = false;
        };
        struct UndoClick {
            FitValues start, kept;
            std::optional<FitValues> restored;
            QList<EditorWrite> writes;
            std::set<std::string> freeBefore, freeAfter;
        };
        FitValues sequenceStart, lastKept;
        QMap<qsizetype, FitValues> fitStarts, solverStarts, publishedFits;
        bool fitAwaitsPublication = false;
        QMap<int, UndoClick> undoClicks;  // by position among the Fit and Undo presses
        QStringList jumped;  // values on screen at a click that its fit does not start from
        bool fitClicked = false;
        int followingUndo = -1;
        FitValues previousValues;
        QPointer<QQuickItem> previousEditor;
        QList<QPointer<edi_app::ParameterItem>> boundItems;
        QObject observer;
        QSignalMapper undoSignal;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            auto* fit = model->fit();
            auto* assistant = session.assistant();
            if (ticked) sequenceStart = fitValues(*model->assistantProject(), true);
            std::set<std::string> openingPaths;
            for (const auto& entry : edi::parameter_entries(*model->assistantProject()))
                if (entry.parameter) openingPaths.insert(entry.path);
            const auto observeEditors = [&, model, root = window.contentItem()] {
                if (followingUndo < 0) return;
                auto& writes = undoClicks[followingUndo].writes;
                QQuickItem* editor = nullptr;
                QString editorPath;
                QList<QQuickItem*> items{root};
                while (!items.isEmpty() && !editor) {
                    auto* item = items.takeLast();
                    if (!item->isVisible() || item->opacity() == 0) continue;
                    items += item->childItems();
                    if (!item->objectName().endsWith(".popup.value") || !item->isEnabled() ||
                        item->property("readOnly").toBool()) continue;
                    auto* popup = item;
                    const QPointF center = sceneBox(*item).center();
                    bool exposed = !item->boundingRect().isEmpty() && sceneBox(*root).contains(center);
                    for (auto* parent = item->parentItem(); parent; parent = parent->parentItem()) {
                        if (parent->clip() && !sceneBox(*parent).contains(center)) exposed = false;
                        if (parent->objectName() == "Menu") popup = parent;
                    }
                    auto* overlay = popup->parentItem();
                    if (!exposed || popup == item || !overlay ||
                        overlay->childAt(overlay->mapFromScene(center).x(), overlay->mapFromScene(center).y()) != popup) continue;
                    if (const auto* parameter = qobject_cast<edi_app::ParameterItem*>(item->property("item").value<QObject*>())) {
                        editor = item;
                        editorPath = parameter->path();
                    }
                }
                const auto values = fitValues(*model->assistantProject(), true);
                for (auto it = values.cbegin(); it != values.cend(); ++it) {
                    const auto previous = previousValues.constFind(it.key());
                    if (previous != previousValues.cend() && *previous == it.value()) continue;
                    const bool original = editor && editor == previousEditor && editorPath == it.key() &&
                                          sceneBox(*editor).contains(pointer);
                    writes.append(EditorWrite{it.key(), it.value(), original ? editor : nullptr});
                }
                for (auto it = previousValues.cbegin(); it != previousValues.cend(); ++it)
                    if (!values.contains(it.key())) writes.append(EditorWrite{it.key(), it.value(), nullptr});
                if (!writes.isEmpty() && !writes.last().shown && writes.last().editor) {
                    auto& write = writes.last();
                    if (editor != write.editor || editorPath != write.path || values.value(write.path) != write.value)
                        write.editor.clear();
                    else {
                        bool valid = false;
                        const auto displayed = QLocale().toDouble(editor->property("text").toString(), &valid);
                        write.shown = valid && displayed == write.value;
                    }
                }
                previousValues = values;
                previousEditor = editor;
            };
            if (ticked) {
                auto* sample = new QTimer(&observer);
                sample->setInterval(10);
                sample->setTimerType(Qt::PreciseTimer);
                connect(sample, &QTimer::timeout, &observer, observeEditors);
                connect(model, &edi_app::ProjectViewModel::recalculated, &observer, observeEditors);
                connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer, observeEditors);
                auto* table = model->parameters();
                const auto bind = [&, table, observeEditors] {
                    for (int row = 0; row < table->rowCount(); ++row) {
                        auto* item = qobject_cast<edi_app::ParameterItem*>(table->item(row, "parameter"));
                        if (!item || boundItems.contains(item)) continue;
                        boundItems.append(item);
                        connect(item, &edi_app::ParameterItem::valueChanged, &observer, observeEditors);
                    }
                };
                bind();
                connect(table, &QAbstractItemModel::rowsInserted, &observer, bind);
                connect(table, &QAbstractItemModel::dataChanged, &observer, bind);
                sample->start();
            }
            connect(&undoSignal, &QSignalMapper::mappedInt, &observer, [&, model](int press) {
                auto undoClick = undoClicks.find(press);
                if (undoClick == undoClicks.end()) return;
                undoClick->restored = fitValues(*model->assistantProject(), ticked);
                undoClick->freeAfter = edi::free_parameters(*model->assistantProject());
                if (ticked) {
                    previousValues = *undoClick->restored;
                    previousEditor.clear();
                    followingUndo = press;
                }
            }, Qt::QueuedConnection);
            connect(model, &edi_app::ProjectViewModel::recalculated, &observer, [&, model] {
                if (!std::exchange(fitAwaitsPublication, false)) return;
                const auto values = fitValues(*model->assistantProject(), ticked);
                publishedFits.insert(endClicks.constLast(), values);
                if (ends.constLast().endsWith(" · accepted")) lastKept = values;
            });
            connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&, contentItem = window.contentItem()](const QPointF& point) {
                pointer = point;
                auto* table = namedItem(contentItem, "parameters.list");
                if (auto* rows = table ? qobject_cast<edi_app::ParameterFilterModel*>(table->property("sourceModel").value<QObject*>()) : nullptr; rows && rows != filter) {
                    filter = rows;
                    watched = true;
                    const auto changed = [&, rows] {
                        if (!chosen) refiltered << QStringLiteral("'%1' %2 '%3' '%4' after %5").arg(rows->categoryFilter()).arg(int(rows->variability())).arg(rows->datablockFilter(), rows->nameFilter(), clicks.join(","));
                    };
                    connect(rows, &edi_app::ParameterFilterModel::categoryFilterChanged, &observer, changed);
                    connect(rows, &edi_app::ParameterFilterModel::variabilityChanged, &observer, changed);
                    connect(rows, &edi_app::ParameterFilterModel::datablockFilterChanged, &observer, changed);
                    connect(rows, &edi_app::ParameterFilterModel::nameFilterChanged, &observer, changed);
                }
                // The button the pointer sets off from is no longer hovered, so its tooltip goes.
                auto* button = namedItem(contentItem, "statusBar.fit.button");
                if (button && button->isVisible() && !sceneBox(*button).contains(point) && button->property("hovered").toBool()) lingering << clicks.join(", ");
            });
            connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&, model, fit, observeEditors, openingPaths = std::move(openingPaths), contentItem = window.contentItem()] {
                const auto on = [&](const char* name) {
                    auto* button = namedItem(contentItem, name);
                    return button && button->isVisible() && sceneBox(*button).contains(pointer);
                };
                chosen = opened;
                opened = on("parameters.category");
                QVERIFY2(!fitAwaitsPublication, "The Fit publishes its values before the next shown press");
                if (on("statusBar.fit.button")) {
                    observeEditors();
                    followingUndo = -1;
                    const auto values = fitValues(*model->assistantProject(), ticked);
                    if (!ticked && clicks.isEmpty()) sequenceStart = lastKept = values;
                    fitStarts.insert(clicks.size(), values);
                    clicks << "fit";
                    fitClicked = true;
                }
                if (on("appBar.button.undo")) {
                    undoClicks.insert(int(clicks.size()), UndoClick{sequenceStart, lastKept, std::nullopt, {},
                                                                  edi::free_parameters(*model->assistantProject()), {}});
                    clicks << "undo";
                }
                if (const auto inputs = fit->stagedInputs(); on("statusBar.fit.button") && inputs) {
                    const auto before = fitValues(*model->assistantProject());
                    // The boxes ticked, whatever the table's filters show, are the fit's.
                    edi_app::ParameterFilterModel freeRows;
                    freeRows.setSourceModel(model->parameters());
                    freeRows.setVariability(edi_app::ParameterFilterModel::Free);
                    std::set<std::string> listed;
                    for (int row = 0; row < freeRows.rowCount(); ++row)
                        if (const auto* item = freeRows.parameterAt(row)) listed.insert(item->path().toStdString());
                    // A correction tried by Auto fit can live only in its candidate copy. Every other
                    // free input must have a checked box in the real project, irrespective of filtering.
                    static const std::map<std::string, std::pair<std::string, QString>> trialEffects{
                        {"effect.absorption", {"absorption", "absorption"}},
                        {"effect.preferred_orientation", {"preferred_orientation", "preferred orientation"}}};
                    auto expectedBoxes = inputs->free;
                    std::set<std::string> projectPaths;
                    for (const auto& entry : edi::parameter_entries(*model->assistantProject()))
                        if (entry.parameter) projectPaths.insert(entry.path);
                    QSet<QString> trialPaths;
                    if (const auto effect = trialEffects.find(inputs->name); effect != trialEffects.end()) {
                        const auto& [category, title] = effect->second;
                        if (fit->stepText().contains(title, Qt::CaseInsensitive))
                            for (const auto& entry : edi::parameter_entries(*inputs->project)) {
                                if (entry.category == category && !projectPaths.contains(entry.path) && !openingPaths.contains(entry.path)) {
                                    expectedBoxes.erase(entry.path);
                                    trialPaths.insert(QString::fromStdString(entry.path));
                                }
                            }
                    }
                    const auto starts = fitValues(*inputs->project);
                    if (ticked) solverStarts.insert(clicks.size() - 1, fitValues(*inputs->project, true));
                    for (auto it = starts.cbegin(); it != starts.cend(); ++it) {
                        if (trialPaths.contains(it.key())) continue;
                        const auto live = before.constFind(it.key());
                        if (live == before.cend() || *live != it.value()) {
                            const auto value = live == before.cend() ? QStringLiteral("no project row")
                                                                    : QString::fromStdString(std::format("{}", *live));
                            const auto expected = QString::fromStdString(std::format("{}", it.value()));
                            jumped << QStringLiteral("%1 %2: %3, not %4").arg(clicks.count("fit")).arg(it.key(), value, expected);
                        }
                    }
                    if (listed != expectedBoxes) hidden << QString::fromStdString(inputs->name) +
                        QStringLiteral(" %1 of %2 project boxes").arg(listed.size()).arg(expectedBoxes.size());
                    const auto& shown = model->assistantProject()->experiments[std::size_t(model->currentExperimentIndex())]->name.value();
                    const auto name = QString::fromStdString(inputs->name);
                    fitGroups << name;
                    ++named;
                    if (std::find(inputs->experiments.begin(), inputs->experiments.end(), std::string(shown)) == inputs->experiments.end())
                        unseen << name;
                    // By its number and what its stage adds, the same at each of its clicks; a retry says what it holds.
                    // The dictionary's own titles where the app takes them from it.
                    static const auto displacement = QString::fromStdString(edi::category_label("atom_site_aniso"));
                    static const std::map<std::string, QString> words{
                        {"structure.displacements", displacement}, {"structure.coordinates", "Atomic coordinates"},
                        {"first_fit", "All selected parameters at once"}, {"everything", "All parameters at once"}};
                    static const QRegularExpression numbered(QString::fromUtf8("^Step (\\d+): ([^·]+?)(?: · |$)"));
                    const auto match = numbered.match(fit->stepText());
                    const int number = match.captured(1).toInt();
                    const auto stage = match.captured(2);
                    const auto expected = words.find(inputs->name);
                    const bool sharedFirstStep = inputs->kind == "first" && lastKind == "scales" &&
                                                 name == lastGroup && lastNumber == 1 && barTexts.size() == 1;
                    const bool ordered = orderedFitStep(inputs->kind, sharedFirstStep, stage == lastStage, number, lastNumber);
                    bool said = match.hasMatch() && (expected == words.end() || stage.startsWith(expected->second)) &&
                                fit->stepText().contains(QString::fromUtf8(" · retry")) == (inputs->kind == "retry") &&
                                fit->stepText().contains(" held") == (inputs->kind == "retry" && !inputs->held.empty());
                    if (sharedFirstStep) {
                        said = said && !barTexts.isEmpty() && fit->stepText() != barTexts.constLast();
                        sharedFirstSteps << barTexts.size();
                    }
                    lastNumber = number;
                    lastStage = stage;
                    lastGroup = name;
                    lastKind = inputs->kind;
                    barTexts << fit->stepText();
                    // One dataset is named; several are said to be fitted together, with their number when some are left out.
                    const auto all = model->assistantProject()->experiments.size();
                    if (all > 1 && inputs->experiments.size() == 1) said = said && fit->stepText().contains(QString::fromStdString(inputs->experiments.front()));
                    else if (all > 1) said = said && fit->stepText().contains("joint") && fit->stepText().contains(" of ") == (inputs->experiments.size() < all);
                    if (!said || !ordered) unnamed << name + ": " + fit->stepText();
                }
                static const QRegularExpression buttons(
                    "^(statusBar\\.fit\\.button|appBar\\.button\\.undo|parameters\\.free\\.\\d+|constraint\\.(enabled|remove)\\.\\d+|"
                    "alias\\.remove\\.\\d+|aliases\\.append|constraints\\.append)$");
                QList<QQuickItem*> items{contentItem};
                while (!items.isEmpty()) {
                    auto* item = items.takeLast();
                    items += item->childItems();
                    if (!item->isVisible() || !buttons.match(item->objectName()).hasMatch() || !sceneBox(*item).contains(pointer)) continue;
                    auto known = std::find_if(pressed.begin(), pressed.end(), [&](const auto& row) { return row.item == item && row.name == item->objectName(); });
                    if (known == pressed.end()) {
                        known = pressed.insert(pressed.end(), Pressed{item, item->objectName(), 0, std::make_unique<QSignalSpy>(item, SIGNAL(clicked()))});
                        if (known->name == "appBar.button.undo")
                            QObject::connect(item, SIGNAL(clicked()), &undoSignal, SLOT(map()));
                    }
                    if (known->name == "appBar.button.undo") undoSignal.setMapping(item, int(clicks.size() - 1));
                    ++known->presses;
                }
            });
            const bool sequence = !edi::fits_a_scan(*model->assistantProject());
            connect(fit, &edi_app::FitViewModel::stepTextChanged, &observer, [&, fit, win = &window] {
                if (fit->running() || fit->stagedText().isEmpty() || fit->stepText() == fit->stagedText()) return;
                ends << fit->stepText();
                endClicks << clicks.size() - 1;
                if (ticked || fit->stepText().endsWith(" · accepted")) fitAwaitsPublication = true;
                // EDI_WORKING_SHOTS names a folder for a screenshot of each result, each in the next theme and icon style.
                const QString shots = qEnvironmentVariable("EDI_WORKING_SHOTS");
                if (shots.isEmpty()) return;
                QTimer::singleShot(300, win, [win, shots, at = int(ends.size())] {
                    auto* engine = qmlEngine(win);
                    auto* colors = engine->singletonInstance<QObject*>("EasyApplication.Gui.Style", "Colors");
                    auto* fonts = engine->singletonInstance<QObject*>("EasyApplication.Gui.Style", "Fonts");
                    const auto styles = fonts->property("iconStyles").toStringList();
                    win->grabWindow().save(QDir(shots).filePath(QStringLiteral("stage-%1-%2-%3.png").arg(QTest::currentDataTag()).arg(at)
                                                                    .arg(fonts->property("iconStyle").toString()).replace(' ', '_')));
                    colors->setProperty("theme", at % 2);
                    fonts->setProperty("iconStyle", styles.at((at / 2) % styles.size()));
                });
            });
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, fit, sequence] {
                if (!fit->running() || (sequence && !fit->stagedSequenceOpen())) return;  // taking the result is no fit
                if (!std::exchange(fitClicked, false)) unclicked << QString::number(clicks.size());
            });
        };
        // Two datasets have more boxes than a test has time to click: their scales and widths go through every kind of
        // fit, of both datasets and of one.
        QJsonObject arguments;
        QJsonArray asked_for;
        if (QString::fromUtf8(QTest::currentDataTag()) == "two datasets") {
            QJsonArray subset;
            auto source = edi::load_project(project.toStdString());
            for (const auto& entry : edi::parameter_entries(source))
                if (entry.parameter && entry.parameter->dependence == edi::Dependence::Independent && entry.block_kind == "experiment" &&
                    (entry.path.ends_with("].scale") || entry.path.find(".broad_gauss_") != std::string::npos))
                    subset << QString::fromStdString(entry.path);
            QVERIFY(subset.size() > 2);
            asked_for = subset;
        }
        // The Lorentz widths, one of which its check holds, on the 2k-point copy: drawing the full pattern after each
        // fit is what took the time, so the row stays inside the nightly limit of 240 s per test with every Undo,
        // re-selection and Fit click kept.
        if (QString::fromUtf8(QTest::currentDataTag()) == "held width term") {
            QJsonArray subset;
            auto source = edi::load_project(project.toStdString());
            for (const auto& entry : edi::parameter_entries(source))
                if (entry.parameter && entry.parameter->dependence == edi::Dependence::Independent &&
                    entry.path.find(".broad_lorentz_") != std::string::npos)
                    subset << QString::fromStdString(entry.path);
            asked_for = subset;
        }
        if (exhausted) {
            // Same offset-only case as auto_fit_cell.projects.project_files("angle-not-ended").
            const QJsonArray offset{QStringLiteral("experiment.instrument.calib_twotheta_offset")};
            arguments = {{"purpose", "Fit the model with Auto fit"}, {"givens", QJsonObject{{"subset", offset}}}};
        } else if (scan.isEmpty() && !ticked) {
            const QString copy = storage.filePath("staged");
            arguments = staged_call(project, copy, asked_for);
            project = copy;
        }
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* rows = session.assistant()->messages();
            for (int row = 0; row < rows->rowCount(); ++row) {
                // The chat keeps the earlier rows' runs: only what follows this run's own message counts.
                if (rows->text(row, "kind") == "user") {
                    steps.clear();
                    tableRows.clear();
                }
                const auto payload = rows->data(rows->index(row, 0), rows->roleNames().key("payload")).toJsonObject();
                if (payload.value("type") == "fitSequenceStage") steps << payload.value("caption").toString();
                if (payload.value("type") == "fitSequenceReport")
                    for (const auto& line : payload.value("report_tables").toString().split('\n'))
                        if (line.startsWith("| Step ") && !line.startsWith("| Step |")) tableRows << line.section(" | ", 0, 0).mid(2);
            }
        };
        QList<QJsonObject> out;
        toolAnswers(project, storage.filePath("clicks"), {QJsonObject{{"tool", tool}, {"arguments", arguments}}}, true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(out.size(), 1);
        qInfo().noquote() << "clicks:" << clicks.join(", ") << QJsonDocument(out.at(0)).toJson(QJsonDocument::Compact).left(300);
        QVERIFY2(clicks.count("fit") > 0, QJsonDocument(out.at(0)).toJson().constData());
        QVERIFY2(lingering.isEmpty(), qPrintable("Fit still hovered after: " + lingering.join(" | ")));
        QVERIFY2(unclicked.isEmpty(), qPrintable("Fits begun with no click, after click: " + unclicked.join(", ")));
        if (!scan.isEmpty()) {
            QCOMPARE(clicks.count("fit"), 1);
            QCOMPARE(out.at(0).value("scan").toObject().value("files").toInt(), 3);
        } else {
            QCOMPARE(out.at(0).value("status").toString(), exhausted ? QString("error") : QString("done"));
        }
        if (undo) QVERIFY2(clicks.contains("undo"), qPrintable(clicks.join(", ")));
        // Each is the button's own click, not a pointer drawn over it.
        QStringList silent;
        int undone = 0, boxes = 0;
        for (const auto& [item, name, presses, clicked] : pressed) {
            if (clicked->count() != presses) silent << QStringLiteral("%1 %2 of %3").arg(name).arg(clicked->count()).arg(presses);
            if (name == "appBar.button.undo") undone += presses;
            if (name.startsWith("parameters.free.")) boxes += presses;
        }
        QVERIFY2(silent.isEmpty(), qPrintable("Pressed with no clicked(): " + silent.join(", ")));
        QCOMPARE(undone, int(clicks.count("undo")));
        QVERIFY2(unseen.isEmpty(), qPrintable("Fits of patterns not shown: " + unseen.join(", ")));
        QVERIFY2(hidden.isEmpty(), qPrintable("Boxes ticked at the click: " + hidden.join(", ")));
        QVERIFY2(jumped.isEmpty(), qPrintable("Values on screen that the fit does not start from: " + jumped.join(" | ")));
        if (scan.isEmpty()) {
            QVERIFY2(boxes > 0, "At least one single Free box was clicked");
            // Every fit's result is said, and every rejected one is followed by its Undo.
            QCOMPARE(ends.size(), clicks.count("fit"));
            qInfo().noquote() << "ends:" << ends.join(" | ");
            QCOMPARE(named, int(clicks.count("fit")));
            // Each click has one step in the chat and one row in its table, under the name the status bar gave it.
            QCOMPARE(barTexts.size(), clicks.count("fit"));
            if (exhausted) {
                // The offset-only hand-back also describes the two groups that had nothing left to fit.
                QCOMPARE(barTexts.size(), 1);
                QCOMPARE(steps.size(), 3);
                QCOMPARE(tableRows.size(), 3);
                QCOMPARE(steps.at(1), QStringLiteral("Step 2: 2θ offset (undone: nothing left to fit)"));
                QCOMPARE(steps.at(2), QStringLiteral("Step 3: 2θ offset (undone: nothing left to fit)"));
                QCOMPARE(tableRows.at(1), QStringLiteral("Step 2: 2θ offset"));
                QCOMPARE(tableRows.at(2), QStringLiteral("Step 3: 2θ offset"));
            } else {
                QCOMPARE(steps.size(), barTexts.size());
                QCOMPARE(tableRows.size(), barTexts.size());
            }
            qInfo().noquote() << "clicks shown as:" << tableRows.join(" / ");
            // The table keeps its filters between clicks.
            QVERIFY(watched);
            QVERIFY2(refiltered.isEmpty(), qPrintable("Filters changed with no click: " + refiltered.join(" | ")));
            const auto report = out.at(0).value("report").toObject();
            // A skipped report row adds no Fit or Undo to the playback.
            const auto rows = report.value("stages").toArray();
            const auto fits = report.value("fits").toArray();
            QVERIFY2(!fits.isEmpty() && fits.size() == clicks.count("fit") && report.value("fits_indexed").toBool(),
                     "Each visible Fit click has its indexed report record");
            int previous = -1;
            for (const auto& fit : fits) {
                const int index = fit.toObject().value("stage_index").toInt(-1);
                QVERIFY2(index >= 0 && index >= previous && index < rows.size() &&
                             rows.at(index).toObject().value("status").toString() != "skipped",
                         "Fits point in order to steps that ran");
                previous = index;
            }
            const auto lastStep = rows.at(previous).toObject();
            const auto lastStatus = lastStep.value("status").toString();
            QVERIFY2(lastStatus == "accepted" || lastStatus == "reduced" || lastStatus == "undone",
                     QJsonDocument(lastStep).toJson(QJsonDocument::Compact).constData());
            const bool lastRejected = ends.last().contains("rejected");
            QVERIFY2(lastStatus != "undone" || lastRejected, "The status bar names the last undone trial as rejected");
            QVERIFY2(clicks.constLast() == (lastRejected ? "undo" : "fit"), qPrintable(clicks.join(", ")));
            if (exhausted) {
                bool undidLimit = false;
                qsizetype i = 0;
                for (qsizetype press = 0; press < clicks.size(); ++press) {
                    if (clicks.at(press) != "fit") continue;
                    if (fits.at(i).toObject().value("reason").toString() == "not_converged:max_iterations" &&
                        endClicks.at(i) == press && ends.at(i) == barTexts.at(i) + QStringLiteral(" · rejected") &&
                        steps.at(i).contains("iteration limit") && clicks.value(press + 1) == "undo")
                        undidLimit = true;
                    ++i;
                }
                QVERIFY2(undidLimit, "The strict run shows an iteration-limit rejection and clicks Undo for that Fit");
                QCOMPARE(report.value("status").toString(), QString("handed_back"));
                QCOMPARE(report.value("reason").toString(), QString("not_converged:max_iterations"));
                QVERIFY2(report.value("project_restored").toBool(), "The offset limit hands back the restored project");
            } else QVERIFY2(report.value("status").toString() != "handed_back", "This fixture keeps a fitted result");
            if (tickedCo2) {
                const auto attempts = std::ranges::count_if(barTexts, [](const QString& name) {
                    return name.endsWith(", second attempt");
                });
                const bool rejectedTrial = std::ranges::any_of(ends, [](const QString& name) {
                    return name.endsWith(" · rejected");
                });
                QVERIFY2(rejectedTrial && attempts == 1, "The selected Co2SiO4 fixture rejects trials and shows one second attempt");
                QVERIFY2(endClicks.size() >= 4 && barTexts.value(3).endsWith(", second attempt"),
                         "The fourth Fit is the second attempt of the selected Co2SiO4 run");
                const auto scale = endClicks.at(2);
                const auto second = endClicks.at(3);
                const auto openingUndo = undoClicks.constFind(int(scale - 1));
                QVERIFY2(clicks.value(scale - 1) == "undo" && openingUndo != undoClicks.cend() &&
                             openingUndo->restored && *openingUndo->restored == sequenceStart,
                         "The delivered Undo before the scale Fit restores the opening project");
                QVERIFY2(fitGroups.value(2) == "structure.scale" && fitStarts.value(scale) == sequenceStart,
                         "The scale Fit starts from the actual restored opening values");
                auto expected = sequenceStart;
                const QString scalePath = QStringLiteral("experiment.linked_structures[cosio].scale");
                const auto published = publishedFits.constFind(scale);
                QVERIFY2(published != publishedFits.cend() && published->contains(scalePath) &&
                             expected.contains(scalePath), "The scale Fit publishes its own result before the second attempt");
                expected[scalePath] = published->value(scalePath);
                QVERIFY2(*published == expected && fitStarts.value(second) == expected,
                         "The second attempt starts from the opening project with only the published scale changed");
            }
            int rejected = 0, restarts = 0;
            QVERIFY2(!fitAwaitsPublication, "The last Fit publishes its own result before settlement");
            QStringList undoMismatches;
            for (qsizetype i = 0; i < ends.size(); ++i) {
                const auto press = endClicks.at(i);
                const bool actualUndo = clicks.value(press + 1) == "undo";
                const bool rejectedTrial = ends.at(i).endsWith(" · rejected");
                const auto nextGroup = fitGroups.value(i + 1);
                const bool continuesWithHold = i + 1 < fits.size() &&
                    fits.at(i + 1).toObject().value("kind").toString() == "retry";
                const bool startsOver = ends.at(i).endsWith(" · continues") && nextGroup == "first_fit" && !continuesWithHold;
                rejected += rejectedTrial;
                restarts += startsOver;
                const auto target = undoTargets.constFind(i + 1);
                const bool expectedUndo = ticked ? target != undoTargets.cend() : rejectedTrial || startsOver;
                QVERIFY2(actualUndo == expectedUndo && (!actualUndo || clicks.value(press + 2) != "undo"),
                         qPrintable(QStringLiteral("Fit %1 requires %2 visible Undo presses").arg(i + 1).arg(int(expectedUndo))));
                if (actualUndo) {
                    const auto witness = undoClicks.constFind(int(press + 1));
                    QVERIFY2(witness != undoClicks.cend() && witness->restored.has_value(),
                             qPrintable(ends.at(i) + ": the Undo click must publish its own restored values"));
                    QVERIFY2(witness->freeBefore == witness->freeAfter,
                             qPrintable(QStringLiteral("Undo after Fit %1 must preserve every Free box").arg(i + 1)));
                    if (ticked) {
                        auto expected = target->fit == 0 ? sequenceStart : publishedFits.value(endClicks.at(target->fit - 1));
                        const auto checkpoint = target->fit == 0 ? QStringLiteral("the opening project")
                                                                 : QStringLiteral("the published end of Fit %1").arg(target->fit);
                        QVERIFY2(!expected.isEmpty(), qPrintable(QStringLiteral("No snapshot was published for %1").arg(checkpoint)));
                        const auto compare = [&](const FitValues& actual, const QString& boundary) {
                            if (actual == expected) return;
                            const auto prefix = QStringLiteral("After Fit %1, %2 differs from %3").arg(i + 1).arg(boundary, checkpoint);
                            for (auto it = expected.cbegin(); it != expected.cend(); ++it) {
                                const auto value = actual.constFind(it.key());
                                if (value == actual.cend() || *value != it.value())
                                    undoMismatches << QStringLiteral("%1 at %2 (expected %3, found %4)")
                                        .arg(prefix, it.key(), QString::number(it.value(), 'g', 17),
                                             value == actual.cend() ? QStringLiteral("no value") : QString::number(*value, 'g', 17));
                            }
                            for (auto it = actual.cbegin(); it != actual.cend(); ++it)
                                if (!expected.contains(it.key())) undoMismatches << prefix + ": unexpected value " + it.key();
                        };
                        compare(*witness->restored, QStringLiteral("the delivered Undo"));
                        QVERIFY2(witness->writes.size() == target->setToOpening.size(),
                                 qPrintable(QStringLiteral("Undo after Fit %1 requires exactly %2 authored value edits, observed %3")
                                                .arg(i + 1).arg(target->setToOpening.size()).arg(witness->writes.size())));
                        for (qsizetype edit = 0; edit < target->setToOpening.size(); ++edit) {
                            const auto& path = target->setToOpening.at(edit);
                            const auto& write = witness->writes.at(edit);
                            QVERIFY2(sequenceStart.contains(path) && write.path == path && write.value == sequenceStart.value(path) &&
                                         write.shown,
                                     qPrintable(QStringLiteral("After Undo of Fit %1, the original visible %2 editor must deliver its opening value")
                                                    .arg(i + 1).arg(path)));
                            expected[path] = sequenceStart.value(path);
                        }
                        if (i + 1 < endClicks.size()) {
                            const auto next = endClicks.at(i + 1);
                            compare(fitStarts.value(next), QStringLiteral("the screen at the next Fit"));
                            compare(solverStarts.value(next), QStringLiteral("the next solver input"));
                        }
                        continue;
                    }
                    // A separately named second attempt starts from the opening project.
                    const bool secondAttempt = (nextGroup == "first_fit" || nextGroup == "everything") &&
                                               barTexts.value(i + 1).endsWith(", second attempt");
                    const auto& expected = startsOver || secondAttempt ? witness->start : witness->kept;
                    QVERIFY2(!expected.isEmpty(), qPrintable(ends.at(i) + ": missing the values that preceded the trial"));
                    QCOMPARE_EQ(*witness->restored, expected);
                }
            }
            QCOMPARE(undone, ticked ? undoTargets.size() : rejected + restarts);
            QVERIFY2(undoMismatches.isEmpty(), qPrintable(undoMismatches.join(" | ")));
            if (QString::fromUtf8(QTest::currentDataTag()) == "LBCO keeps its trials")
                QVERIFY2(rejected == 0 && undone == 0, "The LBCO fixture keeps all its fits without Undo");
            for (qsizetype i = 0; i < barTexts.size(); ++i)
                QVERIFY2(barTexts.at(i).startsWith(tableRows.at(i)) && steps.at(i).startsWith(tableRows.at(i)),
                         qPrintable(barTexts.at(i) + " / " + steps.at(i) + " / " + tableRows.at(i)));
            for (const auto i : sharedFirstSteps)
                QVERIFY2(steps.at(i) != steps.at(i - 1), "The scale Fit and its group need distinct Step 1 texts");
            if (fixture == "two datasets") {
                QVERIFY2(sharedFirstSteps == QList<qsizetype>{1} && fitGroups.value(0) == "profile.cell" &&
                         fitGroups.value(1) == "profile.cell",
                         "The authored opening scale Fit and its profile group must both be Step 1");
                const auto groupTitle = QStringLiteral("Step 1: Scale, peak broadening σ₁²");
                QVERIFY2(tableRows.value(0) == groupTitle + QStringLiteral(" · scales first") &&
                         tableRows.value(1) == groupTitle,
                         "The visible fit table must distinguish the opening scale Fit from its group");
            }
        }
        QVERIFY2(unnamed.isEmpty(), qPrintable("Fits the status bar numbers or names incorrectly: " + unnamed.join(", ")));
    }

    // What the Analysis table says of a parameter: 1 yes, 0 no, -1 when it does not list it.
    static int shownAs(edi_app::ProjectViewModel& model, const edi::Parameter* parameter, const char* role) {
        QString path;
        for (const auto& entry : edi::parameter_entries(*model.assistantProject()))
            if (entry.parameter == parameter) path = QString::fromStdString(entry.path);
        auto* rows = model.parameters();
        const auto roles = rows->roleNames();
        for (int i = 0; i < rows->rowCount(); ++i)
            if (rows->data(rows->index(i, 0), roles.key("path")).toString() == path)
                return rows->data(rows->index(i, 0), roles.key(role)).toBool() ? 1 : 0;
        return -1;
    }
    // The parameters the project's constraints set, and whether each constraint is on.
    static std::vector<std::pair<const edi::Parameter*, bool>> tiedParameters(const edi::Project& project) {
        std::vector<std::pair<const edi::Parameter*, bool>> out;
        for (const auto& row : project.constraints) {
            const auto target = QString::fromStdString(row->expression.value()).section('=', 0, 0).trimmed();
            for (const auto& alias : project.aliases)
                if (QString::fromStdString(std::string(alias->id.value())) == target)
                    for (const auto& slot : edi::named_slots(const_cast<edi::Project&>(project)))
                        if (slot.unique_name == alias->parameter_unique_name.value()) out.emplace_back(slot.parameter, row->enabled.get());
        }
        return out;
    }
    // Once a fit or scan ends the status bar's fit items keep no room for wider values: each is one spacing from the next,
    // after a single fit, after a scan and after a second fit with shorter values.
    void fitStatusItemsReleaseTheirRoom_data() {
        QTest::addColumn<bool>("scan");
        QTest::newRow("fit, then a shorter one") << false;
        QTest::newRow("scan") << true;
    }
    void fitStatusItemsReleaseTheirRoom() {
        QFETCH(bool, scan);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        QString dir = storage.filePath("lbco");
        QString removeLater;
        if (scan) {
            auto project = edi::load_project(EDI_SOURCE_DIR "/tests/fixtures/project_archive/pd-neut-cwl_cosio-d20_scan-3f.zip");
            dir = removeLater = QString::fromStdString(project.scan_data_root);
            project.path = project.scan_data_root;
            project.metadata.path = project.path;
            project.minimizer_max_iterations = 3;
            edi::save_project(project, dir.toStdString());
        } else {
            auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
            for (const auto& entry : edi::parameter_entries(project))
                if (entry.parameter && entry.parameter->free.get()) entry.parameter->value = entry.parameter->value.get() * 1.02;
            // Twelve iterations, so the second fit's one is a digit shorter and the Iterations item had room to give up.
            project.minimizer_max_iterations = 12;
            project.minimizer_shift_tolerance = 1e-15;
            project.minimizer_chi_square_tolerance = 1e-18;
            edi::save_project_as(project, dir.toStdString());
        }
        const auto removeScan = qScopeGuard([&] { if (!removeLater.isEmpty()) QDir(removeLater).removeRecursively(); });
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData("import edi.app\nMain { width: 1600; height: 1000; visible: true }", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
        QVERIFY2(session && session->openProject(QUrl::fromLocalFile(dir)), session ? qPrintable(session->lastError()) : "no session");
        auto* model = session->project();
        QTRY_VERIFY_WITH_TIMEOUT(!model->calculating() && model->viewSettled(), 30000);
        model->setCurrentExperimentIndex(0);
        QTRY_VERIFY_WITH_TIMEOUT(!model->calculating() && model->viewSettled(), 30000);
        QQuickItem* tab = nullptr;
        QTRY_VERIFY(take(tab, namedItem(window->contentItem(), "appBar.tab.analysis")) && tab->isEnabled());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, tab->mapToScene(tab->boundingRect().center()).toPoint());
        auto* fit = model->fit();
        QStringList shots;
        const auto check = [&](const QString& when) {
            QTRY_VERIFY_WITH_TIMEOUT(!fit->running() && !model->calculating(), 120000);
            QTest::qWait(300);
            auto* values = namedItem(window->contentItem(), "statusBar.fit.values");
            QVERIFY(values && values->isVisible());
            // From the end of each value to the start of the next item: the same for every pair to within the text's
            // fraction of a pixel, and no item keeps room.
            QList<qreal> gaps;
            const QQuickItem* last = nullptr;
            int items = 0;
            for (auto* item : values->childItems()) {
                if (!item->isVisible() || item->width() <= 0) continue;
                ++items;
                QVERIFY2(!item->property("holding").toBool(), qPrintable(when + ": an item still holds room after the run"));
                QVERIFY2(item->property("unusedRoom").toDouble() == 0.0,
                         qPrintable(when + QStringLiteral(": an item keeps %1 px").arg(item->property("unusedRoom").toDouble())));
                if (last) gaps << item->mapToScene(QPointF(0, 0)).x() - (last->mapToScene(QPointF(0, 0)).x() + last->width());
                last = namedItem(item, "statusBar.fit.value");
                QVERIFY(last);
            }
            QVERIFY2(items >= 2, qPrintable(when));
            for (const qreal gap : gaps)
                QVERIFY2(qAbs(gap - gaps.first()) < 1.0, qPrintable(when + QStringLiteral(": gaps %1").arg(
                    [&] { QStringList out; for (const qreal g : gaps) out << QString::number(g); return out.join(", "); }())));
            // EDI_WORKING_SHOTS names a folder for the bar in light and dark.
            if (const QString folder = qEnvironmentVariable("EDI_WORKING_SHOTS"); !folder.isEmpty()) {
                auto* colors = engine.singletonInstance<QObject*>("EasyApplication.Gui.Style", "Colors");
                auto* bar = namedItem(window->contentItem(), "statusBar");
                QVERIFY(colors && bar);
                for (int theme = 0; theme < 2; ++theme) {
                    QVERIFY(colors->setProperty("theme", theme));
                    QTest::qWait(600);
                    const auto box = sceneBox(*bar).toAlignedRect();
                    const auto dpr = window->devicePixelRatio();
                    const QImage image = window->grabWindow().copy(QRect(box.topLeft() * dpr, box.size() * dpr));
                    QVERIFY(image.save(QDir(folder).filePath(QStringLiteral("statusbar-%1-%2.png").arg(when, theme == 0 ? "light" : "dark"))));
                }
                colors->setProperty("theme", 0);
            }
        };
        QVERIFY(fit->available());
        fit->start();
        QTRY_VERIFY_WITH_TIMEOUT(fit->running(), 10000);
        check(scan ? "scan" : "first-fit");
        if (QTest::currentTestFailed() || scan) return;
        auto* iterations = namedItem(window->contentItem(), "statusBar.fit.values");
        QQuickItem* counted = nullptr;
        for (auto* item : iterations->childItems())
            if (item->property("keyIcon").toString() == QLatin1String("ed:fit-iterations")) counted = item;
        QVERIFY(counted);
        QCOMPARE(counted->property("valueText").toString(), QStringLiteral("12"));
        // A second fit from where the first ended: fewer iterations and less time.
        model->assistantProject()->minimizer_max_iterations = 1;
        fit->start();
        QTRY_VERIFY_WITH_TIMEOUT(fit->running(), 10000);
        check("second-fit");
        QCOMPARE(counted->property("valueText").toString(), QStringLiteral("1"));
    }

    // A Lorentzian, size or strain term is at the project's own value when the first fit that frees it is clicked
    // (ADR-0171, rule 2: ticked boxes are fitted from the project's values).
    void optionalTermsStartAtTheProjectsValuesWhenShown() {
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const QString project = storage.filePath("project");
        QJsonArray subset;
        const QStringList terms{"broad_lorentz_x", "broad_lorentz_y", "size_lorentz", "S040"};
        const auto optional = [&](const std::string& path) {
            return std::any_of(terms.begin(), terms.end(), [&](const QString& term) { return QString::fromStdString(path).contains(term); });
        };
        {
            auto source = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lamn-3t2/project");
            for (const auto& entry : edi::parameter_entries(source)) {
                if (!entry.parameter) continue;
                entry.parameter->free = false;
                if (entry.path.ends_with(".broad_lorentz_x")) entry.parameter->value = 0.05;
                if (entry.path.ends_with(".broad_lorentz_y")) entry.parameter->value = 0.04;
                if (optional(entry.path) || entry.path.ends_with("].scale") || entry.path.ends_with(".broad_gauss_w"))
                    subset << QString::fromStdString(entry.path);
            }
            edi::save_project_as(source, project.toStdString());
        }
        QMap<QString, double> own;  // what the saved project holds for each of them
        {
            auto saved = edi::load_project(project.toStdString());
            for (const auto& entry : edi::parameter_entries(saved))
                if (entry.parameter && optional(entry.path) && subset.contains(QString::fromStdString(entry.path)))
                    own.insert(QString::fromStdString(entry.path), entry.parameter->value.get());
        }
        QCOMPARE(own.size(), terms.size());
        for (const double value : std::as_const(own)) QVERIFY2(value != 0.0, "Each term starts away from zero");
        QCOMPARE(subset.size(), 6);
        QMap<QString, double> first;  // each optional term, at the first click of Fit with its box ticked
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            connect(model->fit(), &edi_app::FitViewModel::runningChanged, &observer, [&, model] {
                if (!model->fit()->running()) return;
                for (const auto& entry : edi::parameter_entries(*model->assistantProject()))
                    if (entry.parameter && entry.parameter->free.get() && optional(entry.path) && !first.contains(QString::fromStdString(entry.path)))
                        first.insert(QString::fromStdString(entry.path), entry.parameter->value.get());
            });
        };
        QList<QJsonObject> out;
        toolAnswers(project, storage.filePath("own"), {QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{{"givens", QJsonObject{{"subset", subset}}}}}}},
                    true, out, watch, {}, 300000);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(first.keys(), own.keys());
        for (auto it = first.cbegin(); it != first.cend(); ++it)
            QVERIFY2(it.value() == own.value(it.key()),
                     qPrintable(it.key() + QStringLiteral(" starts at %1, not %2").arg(it.value()).arg(own.value(it.key()))));
    }

    // After an Auto fit a parameter the fit tied has no box to tick, and after Undo it has one again.
    void autoFitTiesShowAsDependent_data() {
        QTest::addColumn<QString>("example");
        QTest::newRow("shared site") << "pd-neut-cwl_lbco-hrpt";
        QTest::newRow("FCJ pair") << "pd-neut-cwl_cosio-d20_2k";
    }
    void autoFitTiesShowAsDependent() {
        QFETCH(QString, example);
        auto project = edi::load_project((QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/") + example + "/project").toStdString());
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        project.path = storage.path().toStdString();
        project.metadata.path = project.path;
        project.constraints.clear();
        project.aliases.clear();
        edi::complete_relations(project);
        for (edi::NamedSlot& slot : edi::named_slots(project)) slot.parameter->free = false;
        edi_app::ProjectViewModel model(std::move(project), nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 30000);
        auto* fit = model.fit();
        QSignalSpy running(fit, &edi_app::FitViewModel::runningChanged);
        fit->startAuto();
        QTRY_VERIFY_WITH_TIMEOUT(running.count() >= 2 && !fit->running(), 300000);
        QCOMPARE(fit->outcome(), QString("success"));
        const auto tied = tiedParameters(*model.assistantProject());
        QVERIFY(!tied.empty());
        for (const auto& [parameter, on] : tied) {
            QCOMPARE(shownAs(model, parameter, "fittable"), on ? 0 : 1);
            if (on) QVERIFY(!parameter->free.get() && shownAs(model, parameter, "free") == 0);
        }
        // Undo makes the project's parameters anew, so they are found again by path.
        QSet<QString> paths;
        for (const auto& entry : edi::parameter_entries(*model.assistantProject()))
            for (const auto& tie : tied)
                if (entry.parameter == tie.first) paths << QString::fromStdString(entry.path);
        QCOMPARE(std::size_t(paths.size()), tied.size());
        model.undo();
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 30000);
        QCOMPARE(model.assistantProject()->constraints.size(), std::size_t{0});
        for (const auto& entry : edi::parameter_entries(*model.assistantProject()))
            if (entry.parameter && paths.remove(QString::fromStdString(entry.path)))
                QVERIFY(shownAs(model, entry.parameter, "fittable") == 1 && !entry.parameter->free.get());
        QVERIFY(paths.isEmpty());
    }

    // A parameter a tie of the standard fit sets is shown as one a user's constraint sets: its Free box clear and
    // disabled, while the tie is on. Once the tie is off or gone the box can be used again.
    void tiedParametersShowAsDependent_data() {
        QTest::addColumn<QString>("example");
        QTest::addColumn<bool>("ticked");
        QTest::newRow("FCJ pair") << "pd-neut-cwl_cosio-d20_2k" << false;
        QTest::newRow("FCJ pair ticked before") << "pd-neut-cwl_cosio-d20_2k" << true;
        QTest::newRow("shared site") << "pd-neut-cwl_lbco-hrpt" << false;
    }
    void tiedParametersShowAsDependent() {
        QFETCH(QString, example);
        QFETCH(bool, ticked);
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        const QString project = storage.filePath("project");
        QJsonArray subset;
        {
            auto source = edi::load_project((QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/") + example + "/project").toStdString());
            source.constraints.clear();
            source.aliases.clear();
            edi::complete_relations(source);
            for (const auto& entry : edi::parameter_entries(source)) {
                if (!entry.parameter || entry.parameter->dependence != edi::Dependence::Independent) continue;
                const bool pair = entry.path.find(".asym_fcj_") != std::string::npos;
                entry.parameter->free = ticked && pair;
                if (pair || entry.path.ends_with("].scale") || entry.path.ends_with(".adp_iso") || entry.path.ends_with(".broad_gauss_w"))
                    subset << QString::fromStdString(entry.path);
            }
            edi::save_project_as(source, project.toStdString());
        }
        QStringList wrong;
        int seen = 0, freed = 0;
        QObject observer;
        const auto look = [&](QQuickWindow& window, edi_app::ProjectViewModel& model, const QString& when) {
            for (const auto& [parameter, on] : tiedParameters(*model.assistantProject())) {
                if (!on) continue;
                ++seen;
                const auto name = when + ": " + QString::fromStdString(parameter->spec ? std::string(parameter->spec->name) : std::string());
                if (parameter->free.get()) wrong << name + " is free in the project";
                if (shownAs(model, parameter, "free") != 0) wrong << name + " is free in the table";
                if (shownAs(model, parameter, "fittable") != 0) wrong << name + " can be ticked";
            }
            // The boxes on screen say what the table holds.
            auto* table = namedItem(window.contentItem(), "parameters.list");
            auto* rows = table ? qobject_cast<edi_app::ParameterFilterModel*>(table->property("sourceModel").value<QObject*>()) : nullptr;
            for (int i = 0; rows && i < rows->rowCount(); ++i) {
                auto* box = namedItem(window.contentItem(), QStringLiteral("parameters.free.%1").arg(i));
                const auto* item = rows->parameterAt(i);
                if (!box || !item || !box->isVisible()) continue;
                if (box->property("checked").toBool() != item->isFree()) wrong << when + ": the box of " + item->path() + " is not its flag";
            }
        };
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            auto* fit = model->fit();
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, model, fit, win = &window] {
                const auto inputs = fit->stagedInputs();
                look(*win, *model, (fit->running() ? "running " : "ended ") + (inputs ? QString::fromStdString(inputs->name) : QString()));
            });
        };
        const ToolRunHook settled = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating(), 30000);
            look(window, *model, "at the end");
            // Switching a tie off gives its box back.
            const auto tied = tiedParameters(*model->assistantProject());
            for (std::size_t i = 0; i < tied.size(); ++i) {
                if (!tied[i].second) continue;
                auto& row = *model->assistantProject()->constraints[i];
                QCOMPARE(model->apply_relation_edit(edi::Edit::constraint_enabled(*model->assistantProject(), row, false)), QString());
                QTRY_COMPARE(shownAs(*model, tied[i].first, "fittable"), 1);
                ++freed;
                break;
            }
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
        };
        QList<QJsonObject> out;
        toolAnswers(project, storage.filePath("ties"), {QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{{"givens", QJsonObject{{"subset", subset}}}}}}},
                    true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(out.size(), 1);
        QVERIFY2(seen > 0, QJsonDocument(out.at(0)).toJson().constData());
        wrong.removeDuplicates();
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join("; ")));
        qInfo("tied rows read %d, boxes given back %d", seen, freed);
    }

    // After an accepted fit, a trial that cannot be fitted is taken back by a click on the app bar's Undo: the accepted
    // values and free flags are on the project again before the assistant is told, and no fit follows by itself.
    // When Undo stays covered beyond its allowed wait, the automatic click takes nothing back. The next tool,
    // undo_fit, then restores the accepted fit by clicking Undo.
    void failedFitGoesBackByAClickOnUndo_data() {
        QTest::addColumn<bool>("covered");
        QTest::newRow("Undo clicked") << false;
        QTest::newRow("Undo covered, then undo_fit") << true;
    }
    void failedFitGoesBackByAClickOnUndo() {
        QFETCH(bool, covered);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QString project = QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        // The cell is free already, and no fit can tell it from the wavelength: this one starts and fails.
        QJsonArray flags;
        auto source = edi::load_project(project.toStdString());
        for (const auto& entry : edi::parameter_entries(source))
            if (entry.parameter && entry.path.ends_with("setup_wavelength") && !entry.parameter->free.get())
                flags << QJsonObject{{"path", QString::fromStdString(entry.path)}, {"free", true}};
        QCOMPARE(flags.size(), 1);
        const auto state = [](edi::Project& live) {
            QStringList rows;
            for (const auto& entry : edi::parameter_entries(live))
                if (entry.parameter)
                    rows << QStringLiteral("%1 %2 %3").arg(QString::fromStdString(entry.path)).arg(entry.parameter->value.get(), 0, 'g', 17)
                                .arg(int(entry.parameter->free.get()));
            return rows;
        };
        QPointF pointer;
        QStringList accepted, after;
        QStringList whileCovered;
        int undone = 0, fits = 0, changes = 0, covers = 0, offered = 0;
        bool pressed = false;
        std::unique_ptr<QSignalSpy> spy;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            auto* assistant = session.assistant();
            connect(model->fit(), &edi_app::FitViewModel::runningChanged, &observer, [&, fit = model->fit()] { fits += int(fit->running()); });
            auto* undo = namedItem(window.contentItem(), "appBar.button.undo");
            QVERIFY(undo);
            // Until its own press the button is off, as for the user: the trial is open.
            connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&, undo](const QPointF& point) {
                pointer = point;
                if (fits == 2 && !pressed && sceneBox(*undo).contains(point)) offered += int(undo->isEnabled());
            });
            connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&, undo] {
                pressed = pressed || (fits == 2 && sceneBox(*undo).contains(pointer));
            });
            if (covered)
                connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer,
                        [&, undo, contentItem = window.contentItem()](const QPointF& point) {
                    if (covers || fits != 2 || !sceneBox(*undo).contains(point)) return;
                    ++covers;
                    const auto box = sceneBox(*undo);
                    QQmlComponent area(qmlEngine(contentItem->window()));
                    area.setData("import QtQuick\nMouseArea { acceptedButtons: Qt.AllButtons }", QUrl());
                    auto* cover = qobject_cast<QQuickItem*>(area.create());
                    QVERIFY2(cover, qPrintable(area.errorString()));
                    cover->setParent(contentItem);
                    cover->setParentItem(contentItem);
                    cover->setPosition(box.topLeft());
                    cover->setSize(box.size());
                    cover->setZ(1e6);
                    // Outlast the five-second wait, then let the following undo_fit reach the original button.
                    QTimer::singleShot(7000, Qt::PreciseTimer, cover, [&, cover, model = session.project()] {
                        whileCovered = state(*model->assistantProject());
                        delete cover;
                    });
                });
            connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&, model] {
                if (!fits) return;
                // The first press after the accepted fit finds the project as that fit left it.
                if (accepted.isEmpty() && !model->fit()->running()) accepted = state(*model->assistantProject());
            });
            spy = std::make_unique<QSignalSpy>(undo, SIGNAL(clicked()));
            connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&, undo, model] {
                if (!sceneBox(*undo).contains(pointer)) return;
                changes = int(state(*model->assistantProject()) != accepted);
            });
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            after = state(*session.project()->assistantProject());
            undone = int(spy->count());
            spy.reset();
        };
        QList<QJsonObject> out;
        QJsonArray tools{QJsonObject{{"tool", "run_fit"}, {"arguments", QJsonObject{}}},
                         QJsonObject{{"tool", "set_free"}, {"arguments", QJsonObject{{"flags", flags}}}},
                         QJsonObject{{"tool", "run_fit"}, {"arguments", QJsonObject{}}}};
        if (covered) tools << QJsonObject{{"tool", "undo_fit"}, {"arguments", QJsonObject{}}};
        toolAnswers(project, storage.filePath("failed"), tools, true, out, watch, settled, 120000);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(out.size(), tools.size());
        for (const auto& answer : out) qInfo().noquote() << QJsonDocument(answer).toJson(QJsonDocument::Compact).left(400);
        QCOMPARE(fits, 2);
        QVERIFY(pressed);
        QCOMPARE(offered, 0);
        QCOMPARE(undone, 1);
        QCOMPARE(changes, 1);
        QVERIFY(!accepted.isEmpty());
        QCOMPARE(after, accepted);
        QVERIFY(out.at(2).value("status").toString() != "done");
        QCOMPARE(out.at(2).value("accepted_restored"), QJsonValue(!covered));
        if (!covered) return;
        QCOMPARE(covers, 1);
        QVERIFY2(whileCovered != accepted, "The trial stays until its Undo is clicked");
        QCOMPARE(out.at(3).value("applied"), QJsonValue(true));
    }

    // A shown Auto fit of chosen boxes whose second try holds a value at zero reaches the click of that try: its Undo and the
    // step that sets the value do not take each other back.
    void shownAutoFitReachesItsSecondTry_data() {
        QTest::addColumn<QString>("project");
        QTest::newRow("Lorentzian width") << "pd-neut-cwl_cosio-d20_2k";
        QTest::newRow("domain radius") << "sc-neut-cwl_tb2ti2o7-heidi";
    }
    void shownAutoFitReachesItsSecondTry() {
        QFETCH(QString, project);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        QObject observer;
        QPointF pointer;
        QStringList order;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* assistant = session.assistant();
            connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&](const QPointF& point) { pointer = point; });
            connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&, contentItem = window.contentItem()] {
                for (const auto& [name, press] : {std::pair{"appBar.button.undo", "undo"}, std::pair{"statusBar.fit.button", "click"}})
                    if (auto* button = namedItem(contentItem, name); button && button->isVisible() && sceneBox(*button).contains(pointer)) order << press;
            });
            connect(session.project()->fit(), &edi_app::FitViewModel::runningChanged, &observer,
                    [&, fit = session.project()->fit()] { if (fit->running()) order << "fit"; });
        };
        // The project then holds the values its fit record tells: the fit reads as current.
        QStringList changed{"not asked"};
        qsizetype results = 0;
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating() && !model->fitHoldsProject(), 30000);
            changed = model->fit()->changedSinceFit();
            results = model->fit()->results()->rowCount();
        };
        QList<QJsonObject> out;
        toolAnswers(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/%1/project").arg(project), storage.filePath("second"),
                    {QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}},
                    true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(out.size(), 1);
        qInfo().noquote() << "order:" << order.join(' ');
        QVERIFY2(out.front().value("adopted").toBool(), QJsonDocument(out.front()).toJson(QJsonDocument::Compact).right(800).constData());
        // The last run fits nothing: it takes the result over, without a click.
        static const QRegularExpression tries("^click fit( (undo )?click fit)+( undo)? fit$");
        QVERIFY2(tries.match(order.join(' ')).hasMatch(), qPrintable(order.join(' ')));
        QVERIFY2(order.mid(0, order.lastIndexOf("click")).contains("undo"), "A try goes back before the next one");
        QCOMPARE(changed, QStringList());
        QVERIFY(results > 0);
    }

    // An Auto fit whose Undo cannot be clicked ends there: the result stays on the project, the answer says so, and undo_fit
    // goes back to the project before the Auto fit. After an edit made while it ends there is no such Undo, and none is
    // promised.
    void shownAutoFitKeepsATrialWhoseUndoIsCovered_data() {
        QTest::addColumn<QString>("meanwhile");
        QTest::newRow("left alone") << "";
        QTest::newRow("an edit as it ends") << "edit";
        QTest::newRow("Stop as it ends") << "stop";
    }
    void shownAutoFitKeepsATrialWhoseUndoIsCovered() {
        QFETCH(QString, meanwhile);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QString project = QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        QStringList before, trial, left, after;
        bool between = false;  // it came after the Undo had failed and before that was settled
        QPointer<QQuickItem> cover;
        QObject observer;
        static std::function<void()> undo_failed;
        static QtMessageHandler handler;
        const auto quiet = qScopeGuard([] {
            qInstallMessageHandler(handler);
            undo_failed = nullptr;
        });
        handler = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& context, const QString& text) {
            handler(type, context, text);
            if (undo_failed && text.startsWith("fit sequence: failed: ")) undo_failed();
        });
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            before = stagedState(*model->assistantProject());
            auto* undo = namedItem(window.contentItem(), "appBar.button.undo");
            QVERIFY(undo);
            if (!meanwhile.isEmpty()) undo_failed = [&, model, assistant = session.assistant()] {
                QMetaObject::invokeMethod(&observer, [&, model, assistant] {
                    between = model->fitHoldsProject() && model->fit()->stagedSequenceOpen();
                    if (meanwhile == "stop") assistant->cancel();
                    else model->parameterNamed("lbco.cell.length_a")->setValue(3.8912);
                }, Qt::QueuedConnection);
            };
            connect(session.assistant(), &edi_app::AssistantViewModel::actionPointerMoved, &observer,
                    [&, undo, model, contentItem = window.contentItem()](const QPointF& point) {
                if (!trial.isEmpty() || !model->fit()->stagedSequenceOpen() || !sceneBox(*undo).contains(point)) return;
                trial = stagedState(*model->assistantProject());
                QQmlComponent area(qmlEngine(contentItem->window()));
                area.setData("import QtQuick\nMouseArea { acceptedButtons: Qt.AllButtons }", QUrl());
                cover = qobject_cast<QQuickItem*>(area.create());
                QVERIFY2(cover, qPrintable(area.errorString()));
                cover->setParent(contentItem);
                cover->setParentItem(contentItem);
                cover->setPosition(sceneBox(*undo).topLeft());
                cover->setSize(sceneBox(*undo).size());
                cover->setZ(1e6);
                auto* ended = new QTimer(cover);
                connect(ended, &QTimer::timeout, cover, [&, model] {
                    if (model->fitHoldsProject()) return;
                    left = stagedState(*model->assistantProject());
                    delete cover.data();
                });
                ended->start(50);
            });
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            after = stagedState(*session.project()->assistantProject());
        };
        QList<QJsonObject> out;
        QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}};
        if (meanwhile != "stop") tools.append(QJsonObject{{"tool", "undo_fit"}, {"arguments", QJsonObject{}}});  // a Stop ends the turn
        toolAnswers(project, storage.filePath("covered"), tools, true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        for (const auto& answer : out) qInfo().noquote() << QJsonDocument(answer).toJson(QJsonDocument::Compact).right(500);
        QVERIFY2(!trial.isEmpty() && trial != before, "The fit offers the Undo of a trial");
        if (!meanwhile.isEmpty()) {
            QVERIFY2(between, "It comes before the failure is settled");
            // Everything goes back, with the user's own edit on it.
            auto wanted = before;
            if (meanwhile == "edit")
                QCOMPARE(wanted.replaceInStrings(QRegularExpression("^(lbco\\.cell\\.length_[abc]) \\S+"), "\\1 3.8912").filter(" 3.8912 ").size(), 3);
            QVERIFY2(left == wanted, qPrintable(stagedDifference(wanted, left)));
            QVERIFY2(after == wanted, qPrintable(stagedDifference(wanted, after)));
            for (const auto& answer : out) QVERIFY(!answer.value("message").toString().contains("undo_fit"));
            return;
        }
        QCOMPARE(out.size(), 2);
        QVERIFY2(left == trial, qPrintable(stagedDifference(trial, left)));
        QCOMPARE(out.at(0).value("accepted_restored"), QJsonValue(false));
        const QString said = out.at(0).value("message").toString();
        QVERIFY2(said.contains("could not be clicked. The ") && said.contains(" is still on the project.") && said.contains("undo_fit"), qPrintable(said));
        QCOMPARE(out.at(1).value("applied"), QJsonValue(true));
        QVERIFY2(after == before, qPrintable(stagedDifference(before, after)));
    }

    // A value a shown Auto fit holds changes while the field of that parameter stands open with the pointer on it, and the
    // field shows the new number before it closes. A change the user makes just then is refused with its reason, and the
    // next fit begins. Stopped then, or at once, everything goes back, the mark of a value nobody has set included.
    void shownHeldValueChangesInItsOpenField_data() {
        QTest::addColumn<QString>("edit");
        QTest::newRow("stop") << "";
        QTest::newRow("the same parameter") << "same";
        QTest::newRow("another parameter") << "other";
        QTest::newRow("another parameter, wrong") << "wrong";
        QTest::newRow("another parameter, by a slider let go later") << "slider";
        QTest::newRow("the field goes") << "gone";
        QTest::newRow("the field is covered") << "covered";
        QTest::newRow("closed by the user's Escape") << "escape";
        QTest::newRow("closed by the user's press") << "press";
#if defined(Q_OS_LINUX)
        QTest::newRow("the connection is lost") << "lost";
        QTest::newRow("the connection is lost, then a change") << "lost, changed";
#endif
    }
    void shownHeldValueChangesInItsOpenField() {
        QFETCH(QString, edit);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QString project = QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        const auto state = [](edi::Project& live) {
            QMap<QString, QString> rows;
            for (const auto& entry : edi::parameter_entries(live))
                if (entry.parameter)
                    rows.insert(QString::fromStdString(entry.path),
                                QStringLiteral("%1 %2 %3 %4").arg(QString::fromStdString(edi::edit_text(entry.parameter->value.get())))
                                    .arg(entry.parameter->uncertainty.get().number().value_or(-1)).arg(entry.parameter->free.get())
                                    .arg(entry.parameter->placeholder));
            return rows;
        };
        QPointer<QQuickItem> open;
        QPointF pointer;
        QElapsedTimer since;
        QString changed, field, reads, refusal = "no change made";
        QMap<QString, QString> before, after;
        qint64 stood = -1;
        bool pointed = false;
        int fits = 0;  // begun after the value was set
        bool lost = false;
        QPointer<edi_app::ProjectViewModel> project_model;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            project_model = model;
            unfreeAll(*model);
            // The project's own term each time: a fit's result can put another one in its place.
            const auto held = [model] {
                for (const auto& entry : edi::parameter_entries(*model->assistantProject()))
                    if (entry.parameter && entry.path.ends_with("broad_lorentz_y")) return entry;
                return edi::ParameterEntry{};
            };
            const auto start = held();
            if (!start.parameter) QFAIL("The project has Lorentzian Y");
            start.parameter->placeholder = true;
            before = state(*model->assistantProject());
            connect(session.assistant(), &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&](const QPointF& point) { pointer = point; });
            connect(model->fit(), &edi_app::FitViewModel::runningChanged, &observer, [&, fit = model->fit(), assistant = session.assistant()] {
                if (changed.isEmpty() || !fit->running()) return;
                ++fits;
                QTimer::singleShot(0, assistant, [assistant] { assistant->cancel(); });
            });
            auto* sample = new QTimer(&observer);
            sample->setInterval(10);
            sample->setTimerType(Qt::PreciseTimer);
            connect(sample, &QTimer::timeout, &observer, [&, model, held, last = start.parameter->value.get(), root = &window, assistant = session.assistant()]() mutable {
                if (!reads.isEmpty() || !model->assistantProject()) return;
                const auto* parameter = held().parameter;
                if (!parameter) return;
                QQuickItem* now = nullptr;
                QList<QQuickItem*> items{root->contentItem()};
                while (!items.isEmpty() && !now) {
                    auto* item = items.takeLast();
                    if (!item->isVisible()) continue;
                    const auto* shown = item->objectName().endsWith(".popup.value") ? qobject_cast<edi_app::ParameterItem*>(item->property("item").value<QObject*>()) : nullptr;
                    if (shown && shown->parameter() == parameter) now = item;
                    items += item->childItems();
                }
                const double value = parameter->value.get();
                // Neither a fit's result nor an Undo: the value of a term that was fitted is set to the one it is held at.
                if (changed.isEmpty() && value == 0 && last != 0 && model->fit()->stagedSequenceOpen()) {
                    changed = QString::number(last) + " -> 0";
                    if (open) {
                        field = open->objectName();
                        stood = since.elapsed();
                        pointed = sceneBox(*open).contains(pointer);
                    }
                }
                last = value;
                if (now != open) {
                    if (!changed.isEmpty() && reads.isEmpty()) reads = "closed";
                    open = now;
                    since.start();
                }
                bool number = false;
                if (reads.isEmpty() && !changed.isEmpty() && open && open->property("text").toString().toDouble(&number) == 0 && number)
                    reads = open->property("text").toString();
                if (reads.isEmpty()) return;
                if (const auto file = qEnvironmentVariable("EDI_HELD_VALUE_PICTURE"); !file.isEmpty()) root->grabWindow().save(file);
                QTimer::singleShot(0, assistant, [&, model, held, assistant, root] {
                    if (edit.isEmpty()) assistant->cancel();
#if defined(Q_OS_LINUX)
                    else if (edit.startsWith("lost")) lost = endLocalPeer();
#endif
                    else if (edit == "escape") QTest::keyClick(root, Qt::Key_Escape);
                    else if (edit == "press") QTest::mouseClick(root, Qt::LeftButton, {}, namedItem(root->contentItem(), "statusBar.fit.button")->mapToScene({-200, 5}).toPoint());
                    else if (edit == "gone") {
                        QObject* popup = nullptr;
                        for (auto* item = open.data(); item && !popup; item = item->parentItem())
                            if (item->parent() && item->parent()->inherits("QQuickPopup")) popup = item->parent();
                        QVERIFY(popup && QMetaObject::invokeMethod(popup, "close"));
                    } else if (edit == "covered") {
                        QQmlComponent area(qmlEngine(root));
                        area.setData("import QtQuick\nMouseArea { acceptedButtons: Qt.AllButtons }", QUrl());
                        auto* cover = qobject_cast<QQuickItem*>(area.create());
                        QVERIFY2(cover, qPrintable(area.errorString()));
                        cover->setParent(root->contentItem());
                        cover->setParentItem(root->contentItem());
                        cover->setSize(root->size());
                        cover->setZ(1e7);
                    }
                    else {
                        if (edit == "slider") {
                            model->setAdjusting(true);
                            QTimer::singleShot(1000, model, [model] { model->setAdjusting(false); });
                        }
                        refusal = shownFitRefusalFailure(*root, session, [&] {
                            const bool cell = edit == "other" || edit == "slider";
                            const auto* gauss = &*model->assistantProject()->experiments[0]->peak.broad_gauss_v;
                            for (const auto& slot : edi::named_slots(*model->assistantProject()))
                                if (cell ? slot.unique_name == "lbco.cell.length_a" : slot.parameter == (edit == "same" ? held().parameter : gauss)) {
                                    model->parameterNamed(QString::fromStdString(slot.unique_name))->setValue(cell ? 3.8912 : edit == "same" ? 0.0125 : -5);
                                    break;
                                }
                        });
                    }
                });
            });
            sample->start();
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating() && !model->fitHoldsProject(), 30000);
            if (edit == "lost, changed") {
                // Nothing of the fit holds the project any more: the change is an ordinary one.
                model->parameterNamed("lbco.cell.length_a")->setValue(3.8912);
                QCOMPARE(model->lastError(), QString());
                QTRY_VERIFY_WITH_TIMEOUT(!model->calculating() && model->readyForEdit(), 30000);
            }
            after = state(*model->assistantProject());
        };
        QList<QJsonObject> out;
        toolAnswers(project, storage.filePath("held"),
                    {QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}},
                    true, out, watch, settled, 300000, {QStringLiteral("idle")},
                    edit.startsWith("lost") ? std::function<bool()>([&] { return lost && project_model && !project_model->fitHoldsProject(); }) : nullptr);
        if (QTest::currentTestFailed()) return;
        qInfo().noquote() << "held:" << changed << "in" << field << "open for" << stood << "ms, pointer on it:" << pointed << "then reads" << reads;
        QVERIFY2(!changed.isEmpty(), "The fit holds Lorentzian Y at zero");
        QVERIFY2(!field.isEmpty(), "Its field is open when the value changes");
        QVERIFY2(stood >= 300, qPrintable(QString::number(stood)));
        QVERIFY(pointed);
        QVERIFY2(reads != "closed", "The field shows the new number before it closes");
        QStringList differ;
        for (auto row = before.begin(); row != before.end(); ++row)
            if (after.value(row.key()) != row.value()) differ << row.key() + ": " + row.value() + " -> " + after.value(row.key());
        // A change of the user's before the next fit is refused with its reason, right or wrong, and that fit begins.
        const bool refused = edit == "same" || edit == "other" || edit == "wrong" || edit == "slider";
        QCOMPARE(refusal, refused ? QString() : QString("no change made"));
        if (edit == "lost, changed") {
            QCOMPARE(differ.size(), 3);
            for (const auto& row : differ) QVERIFY2(row.contains("cell.length_") && row.contains(" -> 3.8912 "), qPrintable(differ.join('\n')));
        } else QVERIFY2(differ.isEmpty(), qPrintable(differ.join('\n')));
        QCOMPARE(fits > 0, refused || edit == "escape" || edit == "press");
        const QString said = out.isEmpty() ? QString() : out.front().value("message").toString();
        if (edit == "gone") QVERIFY2(said.contains("did not show the new value"), qPrintable(said));
        if (edit == "covered") QVERIFY2(said.contains(field + " did not answer within"), qPrintable(said));
    }

    // While the user holds a slider, no step of a shown Auto fit begins. Stopped then, everything goes back; let go without a
    // move, the fit goes on to its end.
    void shownFitWaitsForAHeldSlider_data() {
        QTest::addColumn<bool>("stop");
        QTest::newRow("stopped while held") << true;
        QTest::newRow("let go") << false;
    }
    void shownFitWaitsForAHeldSlider() {
        QFETCH(bool, stop);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        QStringList before, held, later, after;
        int fits = 0, fits_held = 0, fits_later = 0;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            unfreeAll(*model);
            if (QTest::currentTestFailed()) return;
            before = stagedState(*model->assistantProject());
            connect(model->fit(), &edi_app::FitViewModel::runningChanged, &observer, [&, model, assistant = session.assistant()] {
                if (model->fit()->running()) { ++fits; return; }
                if (fits != 1) return;
                // The first fit has ended. What it still has on the way comes through, and then nothing more.
                QTimer::singleShot(0, &observer, [model] { model->setAdjusting(true); });
                QTimer::singleShot(3000, &observer, [&, model] { held = stagedState(*model->assistantProject()); fits_held = fits; });
                QTimer::singleShot(7000, &observer, [&, model, assistant] {
                    later = stagedState(*model->assistantProject());
                    fits_later = fits;
                    if (stop) assistant->cancel();
                    QTimer::singleShot(stop ? 500 : 0, model, [model] { model->setAdjusting(false); });
                });
            });
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!later.isEmpty() && !model->fit()->running() && !model->calculating() && !model->fitHoldsProject(), 30000);
            after = stagedState(*model->assistantProject());
        };
        QList<QJsonObject> out;
        toolAnswers(untied_lbco(), storage.filePath("slider"),
                    {QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}},
                    true, out, watch, settled, 300000, {QStringLiteral("idle")});
        if (QTest::currentTestFailed()) return;
        QVERIFY(!held.isEmpty() && !later.isEmpty());
        QCOMPARE(fits_later, fits_held);
        QVERIFY2(later == held, qPrintable(stagedDifference(held, later)));
        if (!stop) {
            QVERIFY(fits > fits_later);
            QVERIFY(!out.isEmpty() && out.front().value("status").toString() != "refused");
            QVERIFY(after != before);
            return;
        }
        QVERIFY2(after == before, qPrintable(stagedDifference(before, after)));
    }

    // The assistant learns what became of an alias whose step the user stopped before its parameter was chosen.
    void stoppedAliasIsReported() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        QObject observer;
        bool stopped = false;
        std::size_t aliases = 1;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session&) {
            auto* sample = new QTimer(&observer);
            connect(sample, &QTimer::timeout, &observer, [&, root = &window] {
                const auto* field = root->activeFocusItem();
                if (stopped || !field || field->objectName() != QLatin1String("comboBox.search")) return;
                stopped = true;
                QTest::keyClick(root, Qt::Key_Escape);
            });
            sample->start(1);
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            aliases = session.project()->assistantProject()->aliases.size();
        };
        const QJsonObject arguments{{"purpose", "Alias the La displacement"}, {"constraints", QJsonArray{}},
            {"aliases", QJsonArray{QJsonObject{{"id", "la_adp"}, {"path", "structure.atom_sites[La].adp_iso"}}}}};
        QList<QJsonObject> out;
        toolAnswers(untied_lbco(), storage.filePath("alias"), {QJsonObject{{"tool", "add_relations"}, {"arguments", arguments}}},
                    true, out, watch, settled);
        if (QTest::currentTestFailed()) return;
        QVERIFY(stopped);
        QCOMPARE(aliases, std::size_t(0));
        const auto answer = out.front();
        qInfo().noquote() << QJsonDocument(answer).toJson(QJsonDocument::Compact);
        QVERIFY(!answer.value("complete").toBool());
        QCOMPARE(answer.value("incomplete_alias_removed"), QJsonValue(true));
        // The other two outcomes: the row stays with its reason, or goes once the project is free.
        const auto sent = [](const QJsonObject& result) {
            return edi_app::outgoing::project(result, edi_app::outgoing::Role::Result, edi_app::outgoing::size(result, edi_app::outgoing::Role::Result));
        };
        const QJsonObject left{{"id", "la_adp"}, {"parameter", "lbco.cell.length_a"}, {"reason", "A save is running"}};
        QCOMPARE(sent({{"status", "partial"}, {"incomplete_alias_left", left}}).value("incomplete_alias_left").toObject(), left);
        QCOMPARE(sent({{"status", "partial"}, {"incomplete_alias_removal", "pending"}}).value("incomplete_alias_removal"), QJsonValue("pending"));
    }

    // The values one fit starts from are set together in the first of their fields, here three scales; the pointer opens the
    // others before Fit is clicked. One that cannot be opened ends the Auto fit: no Fit follows and all go back.
    void shownHeldValuesAreEachShown_data() {
        QTest::addColumn<bool>("covered");
        QTest::newRow("shown") << false;
        QTest::newRow("a later field covered") << true;
    }
    void shownHeldValuesAreEachShown() {
        QFETCH(bool, covered);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        std::map<const edi::Parameter*, double> before, after;
        std::set<const edi::Parameter*> opened;
        QPointer<QQuickItem> cover;
        QString hidden;  // the later field under the cover
        bool over = false, begun = false;
        std::unique_ptr<ScalesSetTogether> set;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            before = linkedScales(*model->assistantProject());
            auto* button = namedItem(window.contentItem(), "statusBar.fit.button");
            QVERIFY(button);
            set = std::make_unique<ScalesSetTogether>(*window.contentItem(), *button, *model->assistantProject());
            connect(model->fit(), &edi_app::FitViewModel::runningChanged, &observer, [&, fit = model->fit(), assistant = session.assistant()] {
                if (set->together == 0 || !fit->running() || std::exchange(begun, true)) return;
                QTimer::singleShot(0, assistant, [assistant] { assistant->cancel(); });
            });
            const auto look = [&, model, root = &window] {
                if (!model->assistantProject() || begun) return;
                const auto open = set->look(*model->assistantProject());
                if (!open.parameter || set->together == 0) return;
                if (covered && open.parameter != set->first) {
                    if (!cover) {
                        QQmlComponent area(qmlEngine(root));
                        area.setData("import QtQuick\nMouseArea { acceptedButtons: Qt.AllButtons }", QUrl());
                        cover = qobject_cast<QQuickItem*>(area.create());
                        QVERIFY2(cover, qPrintable(area.errorString()));
                        cover->setParent(root->contentItem());
                        cover->setParentItem(root->contentItem());
                        cover->setZ(1e7);
                        hidden = open.editor->objectName();
                    }
                    const QRectF box = sceneBox(*open.editor);
                    cover->setPosition(box.topLeft());
                    cover->setSize(box.size());
                    const auto beside = root->contentItem()->childItems();
                    over = cover->isVisible() && std::ranges::all_of(beside, [&](const auto* item) { return item == cover || item->z() < cover->z(); }) &&
                           sceneBox(*cover).contains(box.center());
                } else if (open.reads)
                    opened.insert(open.parameter);
            };
            // Each frame too, before it is drawn: a field that opens is covered before it is seen.
            connect(&window, &QQuickWindow::afterAnimating, &observer, look);
            auto* sample = new QTimer(&observer);
            sample->setInterval(10);
            sample->setTimerType(Qt::PreciseTimer);
            connect(sample, &QTimer::timeout, &observer, look);
            sample->start();
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating() && !model->fitHoldsProject(), 30000);
            after = linkedScales(*model->assistantProject());
        };
        QList<QJsonObject> out;
        toolAnswers(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/sc-neut-cwl_cosio-heidi/project"), storage.filePath("held"),
                    {QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}},
                    true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        const auto fits = set->clicks();  // Fit clicked after the values were set
        qInfo().noquote() << "set together:" << set->together << "opened:" << opened.size() << "fits:" << fits << "covered:" << hidden << QJsonDocument(out.value(0)).toJson(QJsonDocument::Compact).left(1500);
        QCOMPARE(set->together, 3);
        QCOMPARE(opened.size(), std::size_t(covered ? 1 : 3));
        QCOMPARE(fits, qsizetype(covered ? 0 : 1));
        QCOMPARE(after, before);
        if (!covered) return;
        QVERIFY2(over, "The later field is under the cover");
        const auto answer = out.front();
        QCOMPARE(answer.value("status").toString(), QStringLiteral("refused"));
        QVERIFY(answer.value("report").toObject().value("project_restored").toBool());
        const auto said = answer.value("message").toString();
        QVERIFY2(said.contains(hidden + " did not answer within"), qPrintable(said));
        // The assistant is told that all went back; nothing in the answer speaks of values as if they were still set.
        QCOMPARE(answer.value("restored"), QJsonValue(true));
        QVERIFY(!answer.contains("last_step") && !answer.contains("values_set") && !answer.contains("fields_opened"));
    }

    // A shown standard fit stopped, or refused, part way: the live project gets back the free flags and relations it
    // had before the sequence, the sequence's own ticks and the relation it added included, while an edit the user made
    // between stages stays; and nothing tells the user the project was restored before it is.
    void visibleFitSequenceUndoesItsOwnEdits_data() {
        QTest::addColumn<QString>("ending");     // "stop": Stop on the status bar; "refused": a later step refuses
        QTest::addColumn<bool>("acceptedFit");   // an accepted fit before the sequence
        QTest::addColumn<bool>("userEdit");      // a fixed value the user changes between stages
        QTest::newRow("stop, no earlier fit") << "stop" << false << false;
        QTest::newRow("stop, after an accepted fit") << "stop" << true << false;
        QTest::newRow("stop, user edit kept") << "stop" << false << true;
        QTest::newRow("refused step, user edit kept") << "refused" << false << true;
    }
    void visibleFitSequenceUndoesItsOwnEdits() {
        QFETCH(QString, ending);
        QFETCH(bool, acceptedFit);
        QFETCH(bool, userEdit);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        QVERIFY(!untied_lbco().isEmpty());
        const QString project = storage.filePath("project");
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", staged_call(untied_lbco(), project)}}};
        const auto flags = [](edi::Project& live) {
            QMap<QString, bool> rows;
            for (const auto& entry : edi::parameter_entries(live))
                if (entry.parameter) rows.insert(QString::fromStdString(entry.path), entry.parameter->free.get());
            return rows;
        };
        const auto relations = [](const edi::Project& live) {
            QStringList rows;
            for (const auto& alias : live.aliases)
                rows << QString::fromStdString(alias->id.value() + " = " + alias->parameter_unique_name.value());
            for (const auto& constraint : live.constraints) rows << QString::fromStdString(constraint->expression.value());
            return rows;
        };
        QMap<QString, bool> flagsBefore;
        QStringList relationsBefore, saidRestored;
        QString earlyRestored;
        bool relationAdded = false, stopped = false, edited = false;
        const double occupancy = 0.97;  // Co's occupancy, fixed in the fixture and in every stage of this sequence
        std::string scaleName;
        {
            auto source = edi::load_project(project.toStdString());
            for (const auto& slot : edi::named_slots(source))
                if (slot.parameter == &source.experiment().linked_structures.front()->scale) scaleName = slot.unique_name;
        }
        QVERIFY(!scaleName.empty());
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            auto* fit = model->fit();
            if (acceptedFit) {
                // The project has every box clear, so that Auto fit goes by its groups. The user's own fit frees the
                // scale, and the user clears its box again.
                auto* scale = model->parameterNamed(QString::fromStdString(scaleName));
                QVERIFY(scale && !scale->isFree() && !fit->available());
                scale->setFree(true);
                QTRY_VERIFY(fit->available());
                fit->start();
                QTRY_VERIFY_WITH_TIMEOUT(!fit->running(), 120000);
                QTRY_VERIFY_WITH_TIMEOUT(!model->calculating() && model->viewSettled(), 30000);
                QCOMPARE(fit->outcome(), QString("success"));
                // A shown fit waits while a dialog is open (ADR-0057), so the user closes the results first.
                closeFitResults(window);
                if (QTest::currentTestFailed()) return;
                scale = model->parameterNamed(QString::fromStdString(scaleName));
                QVERIFY(scale && scale->isFree());
                scale->setFree(false);
                QTRY_VERIFY_WITH_TIMEOUT(!model->calculating() && model->viewSettled(), 30000);
            }
            flagsBefore = flags(*model->assistantProject());
            relationsBefore = relations(*model->assistantProject());
            QVERIFY(!flagsBefore.isEmpty());
            // The sequence's own relation (La and Ba share one displacement) appears between the adp stage and the next.
            connect(model->analysis()->aliases(), &QAbstractItemModel::rowsInserted, &observer, [&, model] {
                if (relationAdded || relations(*model->assistantProject()).size() <= relationsBefore.size()) return;
                relationAdded = true;
                QTimer::singleShot(0, &observer, [&, model] {
                    if (ending != "refused") return;
                    // A value edited by hand between stages: the sequence cannot adopt over it.
                    auto* item = model->parameterNamed("lbco.atom_site.Co.occupancy");
                    QVERIFY(item);
                    item->setValue(occupancy);
                    edited = true;
                });
            });
            // Stop on the status bar once the relation is added, at the next fit the sequence runs: in this project
            // no stage after adp fits, so that is the sequence's closing run. The button is pressed only while it
            // says Stop, as a press before or after that starts a fit or does nothing; a run too short for it is let go.
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, fit, contentItem = window.contentItem(), win = &window] {
                if (ending != "stop" || stopped || !relationAdded || !fit->running()) return;
                auto* press = new QTimer(&observer);
                connect(press, &QTimer::timeout, &observer, [&, fit, contentItem, win, press] {
                    if (stopped || !fit->running()) {
                        press->stop();
                        press->deleteLater();
                        return;
                    }
                    auto* button = namedItem(contentItem, "statusBar.fit.button");
                    if (!button || !button->isVisible() || !button->isEnabled() || button->property("valueText").toString() != "Stop") return;
                    stopped = true;
                    QTest::mouseClick(win, Qt::LeftButton, {}, sceneBox(*button).center().toPoint());
                });
                press->start(0);
            });
            // The user's edit, between stages: once the stopped stage has ended, before the sequence closes.
            auto* rows = session.assistant()->messages();
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, fit, model] {
                if (!userEdit || !stopped || edited || fit->running() || !fit->stagedSequenceOpen()) return;
                edited = true;
                QTimer::singleShot(0, &observer, [&, model] {
                    auto* item = model->parameterNamed("lbco.atom_site.Co.occupancy");
                    QVERIFY(item);
                    item->setValue(occupancy);
                });
            });
            // Whenever the chat says the project was restored, it must already be.
            const auto check = [&, rows, model] {
                for (int row = 0; row < rows->rowCount(); ++row) {
                    const auto text = rows->text(row, "text");
                    if (!text.contains("restor", Qt::CaseInsensitive) || saidRestored.contains(text)) continue;
                    saidRestored << text;
                    if (flags(*model->assistantProject()) != flagsBefore ||
                        relations(*model->assistantProject()).size() != relationsBefore.size())
                        earlyRestored = text;
                }
            };
            connect(rows, &QAbstractItemModel::rowsInserted, &observer, check);
            connect(rows, &QAbstractItemModel::dataChanged, &observer, check);
        };
        QList<QJsonObject> out;
        QMap<QString, bool> flagsAfter;
        QStringList relationsAfter;
        double occupancyAfter = 0;
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating(), 30000);
            flagsAfter = flags(*model->assistantProject());
            relationsAfter = relations(*model->assistantProject());
            occupancyAfter = model->parameterNamed("lbco.atom_site.Co.occupancy")->value();
        };
        // Stop on the status bar also stops the assistant's turn.
        toolAnswers(project, storage.filePath("visible"), tools, true, out, watch, settled, 300000, {"idle", "interrupted"});
        if (QTest::currentTestFailed()) return;
        QCOMPARE(out.size(), 1);
        qInfo().noquote() << "visible sequence" << ending << "answered" << QJsonDocument(out.at(0)).toJson(QJsonDocument::Compact).left(600);
        QVERIFY2(relationAdded, "The sequence added its relation before the later stage");
        if (ending == "stop") QVERIFY2(stopped, "Stop was pressed during a later stage");
        // Every free flag as it was before the sequence: its ticks and the relation's tie undone.
        QStringList changed;
        for (auto it = flagsBefore.cbegin(); it != flagsBefore.cend(); ++it)
            if (flagsAfter.value(it.key(), !it.value()) != it.value()) changed << it.key();
        QVERIFY2(changed.isEmpty() && relationsAfter == relationsBefore,
                 qPrintable("Free flags the sequence left changed: " + changed.join(", ") + " / relations after: " +
                            relationsAfter.join("; ") + " / expected: " + relationsBefore.join("; ")));
        if (userEdit) {
            QVERIFY2(edited, "The user edited the project between stages");
            QCOMPARE(occupancyAfter, occupancy);
        }
        QVERIFY2(earlyRestored.isEmpty(), qPrintable("Said before it was true: " + earlyRestored));
    }

    // A user edit between the stages of a shown standard fit, here after its last one: the sequence was fitted
    // against the project before it, so it does not adopt its state over the edit, and publishes none of its values;
    // the user's edit stays. An alias the user adds then is refused, and the sequence goes on to its result.
    void visibleFitSequenceRefusesAfterUserEdit_data() {
        QTest::addColumn<QString>("edit");
        QTest::newRow("fitted value changed") << "value";
        QTest::newRow("unused alias refused") << "alias";
    }
    void visibleFitSequenceRefusesAfterUserEdit() {
        QFETCH(QString, edit);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        QVERIFY(!untied_lbco().isEmpty());
        const QString project = storage.filePath("project");
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", staged_call(untied_lbco(), project)}}};
        const auto values = [](edi::Project& live) {
            QMap<QString, double> rows;
            for (const auto& entry : edi::parameter_entries(live))
                if (entry.parameter) rows.insert(QString::fromStdString(entry.path), static_cast<double>(entry.parameter->value));
            return rows;
        };
        const double length = 3.8912;  // a value no stage gives: the cell is fitted in a later stage
        QMap<QString, double> atEdit, began;
        QString aliasRefusalFailure;
        int aliasesBefore = -1;
        bool edited = false;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            auto* fit = model->fit();
            const auto relationsBefore = model->assistantProject()->aliases.size();
            aliasesBefore = int(relationsBefore);
            began = values(*model->assistantProject());
            // After the last stage that follows the sequence's own relation has ended (here the skipped coordinates
            // stage), when no visible step of the sequence is open and only its adoption is left.
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, model, fit, relationsBefore] {
                if (fit->running() || edited || model->assistantProject()->aliases.size() <= relationsBefore) return;
                edited = true;
                QTimer::singleShot(0, &observer, [&, model] {
                    if (edit == "value") {
                        auto* item = model->parameterNamed("lbco.cell.length_a");
                        QVERIFY(item);
                        item->setValue(length);
                    } else {
                        const auto held = stagedState(*model->assistantProject());
                        aliasRefusalFailure = shownFitRefusalFailure(window, session, [&] {
                            model->analysis()->aliases()->append();
                        });
                        const auto now = stagedState(*model->assistantProject());
                        if (now != held) aliasRefusalFailure += " The refused alias changed the project: " + stagedDifference(held, now);
                    }
                    atEdit = values(*model->assistantProject());
                });
            });
        };
        QList<QJsonObject> out;
        QMap<QString, double> after;
        int aliasesAfter = -1;
        double lengthAfter = 0;
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating(), 30000);
            after = values(*model->assistantProject());
            aliasesAfter = int(model->assistantProject()->aliases.size());
            lengthAfter = model->parameterNamed("lbco.cell.length_a")->value();
        };
        toolAnswers(project, storage.filePath("visible"), tools, true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(out.size(), 1);
        QVERIFY2(aliasRefusalFailure.isEmpty(), qPrintable(aliasRefusalFailure));
        qInfo().noquote() << "visible sequence after" << edit << "answered" << QJsonDocument(out.at(0)).toJson(QJsonDocument::Compact).left(600);
        QVERIFY2(edited && !atEdit.isEmpty(), "The user edited the project between stages");
        // Not adopted: the tool does not answer with an adopted, completed sequence.
        const auto status = out.at(0).value("status").toString();
        if (edit == "alias") {
            QCOMPARE(status, QString("done"));
            QVERIFY2(aliasesAfter > aliasesBefore, "The sequence's own relation is kept with its result");
            return;
        }
        QVERIFY2(status != "completed" && status != "ok",
                 qPrintable("The sequence adopted over the user's edit: status " + status));
        // Nothing of the sequence stays: every value is the one the project began with, but for the user's own and what
        // symmetry sets from it.
        QStringList moved;
        for (auto it = began.cbegin(); it != began.cend(); ++it) {
            if (edit == "value" && it.key().contains("cell.length")) continue;
            if (after.value(it.key()) != it.value()) moved << QStringLiteral("%1 %2 -> %3").arg(it.key()).arg(it.value()).arg(after.value(it.key()));
        }
        QVERIFY2(moved.isEmpty(), qPrintable("Values the sequence left on the project: " + moved.join(", ")));
        // The user's own edit stays, and none of the sequence's aliases.
        QCOMPARE(lengthAfter, length);
        QCOMPARE(aliasesAfter, aliasesBefore);
    }

    // An experiment whose data are a link not fetched yet has them downloaded first, as by the user's own Fit. When they
    // cannot come, the shown standard fit is refused with the reason, before any box or Fit.
    void visibleFitSequenceRefusesLinkedDataUnfetched() {
        QTemporaryDir storage, cache;
        QVERIFY(storage.isValid() && cache.isValid());
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"},
                                           {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}};
        // Nothing listens on this port of the computer itself.
        const QString dir = storage.filePath("unreachable");
        {
            auto source = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt_web/project");
            source.experiment().data_url = "http://127.0.0.1:9/hrpt.xye";
            edi::save_project_as(source, dir.toStdString());
        }
        bool linked = false, ran = false;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow&, edi_app::Session& session) {
            linked = session.project()->needsCollectionData();
            auto* fit = session.project()->fit();
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, fit] { ran = ran || fit->running(); });
        };
        bool needed = false;
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) { needed = session.project()->needsCollectionData(); };
        QList<QJsonObject> out;
        toolAnswers(dir, storage.filePath("linked"),
                    tools, true, out, watch, settled);
        if (QTest::currentTestFailed()) return;
        QVERIFY(linked);
        QCOMPARE(out.size(), 1);
        QCOMPARE(out.at(0).value("status").toString(), QStringLiteral("refused"));
        QVERIFY2(out.at(0).value("message").toString().contains("hrpt.xye"), QJsonDocument(out.at(0)).toJson().constData());
        QVERIFY(needed && !ran);
    }

    void fitLinkedScanNotFetched(bool shown, const QString& state, LinkedScanRun& run) {
        QTemporaryDir storage, cache, later;
        QVERIFY2(storage.isValid() && cache.isValid() && later.isValid(), "The project and the downloads need folders");
        edi::online::set_cache_root(cache.path().toStdString());
        const auto reset = qScopeGuard([] { edi::online::set_cache_root({}); });
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const auto bytes = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto sha256 = [](const QByteArray& data) {
            return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
        };
        // Three points of the BM01 example, listed and served by the test instead of the online collection.
        const QDir from(QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-xray-cwl_latp-bm01_scan"));
        const auto listing = std::make_shared<edi_app::ScanFiles>();
        std::map<QString, QByteArray> files;
        QByteArray list;
        qint64 total = 0;
        for (const QString& name : {QStringLiteral("latp_310.dat"), QStringLiteral("latp_311.dat"), QStringLiteral("latp_312.dat")}) {
            const QByteArray content = bytes(from.filePath("scan/" + name));
            QVERIFY2(!content.isEmpty(), "The example keeps its scan's files");
            files[name] = content;
            listing->members.push_back({name.toStdString(), sha256(content).toStdString(), content.size()});
            list += name.toUtf8() + '\t' + sha256(content) + '\n';
            total += content.size();
        }
        const QDir project(storage.filePath("project"));
        for (const QString& relative : {QStringLiteral("project.edi"), QStringLiteral("analysis/analysis.edi"),
                                        QStringLiteral("structures/latp.edi"), QStringLiteral("structures/alpo4_c2221.edi"),
                                        QStringLiteral("structures/alpo4_p63mc.edi"), QStringLiteral("experiments/bm01.edi")}) {
            QByteArray text = bytes(from.filePath("project/" + relative));
            if (relative.startsWith("experiments/"))
                for (const auto& [field, value] : {std::pair<QByteArray, QByteArray>{"_data_source.digest", sha256(list)},
                                                   {"_data_source.bytes", QByteArray::number(total)},
                                                   {"_data_source.file_count", QByteArray::number(files.size())}}) {
                    const qsizetype start = text.indexOf('\n' + field + ' ') + field.size() + 2;
                    text.replace(start, text.indexOf('\n', start) - start, value);
                }
            QVERIFY2(QDir().mkpath(QFileInfo(project.filePath(relative)).absolutePath()), "The copy needs its folders");
            QFile out(project.filePath(relative));
            QVERIFY2(!text.isEmpty() && out.open(QIODevice::WriteOnly) && out.write(text) == text.size(), qPrintable(relative));
        }
        // The list is held back until the fit has waited for it 2 s; what happens meanwhile comes after 0.5 s.
        bool released = false;
        std::vector<std::function<void()>> held;
        QObject observer;
        const auto opening = [&](edi_app::Session& session) {
            connect(&session, &edi_app::Session::projectChanged, &observer, [&] {
                auto* model = session.project();
                if (!model) return;
                model->setScanListFetcher([&](const QString&, const auto& done) {
                    const auto answer = [&, done] {
                        if (state == "download failed") done({}, linkedScanFailure);
                        else done(listing, {});
                    };
                    if (released) answer();
                    else held.push_back(answer);
                });
                model->setScanMemberFetcher([&](const QString&, const QString& name, const QString&, const auto& done) {
                    const auto found = files.find(name);
                    if (found == files.end()) done({}, QStringLiteral("no such file"), false);
                    else done(found->second, {}, false);
                });
            });
        };
        const auto edit = [&run](edi_app::ProjectViewModel& model, bool taken) {
            auto* cell = model.parameterNamed("latp.cell.length_a");
            QVERIFY2(cell, "The scan's template has the cell length to edit");
            const double before = cell->value(), value = before + 0.001;
            cell->setValue(value);
            if (!taken) run.editRefusal = cell->property("lastError").toString();
            QCOMPARE(cell->value(), taken ? value : before);
        };
        const QJsonArray tools{QJsonObject{{"tool", "run_fit"}, {"arguments", QJsonObject{}}}};
        const QString table = project.filePath("analysis/results.csv");
        if (state.startsWith("earlier results")) {
            // A first fit saved with the project; then a cache without the files, as on another computer.
            released = true;
            edi_app::Session session(nullptr);
            opening(session);
            QVERIFY2(session.openProject(QUrl::fromLocalFile(project.path())), qPrintable(session.lastError()));
            const auto ready = [&session] { return session.project()->readyForEdit() && !session.project()->calculating(); };
            QTRY_VERIFY2_WITH_TIMEOUT(ready(), "The project opens", 60000);
            auto* fit = session.project()->fit();
            fit->start();
            QTRY_VERIFY2_WITH_TIMEOUT(fit->running() || fit->scanning(), qPrintable(fit->unavailableReason()), 60000);
            QTRY_VERIFY2_WITH_TIMEOUT(!fit->running() && !fit->scanning() && ready(), "The first fit ends", 120000);
            session.setNextSaveData(QStringLiteral("linked"));
            QVERIFY2(session.save(), qPrintable(session.lastError()));
            QTRY_VERIFY2_WITH_TIMEOUT(ready(), "The project with its results is saved", 30000);
            session.closeProject();
            run.resultsBefore = bytes(table);
            run.writtenBefore = QFileInfo(table).lastModified();
            QVERIFY2(!run.resultsBefore.isEmpty(), "The first fit leaves the scan's results");
            edi::online::set_cache_root(later.path().toStdString());
            released = false;
        }
        QStringList* clicks = &run.clicks;
        // A stopped call may end without an answer: its end is the assistant's.
        std::function<bool()> stoppedEnd;
        bool stopped = false;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            auto* fit = model->fit();
            auto* assistant = session.assistant();
            if (state == "stopped meanwhile")
                stoppedEnd = [&stopped, assistant] { return stopped && QStringList{"idle", "interrupted"}.contains(assistant->state()); };
            if (state == "nothing free") unfreeAll(*model);
            if (state == "modified before") edit(*model, true);
            QTRY_VERIFY2_WITH_TIMEOUT(model->readyForEdit() && !model->calculating(), "The change before the message is calculated", 30000);
            if (state == "nothing free") QVERIFY2(!edi::fit_has_free(*model->assistantProject()), "Every parameter is held");
            run.pending = model->needsCollectionData();
            connect(model, &edi_app::ProjectViewModel::oneWayAsked, &observer, [&](int, const QString& name) {
                run.asked << name;
                answerWithAClick(window, name, state != "earlier results kept", &observer);
            });
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, fit] { run.ran = run.ran || fit->running(); });
            for (const QString& name : {QStringLiteral("appBar.tab.analysis"), QStringLiteral("statusBar.fit.button")}) {
                auto* button = namedItem(window.contentItem(), name);
                QVERIFY2(button, qPrintable("The window has " + name));
                auto* clicked = new QTimer(&observer);
                clicked->setSingleShot(true);
                connect(button, SIGNAL(clicked()), clicked, SLOT(start()));
                connect(clicked, &QTimer::timeout, &observer, [&, name] { *clicks << name; });
            }
            auto* look = new QTimer(&observer);
            connect(look, &QTimer::timeout, &observer, [&, look, model, fit, assistant] {
                if (!fit->waitingForData()) return;
                look->stop();
                QTimer::singleShot(500, &observer, [&, model, assistant] {
                    if (state == "stopped meanwhile") {
                        assistant->cancel();
                        stopped = true;
                    }
                    if (state == "edited meanwhile") edit(*model, false);
                });
                QTimer::singleShot(2000, &observer, [&] {
                    released = true;
                    for (const auto& answer : std::exchange(held, {})) answer();
                });
            });
            look->start(20);
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            if (state.endsWith("meanwhile")) {
                // An ended call starts nothing later either, once the files are here.
                QTRY_VERIFY2_WITH_TIMEOUT(!model->needsCollectionData(), "The files come after the call has ended", 30000);
                QTest::qWait(1000);
            }
            run.here = !model->needsCollectionData();
            run.resultsAfter = bytes(table);
            run.writtenAfter = QFileInfo(table).lastModified();
            if (state != "files awaited" && state != "stopped meanwhile") return;
            // With the files here the next call is shown as any other scan's fit; nothing of the first one is left.
            const bool ran = run.ran;
            clicks = &run.nextClicks;
            if (state == "stopped meanwhile") edit(*model, true);
            if (QTest::currentTestFailed()) return;
            QTRY_VERIFY2_WITH_TIMEOUT(model->readyForEdit() && !model->calculating(), "The project is calculated", 30000);
            QTRY_VERIFY2_WITH_TIMEOUT(session.assistant()->draftAdmissionReady(), "The assistant takes the next message", 10000);
            const auto lines = [&] { return fileText(storage.filePath("linked.results")).split('\n', Qt::SkipEmptyParts); };
            const auto answered = lines().size();
            auto* assistant = session.assistant();
            if (assistant->contextConsentRequired()) {
                // The files came after the call had ended, so the user agrees to share the changed data first.
                run.consents = true;
                const auto offered = assistant->acceptConnectionOffer(assistant->contextConsentIdentity());
                QVERIFY2(offered == "approved", qPrintable(offered + ": " + assistant->lastError()));
                QTRY_VERIFY2_WITH_TIMEOUT(!assistant->contextConsentRequired() && assistant->state() == "idle" && assistant->draftAdmissionReady(),
                                          qPrintable(assistant->state() + ": " + assistant->lastError()), 10000);
            }
            assistant->send("Fit this project once more.");
            QTRY_VERIFY2_WITH_TIMEOUT(lines().size() == answered + 1, qPrintable("The next message is not answered: " + assistant->lastError()), 40000);
            run.next = QJsonDocument::fromJson(lines().last().toUtf8()).object();
            QTRY_VERIFY2_WITH_TIMEOUT(session.assistant()->state() == "idle", "The next turn ends", 10000);
            if (state == "stopped meanwhile") {
                run.ran = false;
                model->fit()->start();
                QTRY_VERIFY2_WITH_TIMEOUT(run.ran, "The user's own fit starts", 60000);
                QTRY_VERIFY2_WITH_TIMEOUT(!model->fit()->running() && !model->fit()->scanning(), "The user's own fit ends", 120000);
                run.userFitted = true;
            }
            run.ran = ran;
        };
        QList<QJsonObject> out;
        toolAnswers(project.path(), storage.filePath("linked"), tools, shown, out, watch, settled, state == "stopped meanwhile" ? 30000 : 300000, {"idle"},
                    state == "stopped meanwhile" ? std::function<bool()>([&] { return stoppedEnd && stoppedEnd(); }) : std::function<bool()>(), opening);
        if (QTest::currentTestFailed()) return;
        if (!out.isEmpty()) run.answer = out.at(0);
        run.answer.remove("where");  // a file in this run's own folder
        qInfo().noquote() << "linked scan:" << state << (shown ? "shown" : "normal") << "clicks" << run.clicks.join(", ") << "then"
                          << run.nextClicks.join(", ") << "asked" << run.asked.join(", ") << "ran" << run.ran << "edit" << run.editRefusal << "answer"
                          << QJsonDocument(run.answer).toJson(QJsonDocument::Compact);
    }
    // A linked scan whose files are not here yet, fitted by the assistant: with Show actions the call goes as without
    // them, with no click, since the files change the project as they come. Its next fit, with the files here, is clicked.
    void linkedScanNotFetchedIsFittedAlikeShownOrNot_data() {
        QTest::addColumn<QString>("state");
        for (const char* state : {"files awaited", "modified before", "nothing free", "edited meanwhile", "stopped meanwhile",
                                  "download failed", "earlier results kept", "earlier results replaced"})
            QTest::newRow(state) << QString(state);
    }
    void linkedScanNotFetchedIsFittedAlikeShownOrNot() {
        QFETCH(QString, state);
        const auto fittedAll = [](const QJsonObject& answer) {
            return answer.value("status").toString() == "done" && answer.value("scan").toObject().value("fitted").toInt() == 3;
        };
        const auto text = [](const QJsonObject& answer) { return QJsonDocument(answer).toJson(QJsonDocument::Compact); };
        const bool kept = state == "earlier results kept", replaced = state == "earlier results replaced";
        const bool fitted = state == "files awaited" || state == "modified before" || state == "edited meanwhile" || replaced;
        const bool again = state == "files awaited" || state == "stopped meanwhile";
        QJsonObject normal;
        QString refusal;
        for (const bool shown : {false, true}) {
            LinkedScanRun run;
            fitLinkedScanNotFetched(shown, state, run);
            if (QTest::currentTestFailed()) return;
            const auto said = text(run.answer);
            QVERIFY2(run.pending, "The scan's files are not here when the fit is asked for");
            QVERIFY2(run.clicks.isEmpty(), qPrintable("Nothing is clicked while the files are awaited; clicked: " + run.clicks.join(", ") + "; answer: " + said));
            QVERIFY2(run.ran == fitted && fittedAll(run.answer) == fitted, said.constData());
            if (fitted) QVERIFY2(run.here, "The fit had its files");
            if (state == "nothing free") QVERIFY2(run.answer.value("message").toString().contains("free parameter"), said.constData());
            if (state == "download failed") QVERIFY2(run.answer.value("message").toString().contains(linkedScanFailure), said.constData());
            if (kept || replaced)
                QVERIFY2(run.asked == QStringList{"statusBar.fit.againDialog"}, qPrintable("One question; asked: " + run.asked.join(", ") + "; answer: " + said));
            if (kept) QVERIFY2(run.resultsAfter == run.resultsBefore, "The earlier results stay as they were");
            if (replaced) QVERIFY2(run.writtenAfter > run.writtenBefore, "The agreed fit writes the results again");
            if (again) {
                QVERIFY2(fittedAll(run.next), text(run.next).constData());
                QVERIFY2(run.nextClicks == (shown ? QStringList{"appBar.tab.analysis", "statusBar.fit.button"} : QStringList{}),
                         qPrintable("The next fit's clicks: " + run.nextClicks.join(", ")));
            }
            // An edit is not taken while the fit waits, and the user reads why; the fit goes on without it.
            if (state == "edited meanwhile") {
                QVERIFY2(!run.editRefusal.isEmpty(), "The refused edit says why");
                if (!shown) refusal = run.editRefusal;
                QCOMPARE(run.editRefusal, refusal);
            }
            if (again) QVERIFY2(run.consents == (state == "stopped meanwhile"), "Only data that came after the call needs the user's agreement");
            if (state == "stopped meanwhile") QVERIFY2(run.userFitted, "The user's own fit works after Stop");
            if (!shown) normal = run.answer;
            else QVERIFY2(run.answer == normal, qPrintable("With Show actions: " + said + "; without: " + text(normal)));
        }
    }

    // Every parameter's value and free flag, and the relations, as one list to compare.
    static QStringList stagedState(edi::Project& project, int precision = 17) {
        QStringList rows;
        for (const auto& slot : edi::named_slots(project)) {
            const double value = slot.parameter->value.get();
            const QString text = precision == 17 ? QString::fromStdString(edi::edit_text(value))
                                                 : QStringLiteral("%1").arg(value, 0, 'g', precision);
            rows << QStringLiteral("%1 %2 %3").arg(QString::fromStdString(slot.unique_name), text).arg(slot.parameter->free.get());
        }
        for (const auto& alias : project.aliases)
            rows << QString::fromStdString("alias " + std::string(alias->id.value()) + " " + std::string(alias->parameter_unique_name.value()));
        for (const auto& rule : project.constraints)
            rows << QString::fromStdString("constraint " + std::string(rule->expression.value()) + (rule->enabled.get() ? " on" : " off"));
        return rows;
    }
    static QString stagedDifference(const QStringList& before, const QStringList& after) {
        QStringList out;
        for (const auto& row : before) if (!after.contains(row)) out << "- " + row;
        for (const auto& row : after) if (!before.contains(row)) out << "+ " + row;
        return out.join('\n');
    }
    // Nothing free to start with, so each stage of a shown sequence ticks its own boxes. One ordinary Undo step.
    static void unfreeAll(edi_app::ProjectViewModel& model) {
        auto& live = *model.assistantProject();
        std::vector<std::pair<std::string, bool>> flags;
        for (const auto& slot : edi::named_slots(live))
            if (slot.parameter->free.get()) flags.emplace_back(slot.unique_name, false);
        QVERIFY(!flags.empty());
        QVERIFY(model.applyRecordedEdit(edi::Edit::set_free(live, std::move(flags)), false).applied);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 30000);
    }
    // One flag ticked and taken back, so the project has a step to redo.
    static void leaveARedo(edi_app::ProjectViewModel& model) {
        auto& live = *model.assistantProject();
        const auto named = edi::named_slots(live);
        const auto found = std::find_if(named.begin(), named.end(), [](const auto& s) { return !s.parameter->free.get(); });
        QVERIFY(found != named.end());
        std::vector<std::pair<std::string, bool>> tick{{found->unique_name, true}};
        QVERIFY(model.applyRecordedEdit(edi::Edit::set_free(live, std::move(tick)), false).applied);
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 30000);
        model.undo();
        QTRY_VERIFY_WITH_TIMEOUT(!model.calculating(), 30000);
        QVERIFY(model.canRedo());
    }
    // Stopped in a later stage, or while the kept result is calculated after the last fit, a shown sequence leaves no
    // Undo step of its own: the next Undo is the user's step before it, and nothing the sequence ticked comes back. What
    // the user could redo before it can still be redone.
    void visibleFitSequenceStopLeavesNoUndoOfItsOwn_data() {
        QTest::addColumn<bool>("last");
        QTest::newRow("in the second stage") << false;
        QTest::newRow("after the last fit") << true;
    }
    void visibleFitSequenceStopLeavesNoUndoOfItsOwn() {
        QFETCH(bool, last);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"},
                                           {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}};
        QStringList loaded, before, after, redone, redo, undone;
        bool undoLeft = true;
        int started = 0, stopped = 0;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            loaded = stagedState(*model->assistantProject());
            unfreeAll(*model);
            if (QTest::currentTestFailed()) return;
            leaveARedo(*model);
            if (QTest::currentTestFailed()) return;
            before = stagedState(*model->assistantProject());
            model->redo();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
            redo = stagedState(*model->assistantProject());
            model->undo();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
            auto* fit = model->fit();
            connect(fit, &edi_app::FitViewModel::stepTextChanged, &observer, [&, fit] {
                if (last && !stopped && fit->running() && !fit->stagedSequenceOpen() && fit->stepText().contains("Finishing")) {
                    ++stopped;
                    fit->cancel();
                }
            });
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, fit] {
                // The second stage, after its own ticks: Stop, as the status bar's button does.
                if (fit->running() && ++started == 2 && !last)
                    QTimer::singleShot(0, fit, [&, fit] { if (fit->running()) { ++stopped; fit->cancel(); } });
            });
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating(), 30000);
            after = stagedState(*model->assistantProject());
            QVERIFY(model->canRedo());
            model->redo();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
            redone = stagedState(*model->assistantProject());
            model->undo();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
            QVERIFY(model->canUndo());
            model->undo();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
            undone = stagedState(*model->assistantProject());
            undoLeft = model->canUndo();
        };
        QList<QJsonObject> out;
        toolAnswers(untied_lbco(), storage.filePath("undo"),
                    tools, true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(stopped, 1);
        QVERIFY2(after == before, qPrintable(stagedDifference(before, after)));
        QVERIFY2(redo != before && redone == redo, qPrintable(stagedDifference(redo, redone)));
        QVERIFY2(undone == loaded, qPrintable(stagedDifference(loaded, undone)));
        QVERIFY(!undoLeft);
    }
    // Between two fits of a shown sequence Undo, Redo and every change of an alias or a constraint are refused, with a
    // reason that names Stop, and change nothing. Another value can still be edited: the sequence ends, all it wrote
    // goes back and the user's value stays, one Undo from the project as it was. A tutorial does not set the project
    // aside meanwhile.
    void visibleFitSequenceKeepsUndoAndRelationsUntilItEnds_data() {
        QTest::addColumn<QString>("change");
        QTest::newRow("another value") << "another";
        QTest::newRow("fitted value") << "fitted";
        QTest::newRow("stop") << "";
        QTest::newRow("refusal dialog pauses playback") << "wait";
    }
    void visibleFitSequenceKeepsUndoAndRelationsUntilItEnds() {
        QFETCH(QString, change);
        const bool waitForRefusal = change == "wait";
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"},
                                           {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}};
        const QString project = untied_lbco();
        const QString receipt = storage.filePath("held");
        QStringList before, after, undone, again, relationRefusalFailures;
        QString name = "lbco.cell.length_a", refusal;
        double typed = 3.8912, left = 0, restored = 0;
        bool edited = false, aside = true;
        bool stayedPaused = false;
        qsizetype pressesBeforeDialog = -1;
        std::unique_ptr<QSignalSpy> presses;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            unfreeAll(*model);
            if (QTest::currentTestFailed()) return;
            before = stagedState(*model->assistantProject());
            if (waitForRefusal) {
                auto* fitButton = namedItem(window.contentItem(), "statusBar.fit.button");
                QVERIFY2(fitButton, "Observe the Fit control before and after the refusal dialog");
                presses = std::make_unique<QSignalSpy>(fitButton, SIGNAL(clicked()));
                QVERIFY2(presses->isValid(), "Count genuine Fit presses through the refusal pause");
            }
            const auto rules = model->assistantProject()->constraints.size();
            auto* fit = model->fit();
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, fit, model, rules] {
                if (edited || fit->running() || !fit->stagedSequenceOpen()) return;
                if (model->assistantProject()->constraints.size() <= rules) return;
                edited = true;
                QTimer::singleShot(0, &observer, [&, model] {
                    if (waitForRefusal) {
                        const auto held = stagedState(*model->assistantProject());
                        pressesBeforeDialog = presses->size();
                        const auto newest = static_cast<int>(model->assistantProject()->constraints.size()) - 1;
                        QSignalSpy notices(model, &edi_app::ProjectViewModel::refused);
                        model->analysis()->constraints()->setEnabled(newest, false);
                        const QPointer<QObject> popup = window.findChild<QObject*>("refusal.dialog");
                        auto* label = namedItem(window.contentItem(), "refusal.dialog.message");
                        if (notices.size() != 1 || !popup || !popup->property("visible").toBool() ||
                            !label || !label->isVisible() || !label->property("text").toString().contains("Stop")) {
                            relationRefusalFailures.append("The constraint refusal must open one dialog naming Stop");
                            return;
                        }
                        if (stagedState(*model->assistantProject()) != held)
                            relationRefusalFailures.append("The refused constraint must leave the live project unchanged");
                        // Keep the real dialog open past an ordinary control's deadline, with no user edit or Stop.
                        QTimer::singleShot(10000, Qt::PreciseTimer, &window, [&, popup, model, held] {
                            stayedPaused = popup && popup->property("visible").toBool() && model->fitHoldsProject() &&
                                          !model->fit()->running() && presses->size() == pressesBeforeDialog &&
                                          stagedState(*model->assistantProject()) == held &&
                                          fileText(receipt + ".results").isEmpty();
                            if (popup) QMetaObject::invokeMethod(popup, "close");
                        });
                        return;
                    }
                    aside = session.setProjectAside();
                    refusal = session.lastError();
                    QVERIFY(session.project() == model && !session.hasProjectSetAside());
                    if (change == "fitted") {
                        name.clear();
                        for (const auto& slot : edi::named_slots(*model->assistantProject()))
                            if (slot.parameter->free.get() && QString::fromStdString(slot.unique_name).endsWith("scale"))
                                name = QString::fromStdString(slot.unique_name);
                        QVERIFY2(!name.isEmpty(), "The first fit frees the scale");
                    }
                    const auto held = stagedState(*model->assistantProject());
                    const auto refusedHistory = [&](const char* what, const auto& act) {
                        model->forgetLastError();
                        act();
                        QVERIFY2(model->lastError().contains("Stop"), qPrintable(QString(what) + ": " + model->lastError()));
                        const auto now = stagedState(*model->assistantProject());
                        QVERIFY2(now == held, qPrintable(QString(what) + ": " + stagedDifference(held, now)));
                    };
                    const auto refusedRelation = [&](const char* what, const auto& act) {
                        const QString failure = shownFitRefusalFailure(window, session, act);
                        if (!failure.isEmpty()) relationRefusalFailures.append(QString(what) + ": " + failure);
                        const auto now = stagedState(*model->assistantProject());
                        if (now != held) relationRefusalFailures.append(QString(what) + " changed the project: " + stagedDifference(held, now));
                    };
                    QVERIFY2(model->undoBlocked().contains("Stop"), qPrintable(model->undoBlocked()));
                    for (const char* button : {"appBar.button.undo", "appBar.button.redo"}) {
                        auto* item = namedItem(window.contentItem(), button);
                        QVERIFY2(item && !item->isEnabled(), button);
                    }
                    const auto newest = int(model->assistantProject()->constraints.size()) - 1;
                    refusedHistory("Undo", [&] { model->undo(); });
                    refusedHistory("Redo", [&] { model->redo(); });
                    refusedRelation("Switching a constraint", [&] { model->analysis()->constraints()->setEnabled(newest, false); });
                    refusedRelation("Adding an alias", [&] { model->analysis()->aliases()->append(); });
                    refusedRelation("Adding a constraint", [&] { model->analysis()->constraints()->append(); });
                    if (change.isEmpty()) { session.assistant()->cancel(); return; }
                    if (change == "fitted") typed = model->parameterNamed(name)->value() * 1.01;
                    model->parameterNamed(name)->setValue(typed);
                    QVERIFY2(stagedState(*model->assistantProject()) != held, "The user changed the project");
                });
            });
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating() && !model->fitHoldsProject(), 30000);
            QVERIFY2(model->undoBlocked().isEmpty(), qPrintable(model->undoBlocked()));
            after = stagedState(*model->assistantProject());
            left = model->parameterNamed(name)->value();
            if (change.isEmpty() || waitForRefusal) return;
            model->undo();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
            undone = stagedState(*model->assistantProject());
            QVERIFY(model->canRedo());
            model->redo();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
            again = stagedState(*model->assistantProject());
            restored = model->parameterNamed(name)->value();
        };
        QList<QJsonObject> out;
        toolAnswers(project, receipt, tools, true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        QVERIFY(edited);
        QVERIFY2(relationRefusalFailures.isEmpty(), qPrintable(relationRefusalFailures.join('\n')));
        if (waitForRefusal) {
            QCOMPARE(out.size(), 1);
            QVERIFY2(out.front().value("status").toString() == "done" && out.front().value("adopted").toBool(),
                     QJsonDocument(out.front()).toJson(QJsonDocument::Compact).constData());
            QVERIFY2(stayedPaused, "The open refusal must preserve the live fit without a press, rollback or answer");
            QVERIFY2(pressesBeforeDialog > 0 && presses->size() > pressesBeforeDialog,
                     "After the message closes, playback must continue through its next Fit press");
            QStringList uninterrupted;
            QList<QJsonObject> uninterruptedAnswer;
            toolAnswers(project, storage.filePath("uninterrupted"), tools, true, uninterruptedAnswer,
                        [](QQuickWindow&, edi_app::Session& session) { unfreeAll(*session.project()); },
                        [&](QQuickWindow&, edi_app::Session& session) {
                            auto* model = session.project();
                            QTRY_VERIFY_WITH_TIMEOUT(!model->fitHoldsProject() && !model->calculating(), 30000);
                            uninterrupted = stagedState(*model->assistantProject());
                        }, 300000);
            if (QTest::currentTestFailed()) return;
            QCOMPARE(uninterruptedAnswer.size(), 1);
            QVERIFY2(uninterruptedAnswer.front().value("status").toString() == "done" &&
                         uninterruptedAnswer.front().value("adopted").toBool(),
                     "The same project and shown fit must succeed without a refusal");
            QVERIFY2(after == uninterrupted, qPrintable(stagedDifference(uninterrupted, after)));
            return;
        }
        QVERIFY(!aside);
        QVERIFY2(refusal.contains("Auto fit"), qPrintable(refusal));
        if (change.isEmpty()) {
            QVERIFY2(after == before, qPrintable(stagedDifference(before, after)));
            return;
        }
        // The rows of the parameter the user set; symmetry sets the other cell lengths from the first.
        const auto others = [&](QStringList rows) {
            rows.removeIf([&](const QString& row) { return row.startsWith(change == "another" ? "lbco.cell.length" : name + " "); });
            return rows;
        };
        QCOMPARE(left, typed);
        QVERIFY2(others(after) == others(before), qPrintable(stagedDifference(others(before), others(after))));
        QVERIFY2(undone == before, qPrintable("After Undo: " + stagedDifference(before, undone)));
        QCOMPARE(restored, typed);
        QVERIFY2(again == after, qPrintable("After Redo: " + stagedDifference(after, again)));
    }

    void shownFitDoesNotOfferItsStepsAsUserHistory_data() {
        QTest::addColumn<QString>("entrance");
        QTest::addColumn<bool>("redo");
        QTest::addColumn<bool>("afterFit");
        QTest::newRow("first-free-button-undo") << "button" << false << false;
        QTest::newRow("first-free-shortcut-undo") << "shortcut" << false << false;
        QTest::newRow("first-free-call-undo") << "call" << false << false;
        QTest::newRow("first-free-button-redo") << "button" << true << false;
        QTest::newRow("first-free-shortcut-redo") << "shortcut" << true << false;
        QTest::newRow("first-free-control-shift-z") << "control-shift-z" << true << false;
        QTest::newRow("first-free-call-redo") << "call" << true << false;
        QTest::newRow("after-stage-button-undo") << "button" << false << true;
        QTest::newRow("after-stage-button-redo") << "button" << true << true;
    }

    void shownFitDoesNotOfferItsStepsAsUserHistory() {
        QFETCH(QString, entrance);
        QFETCH(bool, redo);
        QFETCH(bool, afterFit);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"},
                                           {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}};
        QObject observer;
        QStringList before;
        QString previousTitle;
        const bool keyboard = entrance == "shortcut" || entrance == "control-shift-z";
        qsizetype pressesAtInput = -1;
        std::unique_ptr<QSignalSpy> presses, takeovers;
        const QString userTitle = QStringLiteral("User edit");
        const QString redoTitle = QStringLiteral("User redo");
        bool exercised = false, started = false;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            auto* fit = model->fit();
            unfreeAll(*model);
            QVERIFY(!model->project().fit_result.n_free_parameters);
            previousTitle = model->title();
            model->setTitle(userTitle);
            model->setTitle(redoTitle);
            model->undo();
            QCOMPARE(model->title(), userTitle);
            QVERIFY(model->canUndo() && model->canRedo());
            before = stagedState(*model->assistantProject());
            auto* fitButton = namedItem(window.contentItem(), "statusBar.fit.button");
            QVERIFY2(fitButton, "Observe the actual Fit button for the whole playback");
            presses = std::make_unique<QSignalSpy>(fitButton, SIGNAL(clicked()));
            QVERIFY2(presses->isValid(), "Count every delivered Fit press");
            takeovers = std::make_unique<QSignalSpy>(session.assistant(), &edi_app::AssistantViewModel::actionManualTakeover);

            const auto exercise = [&, model, fit] {
                if (exercised || fit->running()) return;
                const auto live = stagedState(*model->assistantProject());
                if (live == before) return;
                exercised = true;
                QCOMPARE(started, afterFit);
                const QString name = redo ? "appBar.button.redo" : "appBar.button.undo";
                auto* button = namedItem(window.contentItem(), name);
                QVERIFY(button && button->isVisible());
                QVERIFY2(!button->isEnabled(), "User history controls must be disabled between playback actions");
                if (entrance == "button")
                    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, sceneBox(*button).center().toPoint());
                else if (keyboard) {
                    QQuickItem* freeBox = nullptr;
                    for (int i = 0; i < model->parameters()->count() && !freeBox; ++i) {
                        auto* item = namedItem(window.contentItem(), QStringLiteral("parameters.free.%1").arg(i));
                        if (item && item->isVisible() && item->isEnabled()) freeBox = item;
                    }
                    if (!freeBox) QFAIL("Focus an enabled project Free control on the current Analysis page");
                    freeBox->forceActiveFocus();
                    QCOMPARE(window.activeFocusItem(), freeBox);
                    const auto previousTakeovers = takeovers->size();
                    pressesAtInput = presses->size();
                    QCOMPARE(pressesAtInput, 0);
                    if (entrance == "control-shift-z")
                        QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
                    else
                        QTest::keySequence(&window, redo ? QKeySequence::Redo : QKeySequence::Undo);
                    QVERIFY2(takeovers->size() > previousTakeovers,
                             "The focused key must be observed as a manual takeover");
                } else if (redo)
                    model->redo();
                else
                    model->undo();
                QCOMPARE(model->title(), userTitle);
                if (!keyboard) {
                    QVERIFY2(stagedState(*model->assistantProject()) == live,
                             "A button or call must leave the live playback edits alone");
                    session.assistant()->cancel();
                }
            };
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, exercise, fit] {
                if (fit->running()) started = true;
                else if (afterFit) QTimer::singleShot(0, &observer, exercise);
            });
            if (!afterFit) {
                for (const auto& entry : edi::parameter_entries(*model->assistantProject())) {
                    if (entry.category != "linked_structure" || entry.name != "scale") continue;
                    auto* scale = model->parameterNamed(QString::fromStdString(edi::edi_name_of(entry)));
                    QVERIFY2(scale, "Observe the scale edited before the first Fit press");
                    connect(scale, &edi_app::ParameterItem::freeChanged, &observer, [&, exercise, scale] {
                        if (scale->isFree()) QTimer::singleShot(0, &observer, exercise);
                    });
                }
            }
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating(), 30000);
            QVERIFY2(exercised, "The manual action must reach a gap with live playback changes");
            if (keyboard) {
                QVERIFY2(pressesAtInput >= 0, "The focused key must be delivered during playback");
                QTRY_VERIFY2_WITH_TIMEOUT(!model->fitHoldsProject(), "The key must release the shown fit's project hold", 30000);
                QCOMPARE(presses->size(), pressesAtInput);
            }
            QCOMPARE(model->title(), userTitle);
            QVERIFY2(stagedState(*model->assistantProject()) == before,
                     "Playback rollback must restore the user's scientific project before traversing history");
            model->redo();
            QCOMPARE(model->title(), redoTitle);
            model->undo();
            QCOMPARE(model->title(), userTitle);
            model->undo();
            QCOMPARE(model->title(), previousTitle);
            model->redo();
            QCOMPARE(model->title(), userTitle);
            model->redo();
            QCOMPARE(model->title(), redoTitle);
        };
        QList<QJsonObject> out;
        toolAnswers(untied_lbco(), storage.filePath("history"),
                    tools, true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(out.size(), 1);
        QVERIFY2(!out.front().value("adopted").toBool(), "The interrupted playback must not adopt a fit");
    }

    void backgroundPositionAcrossNeighbour_data() {
        QTest::addColumn<QString>("actor");
        QTest::addColumn<bool>("outsideMeasuredRange");
        QTest::newRow("assistant-ordinary") << "assistant" << false;
        QTest::newRow("assistant-shown") << "shown" << false;
        QTest::newRow("assistant-shown-add-without-control") << "shown-add" << false;
        QTest::newRow("user-table") << "user" << false;
        QTest::newRow("assistant-ordinary-outside-measured-range") << "assistant" << true;
        QTest::newRow("assistant-shown-outside-measured-range") << "shown" << true;
    }

    void backgroundPositionAcrossNeighbour() {
        QFETCH(QString, actor);
        QFETCH(bool, outsideMeasuredRange);
        const bool assistantEdit = actor != "user";
        const bool fallbackAdd = actor == "shown-add";
        QTemporaryDir storage;
        QVERIFY2(storage.isValid(), "The edited project needs its own writable save directory");
        const QString path = storage.filePath("project");
        auto fixture = edi::load_project(untied_lbco().toStdString());
        const auto& bank = fixture.experiment();
        using Point = QPair<QString, double>;
        const auto rows = [](const edi::ExperimentBase& experiment) {
            QList<Point> result;
            for (const auto& point : experiment.background)
                result.append({QString::fromStdString(point->id.value()), point->position.get()});
            return result;
        };
        const auto original = rows(bank);
        QVERIFY2(original.size() >= 4, "The fixture has anchors on either side of the crossing");
        QCOMPARE(original.at(1), Point("2", 30.0));
        QCOMPARE(original.at(2), Point("3", 50.0));
        if (!bank.data || bank.data->axis().empty()) QFAIL("The measured axis defines the limits for a written anchor");
        const auto& axis = bank.data->axis();
        const auto [low, high] = std::ranges::minmax_element(axis);
        QCOMPARE(*high, 164.85);
        QCOMPARE(original.last(), Point("5", 165.0));
        QVERIFY2(original.last().second > *high, "The existing untouched anchor is outside the measured axis");
        const double moved = outsideMeasuredRange ? 166.0 : 60.0;
        if (outsideMeasuredRange) {
            QVERIFY2(moved > *high && moved != original.last().second,
                     "The only defect in the requested anchor is that it lies beyond the measured axis");
        } else {
            QVERIFY2(moved >= *low && moved <= *high && original.at(3).second > moved,
                     "The in-range move crosses exactly one neighbour");
        }
        auto expected = original;
        const QString anchorId = fallbackAdd ? QStringLiteral("requested-anchor") : QStringLiteral("2");
        constexpr double addedIntensity = 160.0;
        if (fallbackAdd) {
            expected.insert(3, {anchorId, moved});
        } else if (!outsideMeasuredRange) {
            expected[1].second = moved;
            if (assistantEdit) expected.swapItemsAt(1, 2);
        }
        edi::save_project_as(fixture, path.toStdString());
        const QJsonObject arguments{{"experiment", QString::fromStdString(bank.name)}, {"operation", fallbackAdd ? "add" : "update"},
                                    {"id", anchorId}, {"position", moved},
                                    {"intensity", fallbackAdd ? addedIntensity : bank.background[1]->intensity.value.get()},
                                    {"free", !fallbackAdd && bank.background[1]->intensity.free.get()}};
        const QJsonArray tools{QJsonObject{{"tool", assistantEdit ? "edit_background" : "inspect_project"},
                                           {"arguments", assistantEdit ? arguments : QJsonObject{}}}};
        const auto oldRecord = qgetenv("EDI_UI_RECORD_RESULTS");
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto restoreRecord = qScopeGuard([oldRecord] {
            if (oldRecord.isNull()) qunsetenv("EDI_UI_RECORD_RESULTS");
            else qputenv("EDI_UI_RECORD_RESULTS", oldRecord);
        });
        bool exposedFallback = false, publishedAnchor = false, tableAnchor = false, partialAnchor = false;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            if (!fallbackAdd) return;
            QVERIFY2(openWorkflowTab(window, "experiment", true), "Expose the original Background sidebar for the shown Add");
            auto* content = window.contentItem();
            auto* group = namedItem(content, "group.background");
            QVERIFY2(group && group->setProperty("collapsed", false), "Materialize the real Add control before removing it from the route");
            QQuickItem* add = nullptr;
            QTRY_VERIFY2(take(add, namedItem(content, "background.append")) && add->isVisible(),
                         "The ordinary Add control must exist before the test makes it unavailable");
            add->setObjectName("acceptance.unreachableBackgroundAdd");
            exposedFallback = !namedItem(content, "background.append");
            auto* model = session.project();
            auto* points = model->currentExperiment()->background();
            const auto observeRows = [&, points](int first, int last) {
                for (int row = first; row <= last; ++row) {
                    const auto id = points->text(row, "id");
                    if (std::ranges::any_of(original, [&](const Point& point) { return point.first == id; })) continue;
                    tableAnchor = true;
                    partialAnchor |= id != anchorId || points->get(row, "position").toDouble() != moved;
                }
            };
            connect(points, &QAbstractItemModel::rowsInserted, &window,
                    [observeRows](const QModelIndex&, int first, int last) { observeRows(first, last); });
            connect(points, &QAbstractItemModel::modelReset, &window,
                    [observeRows, points] { observeRows(0, points->count() - 1); });
            connect(model, &edi_app::ProjectViewModel::edited, &window, [&, model] {
                const auto& live = model->project().experiment();
                if (rows(live) == original) return;
                publishedAnchor = true;
                partialAnchor |= rows(live) != expected || live.background[3]->intensity.value.get() != addedIntensity ||
                                 live.background[3]->intensity.free.get();
            });
        };
        const ToolRunHook settled = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            if (!assistantEdit) {
                QVERIFY2(openWorkflowTab(window, "experiment"), "Open Experiment so its sidebar can be uncovered");
                QVERIFY2(closeAssistantPanel(window), "The toolbar must close the chat before the manual table edit");
            }
            QVERIFY2(openWorkflowTab(window, "experiment", true), "The background table is on the Experiment page");
            auto* content = window.contentItem();
            auto* group = namedItem(content, "group.background");
            if (!group) QFAIL("The Experiment sidebar exposes its Background group");
            QVERIFY2(group->setProperty("collapsed", false), "Expose the actual background table");
            if (!assistantEdit) {
                QPointer<QQuickItem> field;
                QRectF previousBox;
                QElapsedTimer still;
                QVERIFY2(QTest::qWaitFor([&] {
                    auto* current = namedItem(content, "background.position.1");
                    if (!group->property("onScreen").toBool() || group->property("folding").toBool() ||
                        !current || !current->isVisible() || !current->isEnabled()) {
                        still.invalidate();
                        return false;
                    }
                    const auto box = sceneBox(*current);
                    if (box.isEmpty() || !content->boundingRect().contains(box.center())) {
                        still.invalidate();
                        return false;
                    }
                    if (field != current || box != previousBox || !still.isValid()) {
                        field = current;
                        previousBox = box;
                        still.start();
                    }
                    return still.hasExpired(150);
                }, 10000), "The visible position cell must settle after the Background group unfolds");
                QTest::mouseClick(&window, Qt::LeftButton, {}, previousBox.center().toPoint());
                QTRY_VERIFY2(field && field->hasActiveFocus(), "The real click focuses the rendered position cell");
                QTest::keySequence(&window, QKeySequence::SelectAll);
                QTest::keyClick(&window, Qt::Key_6);
                QTest::keyClick(&window, Qt::Key_0);
                QTest::keyClick(&window, Qt::Key_Return);
            }
            QTRY_VERIFY2_WITH_TIMEOUT(!model->calculating() && model->viewSettled(), "The edit and its table must settle", 30000);
            const auto verify = [&](const QList<Point>& want) {
                QCOMPARE(rows(model->project().experiment()), want);
                auto* table = namedItem(content, "background.list");
                auto* points = model->currentExperiment()->background();
                QVERIFY2(table && table->property("sourceModel").value<QObject*>() == points,
                         "The rendered table uses the edited point model");
                QCOMPARE(static_cast<qsizetype>(points->count()), want.size());
                for (int row = 0; row < points->count(); ++row) {
                    QCOMPARE(points->text(row, "id"), want.at(row).first);
                    QCOMPARE(points->get(row, "position").toDouble(), want.at(row).second);
                }
            };
            verify(expected);
            if (QTest::currentTestFailed()) return;
            if (fallbackAdd) {
                QVERIFY2(exposedFallback && publishedAnchor && tableAnchor && !partialAnchor,
                         "Fallback must publish the requested point without ever publishing a temporary row");
            }
            if (outsideMeasuredRange) {
                QVERIFY2(!model->canUndo() && !model->modified(), "The refusal leaves no edit or Undo");
                QCOMPARE(rows(edi::load_project(path.toStdString()).experiment()), original);
                return;
            }
            QSignalSpy deferred(&session, &edi_app::Session::deferredSaveSettled);
            if (!session.save()) {
                QVERIFY2(session.saveGoesOn() || !deferred.isEmpty(), qPrintable(session.lastError()));
            }
            QTRY_VERIFY2_WITH_TIMEOUT(!model->modified(), "The reordered point must be saved", 30000);
            const auto saved = edi::load_project(path.toStdString());
            QCOMPARE(rows(saved.experiment()), expected);
            if (fallbackAdd) {
                QCOMPARE(saved.experiment().background[3]->intensity.value.get(), addedIntensity);
                QVERIFY2(!saved.experiment().background[3]->intensity.free.get(), "The saved anchor retains the requested fixed intensity");
            }
            QVERIFY2(model->canUndo(), "The position edit has an Undo after saving");
            model->undo();
            QTRY_VERIFY2_WITH_TIMEOUT(!model->calculating() && model->viewSettled(), "Undo must recalculate", 30000);
            verify(original);
            if (fallbackAdd) QVERIFY2(!model->canUndo(), "Add fallback is one Undo with no temporary-row history");
        };
        QList<QJsonObject> answers;
        toolAnswers(path, storage.filePath("background-position"), tools, actor.startsWith("shown"), answers, watch, settled);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(answers.size(), 1);
        if (outsideMeasuredRange) {
            QCOMPARE(answers.front().value("status").toString(), QString("refused"));
            const auto reason = answers.front().value("message").toString();
            const QRegularExpression rangeViolation(
                R"((?:outside|beyond|must (?:lie|be) (?:in|within)).*\bmeasured (?:range|domain|axis)\b)",
                QRegularExpression::CaseInsensitiveOption);
            QVERIFY2(rangeViolation.match(reason).hasMatch(),
                     qPrintable("The refusal must identify the measured-range violation: " + reason));
        } else if (assistantEdit) {
            QCOMPARE(answers.front().value("background_id").toString(), anchorId);
        }
    }

    void shownPointerCuesMatchDeliveredPresses_data() {
        QTest::addColumn<QString>("control");
        QTest::addColumn<QString>("fault");
        for (const auto* control : {"Fit", "Undo", "search", "choice"}) {
            for (const auto* fault : {"short-cover", "lasting-cover"})
                QTest::addRow("%s-%s", control, fault) << QString::fromLatin1(control) << QString::fromLatin1(fault);
        }
        // A popup that takes the focus moves it when it finishes opening or closing; a press before that would be lost.
        QTest::newRow("Fit-while-the-assistant-panel-closes") << "Fit" << "panel";
        QTest::newRow("Undo-while-the-assistant-panel-closes") << "Undo" << "panel";
        QTest::newRow("search-while-the-list-opens") << "search" << "slow-list";
        QTest::newRow("choice-while-another-popup-closes") << "choice" << "popup";
        QTest::newRow("choice-late-list") << "choice" << "late";
        QTest::newRow("search-late-list") << "search" << "late";
        for (const auto* control : {"choice", "search"}) {
            for (const auto* fault : {"target-returns", "target-missing", "option-changed"})
                QTest::addRow("%s-%s", control, fault) << control << fault;
        }
        QTest::newRow("choice-in-owned-dialog") << "choice" << "owned-dialog";
        QTest::newRow("choice-with-own-separate-dialog") << "choice" << "own-separate-dialog";
        QTest::newRow("Undo-dialog-between-press-and-release") << "Undo" << "after-press";
        QTest::newRow("choice-dialog-between-press-and-release") << "choice" << "after-press";
        for (const auto* control : {"Fit", "Undo", "choice"}) {
            QTest::addRow("%s-dialog-opens-and-closes-inside-press", control) << control << "brief-dialog";
            QTest::addRow("%s-dialog-opens-during-commit-preparation", control) << control << "prepare-dialog";
        }
        QTest::newRow("choice-dialog-near-moving-target-limit") << "choice" << "moving-limit";
        QTest::newRow("Fit-cover-then-dialog") << "Fit" << "dialog";
        QTest::newRow("Fit-cover-near-five-second-limit") << "Fit" << "cover-budget";
    }
    void shownPointerCuesMatchDeliveredPresses() {
        QFETCH(QString, control);
        QFETCH(QString, fault);
        const bool search = control == "search";
        const bool picker = search || control == "choice";
        const bool lasting = fault == "lasting-cover";
        const bool nearLimit = fault == "cover-budget";
        const bool withDialog = fault == "dialog" || nearLimit;
        const bool briefDialog = fault == "brief-dialog";
        const bool duringPrepare = fault == "prepare-dialog";
        const bool interruptedPress = fault == "after-press" || briefDialog || duringPrepare;
        const bool movingLimit = fault == "moving-limit";
        const bool separateDialog = fault == "own-separate-dialog";
        const bool ownedDialog = fault == "owned-dialog" || separateDialog;
        const bool late = fault == "late";
        const bool panelCloses = fault == "panel";
        const bool slowList = fault == "slow-list";
        const bool popupCloses = fault == "popup";
        const bool targetReturns = fault == "target-returns";
        const bool optionChanges = fault == "option-changed";
        const bool unavailableTarget = targetReturns || optionChanges || fault == "target-missing";
        constexpr int chosenIndex = 2;
        QQmlApplicationEngine engine;
        edi_app::configure_engine(engine);
        edi_app::test::assistant_defaults();
        QQmlComponent shell(&engine);
        if (ownedDialog) {
            // A genuine opener press must be able to continue into the dialog opened by that same request.
            shell.setData("import QtQuick\nimport QtQuick.Controls\n"
                          "ApplicationWindow { width: 800; height: 600; visible: true\n"
                          "Dialog { id: other; objectName: 'own.separate.dialog'; x: 440; y: 300;"
                          " width: 300; height: 100; focus: false; closePolicy: Popup.NoAutoClose }\n"
                          "ComboBox { id: box; objectName: 'picker'; x: 60; y: 60; width: 300;"
                          " model: ['one', 'two', 'three']; currentIndex: 0;" +
                          QByteArray(separateDialog ? " onPressedChanged: if (pressed) other.open();" : "") +
                          " popup: Dialog { id: choices; modal: true; y: box.height; width: box.width; height: 180;"
                          " contentItem: ListView { model: box.model; interactive: false;"
                          " delegate: ItemDelegate { required property int index; required property string modelData;"
                          " width: ListView.view.width; height: 40; text: modelData;"
                          " onClicked: { box.currentIndex = index; box.activated(index); choices.accept(); } } } } } }", QUrl());
        } else if (picker) {
            // Use the app's ComboBox and popup rows. Start the searchable popup in its list so focus needs a press.
            shell.setData("import QtQuick\nimport QtQuick.Controls\nimport edi.app\n"
                          "ApplicationWindow { id: fixture; width: 800; height: 600; visible: true\n"
                          "property bool searchCueReached: false\n"
                          "property string lastChoice: 'three'\n"
                          "SearchableComboBox { id: box; objectName: 'picker'; x: 60; y: 60; width: 300\n"
                          "model: ['one', 'two', fixture.lastChoice]; currentIndex: 0; searchThreshold: " +
                          QByteArray(search ? "0" : "10") + " }\n"
                          "Transition { id: slow; PauseAnimation { duration: 1500 } }\n"
                          "Popup { objectName: 'other'; x: 440; y: 300; width: 100; height: 100; focus: true;"
                          " closePolicy: Popup.NoAutoClose; enter: null; exit: slow }\n" +
                          QByteArray(slowList ? "Component.onCompleted: box.popup.enter = slow\n" : "") +
                          "Timer { interval: 20; repeat: true; running: box.searchable && box.popup.opened && !fixture.searchCueReached;"
                          " onTriggered: if (box.searchField && box.searchField.activeFocus) box.searchField.focus = false } }", QUrl());
        } else {
            shell.setData("import QtQuick\nimport QtQuick.Controls\nimport edi.app\n"
                          "Main { width: 1400; height: 1000; visible: true\n"
                          "Shortcut { sequence: 'F12'; onActivated: pause.open() }\n"
                          "Transition { id: slow; PauseAnimation { duration: 1500 } }\n"
                          "function showPanel(shown) { Preferences.assistantShown = shown; assistantPanel.exit = slow }\n"
                          "Dialog { id: pause; objectName: 'pause.pointer'; modal: true; width: 300; height: 100;"
                          " contentItem: Label { text: 'Close this message to continue' } } }", QUrl());
        }
        QScopedPointer<QObject> root(shell.create());
        QVERIFY2(root, qPrintable(shell.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.data());
        QVERIFY2(window, "Create the visible window that receives the shown input");
        window->requestActivate();
        QVERIFY2(QTest::qWaitForWindowActive(window), "The shown input needs an active window");
        const auto find = [&](const QString& name) { return namedItem(window->contentItem(), name); };
        if (!picker) {
            auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
            QVERIFY2(session && session->openProject(QUrl::fromLocalFile(untied_lbco())),
                     "Load the project for the real toolbar");
            auto* project = session->project();
            QTRY_VERIFY_WITH_TIMEOUT(!project->calculating() && project->viewSettled(), 30000);
            if (control == "Fit")
                QVERIFY2(openWorkflowTab(*window, "analysis"), "The Analysis page exposes the real Fit toolbar");
            if (control == "Undo") {
                QVERIFY2(openWorkflowTab(*window, "project"), "The Project page exposes the title for a real Undo step");
                QVERIFY2(closeAssistantPanel(*window), "The Project title must be uncovered for ordinary input");
                QQuickItem* title = nullptr;
                QTRY_VERIFY2_WITH_TIMEOUT(take(title, find("project.title")) && title->isVisible() &&
                                              window->contentItem()->boundingRect().contains(sceneBox(*title)),
                                          "The title field must finish sliding into the viewport", 20000);
                QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, sceneBox(*title).center().toPoint());
                QVERIFY2(title->hasActiveFocus(), "The real title field took the mouse click");
                QTest::keySequence(window, QKeySequence::SelectAll);
                QTest::keyClick(window, 'T');
                QTest::keyClick(window, Qt::Key_Return);
                QTRY_VERIFY2(project->canUndo(), "The real title edit must arm the user's Undo button");
            }
        }
        QQuickItem* target = nullptr;
        QTRY_VERIFY2_WITH_TIMEOUT(
            take(target, find(picker ? "picker" : control == "Fit" ? "statusBar.fit.button" : "appBar.button.undo"))
                && target->isVisible() && target->isEnabled(), "The real input target must be available before the fault", 20000);
        const auto panel = [&] { return root->property("assistantPanel").value<QObject*>(); };
        const auto showPanel = [&](bool on) { return QMetaObject::invokeMethod(root.data(), "showPanel", Q_ARG(QVariant, on)); };
        if (panelCloses) {
            QVERIFY2(panel() && showPanel(true), "The window has the assistant's panel");
            QTRY_VERIFY2(panel()->property("opened").toBool(), "The panel must be open before it closes");
        }
        auto* closing = root->findChild<QObject*>("other");
        if (popupCloses)
            QVERIFY2(closing && QMetaObject::invokeMethod(closing, "open") && closing->property("opened").toBool(),
                     "Another popup is open before the list");
        QSignalSpy activation(target, picker ? SIGNAL(activated(int)) : SIGNAL(clicked()));
        std::unique_ptr<QSignalSpy> ownedOpened;
        if (ownedDialog) {
            auto* dialog = target->property("popup").value<QObject*>();
            QVERIFY2(dialog && !dialog->property("visible").toBool(), "The owned dialog starts closed");
            ownedOpened = std::make_unique<QSignalSpy>(dialog, SIGNAL(opened()));
            QVERIFY2(ownedOpened->isValid(), "Observe the dialog opened by the delivered opener press");
        }
        edi_app::AssistantWidgetInput input(*window);
        QSignalSpy cues(&input, &edi_app::AssistantWidgetInput::pointerPressed);
        AssistantPressDeliveries received;
        received.window = window;
        received.target = target;
        qApp->installEventFilter(&received);
        const auto unwatch = qScopeGuard([&] { qApp->removeEventFilter(&received); });
        QQmlComponent blocker(&engine);
        blocker.setData("import QtQuick\nMouseArea { acceptedButtons: Qt.AllButtons }", QUrl());
        QScopedPointer<QObject> coverObject(blocker.create());
        auto* cover = qobject_cast<QQuickItem*>(coverObject.data());
        QVERIFY2(cover, qPrintable(blocker.errorString()));
        cover->setVisible(false);
        cover->setSize(QSizeF(56, 32));
        cover->setZ(100000);
        QQmlComponent interruptComponent(&engine);
        QScopedPointer<QObject> interrupt;
        if (interruptedPress || movingLimit) {
            interruptComponent.setData("import QtQuick.Controls\n"
                                       "Dialog { x: 440; y: 300; width: 300; height: 100;"
                                       " focus: false; closePolicy: Popup.NoAutoClose;"
                                       " enter: null; exit: null }", QUrl());
            interrupt.reset(interruptComponent.create());
            QVERIFY2(interrupt && interrupt->setProperty("parent", QVariant::fromValue(window->contentItem())),
                     qPrintable(interruptComponent.errorString()));
        }
        bool done = false, delivered = false, covered = false, paused = false, interrupted = false;
        QString diagnostic;
        edi_app::ControlCause refusal = edi_app::ControlCause::None;
        QPointer<QQuickItem> blockedTarget, originalList;
        QPointer<QObject> originalPopup;
        bool targetInterrupted = false, samePopupAtCheck = false;
        std::optional<bool> hiddenAtCheck;
        bool restored = false;
        QString offeredAtCheck;
        const auto sameOpenPopup = [&] {
            return originalPopup && originalList && target->property("popup").value<QObject*>() == originalPopup &&
                originalPopup->property("contentItem").value<QQuickItem*>() == originalList &&
                originalPopup->property("opened").toBool();
        };
        int shifted = 0, preparations = 0, rowPresses = 0;
        constexpr int movingRetries = 10;
        qsizetype pressesAtInterrupt = 0;
        bool retryBeforeActivation = false;
        connect(&input, &edi_app::AssistantWidgetInput::pointerPressed, window, [&] {
            if (interruptedPress && picker && received.target != target) ++rowPresses;
            if (interrupted && (!picker || received.target != target) &&
                static_cast<qsizetype>(received.stamps.size()) > pressesAtInterrupt && activation.isEmpty())
                retryBeforeActivation = true;
        });
        std::unique_ptr<QSignalSpy> shown, hidden;
        if (interruptedPress) {
            shown = std::make_unique<QSignalSpy>(interrupt.data(), SIGNAL(aboutToShow()));
            hidden = std::make_unique<QSignalSpy>(interrupt.data(), SIGNAL(aboutToHide()));
        }
        const auto openInterrupt = [&] {
            if (interrupted || (picker && received.target == target)) return;
            interrupted = true;
            pressesAtInterrupt = static_cast<qsizetype>(received.stamps.size());
            if (!QMetaObject::invokeMethod(interrupt.data(), "open") || !interrupt->property("visible").toBool()) return;
            if (briefDialog) {
                // Both visibility transitions happen inside the press callback, before the event loop returns.
                paused = QMetaObject::invokeMethod(interrupt.data(), "close") &&
                         !interrupt->property("visible").toBool() && activation.isEmpty();
                return;
            }
            QTimer::singleShot(1100, Qt::PreciseTimer, window, [&] {
                paused = !done && interrupt->property("visible").toBool() && activation.isEmpty() &&
                         (!picker || preparations == (duringPrepare ? 1 : 0)) &&
                         received.stamps.size() == static_cast<std::size_t>(pressesAtInterrupt) &&
                         (!picker || target->property("currentIndex").toInt() == 0);
                QMetaObject::invokeMethod(interrupt.data(), "close");
            });
        };
        connect(&input, &edi_app::AssistantWidgetInput::pointerPressed, window, [&] {
            if (interruptedPress && !duringPrepare) openInterrupt();
        });
        bool early = false;
        connect(&input, &edi_app::AssistantWidgetInput::pointerPressed, window, [&] {
            if (slowList && received.target != target && !target->property("popup").value<QObject*>()->property("opened").toBool())
                early = true;
            if (popupCloses && received.target != target && closing->property("visible").toBool()) early = true;
            if (panelCloses && panel()->property("visible").toBool()) {
                early = true;
                QTest::qSleep(1500);  // a busy computer: the panel is gone before the button is released
            }
        });
        connect(&input, &edi_app::AssistantWidgetInput::pointerMoved, window, [&](const QPointF& point) {
            if (panelCloses) {
                if (!covered)
                    covered = showPanel(false) && panel()->property("visible").toBool() && !panel()->property("opened").toBool();
                return;
            }
            QQuickItem* layer = window->contentItem();
            if (picker) {
                if (sceneBox(*target).contains(point)) received.target = target;
                auto* popup = target->property("popup").value<QObject*>();
                if (movingLimit && popup && !popup->property("visible").toBool()) {
                    if (shifted++ <= movingRetries + 1) target->setX(target->x() == 60.0 ? 84.0 : 60.0);
                    if (shifted == movingRetries + 1) {
                        if (!QMetaObject::invokeMethod(interrupt.data(), "open") || !interrupt->property("visible").toBool()) return;
                        QTimer::singleShot(1100, Qt::PreciseTimer, window, [&] {
                            paused = !done && received.stamps.empty() && interrupt->property("visible").toBool();
                            QMetaObject::invokeMethod(interrupt.data(), "close");
                        });
                    }
                    return;
                }
                auto* list = popup ? popup->property("contentItem").value<QQuickItem*>() : nullptr;
                if (!popup || !list || (!slowList && !popup->property("opened").toBool())) return;
                auto* editor = find("comboBox.search");
                const bool onSearch = search && editor && sceneBox(*editor).contains(point);
                QQuickItem* option = nullptr;
                if (!onSearch)
                    QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, option), Q_ARG(int, chosenIndex));
                if (!onSearch && (!option || !sceneBox(*option).contains(point))) return;
                received.target = onSearch ? editor : option;
                if (popupCloses) {
                    if (!covered)
                        covered = QMetaObject::invokeMethod(closing, "close") && closing->property("visible").toBool() &&
                                  !closing->property("opened").toBool();
                    return;
                }
                if (ownedDialog || interruptedPress || movingLimit) return;
                if (onSearch) root->setProperty("searchCueReached", true);
                if (unavailableTarget) {
                    if (targetInterrupted || (search && !onSearch)) return;
                    originalPopup = popup;
                    originalList = list;
                    blockedTarget = received.target;
                    targetInterrupted = true;
                    if (optionChanges) root->setProperty("lastChoice", QStringLiteral("replacement"));
                    else blockedTarget->setVisible(false);
                    return;
                }
                if (slowList) {
                    covered = covered || !popup->property("opened").toBool();
                    return;
                }
                if (late) {
                    if (onSearch) return;  // Let typing finish before moving the list's offered row.
                    if (shifted++ < 3)
                        popup->setProperty("y", popup->property("y").toReal() + (shifted % 2 ? 18 : -18));
                    return;
                }
                if (search && !onSearch) return;  // For covered search, obstruct the editor's own press.
                layer = list->parentItem();
            }
            if (interruptedPress || covered) return;
            covered = true;
            cover->setParentItem(layer);
            cover->setPosition(layer->mapFromScene(point) - QPointF(28, 16));
            cover->setVisible(true);
            if (withDialog) {
                // The cover has already consumed part of the ordinary wait when the modal message opens.
                // The pointer moves 500 ms before the covered press starts its five-second wait.
                const int untilHold = nearLimit ? 4875 + qRound(500.0 * edi_app::assistant_action_pace()) : 1400;
                QTimer::singleShot(untilHold, Qt::PreciseTimer, window, [&] {
                    if (done) return;
                    QTest::keyClick(window, Qt::Key_F12);
                    const QPointer<QObject> dialog = window->findChild<QObject*>("pause.pointer");
                    if (!dialog || !dialog->property("visible").toBool()) return;
                    const auto before = cues.size();
                    QTimer::singleShot(nearLimit ? 6575 : 6500, Qt::PreciseTimer, window, [&, dialog, before] {
                        paused = !done && dialog && dialog->property("visible").toBool() && cues.size() == before &&
                                 received.stamps.empty();
                        QTest::keyClick(window, Qt::Key_Escape);
                        // Keep the cover over the first lookup after dismissal. The target becomes
                        // reachable on the retry the user is owed even at the edge of the budget.
                        QTimer::singleShot(nearLimit ? 275 : 500, Qt::PreciseTimer, cover, [cover] { cover->setVisible(false); });
                    });
                });
            } else if (!lasting) {
                QTimer::singleShot(1300, Qt::PreciseTimer, cover, [cover] { cover->setVisible(false); });
            }
        });
        edi_app::AssistantWidgetInput::Request request;
        request.kind = search ? edi_app::AssistantWidgetInput::Kind::SearchChoice :
                       picker ? edi_app::AssistantWidgetInput::Kind::Choose : edi_app::AssistantWidgetInput::Kind::Navigate;
        request.target = target;
        request.option = picker ? chosenIndex : -1;
        if (search) request.value = QStringLiteral("three");
        request.current = [target, window] { return target->window() == window; };
        request.restoreCurrent = request.current;
        if (unavailableTarget) {
            request.current = [&] {
                if (targetInterrupted && !hiddenAtCheck.has_value()) {
                    hiddenAtCheck = !blockedTarget || !blockedTarget->isVisible();
                    samePopupAtCheck = sameOpenPopup();
                    QMetaObject::invokeMethod(target, "textAt", Qt::DirectConnection,
                                              Q_RETURN_ARG(QString, offeredAtCheck), Q_ARG(int, chosenIndex));
                    if (targetReturns) {
                        // Keep the item hidden for this press check. Restore it before the queued reveal.
                        QMetaObject::invokeMethod(&input, [&] {
                            if (done || !blockedTarget || !sameOpenPopup() || received.windowStamps.size() != 1) return;
                            blockedTarget->setVisible(true);
                            restored = blockedTarget->isVisible();
                        }, Qt::QueuedConnection);
                    }
                }
                return target->window() == window;
            };
        }
        request.prepareCommit = [&] {
            ++preparations;
            if (duringPrepare) openInterrupt();
            return true;
        };
        request.finishCommit = [] {};
        request.completed = [&](bool ok, const QString& reason, edi_app::ControlCause cause) {
            delivered = ok;
            diagnostic = reason;
            refusal = cause;
            done = true;
        };
        input.start(std::move(request));
        QTRY_VERIFY2_WITH_TIMEOUT(done, "The original shown step must settle", 25000);
        if (unavailableTarget) {
            QVERIFY2(targetInterrupted && hiddenAtCheck.has_value() && samePopupAtCheck,
                     "The next check must reach the interrupted choice in the same open popup");
            QVERIFY2(optionChanges || hiddenAtCheck == true,
                     "The cued item must still be hidden when the next press is checked");
            QCOMPARE(offeredAtCheck, optionChanges ? QString("replacement") : QString("three"));
            QCOMPARE(cues.size(), targetReturns ? (search ? 3 : 2) : 1);
            QVERIFY2(received.windowStamps == received.stamps &&
                         static_cast<qsizetype>(received.stamps.size()) == cues.size(),
                     "Every actual press must reach its intended control, with no press on a different row");
            QVERIFY2(delivered == targetReturns, qPrintable(diagnostic));
            if (targetReturns) {
                QVERIFY2(restored, "The original popup has to offer the cued item again before the press");
                QCOMPARE(activation.size(), 1);
                QCOMPARE(activation.first().first().toInt(), chosenIndex);
                QCOMPARE(target->property("currentText").toString(), QString("three"));
            } else {
                QVERIFY2(!diagnostic.isEmpty(), "An unavailable or changed choice must give a refusal");
                QCOMPARE(refusal, optionChanges ? edi_app::ControlCause::Superseded : edi_app::ControlCause::Unavailable);
                QVERIFY2(activation.isEmpty(), "A refused choice must not activate any entry");
                QCOMPARE(target->property("currentIndex").toInt(), 0);
            }
            return;
        }
        if (ownedDialog) {
            QCOMPARE(ownedOpened->size(), 1);
            if (separateDialog) {
                auto* other = root->findChild<QObject*>("own.separate.dialog");
                QVERIFY2(other && other != target->property("popup").value<QObject*>() &&
                             other->property("visible").toBool(), "The successful choice must leave its own separate dialog open");
            }
        } else if (interruptedPress) {
            QCOMPARE(shown->size(), 1);
            QCOMPARE(hidden->size(), 1);
            QCOMPARE(pressesAtInterrupt, picker ? 2 : 1);
            QVERIFY2(paused, "Opening a dialog after delivery but before release must suppress the original action");
            QVERIFY2(retryBeforeActivation, "The fresh press must reach the target before its one activation");
            if (picker) QCOMPARE(rowPresses, 2);
        } else if (movingLimit) {
            QVERIFY2(paused && shifted > movingRetries + 1,
                     "At the moving-target limit the reopened step must get a fresh attempt");
        } else {
            QVERIFY2(late ? shifted >= 3 : covered, "The specified obstruction must be exercised");
        }
        QVERIFY2(!early, "The popup must have finished opening or closing before the press");
        QVERIFY2(!withDialog || paused, "The open message must suspend the partially used cover timeout");
        QCOMPARE(cues.size(), static_cast<qsizetype>(received.stamps.size()));
        const qsizetype expectedPresses = lasting ? (picker ? 1 : 0) : search ? 3 : picker ? 2 : 1;
        if (!interruptedPress || !picker) QCOMPARE(cues.size(), expectedPresses + (interruptedPress ? 1 : 0));
        if (interruptedPress && picker) QVERIFY(cues.size() >= expectedPresses + 1);
        QVERIFY2(delivered == !lasting, qPrintable(diagnostic));
        QCOMPARE(activation.size(), lasting ? 0 : 1);
        if (picker) QCOMPARE(target->property("currentIndex").toInt(), lasting ? 0 : 2);
    }

    void foldedGroupCuesMatchDeliveredPresses_data() {
        QTest::addColumn<QString>("groupName");
        QTest::addColumn<bool>("covered");
        for (const auto* group : {"constraint", "alias"})
            for (const bool covered : {false, true})
                QTest::addRow("%s-%s", group, covered ? "covered" : "uncovered") << QString::fromLatin1(group) << covered;
    }

    void foldedGroupCuesMatchDeliveredPresses() {
        QFETCH(QString, groupName);
        QFETCH(bool, covered);
        const bool constraints = groupName == "constraint";
        const QJsonArray aliases{QJsonObject{{"id", "la_adp"}, {"path", "structure.atom_sites[La].adp_iso"}}};
        const QJsonArray rules{QJsonObject{{"id", "hold_la"}, {"expression", "la_adp = 1"}, {"enabled", false}}};
        const QJsonObject arguments{{"aliases", constraints ? QJsonArray{} : aliases},
                                    {"constraints", constraints ? rules : QJsonArray{}}};
        const QJsonArray tools{QJsonObject{{"tool", "add_relations"}, {"arguments", arguments}}};
        QTemporaryDir storage;
        QVERIFY2(storage.isValid(), "The pointer route needs a writable project copy");
        const QDir project(storage.filePath("project"));
        auto fixture = edi::load_project(untied_lbco().toStdString());
        if (constraints) {
            edi::ParameterAlias alias;
            alias.id = "la_adp";
            alias.parameter_unique_name = "lbco.atom_site.La.adp_iso";
            fixture.aliases.push_back(alias);
        }
        edi::clear_fit_result(fixture);
        edi::save_project_as(fixture, project.absolutePath().toStdString());
        const auto oldRecord = qgetenv("EDI_UI_RECORD_RESULTS");
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto restoreRecord = qScopeGuard([oldRecord] {
            if (oldRecord.isNull()) qunsetenv("EDI_UI_RECORD_RESULTS");
            else qputenv("EDI_UI_RECORD_RESULTS", oldRecord);
        });
        AssistantPressDeliveries received;
        qApp->installEventFilter(&received);
        const auto unwatch = qScopeGuard([&] { qApp->removeEventFilter(&received); });
        bool reached = false;
        bool onTitle = false;
        bool stayedFolded = false;
        qsizetype cues = 0;
        std::unique_ptr<QSignalSpy> folds;
        QPointer<QQuickItem> foldedGroup;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            QVERIFY2(openWorkflowTab(window, "analysis"), "Open Analysis before folding its group");
            QVERIFY2(closeAssistantPanel(window), "The Analysis sidebar tab must be uncovered before clicking it");
            auto* content = window.contentItem();
            auto* analysis = namedItem(content, "appBar.tab.analysis");
            auto* loader = analysis ? analysis->property("page").value<QObject*>() : nullptr;
            auto* page = loader ? qobject_cast<QQuickItem*>(loader->property("item").value<QObject*>()) : nullptr;
            QVERIFY2(page, "The selected Analysis page owns the sidebar controls");
            QQuickItem* extras = nullptr;
            QVERIFY2(QTest::qWaitFor([&] {
                QList<QQuickItem*> candidates;
                namedItems(page, "sideBar.tab.extras", candidates);
                const auto visible = std::ranges::find_if(candidates, [](const auto* item) {
                    return item->isVisible() && item->isEnabled();
                });
                return visible != candidates.end() && take(extras, *visible);
            }, 10000), "The visible Analysis Extras tab opens the relation groups");
            if (!extras->property("checked").toBool())
                QTest::mouseClick(&window, Qt::LeftButton, {}, sceneBox(*extras).center().toPoint());
            QQuickItem* extraContent = nullptr;
            QTRY_VERIFY2(take(extraContent, page->property("displayedSidebarItem").value<QQuickItem*>()) &&
                             extraContent->objectName() == "sideBar.content.extras",
                         "The click selects the Analysis Extras sidebar content");
            QQuickItem* section = nullptr;
            QTRY_VERIFY2(take(section, namedItem(extraContent, "group." + groupName)) && section->isVisible() &&
                             section->property("onScreen").toBool() && section->property("collapsible").toBool(),
                         "The actual sidebar group is present before playback");
            QVERIFY2(section->setProperty("collapsed", true), "Start from an intentionally folded group");
            QQuickItem* title = nullptr;
            QTRY_VERIFY2(take(title, qobject_cast<QQuickItem*>(section->property("titleArea").value<QObject*>())) &&
                             title->isVisible() && section->property("collapsed").toBool() &&
                             !section->property("folding").toBool(),
                         "The folded group exposes a settled title");
            foldedGroup = section;
            folds = std::make_unique<QSignalSpy>(section, SIGNAL(collapsedChanged()));
            QVERIFY2(folds->isValid(), "Observe each transition of the real group's collapsed state");
            received.window = &window;
            received.target = title;
            QQmlComponent blocker(qmlEngine(&window));
            blocker.setData("import QtQuick\nMouseArea { acceptedButtons: Qt.AllButtons }", QUrl());
            auto* cover = qobject_cast<QQuickItem*>(blocker.create());
            QVERIFY2(cover, qPrintable(blocker.errorString()));
            cover->setParent(content);
            cover->setParentItem(content);
            cover->setZ(100000);
            cover->setVisible(false);
            auto* assistant = session.assistant();
            connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &window,
                    [&, title, section, content, cover](const QPointF& point) {
                onTitle = sceneBox(*title).contains(point);
                if (!onTitle || !section->property("collapsed").toBool()) return;
                reached = true;
                if (!covered) return;
                const auto box = sceneBox(*title);
                cover->setPosition(content->mapFromScene(box.topLeft()));
                cover->setSize(box.size());
                cover->setVisible(true);
            });
            connect(assistant, &edi_app::AssistantViewModel::actionPointerPressed, &window, [&] {
                if (onTitle) ++cues;
            });
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            if (covered) {
                stayedFolded = foldedGroup && foldedGroup->property("collapsed").toBool() && folds->isEmpty();
                return;
            }
            QVERIFY2(foldedGroup && !foldedGroup->property("collapsed").toBool(),
                     "Uncovered playback opens the actual group");
            const auto& live = *session.project()->assistantProject();
            if (constraints) {
                QVERIFY2(std::ranges::any_of(live.constraints, [](const auto& row) {
                    return row->id.value() == "hold_la";
                }), "The uncovered Constraints route publishes its edit");
            } else {
                QVERIFY2(std::ranges::any_of(live.aliases, [](const auto& row) {
                    return row->id.value() == "la_adp";
                }), "The uncovered Aliases route publishes its edit");
            }
        };
        QList<QJsonObject> answers;
        toolAnswers(project.absolutePath(), storage.filePath("folded-group"), tools, true, answers, watch, settled);
        if (QTest::currentTestFailed()) return;
        QVERIFY2(reached, "Playback must reach the real folded title");
        const qsizetype expectedPresses = covered ? 0 : 1;
        QCOMPARE(static_cast<qsizetype>(received.stamps.size()), expectedPresses);
        QCOMPARE(cues, expectedPresses);
        QVERIFY2(!covered || stayedFolded, "The covered group must stay folded through the blocked step");
    }

    void shownFitArbitratesDeliveredUserInput_data() {
        QTest::addColumn<QString>("action");
        QTest::addColumn<bool>("duringFit");
        QTest::addColumn<int>("pauseMs");
        for (const auto* action : {"append", "duplicate", "remove", "structure", "focus", "outside",
                                   "estimate-points", "estimate-terms"}) {
            QTest::addRow("%s-between-stages", action) << QString::fromLatin1(action) << false << 0;
            QTest::addRow("%s-running-stage", action) << QString::fromLatin1(action) << true << 0;
        }
        for (const auto* action : {"title", "background-position", "background-add", "background-remove"})
            QTest::newRow(action) << QString::fromLatin1(action) << false << 0;
        // Cross both of the outer shown-step limits as well as the pointer's own five seconds.
        QTest::newRow("refusal-past-still-limit") << "append" << false << 12000;
        QTest::newRow("refusal-past-total-limit") << "append" << false << 48000;
        QTest::newRow("draft-past-still-limit") << "draft" << false << 12000;
        QTest::newRow("draft-past-total-limit") << "draft" << false << 48000;
        QTest::newRow("save-refusal-past-still-limit") << "save.error" << false << 12000;
        QTest::newRow("save-as-past-still-limit") << "saveAs.choice" << false << 12000;
        QTest::newRow("ordinary-question-past-still-limit") << "unsavedChanges" << false << 12000;
        QTest::newRow("preferences-past-still-limit") << "preferences" << false << 12000;
        QTest::newRow("independent-modal-past-still-limit") << "independent-window-modal" << false << 12000;
        QTest::newRow("refusal-holds-final-adoption") << "last-refusal" << false << 12000;
        QTest::newRow("submitted-final-job-resumes-after-dialog") << "final-resume" << true << 12000;
        QTest::newRow("submitted-final-job-stops-under-dialog") << "final-stop" << true << 12000;
        QTest::newRow("submitted-final-job-closes-under-dialog") << "final-close" << true << 12000;
        QTest::newRow("fit-dialog-between-press-and-release") << "after-fit-press" << false << 1500;
        QTest::newRow("adjacent-dialogs-each-explain-the-hold") << "successive-dialogs" << false << 12000;
        QTest::newRow("dialog-near-ten-second-limit") << "still-budget" << false << 0;
        QTest::newRow("dialog-near-forty-five-second-limit") << "total-budget" << false << 0;
        QTest::newRow("dialog-dismissed-while-inactive-near-limit") << "inactive-budget" << false << 0;
        QTest::newRow("category-list-reopens-after-dialog-near-limit") << "category-budget" << false << 0;
        QTest::newRow("available-retry-times-out-on-covered-free-box") << "failed-retry-budget" << false << 0;
        for (const auto* action : {"load-instrument", "load-add-datasets", "load-empty-bank", "load-folder",
                                   "load-nexus", "load-old-answer"})
            QTest::newRow(action) << QString::fromLatin1(action) << false << 0;
        QTest::newRow("stop-under-modal") << "modal-stop" << false << 0;
        QTest::newRow("close-project-under-modal") << "modal-close-project" << false << 0;
        QTest::newRow("close-window-under-modal") << "modal-close-window" << false << 0;
        for (const auto* route : {"window", "reset", "open", "create"}) {
            QTest::addRow("cancel-%s-close-during-fit", route) << QStringLiteral("cancel-leave-") + route << true << 1500;
            QTest::addRow("cancel-%s-close-during-pointer", route) << QStringLiteral("cancel-leave-") + route << false << 1500;
        }
    }
    void shownFitArbitratesDeliveredUserInput() {
        QFETCH(QString, action);
        QFETCH(bool, duringFit);
        QFETCH(int, pauseMs);
        const bool position = action == "background-position";
        const bool commits = position || action == "title";
        const bool draft = action == "draft";
        const bool estimate = action.startsWith("estimate-");
        const bool terms = action == "estimate-terms";
        const bool lastRefusal = action == "last-refusal";
        const bool finalJob = action.startsWith("final-");
        const bool finalClose = action == "final-close";
        const bool successive = action == "successive-dialogs";
        const bool fitPressHeld = action == "after-fit-press";
        const bool cancelLeave = action.startsWith("cancel-leave-");
        const bool budget = action.endsWith("-budget");
        const bool inactiveBudget = action == "inactive-budget";
        const bool categoryBudget = action == "category-budget";
        const bool failedBudget = action == "failed-retry-budget";
        const bool totalBudget = categoryBudget || action == "total-budget";
        const bool loading = action.startsWith("load-");
        const bool emptyBank = action == "load-empty-bank";
        const bool oldAnswer = action == "load-old-answer";
        const bool stops = action == "modal-stop" || action == "final-stop";
        const bool closes = action.startsWith("modal-close-") || finalClose;
        const bool independentModal = action == "independent-window-modal";
        const QString dialogName = cancelLeave ? QStringLiteral("unsavedChanges") :
            stops || closes || finalJob || successive || fitPressHeld ? QStringLiteral("saveAs.choice") : action;
        const bool opensDialog = cancelLeave || stops || closes || finalJob || successive || fitPressHeld || independentModal || action == "preferences" ||
                                 action == "save.error" || action == "saveAs.choice" || action == "unsavedChanges";
        const bool focuses = action == "focus" || draft || commits;
        const bool outside = action == "outside";
        const bool refused = !focuses && !outside;
        const bool background = action.startsWith("background-") || action == "focus" || draft || estimate;
        const QString page = background ? "experiment" : action == "structure" ? "structure" :
                             action == "title" ? "project" : "analysis";
        const QString group = background ? "group.background" : action == "append" || action == "duplicate" ? "group.alias" :
                              page == "analysis" && !outside && !opensDialog && !lastRefusal ? "group.constraint" : "";
        // "append" presses Add alias: Add constraint only opens a row to fill in, which changes nothing yet.
        const QMap<QString, QString> controls{
            {"append", "aliases.append"}, {"duplicate", "aliases.duplicate"}, {"remove", "constraint.remove.0"},
            {"structure", "structures.duplicate"}, {"focus", "background.position.1"}, {"title", "project.title"},
            {"draft", "background.position.1"},
            {"background-position", "background.position.1"}, {"background-add", "background.append"},
            {"background-remove", "background.remove.1"},
            {"estimate-points", "background.estimate"}, {"estimate-terms", "background.estimate"},
            {"save.error", "appBar.button.save"},
            {"preferences", "appBar.button.preferences"},
        };
        const QString control = controls.value(action);
        const QString newTitle = QStringLiteral("User title during shown fit");
        constexpr double newPosition = 31.0;  // Fixture's point 2 is at 30, between points at 10 and 50.
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        QString intake;
        if (action == "load-instrument") {
            intake = storage.filePath("banks.instprm");
            QVERIFY2(QFile::copy(EDI_SOURCE_DIR "/tests/fixtures/instrument_resolution/gsas2_written/two-sections.instprm", intake),
                     "Use a real instrument file that could otherwise reach bank selection");
        } else if (action == "load-nexus") {
            intake = storage.filePath("patterns.nxs");
            QVERIFY2(QFile::copy(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt_nexus/project/data/hrpt.nxs", intake),
                     "Use the bundled NeXus data without observing reads from unrelated tests");
        } else if (action == "load-folder") {
            intake = storage.filePath("incoming-data");
            QVERIFY2(QDir().mkpath(intake), "Provide an isolated directory to the real dataset-folder reader");
            QFile measurement(intake + "/pattern.xye");
            QVERIFY2(measurement.open(QIODevice::WriteOnly) && measurement.write("10 100 10\n11 120 11\n12 90 9\n") > 0,
                     "The offered folder holds a recognizable measurement file");
        }
#if defined(Q_OS_LINUX)
        const int fileWatcher = intake.isEmpty() ? -1 : ::inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
        const auto closeWatcher = qScopeGuard([&] { if (fileWatcher >= 0) ::close(fileWatcher); });
        if (!intake.isEmpty()) {
            QVERIFY2(fileWatcher >= 0 && ::inotify_add_watch(fileWatcher, QFile::encodeName(intake).constData(),
                                                           IN_OPEN | IN_ACCESS) >= 0,
                     "Observe file opens and directory reads at the operating-system boundary");
            QFile check(intake);
            if (action == "load-folder") {
                QCOMPARE(QDir(intake).entryList(QDir::Files), QStringList{"pattern.xye"});
            } else {
                QVERIFY2(check.open(QIODevice::ReadOnly), "The observer's file is readable before fitting");
                QVERIFY2(!check.read(1).isEmpty(), "Exercise the observer with a real read before fitting");
            }
            char event[1024];
            QVERIFY2(::read(fileWatcher, event, sizeof(event)) > 0, "A real preparatory read must reach the observer");
        }
#endif
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QString project = storage.filePath("project");
        auto fixture = edi::load_project(untied_lbco().toStdString());
        auto& experiment = fixture.experiment();
        QCOMPARE(edi::background_estimate_mode(experiment), std::string("manual"));
        QVERIFY2(experiment.background.size() > 2, "The fixture has neighbours on both sides of the edited point");
        QCOMPARE(experiment.background[1]->id.value(), std::string("2"));
        QCOMPARE(experiment.background[1]->position.get(), 30.0);
        if (terms) {
            edi::select_background_type(experiment, "polynomial");
            auto term = std::make_shared<edi::PolynomialTerm>();
            term->id = "constant";
            term->coef.value = 169.0;
            experiment.background_terms.push_back(std::move(term));
        }
        auto& scale = experiment.linked_structures.front()->scale;
        scale.value = 4;
        edi::ParameterAlias alias;
        alias.id = "user_scale";
        const auto parameters = edi::named_slots(fixture);
        const auto namedScale = std::ranges::find_if(parameters, [&](const auto& slot) { return slot.parameter == &scale; });
        QVERIFY2(namedScale != parameters.end(), "The authored alias names the fitted scale");
        alias.parameter_unique_name = namedScale->unique_name;
        fixture.aliases.push_back(alias);
        for (const auto& slot : edi::named_slots(fixture)) slot.parameter->free = false;
        edi::ParameterConstraint rule;
        rule.id = "user_rule";
        rule.expression = "user_scale = 4";
        rule.enabled = false;
        fixture.constraints.push_back(rule);
        edi::clear_fit_result(fixture);
        if (emptyBank)
            fixture.experiments.push_back(std::make_shared<edi::BraggPdExperiment>(
                edi::simulation_experiment("unmeasured", {}, std::string("lbco"))));
        edi::save_project_as(fixture, project.toStdString());
        const auto experimentPath = emptyBank ? QStringLiteral("experiments[") +
            QString::fromStdString(experiment.name.value()) + u']' : QStringLiteral("experiment");
        const QJsonArray subset{experimentPath + ".linked_structures[lbco].scale",
                                experimentPath + (terms ? ".background[constant].coef" : ".background[3].intensity")};
        if (emptyBank) {
            const auto paths = edi::parameter_entries(fixture);
            for (const auto& member : subset) {
                const auto path = member.toString().toStdString();
                QVERIFY2(std::ranges::any_of(paths, [&](const auto& entry) { return entry.path == path; }),
                         qPrintable("The measured bank must supply the fit input " + member.toString()));
            }
        }
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"},
                                           {"arguments", QJsonObject{{"givens", QJsonObject{{"subset", subset}}}}}}};
        const auto snapshot = [](edi::Project& live) {
            auto state = stagedState(live);
            state << QString::fromStdString(live.metadata.title);
            for (const auto& structure : live.structures) state << QString::fromStdString(structure->name.value());
            for (const auto& point : live.experiment().background)
                state << QString::fromStdString(point->id.value() + " " + edi::edit_text(point->position.get()));
            for (const auto& term : live.experiment().background_terms)
                state << QString::fromStdString(term->id.value() + " " + std::to_string(term->order.get()));
            return state;
        };
        edi::Project expected;
        QStringList before, after, problems;
        QVariantList patternBefore;
        const auto pattern = [](const edi_app::ProjectViewModel& model) {
            const auto* chart = model.currentExperiment()->pattern();
            QVariantList calculated;
            if (chart->calculatedPointCount() == 0) return calculated;
            calculated.reserve(chart->rowCount());
            for (int row = 0; row < chart->rowCount(); ++row)
                calculated << chart->data(chart->index(row, 0), edi_app::PatternModel::IntensityCalcRole);
            return calculated;
        };
        bool tried = false, started = false, stayedPaused = false;
        bool saidHowToContinue = false;
        bool closed = false;
        bool cancelledLeave = false;
        bool undoPublished = false, reopened = false;
        bool onFitButton = false;
        int outstandingQuestion = 0;
        QJSValue chooser;
        qsizetype fitPressesAtEdit = -1;
        std::unique_ptr<QSignalSpy> fitPresses;
        std::unique_ptr<QSignalSpy> pointerPresses;
        std::unique_ptr<QSignalSpy> budgetFreeClicks;
        std::unique_ptr<QSignalSpy> budgetCategoryChoices;
        int categoryOption = -1;
        bool dismissingBudget = false, inactiveStayedPending = false, offeredFailedRetry = false;
        AssistantPressDeliveries categoryPresses;
        if (categoryBudget) qApp->installEventFilter(&categoryPresses);
        const auto unwatchCategory = qScopeGuard([&] { if (categoryBudget) qApp->removeEventFilter(&categoryPresses); });
        QElapsedTimer retryOfferedAt;
        AssistantPressDeliveries nativeFitPresses;
        if (fitPressHeld || cancelLeave) qApp->installEventFilter(&nativeFitPresses);
        const auto unwatchFit = qScopeGuard([&] { if (fitPressHeld || cancelLeave) qApp->removeEventFilter(&nativeFitPresses); });
        std::size_t fitDeliveriesAtHold = 0;
        struct DialogAnswer {
            explicit DialogAnswer(QObject* dialog)
                : hiding(dialog, SIGNAL(aboutToHide())), accepted(dialog, SIGNAL(accepted())),
                  rejected(dialog, SIGNAL(rejected())) {}
            bool valid() const { return hiding.isValid() && accepted.isValid() && rejected.isValid(); }
            bool unanswered() const { return hiding.isEmpty() && accepted.isEmpty() && rejected.isEmpty(); }
            QSignalSpy hiding, accepted, rejected;
        };
        quint64 mouseStamp = 0;
        const QString receipt = storage.filePath("user-input");
        const auto wireReceipt = storage.filePath("close-reply");
        const auto oldWireReceipt = qgetenv("EDI_UI_TOOL_WIRE_RECEIPT");
        if (finalClose) qputenv("EDI_UI_TOOL_WIRE_RECEIPT", wireReceipt.toUtf8());
        const auto restoreWireReceipt = qScopeGuard([&] {
            if (!finalClose) return;
            if (oldWireReceipt.isNull()) qunsetenv("EDI_UI_TOOL_WIRE_RECEIPT");
            else qputenv("EDI_UI_TOOL_WIRE_RECEIPT", oldWireReceipt);
        });
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            auto* fit = model->fit();
            auto* chat = session.assistant()->messages();
            if (cancelLeave) {
                model->setTitle("Keep this unsaved user title");
                QVERIFY2(model->modified() && model->canUndo(), "The real leave route must ask about a dirty project");
                if (action == "cancel-leave-create") {
                    QVERIFY2(openWorkflowTab(window, "project", true), "Materialize the production Create control before fitting");
                    QTRY_VERIFY2(namedItem(window.contentItem(), "project.create"), "The Project page exposes the Create route");
                    QVERIFY2(openWorkflowTab(window, "analysis"), "Leave the window on the fit controls");
                }
            }
            if (finalClose) {
                QVERIFY2(!model->canUndo(), "The fixture starts with no user Undo step");
                connect(model, &edi_app::ProjectViewModel::canUndoChanged, &window,
                        [&, model] { undoPublished |= tried && model->canUndo(); });  // playback uses Undo until the final job
                connect(&session, &edi_app::Session::projectChanged, &window,
                        [&] { reopened |= session.hasProject(); });
            }
            const auto waitingMessage = [chat] {
                int count = 0;
                for (int row = chat->rowCount() - 1; row >= 0; --row) {
                    if (chat->text(row, "kind") == "user") break;
                    if (chat->get(row, "payload").toJsonObject().value("caption") == "The fit goes on when the open dialog is closed") ++count;
                }
                return count;
            };
            const auto newFitReport = [chat] {
                for (int row = chat->rowCount() - 1; row >= 0; --row) {
                    if (chat->text(row, "kind") == "user") break;
                    if (chat->get(row, "payload").toJsonObject().value("type") == "fitSequenceReport") return true;
                }
                return false;
            };
            if (independentModal) {
                QQmlComponent shell(qmlEngine(&window));
                shell.setData("import QtQuick.Controls\n"
                              "Dialog { objectName: 'independent-window-modal'; modal: true;"
                              " title: 'Continue?'; standardButtons: Dialog.Cancel }", QUrl());
                auto* popup = shell.create();
                QVERIFY2(popup, qPrintable(shell.errorString()));
                popup->setParent(&window);
                QVERIFY2(popup->setProperty("parent", QVariant::fromValue(window.contentItem())),
                         "The independent modal must belong to the same window as the shown fit");
            }
            before = snapshot(*model->assistantProject());
            if (finalJob) patternBefore = pattern(*model);
            QQuickItem* experiments = nullptr;
            auto* js = qmlEngine(&window);
            if (loading) {
                QVERIFY2(openWorkflowTab(window, "experiment", true), "Open the production Experiments group for file preparation");
                QTRY_VERIFY2(take(experiments, namedItem(window.contentItem(), "group.experiments")) && experiments->isVisible(),
                             "The production group must receive the load routes");
                chooser = js->evaluate("(() => { const state = { calls: 0 }; state.open = () => ++state.calls; return state; })()");
                QVERIFY2(chooser.property("open").isCallable(), "Track any attempt to open the chooser after consent");
            }
            if (oldAnswer) {
                QSignalSpy asked(model, &edi_app::ProjectViewModel::oneWayAsked);
                model->askReplacing(model->currentExperiment(), chooser.property("open"));
                QCOMPARE(asked.size(), 1);
                outstandingQuestion = asked.front().at(0).toInt();
                const auto questionName = asked.front().at(1).toString();
                auto* question = window.findChild<QObject*>(questionName);
                QVERIFY2(question && question->property("visible").toBool(), "Present the real irreversible replacement question before fitting");
                DialogAnswer unanswered(question);
                QVERIFY2(QMetaObject::invokeMethod(question, "close"), "Remove the dialog without sending its answer yet");
                QTRY_VERIFY(unanswered.hiding.size() == 1);
                QVERIFY2(unanswered.accepted.isEmpty() && unanswered.rejected.isEmpty(), "The original answer is still in flight");
            }
            // Use an oracle based on the actual opened inputs, with only the authored user change applied to a copy.
            expected = *model->assistantProject();
            if (position) expected.experiment().background[1]->position = newPosition;
            if (action == "title") expected.metadata.title = newTitle.toStdString();
            const auto openControl = [&, content = window.contentItem()]() -> QQuickItem* {
                const auto target = [content](const QString& name) -> QQuickItem* {
                    QList<QQuickItem*> candidates;
                    namedItems(content, name, candidates);
                    for (auto* item : candidates)
                        if (item->isVisible() && item->isEnabled()) return item;
                    return nullptr;
                };
                if (lastRefusal || opensDialog || loading) return control.isEmpty() ? content : target(control);
                const auto click = [&](QQuickItem* item) { clickWindowAt(window, sceneBox(*item).center(), mouseStamp); };
                auto* tab = target("appBar.tab." + page);
                if (!tab) return nullptr;
                if (!tab->property("checked").toBool()) click(tab);
                if (auto* sidebar = target(page == "analysis" && !outside ? "sideBar.tab.extras" : "sideBar.tab.basic");
                    sidebar && !sidebar->property("checked").toBool()) click(sidebar);
                if (!group.isEmpty())
                    if (auto* section = target(group); section && section->property("collapsed").toBool())
                        if (auto* heading = section->property("titleArea").value<QQuickItem*>()) click(heading);
                return outside ? content : target(control);
            };
            if (budget || cancelLeave) {
                QVERIFY2(openWorkflowTab(window, "analysis", true), "Open the visible Analysis Main sidebar for the first Free step");
            } else if (action == "save.error") {
                QTRY_VERIFY2_WITH_TIMEOUT(namedItem(window.contentItem(), control),
                                          "The Save control must exist before playback modifies the project", 10000);
            } else {
                QTRY_VERIFY2_WITH_TIMEOUT(openControl(), qPrintable("Materialize the production control " + control), 10000);
            }
            auto* fitButton = namedItem(window.contentItem(), "statusBar.fit.button");
            QVERIFY2(fitButton, "Observe the actual Fit button throughout playback");
            fitPresses = std::make_unique<QSignalSpy>(fitButton, SIGNAL(clicked()));
            QVERIFY2(fitPresses->isValid(), "Count Fit button presses");
            pointerPresses = std::make_unique<QSignalSpy>(session.assistant(), &edi_app::AssistantViewModel::actionPointerPressed);
            QVERIFY2(pointerPresses->isValid(), "Count all shown pointer presses while a dialog is open");
            if (fitPressHeld || cancelLeave) {
                nativeFitPresses.window = &window;
                nativeFitPresses.target = fitButton;
                connect(session.assistant(), &edi_app::AssistantViewModel::actionPointerMoved, &window,
                        [&, fitButton](const QPointF& point) { onFitButton = sceneBox(*fitButton).contains(point); });
            }
            if (budget) {
                QQuickItem* table = nullptr;
                QTRY_VERIFY2(take(table, namedItem(window.contentItem(), "parameters.list")) && table->isVisible(),
                             "The original parameters table must exist before simulating a late list");
                auto* filter = qobject_cast<edi_app::ParameterFilterModel*>(table->property("sourceModel").value<QObject*>());
                QVERIFY2(filter, "The original table uses the live Analysis filter");
                auto* parameterRows = model->parameters();
                // The first Fit frees every member of the subset; the pointer ticks the background before the scale.
                edi_app::ParameterItem* firstFree = nullptr;
                for (int row = 0; row < parameterRows->count(); ++row) {
                    if (parameterRows->text(row, "path") != subset.last().toString()) continue;
                    firstFree = parameterRows->get(row, "parameter").value<edi_app::ParameterItem*>();
                    break;
                }
                QVERIFY2(firstFree, "The background point, which the first Fit frees first, is offered in the Analysis table");
                const auto firstCategory = filter->categoryFor(firstFree);
                filter->setCategoryFilter(categoryBudget ? QString{} : firstCategory);
                QQuickItem* box = nullptr;
                QPointer<QQuickItem> picker;
                QPointer<QObject> list;
                if (categoryBudget) {
                    picker = namedItem(window.contentItem(), "parameters.category");
                    list = picker ? picker->property("popup").value<QObject*>() : nullptr;
                    categoryOption = static_cast<int>(filter->categories().indexOf(firstCategory));
                    QVERIFY2(picker && list && categoryOption > 0 && picker->property("currentIndex").toInt() != categoryOption,
                             "The real category picker needs a new selection for the first Free step");
                    budgetCategoryChoices = std::make_unique<QSignalSpy>(picker, SIGNAL(activated(int)));
                    QVERIFY2(budgetCategoryChoices->isValid(), "Observe the reopened list's actual category");
                    categoryPresses.window = &window;
                    categoryPresses.target = picker;
                } else {
                    QTRY_VERIFY2(filter->rowOf(firstFree) >= 0 &&
                                 take(box, namedItem(table, QStringLiteral("parameters.free.%1").arg(filter->rowOf(firstFree)))) &&
                                 box->isVisible() && !box->property("checked").toBool(),
                                 "The first real Free checkbox is already visible when its table is withheld");
                    budgetFreeClicks = std::make_unique<QSignalSpy>(box, SIGNAL(clicked()));
                    QVERIFY2(budgetFreeClicks->isValid(), "Observe a genuine attempt at the original Free step");
                }
                const QPointer<QQuickItem> withheld(table);
                table->setObjectName("acceptance.lateParametersList");
                // This item can be seen as the late list moving, but cannot supply a parameter
                // or take input. Only the original table in the Parameters group can do that.
                auto* movingList = new QQuickItem(window.contentItem());
                movingList->setObjectName("parameters.list");
                auto* motion = new QTimer(movingList);
                motion->setInterval(1600);
                connect(motion, &QTimer::timeout, movingList, [movingList] {
                    movingList->setX(movingList->x() > 0.0 ? 0.0 : 24.0);
                });
                const QPointer<QObject> pause = window.findChild<QObject*>("saveAs.choice");
                QVERIFY2(pause && !pause->property("visible").toBool(), "The unrelated question starts closed");
                auto* assistant = session.assistant();
                QQuickWindow* foreground = nullptr;
                if (inactiveBudget) {
                    foreground = new QQuickWindow;
                    foreground->QObject::setParent(&window);
                    foreground->setGeometry(40, 40, 220, 160);
                }
                if (failedBudget) {
                    QQmlComponent blocker(js);
                    blocker.setData("import QtQuick\nMouseArea { acceptedButtons: Qt.AllButtons }", QUrl());
                    auto* cover = qobject_cast<QQuickItem*>(blocker.create());
                    QVERIFY2(cover, qPrintable(blocker.errorString()));
                    cover->setParent(window.contentItem());
                    cover->setParentItem(window.contentItem());
                    cover->setZ(100000);
                    cover->setVisible(false);
                    connect(assistant, &edi_app::AssistantViewModel::actionPointerMoved, &window,
                        [&, owner = QPointer(box), cover](const QPointF& point) {
                            if (!dismissingBudget || !owner || !sceneBox(*owner).contains(point)) return;
                            offeredFailedRetry = true;
                            if (!retryOfferedAt.isValid()) retryOfferedAt.start();
                            const auto bounds = sceneBox(*owner);
                            cover->setPosition(cover->parentItem()->mapFromScene(bounds.topLeft()));
                            cover->setSize(bounds.size());
                            cover->setVisible(true);
                        });
                }
                connect(assistant, &edi_app::AssistantViewModel::actionControlsRequested, &window,
                        [&, assistant, model, withheld, pause, movingList, motion, picker, list, foreground] {
                    if (tried || !model->fitHoldsProject()) return;
                    tried = true;
                    if (totalBudget) motion->start();
                    const int limit = totalBudget ? shownItemLimit : shownControlLimit;
                    constexpr int remaining = 325;
                    QElapsedTimer activeWait;
                    activeWait.start();
                    QTimer::singleShot(limit - remaining, Qt::PreciseTimer, &window,
                        [&, assistant, model, withheld, pause, movingList, motion, activeWait, limit, picker, list, foreground] {
                            motion->stop();
                            if (!withheld || !pause || !model->fitHoldsProject() || !fitPresses->isEmpty() ||
                                activeWait.elapsed() < limit - shownWatchdogLook || activeWait.elapsed() >= limit) {
                                problems << "Opening the dialog must interrupt the original Free step near its limit";
                                return;
                            }
                            if (categoryBudget) {
                                if (picker) clickWindowAt(window, sceneBox(*picker).center(), mouseStamp);
                                if (!list || !list->property("visible").toBool()) {
                                    problems << "The visible category list must be open before the dialog dismisses it";
                                    return;
                                }
                            }
                            if (!QMetaObject::invokeMethod(pause, "open") || !pause->property("visible").toBool()) {
                                problems << "The unrelated user dialog did not open";
                                return;
                            }
                            if (list && list->property("visible").toBool()) QMetaObject::invokeMethod(list, "close");
                            if (foreground) {
                                foreground->show();
                                foreground->requestActivate();
                            }
                            const auto held = snapshot(*model->assistantProject());
                            const auto pressCount = pointerPresses->size();
                            const auto answer = std::make_shared<DialogAnswer>(pause);
                            // Hold well past the remainder. Use the pending watchdog look to place
                            // dismissal, keeping the oracle on the actual Free press and fit result.
                            auto* align = new QTimer(&window);
                            align->setTimerType(Qt::PreciseTimer);
                            align->setInterval(10);
                            QElapsedTimer opened;
                            opened.start();
                            connect(align, &QTimer::timeout, &window,
                                [&, assistant, model, withheld, pause, movingList, held, pressCount, answer, align, opened, list, foreground] {
                                    if (opened.elapsed() < 2400) return;
                                    const auto timers = assistant->findChildren<QTimer*>(QString(), Qt::FindDirectChildrenOnly);
                                    const bool beforeLook = std::ranges::any_of(timers, [](const QTimer* timer) {
                                        const int left = timer->remainingTime();
                                        return timer->timerType() == Qt::PreciseTimer && timer->interval() == shownWatchdogLook &&
                                               left >= 0 && left <= 35;  // 0: due, but not run yet
                                    });
                                    if (!beforeLook && opened.elapsed() < 2400 + 2 * shownWatchdogLook) return;
                                    align->stop();
                                    if (!beforeLook)
                                        problems << "The dialog must be dismissed just before the app's next look at the step";
                                    stayedPaused = withheld && pause && pause->property("opened").toBool() &&
                                        answer->unanswered() && model->fitHoldsProject() && fitPresses->isEmpty() &&
                                        fileText(receipt + ".results").isEmpty() && pressCount == pointerPresses->size() &&
                                        snapshot(*model->assistantProject()) == held &&
                                        (!categoryBudget || (list && !list->property("visible").toBool())) &&
                                        (!foreground || (foreground->isActive() && !window.isActive()));
                                    movingList->setObjectName("acceptance.retiredListPlaceholder");
                                    if (withheld) withheld->setObjectName("parameters.list");
                                    dismissingBudget = true;
                                    if (pause) QMetaObject::invokeMethod(pause, "close");
                                    fitPressesAtEdit = fitPresses->size();
                                    if (foreground) {
                                        QTimer::singleShot(3000, Qt::PreciseTimer, &window,
                                            [&, model, pause, held, pressCount, foreground] {
                                                inactiveStayedPending = foreground->isActive() && !window.isActive() &&
                                                    pause && !pause->property("visible").toBool() && model->fitHoldsProject() &&
                                                    snapshot(*model->assistantProject()) == held &&
                                                    fileText(receipt + ".results").isEmpty() && pressCount == pointerPresses->size();
                                                foreground->hide();
                                                window.requestActivate();
                                            });
                                    }
                                });
                            align->start();
                        });
                });
                return;
            }
            if (duringFit && !finalJob)
                connect(session.assistant(), &edi_app::AssistantViewModel::actionPointerMoved, &window,
                        [&, fitButton, openControl](const QPointF& point) {
                    if (!tried && sceneBox(*fitButton).contains(point)) openControl();
                });
            const auto requestLeave = [&window, js, &action] {
                if (action == "cancel-leave-window") {
                    window.close();
                    return true;
                }
                if (action == "cancel-leave-open") {
                    auto* appState = js->singletonInstance<QObject*>("edi.app", "AppState");
                    return appState && QMetaObject::invokeMethod(appState, "openProjectRequested", Q_ARG(bool, false));
                }
                auto* button = namedItem(window.contentItem(), action == "cancel-leave-reset" ? "appBar.button.reset" : "project.create");
                if (!button) return false;
                // Dispatch the Project page's original leave action without navigating away from a pending Fit step.
                return QMetaObject::invokeMethod(button, "clicked");
            };
            const auto exercise = [&, model, fit, openControl, waitingMessage, newFitReport, experiments, js, requestLeave] {
                if (tried || !started || fit->running() != duringFit || (lastRefusal && !fit->stagedSequenceFinished()) ||
                    (finalJob && fit->stagedSequenceOpen()) ||
                    (cancelLeave && duringFit && !fit->stagedSequenceOpen()) ||
                    (!duringFit && model->calculating()) || !model->fitHoldsProject() ||
                    fitPresses->isEmpty()) return;
                auto* stop = namedItem(window.contentItem(), "assistant.stopVisibleAction");
                if (!stop || !stop->isVisible()) return;
                auto* item = openControl();
                if (!item || fit->running() != duringFit) return;
                const QPointF hit = outside ? QPointF(3, 3) : sceneBox(*item).center();
                if (!QRectF(window.contentItem()->boundingRect()).contains(hit)) return;
                tried = true;
                fitPressesAtEdit = fitPresses->size();
                fitDeliveriesAtHold = nativeFitPresses.stamps.size();
                if (cancelLeave && duringFit && fitDeliveriesAtHold != static_cast<std::size_t>(fitPressesAtEdit))
                    problems << "The leave request must arrive after the shown Fit click is complete";
                const auto held = snapshot(*model->assistantProject());
                const auto heldPattern = finalJob ? pattern(*model) : QVariantList{};
                QSignalSpy notices(model, &edi_app::ProjectViewModel::refused);
                QSignalSpy pageNotices(&session, &edi_app::Session::refused);
                const QPointer<QQuickItem> field(item);
                const auto popupName = opensDialog ? dialogName : QStringLiteral("refusal.dialog");
                const QPointer<QObject> popup = window.findChild<QObject*>(popupName);
                const int noticesBeforeDialog = waitingMessage();
                const auto answer = popup ? std::make_shared<DialogAnswer>(popup.data()) : nullptr;
                if (loading) {
                    if (!experiments) {
                        problems << "The production Experiments group disappeared";
                        return;
                    }
                    auto fileControls = js->newQObject(experiments);
                    auto* bank = model->currentExperiment();
                    const QSignalSpy asked(model, &edi_app::ProjectViewModel::oneWayAsked);
                    const QSignalSpy listing(model, &edi_app::ProjectViewModel::listingDatasetFolderChanged);
                    const QSignalSpy counted(model, &edi_app::ProjectViewModel::filePatternsCounted);
                    QJSValue reply;
                    if (action == "load-instrument") {
                        auto blocks = js->newArray(1);
                        blocks.setProperty(0, model->currentExperimentIndex());
                        reply = fileControls.property("openInstrumentFile").callWithInstance(
                            fileControls, {js->newQObject(bank), blocks, intake});
                    } else if (action == "load-folder") {
                        model->listDatasetFolder(bank, QUrl::fromLocalFile(intake), true);
                    } else if (action == "load-nexus") {
                        reply = fileControls.property("loadDataFile").callWithInstance(
                            fileControls, {js->newQObject(bank), js->toScriptValue(QUrl::fromLocalFile(intake)), true});
                    } else if (oldAnswer) {
                        model->answerOneWay(outstandingQuestion, true);
                    } else {
                        if (emptyBank) {
                            const auto banks = model->experimentModels();
                            const auto empty = std::ranges::find_if(banks, [](const auto* candidate) {
                                return candidate->name() == "unmeasured";
                            });
                            if (empty == banks.end()) {
                                problems << "The empty bank was not opened with the measured experiment";
                                return;
                            }
                            bank = *empty;
                        }
                        reply = fileControls.property("confirmDataReplacement").callWithInstance(
                            fileControls, {js->newQObject(bank), action == "load-add-datasets", chooser.property("open")});
                    }
                    if (reply.isError()) problems << reply.toString();
                    if (!asked.isEmpty() || !listing.isEmpty() || !counted.isEmpty() ||
                        (action == "load-nexus" && !fileControls.property("countedFile").isNull()) ||
                        chooser.property("calls").toInt() != 0)
                        problems << "The action opened a chooser or question, listed a folder, or submitted a file count before refusing";
                } else if (cancelLeave) {
                    if (!requestLeave() || !window.isVisible() || session.project() != model)
                        problems << "The original leave route must present its question without closing the project";
                } else if (lastRefusal) {
                    model->analysis()->constraints()->append();
                } else if (opensDialog && control.isEmpty()) {
                    // Present the production dialog only. Its accept path would launch a separate operation.
                    if (!popup || !QMetaObject::invokeMethod(popup.data(), "open")) problems << "The named Main dialog did not open";
                } else {
                    clickWindowAt(window, hit, mouseStamp);
                }
                if (snapshot(*model->assistantProject()) != held)
                    problems << "The press changed the live project before any admitted commit";
                if (focuses) {
                    if (!field || !field->hasActiveFocus()) problems << "The mouse did not focus the intended value field";
                    if ((commits || draft) && field && field->hasActiveFocus()) {
                        QTest::keySequence(&window, QKeySequence::SelectAll);
                        for (const char key : (position || draft ? QStringLiteral("31") : newTitle).toLatin1())
                            QTest::keyClick(&window, key);
                        if (snapshot(*model->assistantProject()) != held)
                            problems << "Typing changed the project before Return";
                        if (!model->fitHoldsProject() || fitPresses->size() != fitPressesAtEdit)
                            problems << "The uncommitted value did not leave the original shown fit in place";
                        if (commits) QTest::keyClick(&window, Qt::Key_Return);
                    }
                }
                const auto deliveries = notices.size() + pageNotices.size();
                const auto pending = [&, model] {
                    return model->fitHoldsProject() && fitPresses->size() == fitPressesAtEdit &&
                           fileText(receipt + ".results").isEmpty();
                };
                const auto earlyPublication = std::make_shared<bool>(false);
                if (finalJob) {
                    const auto observe = [&, model, held, heldPattern, popup, earlyPublication, newFitReport] {
                        if (popup && popup->property("visible").toBool() &&
                            (snapshot(*model->assistantProject()) != held || pattern(*model) != heldPattern || newFitReport()))
                            *earlyPublication = true;
                    };
                    connect(model, &edi_app::ProjectViewModel::edited, popup, observe);
                    connect(model, &edi_app::ProjectViewModel::recalculated, popup, observe);
                    connect(model->currentExperiment()->pattern(), &QAbstractItemModel::dataChanged, popup, observe);
                }
                if (draft) {
                    const auto draftHeld = [field] {
                        return field && field->hasActiveFocus() && field->property("assistantManualDraft").toBool() &&
                               field->property("text").toString() == "31";
                    };
                    if (deliveries || !draftHeld()) {
                        problems << "The ordinary keys must produce an uncommitted draft without a refusal";
                        return;
                    }
                    QTimer::singleShot(pauseMs, Qt::PreciseTimer, &window, [&, model, pending, draftHeld, held] {
                        stayedPaused = draftHeld() && pending() && snapshot(*model->assistantProject()) == held;
                        QTest::keyClick(&window, Qt::Key_Escape);
                        if (draftHeld() || snapshot(*model->assistantProject()) != held)
                            problems << "Escape must discard the draft without committing a project edit";
                    });
                    return;
                }
                if (!refused) {
                    if (deliveries) problems << "Focusing, clicking outside or committing an admitted edit displayed a refusal";
                    return;
                }
                const auto* label = namedItem(window.contentItem(), popupName + ".message");
                if (!popup || !popup->property("visible").toBool() || !answer || !answer->valid() ||
                    (!opensDialog && (deliveries != 1 || !label || !label->isVisible() ||
                                !label->property("text").toString().contains("Stop"))) ||
                    (action == "save.error" && (!label || !label->isVisible() || label->property("text").toString().isEmpty()))) {
                    problems << "The named dialog must be visible and a refused edit must say Stop exactly once";
                    return;
                }
                const auto clicksBeforePause = pointerPresses->size();
                if (successive) {
                    const QPointer<QObject> next = window.findChild<QObject*>("preferences");
                    if (!next) {
                        problems << "The second dialog must be the production Preferences";
                        return;
                    }
                    const auto nextAnswer = std::make_shared<DialogAnswer>(next);
                    QTimer::singleShot(pauseMs / 2, Qt::PreciseTimer, &window,
                        [&, popup, answer, model, pending, held, clicksBeforePause, waitingMessage, noticesBeforeDialog, next, nextAnswer] {
                            const bool firstHeld = popup && popup->property("opened").toBool() && answer->unanswered() &&
                                                   pending() && waitingMessage() == noticesBeforeDialog + 1;
                            if (!next || !QMetaObject::invokeMethod(next, "open") || !next->property("visible").toBool()) {
                                problems << "Open the second dialog before dismissing the first";
                                return;
                            }
                            QMetaObject::invokeMethod(popup, "close");
                            QTimer::singleShot(pauseMs / 2, Qt::PreciseTimer, &window,
                                [&, next, nextAnswer, model, pending, held, clicksBeforePause, waitingMessage, noticesBeforeDialog, firstHeld] {
                                    stayedPaused = firstHeld && next && next->property("opened").toBool() && nextAnswer->unanswered() &&
                                                   pending() && pointerPresses->size() == clicksBeforePause &&
                                                   snapshot(*model->assistantProject()) == held;
                                    saidHowToContinue = stayedPaused && waitingMessage() == noticesBeforeDialog + 2;
                                    if (next) QMetaObject::invokeMethod(next, "close");
                                });
                        });
                    return;
                }
                QTimer::singleShot(pauseMs ? pauseMs : 1500, Qt::PreciseTimer, &window,
                                   [&, popup, answer, model, pending, held, heldPattern, clicksBeforePause,
                                    waitingMessage, noticesBeforeDialog, earlyPublication, newFitReport] {
                    stayedPaused = popup && popup->property("visible").toBool() && popup->property("opened").toBool() &&
                                   answer->unanswered() && pending() &&
                                   pointerPresses->size() == clicksBeforePause &&
                                   (!lastRefusal || model->fit()->stagedSequenceFinished()) &&
                                   (!pauseMs || snapshot(*model->assistantProject()) == held) &&
                                   (!finalJob || (!*earlyPublication && !newFitReport() && !heldPattern.empty() &&
                                                  pattern(*model) == heldPattern));
                    saidHowToContinue = stayedPaused && waitingMessage() == noticesBeforeDialog + 1;
                    if (stops) {
                        session.assistant()->cancel();  // the same action as the status bar's Stop
                    } else if (action == "modal-close-project" || finalClose) {
                        undoPublished |= finalClose && model->canUndo();
                        session.closeProject();
                        closed = !session.hasProject();
                    } else if (action == "modal-close-window") {
                        window.close();
                        QQuickItem* discard = nullptr;
                        QTRY_VERIFY2(!window.isVisible() ||
                                         (take(discard, namedItem(window.contentItem(), "unsavedChanges.discard")) && discard->isVisible()),
                                     "An open window asks the user what to do with its changes");
                        if (discard) clickWindowAt(window, sceneBox(*discard).center(), mouseStamp);
                        QTRY_VERIFY2(!window.isVisible(), "Closing the window and answering its own changes question must work");
                        closed = !window.isVisible();
                    } else if (cancelLeave) {
                        auto* cancel = namedItem(window.contentItem(), "unsavedChanges.cancel");
                        if (!cancel || !cancel->isVisible() || !cancel->isEnabled()) {
                            problems << "The unsaved-changes question must offer its visible Cancel button";
                            return;
                        }
                        clickWindowAt(window, sceneBox(*cancel).center(), mouseStamp);
                        cancelledLeave = answer->rejected.size() == 1 && answer->accepted.isEmpty() &&
                                         window.isVisible() && session.project() == model;
                    } else if (popup) {
                        QMetaObject::invokeMethod(popup, "close");
                    }
                });
            };
            connect(fit, &edi_app::FitViewModel::runningChanged, &window, [&, fit, exercise] {
                if (fit->running()) started = true;
                // finish_sequence has already submitted its job before runningChanged, and its result is
                // delivered back to this thread. Open the dialog before that delivery can run.
                if (finalJob && fit->running() && !fit->stagedSequenceOpen()) exercise();
                // The shown click starts the stage before its delivery returns. A user's close is an event of its own.
                else if (!pauseMs || draft || lastRefusal || (cancelLeave && duringFit)) QTimer::singleShot(0, &window, exercise);
            });
            if (fitPressHeld) {
                connect(session.assistant(), &edi_app::AssistantViewModel::actionPointerPressed, &window, [&, exercise] {
                    if (onFitButton && nativeFitPresses.stamps.size() > static_cast<std::size_t>(fitPresses->size())) exercise();
                });
            } else if (pauseMs && !draft && !lastRefusal && !finalJob && !(cancelLeave && duringFit)) {
                // Pause after the next Fit control has a pending step, before its press can be delivered.
                connect(session.assistant(), &edi_app::AssistantViewModel::actionPointerMoved, &window,
                        [&, fitButton, exercise](const QPointF& point) {
                    if (!tried && sceneBox(*fitButton).contains(point)) QTimer::singleShot(0, &window, exercise);
                });
            } else {
                connect(model, &edi_app::ProjectViewModel::recalculated, &window, [&, exercise] {
                    QTimer::singleShot(0, &window, exercise);
                });
            }
        };
        const ToolRunHook settled = [&](QQuickWindow& window, edi_app::Session& session) {
            if (closes) {
                if (finalClose) {
                    if (auto* dialog = window.findChild<QObject*>(dialogName)) QMetaObject::invokeMethod(dialog, "close");
                    const auto received = [&] { return fileText(wireReceipt).split('\n', Qt::SkipEmptyParts); };
                    QTRY_VERIFY2_WITH_TIMEOUT(!received().isEmpty(), "The retired call must still receive its one reply", 5000);
                    QTest::qWait(shownObservationMargin);
                    const auto replies = received();
                    QCOMPARE(replies.size(), 1);
                    const auto response = QJsonDocument::fromJson(replies.front().toUtf8()).object().value("result").toObject();
                    QCOMPARE(response.value("success"), QJsonValue(false));
                    const auto items = response.value("contentItems").toArray();
                    QCOMPARE(items.size(), 1);
                    const auto outcome = QJsonDocument::fromJson(items.first().toObject().value("text").toString().toUtf8()).object();
                    QCOMPARE(outcome.value("status").toString(), QStringLiteral("unconfirmed"));
                    QCOMPARE(outcome.value("code").toString(), QStringLiteral("uncertain"));
                    QCOMPARE(outcome.value("schema").toString(), QStringLiteral("edi.assistant.outgoing/1"));
                    for (const auto& key : outcome.keys())
                        QVERIFY2(key == "status" || key == "message" || key == "code" || key == "schema",
                                 qPrintable("The close reply exposes an unexpected result field: " + key));
                    const auto message = outcome.value("message").toString();
                    QVERIFY2(!message.isEmpty() && !QRegularExpression(QStringLiteral("\\d")).match(message).hasMatch(),
                             "The close receipt contains a diagnostic without any fitted value or statistic");
                    auto* undo = namedItem(window.contentItem(), "appBar.button.undo");
                    QVERIFY2(!session.hasProject() && !reopened && !undoPublished && undo && !undo->isEnabled(),
                             "Dismissing the dialog must leave the project closed without publishing an Undo step");
                }
                return;
            }
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fitHoldsProject() && !model->calculating(), 30000);
            after = snapshot(*model->assistantProject());
            if (finalJob && stops) QCOMPARE(pattern(*model), patternBefore);
            if (action == "final-resume" || cancelLeave) {
                QVERIFY2(model->canUndo(), "The deferred final result contributes one adoption to history");
                model->undo();
                QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
                QCOMPARE(snapshot(*model->assistantProject()), before);
                QCOMPARE(model->canUndo(), cancelLeave);
            }
            if (oldAnswer) {
                const QSignalSpy asked(model, &edi_app::ProjectViewModel::oneWayAsked);
                model->askReplacing(model->currentExperiment(), chooser.property("open"));
                QCOMPARE(asked.size(), 1);
                const int newQuestion = asked.front().at(0).toInt();
                QVERIFY2(newQuestion != outstandingQuestion && chooser.property("calls").toInt() == 0,
                         "The old answer is discarded and a fresh replacement must ask again");
                auto* question = window.findChild<QObject*>(asked.front().at(1).toString());
                if (question) QMetaObject::invokeMethod(question, "reject");
                else model->answerOneWay(newQuestion, false);
            }
        };
        QList<QJsonObject> answers;
        const auto quitOnClose = QGuiApplication::quitOnLastWindowClosed();
        if (closes) QGuiApplication::setQuitOnLastWindowClosed(false);
        const auto restoreQuit = qScopeGuard([quitOnClose] { QGuiApplication::setQuitOnLastWindowClosed(quitOnClose); });
        toolAnswers(project, receipt, tools, true, answers, watch, settled, closes ? 45000 : 300000,
                    {"idle", "interrupted"}, closes ? std::function<bool()>([&] { return closed; }) : std::function<bool()>{});
        if (QTest::currentTestFailed()) return;
        if (emptyBank)
            QVERIFY2(started && fitPresses && !fitPresses->isEmpty(),
                     qPrintable("The measured bank must start a shown Fit before the empty-bank action. Tool reply: " +
                                fileText(receipt + ".results")));
        QVERIFY2(tried, "Deliver the named ordinary input in the specified fit phase");
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
        if (cancelLeave)
            QVERIFY2(cancelledLeave, "The real Cancel press keeps the original dirty project open and abandons the leave action");
#if defined(Q_OS_LINUX)
        if (fileWatcher >= 0) {
            char event[1024];
            const auto reads = ::read(fileWatcher, event, sizeof(event));
            const int error = errno;
            QVERIFY2(reads == -1 && error == EAGAIN, "The refusal must precede any file open or directory listing");
        }
#endif
        if (finalClose) {
            QVERIFY2(stayedPaused && closed, "Close must retire the original pending fit while the dialog holds its result");
            return;
        }
        if (closes) {
            QVERIFY2(stayedPaused && closed && fileText(receipt + ".results").isEmpty(),
                     "Closing while the dialog holds the fit must retire playback before it can answer or adopt");
            return;
        }
        QCOMPARE(answers.size(), 1);
        if (failedBudget) {
            QVERIFY2(stayedPaused && offeredFailedRetry && fitPresses->isEmpty() && budgetFreeClicks->isEmpty(),
                     "After dismissal the active window gets a real attempt at the covered box without delivering a press");
            QVERIFY2(answers.front().value("status") == "refused" && !answers.front().value("adopted").toBool() && after == before,
                     qPrintable("A failed retry must still time out and restore the project: " + fileText(receipt + ".results")));
            QVERIFY2(retryOfferedAt.isValid() && retryOfferedAt.elapsed() <= shownControlLimit + shownWatchdogLook + shownObservationMargin,
                     "An unsuccessful post-dialog attempt must still settle within the ordinary inactivity bound");
            return;
        }
        if (stops) {
            QVERIFY2(stayedPaused && !answers.front().value("adopted").toBool() && after == before,
                     "Stop works while the dialog is open and takes back the shown fit");
            QCOMPARE(fitPresses->size(), fitPressesAtEdit);
        } else if (commits) {
            QVERIFY2(!answers.front().value("adopted").toBool(), "An admitted edit ends the shown sequence");
            QCOMPARE(fitPresses->size(), fitPressesAtEdit);
            QCOMPARE(after, snapshot(expected));
        } else {
            QVERIFY2((!refused && !draft) || stayedPaused,
                     "The unanswered dialog or unfinished draft must keep the fit live without another press or reply");
            if (pauseMs && !draft)
                QVERIFY2(saidHowToContinue, "While the dialog is still open, the chat says exactly once that the fit goes on when it is closed");
            QVERIFY2(answers.front().value("status").toString() == "done" && answers.front().value("adopted").toBool(),
                     QJsonDocument(answers.front()).toJson(QJsonDocument::Compact).constData());
            QVERIFY2((cancelLeave && duringFit ? fitPresses->size() >= fitPressesAtEdit :
                         (lastRefusal || finalJob) ? fitPresses->size() == fitPressesAtEdit : fitPresses->size() > fitPressesAtEdit) &&
                         after != before, "Playback continues to one adoption, with further Fit presses only if stages remain");
            if (fitPressHeld) {
                QCOMPARE(fitDeliveriesAtHold, static_cast<std::size_t>(fitPressesAtEdit + 1));
                QCOMPARE(nativeFitPresses.stamps.size(), static_cast<std::size_t>(fitPresses->size() + 1));
            }
            if (inactiveBudget)
                QVERIFY2(inactiveStayedPending, "A dismissed dialog gives an inactive window time to return before the retry");
            if (categoryBudget) {
                QVERIFY2(!categoryPresses.stamps.empty() && !budgetCategoryChoices->isEmpty(),
                         "The assistant must reopen the real category list and select a row before fitting");
                QCOMPARE(budgetCategoryChoices->front().front().toInt(), categoryOption);
            } else if (budget) {
                QVERIFY2(!budgetFreeClicks->isEmpty(), "The first Free step gets its real press after the held interval");
            }
        }
    }

    // The project is closed, or another one opened, while a shown Auto fit has the field of a held value open or an Undo
    // under way. Nothing of the fit reaches the next project, and the chat promises nothing about the one that is gone.
    void shownAutoFitEndsWithItsProject_data() {
        QTest::addColumn<QString>("moment");
        QTest::addColumn<bool>("opens");
        for (const QString moment : {"the held field open", "an Undo clicked", "a failed Undo settled"}) {
            QTest::addRow("Close, %s", qPrintable(moment)) << moment << false;
            QTest::addRow("Open, %s", qPrintable(moment)) << moment << true;
        }
    }

    // A fit of the scales alone is stopped, or its project goes: while it runs, with its result on screen before the Undo, or
    // between two of the scales that are set after it. Nothing of it stays or reaches the next project, and no other fit
    // runs. While the project stays open the chat has the step of a result that was shown, also when the Undo is gone.
    void shownScaleFitEndsEarly_data() {
        QTest::addColumn<QString>("moment");
        QTest::addColumn<QString>("action");
        for (const QString moment : {"running", "before its Undo", "between two scales"})
            for (const QString action : {"Stop", "Close", "Open"}) QTest::addRow("%s, %s", qPrintable(action), qPrintable(moment)) << moment << action;
        QTest::newRow("no Undo button") << "before its Undo" << "Hide";
        QTest::newRow("a covered field, between two scales") << "between two scales" << "Cover";
        QTest::newRow("an edit, between two scales") << "between two scales" << "Edit";
        // The fit after that of the scales: stopped while it runs, and once it ended.
        QTest::newRow("Stop, the next fit running") << "the next fit running" << "Stop";
        QTest::newRow("Stop, after the next fit") << "after the next fit" << "Stop";
        // A new chat on the same project, before the next step looks whether its fit is still wanted. After a Stop the old fit
        // has gone back before the new chat is ready.
        QTest::newRow("New session") << "before its Undo" << "New session";
        QTest::newRow("Stop, then New session") << "before its Undo" << "Stop, New session";
    }
    void shownScaleFitEndsEarly() {
        QFETCH(QString, moment);
        QFETCH(QString, action);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QString cli = QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/");
        const QString first = cli + "pd-neut-cwl_yap-spodi_3k/project", next = cli + "pd-neut-tof_si-sepd/project";
        const bool running = moment.endsWith("running"), between = moment == "between two scales";
        const int last = moment.contains("next fit") ? 2 : 1;  // the fit it ends at
        const bool cleared = action.endsWith("New session");
        bool left = false, inTime = false, waited = false;
        int fits = 0, ends = 0, undone = 0;
        QElapsedTimer since, begun;
        begun.start();
        QObject observer;
        HeldPause held;
        std::unique_ptr<ScalesSetTogether> set;
        // Both scales have the values set together, the first one's field is open with its value, the second has not been shown,
        // and Fit has not been clicked since the Undo.
        std::function<bool()> bothSet;
        QStringList before;
        QString edited, refusal = "no change made";
        bool goesOn = false;  // after the refused change
        const auto count = [&](edi_app::FitViewModel* fit) {
            // The end of a stopped Auto fit runs too, but fits nothing: the sequence is closed then.
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, fit] {
                if (fit->running()) ++(left && !fit->stagedSequenceOpen() ? ends : fits);
            });
        };
        const auto scalesOf = [](edi::Project& project) {
            std::vector<double> values;
            for (const auto& entry : edi::parameter_entries(project))
                if (entry.parameter && entry.path.starts_with("experiment.linked_structures[") && entry.path.ends_with("].scale"))
                    values.push_back(entry.parameter->value.get());
            return values;
        };
        std::vector<double> first_scales;  // before the fit
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            before = stagedState(*model->assistantProject());
            first_scales = scalesOf(*model->assistantProject());
            auto* undo = namedItem(window.contentItem(), "appBar.button.undo");
            QVERIFY(undo);
            auto* fit = model->fit();
            count(fit);
            bothSet = [&, model] {
                const auto open = set->look(*model->assistantProject());
                return set->together == 2 && set->last.size() == 2 && set->last == set->written && open.parameter == set->first && open.reads &&
                       !set->later && set->presses.isEmpty();
            };
            const auto leave = [&, model, fit, undo] {
                left = true;
                QMetaObject::invokeMethod(&observer, [&, model, fit, undo] {
                    inTime = fit->running() == running && fits == last && undone == int(between || last == 2) && model->fitHoldsProject() && (!between || bothSet());
                    if (cleared) {
                        // The new chat comes in the held pause. The old fit goes on once that chat is ready.
                        auto* assistant = session.assistant();
                        qApp->installEventFilter(&held);
                        auto* look = new QTimer(&observer);
                        connect(look, &QTimer::timeout, &observer, [&, assistant, model, look, asked = false, emptied = std::make_shared<bool>(false)]() mutable {
                            if (!held.pause) return;
                            if (!asked) {
                                asked = true;
                                if (action.startsWith("Stop")) assistant->cancel();
                                QTimer::singleShot(50, assistant, [assistant, emptied] {
                                    assistant->clearHistory();
                                    *emptied = true;
                                });
                                return;
                            }
                            if (!*emptied || assistant->messages()->rowCount() > 0 || assistant->state() != "idle" || !assistant->draftAdmissionReady()) return;
                            waited = model->fitHoldsProject() != action.startsWith("Stop");
                            qApp->removeEventFilter(&held);
                            look->stop();
                        });
                        look->start(5);
                    } else if (action == "Stop") session.assistant()->cancel();
                    else if (action == "Close") session.closeProject();
                    else if (action == "Hide") undo->setVisible(false);
                    else if (action == "Edit") {
                        for (const auto& slot : edi::named_slots(*model->assistantProject()))
                            if (edited.isEmpty() && slot.unique_name.ends_with(".cell.length_a")) edited = QString::fromStdString(slot.unique_name);
                        // Refused until the next fit: only the Stop after it ends the Auto fit.
                        auto* length = model->parameterNamed(edited);
                        const double was = length->value();
                        refusal = shownFitRefusalFailure(window, session, [&] { length->setValue(was + 0.001); });
                        QTimer::singleShot(50, &observer, [&, model, fit, was] {
                            goesOn = model->parameterNamed(edited)->value() == was && model->fitHoldsProject() && fit->stagedSequenceOpen();
                            session.assistant()->cancel();
                        });
                    } else if (action == "Cover") {
                        QQmlComponent area(qmlEngine(&window));
                        area.setData("import QtQuick\nMouseArea { acceptedButtons: Qt.AllButtons }", QUrl());
                        auto* cover = qobject_cast<QQuickItem*>(area.create());
                        QVERIFY2(cover, qPrintable(area.errorString()));
                        cover->setParent(window.contentItem());
                        cover->setParentItem(window.contentItem());
                        cover->setSize(window.size());
                        cover->setZ(1e7);
                    }
                    else QVERIFY2(session.openProject(QUrl::fromLocalFile(next)), qPrintable(session.lastError()));
                    if (action == "Open") count(session.project()->fit());
                    since.start();
                }, Qt::QueuedConnection);
            };
            auto* clicked = new QTimer(&observer);
            clicked->setSingleShot(true);
            connect(undo, SIGNAL(clicked()), clicked, SLOT(start()));
            auto* button = namedItem(window.contentItem(), "statusBar.fit.button");
            QVERIFY(button);
            connect(clicked, &QTimer::timeout, &observer, [&, model, button, root = window.contentItem()] {
                ++undone;
                if (between && undone == 1) set = std::make_unique<ScalesSetTogether>(*root, *button, *model->assistantProject());
            });
            if (between) {
                auto* look = new QTimer(&observer);
                look->setTimerType(Qt::PreciseTimer);
                connect(look, &QTimer::timeout, &observer, [&, look, leave] {
                    if (left) return look->stop();
                    if (set && undone == 1 && bothSet()) leave();
                });
                look->start(5);
            } else
                connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, fit, leave] {
                    if (!left && fits == last && fit->running() == running && (last == 2 || fit->stagedText().contains("scales first"))) leave();
                });
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            QVERIFY2(inTime, "The first fit of the run is that of the scales, and it is caught at the named moment");
            QTRY_COMPARE_WITH_TIMEOUT(session.assistant()->state(), QStringLiteral("idle"), 60000);
            // Longer than every pause of a shown step.
            QTest::qWait(4000);
            QCOMPARE(fits, last);
            QCOMPARE(ends, int(running && action == "Stop"));
            const auto* chat = session.assistant()->messages();
            QStringList clicks, reports;  // the fits as steps of the chat, and the report cards
            int waits = 0;
            for (int row = 0; row < chat->rowCount(); ++row) {
                // A step's title is its caption.
                const auto payload = chat->get(row, "payload").toMap();
                const QString said = payload.value("type") == "fitSequenceStage" ? payload.value("caption").toString() : chat->text(row, "text");
                qInfo().noquote() << "chat" << chat->text(row, "kind") << chat->text(row, "status") << said.left(300);
                if (payload.value("type") == "fitSequenceReport") {
                    QCOMPARE(payload.value("caption").toString(), QStringLiteral("Fit report"));
                    reports << payload.value("report_tables").toString();
                }
                if (payload.value("type") != "fitSequenceStage") continue;
                if (said == "The fit goes on when the open dialog is closed") {  // the refused edit's message, no fit
                    ++waits;
                    continue;
                }
                if (last == 1) QVERIFY2(!said.contains("accepted"), qPrintable("A result that was not kept: " + said));
                clicks << said;
            }
            // The fit looks for an open dialog now and then, so it can miss one that is open for half a second.
            QVERIFY2(waits <= int(action == "Edit"), qPrintable(QStringLiteral("%1 lines that the fit waits for a dialog").arg(waits)));
            if (cleared) {
                QVERIFY2(waited, "The new chat must be ready before the old fit has gone back, and after it when the fit was stopped");
                QCOMPARE(chat->rowCount(), 0);
            }
            const bool stays = action != "Close" && action != "Open" && !cleared;
            QCOMPARE(reports.size(), stays ? 1 : 0);
            if (stays) {
                // Every fit that ended has its step and its row, with the same numbers; so has the one that was stopped, without any.
                static const QRegularExpression number(QStringLiteral("χ² ([^()]+) \\("));
                QStringList rows;
                for (const auto& line : reports.front().section(QStringLiteral("| --- |\n"), 1).section(QStringLiteral("\n\n"), 0, 0).split('\n', Qt::SkipEmptyParts))
                    if (line.startsWith("| ")) rows << line;
                qInfo().noquote() << "report" << reports.front();
                QCOMPARE(clicks.size(), last);
                QCOMPARE(rows.size(), last);
                QVERIFY(clicks.front().contains("scales first") && rows.front().contains("scales first"));
                int ended = 0;
                for (int at = 0; at < last; ++at) {
                    const auto told = number.match(clicks.at(at));
                    if (!told.hasMatch()) continue;
                    ++ended;
                    QVERIFY2(rows.at(at).contains("| " + told.captured(1) + " |"), qPrintable(clicks.at(at) + " <> " + rows.at(at)));
                }
                QCOMPARE(ended, running ? last - 1 : last);
                QVERIFY2(reports.front().startsWith("Auto fit was stopped before its end."), qPrintable(reports.front()));
            }
            QCOMPARE(session.hasProject(), action != "Close");
            if (action == "Close" || action == "Hide") return;  // without its Undo the trial stays
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating() && model->viewSettled(), 30000);
            const auto now = stagedState(*model->assistantProject());
            auto fresh = edi::load_project(next.toStdString());
            if (action == "Edit") {
                QVERIFY(!edited.isEmpty());
                QCOMPARE(refusal, QString());
                QVERIFY2(goesOn, "The refused change leaves its value and the Auto fit as they were");
                QCOMPARE(scalesOf(*model->assistantProject()), first_scales);
            }
            const auto wanted = action == "Open" ? stagedState(fresh) : before;
            QVERIFY2(now == wanted, qPrintable(stagedDifference(wanted, now)));
            QVERIFY(!model->fit()->running() && !model->fitHoldsProject() && !model->fit()->stagedSequenceOpen());
            if (action == "Open") QVERIFY(!model->modified() && !model->canUndo());
        };
        QList<QJsonObject> out;
        toolAnswers(first, storage.filePath("scales"),
                    {QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}},
                    true, out, watch, settled, 700000, {}, [&] { return since.isValid() || begun.hasExpired(600000); });  // a moment that never comes is a red row
        for (const auto& answer : out) {
            const auto text = QJsonDocument(answer).toJson(QJsonDocument::Compact);
            qInfo().noquote() << "answer" << text.right(800);
            QVERIFY2(!answer.value("adopted").toBool() && answer.value("status").toString() != "done", text.constData());
        }
    }
    void shownAutoFitEndsWithItsProject() {
        QFETCH(QString, moment);
        QFETCH(bool, opens);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QString cli = QStringLiteral(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/");
        const QString next = cli + "pd-neut-tof_si-sepd/project";
        bool left = false, during = false;
        QElapsedTimer since;
        QObject observer;
        static std::function<void()> undo_failed;
        static QtMessageHandler handler;
        const auto quiet = qScopeGuard([] {
            qInstallMessageHandler(handler);
            undo_failed = nullptr;
        });
        handler = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& context, const QString& text) {
            handler(type, context, text);
            if (undo_failed && text.startsWith("fit sequence: failed: ")) undo_failed();
        });
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            // With the saved boxes a trial is undone, with none a value is held.
            if (moment == "the held field open") unfreeAll(*model);
            auto* undo = namedItem(window.contentItem(), "appBar.button.undo");
            QVERIFY(undo);
            // Queued: the user's close is an event of its own.
            const auto leave = [&, model] {
                if (left) return;
                left = true;
                QMetaObject::invokeMethod(&observer, [&, model] {
                    during = model->fitHoldsProject() && model->fit()->stagedSequenceOpen();
                    if (opens) QVERIFY2(session.openProject(QUrl::fromLocalFile(next)), qPrintable(session.lastError()));
                    else session.closeProject();
                    since.start();
                }, Qt::QueuedConnection);
            };
            if (moment == "the held field open") {
                auto* sample = new QTimer(&observer);
                connect(sample, &QTimer::timeout, &observer, [&, sample, model, leave, root = window.contentItem()] {
                    if (left) return sample->stop();
                    QList<QQuickItem*> items{root};
                    while (!items.isEmpty()) {
                        auto* item = items.takeLast();
                        if (!item->isVisible()) continue;
                        items += item->childItems();
                        if (!item->objectName().endsWith(".popup.value") || !model->fit()->stagedSequenceOpen()) continue;
                        const auto* shown = qobject_cast<edi_app::ParameterItem*>(item->property("item").value<QObject*>());
                        if (shown && shown->value() == 0 && item->property("text").toString().toDouble() == 0) return leave();
                    }
                });
                sample->start(10);
            } else if (moment == "an Undo clicked") {
                auto* clicked = new QTimer(&observer);
                clicked->setSingleShot(true);
                connect(undo, SIGNAL(clicked()), clicked, SLOT(start()));
                connect(clicked, &QTimer::timeout, &observer, leave);
            } else {
                undo_failed = leave;
                connect(session.assistant(), &edi_app::AssistantViewModel::actionPointerMoved, &observer, [undo, model](const QPointF& point) {
                    // The pointer reaches a button that is gone.
                    if (model->fit()->stagedSequenceOpen() && sceneBox(*undo).contains(point)) undo->setVisible(false);
                });
            }
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            undo_failed = nullptr;
            QVERIFY2(during, "The project goes while the shown fit still holds it");
            // Longer than the settlement of a failed Undo and every pause of a shown step.
            QTest::qWait(4000);
            QCOMPARE(session.hasProject(), opens);
            const auto* chat = session.assistant()->messages();
            for (int row = 0; row < chat->rowCount(); ++row) qInfo().noquote() << "chat" << chat->text(row, "kind") << chat->text(row, "status") << chat->text(row, "text").left(300);
            qInfo() << "assistant" << session.assistant()->state() << "project" << (session.project() ? session.project()->name() : QString());
            if (!opens) return;
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating() && model->viewSettled(), 30000);
            auto fresh = edi::load_project(next.toStdString());
            const auto wanted = stagedState(fresh), now = stagedState(*model->assistantProject());
            QVERIFY2(now == wanted, qPrintable(stagedDifference(wanted, now)));
            QVERIFY(!model->modified() && !model->canUndo() && !model->fit()->running() && !model->fitHoldsProject());
            // It takes an edit as any other project does.
            auto* cell = model->parameterNamed("si.cell.length_a");
            QVERIFY(cell);
            cell->setValue(cell->value() + 0.001);
            QVERIFY(model->canUndo());
            model->undo();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
            QVERIFY(stagedState(*model->assistantProject()) == wanted);
        };
        QList<QJsonObject> out;
        toolAnswers(cli + "pd-neut-cwl_lbco-hrpt/project", storage.filePath("leaves"),
                    {QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}},
                    true, out, watch, settled, 300000, {}, [&] { return since.isValid(); });
        for (const auto& answer : out) qInfo().noquote() << "answer" << QJsonDocument(answer).toJson(QJsonDocument::Compact).right(500);
    }

    void shownFitStopPreservesRelationsAndBackground_data() {
        QTest::addColumn<QString>("action");
        QTest::addColumn<QString>("page");
        QTest::addColumn<QString>("group");
        QTest::addColumn<QString>("control");
        const auto row = [](const char* action, const char* page = "", const char* group = "", const char* control = "") {
            QTest::newRow(action) << QString::fromLatin1(action) << QString::fromLatin1(page)
                                  << QString::fromLatin1(group) << QString::fromLatin1(control);
        };
        // The user edit categories in the 09:31 CET decision. An unlisted operation also reaches the same boundary.
        row("add-linked-phase", "experiment", "linked_structure", "linkedStructure.append");
        row("remove-linked-phase", "experiment", "linked_structure", "linkedStructure.remove");
        row("retarget-linked-phase", "experiment", "linked_structure", "linkedStructure.structureId");
        row("rename-linked-structure", "structure", "", "structures.name");
        row("duplicate-atom", "structure", "atom_site", "atomSites.duplicate");
        row("duplicate-alias", "analysis", "alias", "aliases.duplicate");
        row("duplicate-disabled-constraint", "analysis", "constraint", "constraints.duplicate");
        row("toggle-symmetry-mode", "structure", "", "structures.modes");
        row("convert-to-crystal", "structure", "", "structures.structure");
        row("add-relation");
        row("remove-relation");
        row("change-alias-target");
        row("change-constraint-expression");
        row("change-constraint-enabled");
        row("replace-project");
        row("unlisted-edit");
        row("keep-existing-auto-background");
        row("remove-fit-created-auto-background");
        row("admit-value");
        row("admit-free-flag");
        row("admit-plain-setting");
    }

    void shownFitStopPreservesRelationsAndBackground() {
        QFETCH(QString, action);
        QFETCH(QString, page);
        QFETCH(QString, group);
        QFETCH(QString, control);
        const bool createdBackground = action == "remove-fit-created-auto-background";
        const bool background = action == "keep-existing-auto-background" || createdBackground;
        const bool modes = action == "toggle-symmetry-mode" || action == "convert-to-crystal";
        const bool admitted = action.startsWith("admit-");
        const auto rowOf = [](const auto& items, auto member, std::string_view key) {
            const auto found = std::ranges::find_if(items, [member, key](const auto& item) {
                return (item.get()->*member).value() == key;
            });
            return found == items.end() ? -1 : static_cast<int>(found - items.begin());
        };
        const char* fittedPhase = background ? "cosio" : "lbco";
        const char* replacementPhase = "replacement";
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QString dir = storage.filePath("project");
        const std::string source = background
            ? std::string(EDI_SOURCE_DIR "/tests/fixtures/background_estimate/projects/fitted-auto-fast-line-segment")
            : untied_lbco().toStdString();
        auto fixture = edi::load_project(source);
        auto& bank = fixture.experiment();
        const auto fittedLink = rowOf(bank.linked_structures, &edi::LinkedStructure::structure_id, fittedPhase);
        QVERIFY2(fittedLink >= 0, "The fixture must link the phase whose scale the shown fit changes");
        bank.linked_structures[static_cast<std::size_t>(fittedLink)]->scale.value = background ? 0.75 : 4.0;
        if (background) {
            if (createdBackground) bank.background.clear();
            // The empty background is the recorded starting state. Only the fit is to estimate it.
            edi::retain_background_estimate(bank);
        } else {
            const auto fittedStructure = rowOf(fixture.structures, &edi::Structure::name, fittedPhase);
            QVERIFY2(fittedStructure >= 0, "The fixture has the named structure of the fitted phase");
            for (const auto* name : {"second", replacementPhase}) {
                edi::Structure phase = *fixture.structures[static_cast<std::size_t>(fittedStructure)];
                if (modes && std::string_view(name) == replacementPhase)
                    phase = edi::load_structure_file(EDI_SOURCE_DIR "/tests/fixtures/magnetic_modes/cosio-nonzero-algebraic.mcif");
                phase.name = name;
                phase.entity.renew();
                fixture.structures.push_back(phase);
            }
            edi::LinkedStructure second;
            second.structure_id = "second";
            second.scale.value = 0.02;
            bank.linked_structures.push_back(second);
            for (const auto& entry : edi::parameter_entries(fixture)) {
                if (entry.category != "linked_structure" || entry.row_label != "lbco" || entry.name != "scale") continue;
                edi::ParameterAlias alias;
                alias.id = "original_scale";
                alias.parameter_unique_name = edi::edi_name_of(entry);
                fixture.aliases.push_back(alias);
            }
            QCOMPARE(fixture.aliases.size(), std::size_t{1});
            edi::ParameterConstraint disabled;
            disabled.id = "disabled_original";
            disabled.expression = "original_scale = 4";
            disabled.enabled = false;
            fixture.constraints.push_back(disabled);
            if (modes) {
                const auto row = rowOf(fixture.structures, &edi::Structure::name, replacementPhase);
                QVERIFY2(row >= 0, "The fixture includes the named magnetic structure");
                auto& magnetic = *fixture.structures[static_cast<std::size_t>(row)];
                const auto mode = std::ranges::find_if(magnetic.mode_amplitudes, [](const auto& amplitude) {
                    return amplitude->type() == "magnetic";
                });
                QVERIFY2(mode != magnetic.mode_amplitudes.end(), "The named structure has a magnetic amplitude");
                const auto parameters = edi::named_slots(fixture);
                const auto amplitude = std::ranges::find_if(parameters, [&](const auto& slot) {
                    return slot.parameter == &(*mode)->value;
                });
                QVERIFY2(amplitude != parameters.end(), "An alias can name the amplitude of the family being discarded");
                edi::ParameterAlias alias;
                alias.id = "mode_target";
                alias.parameter_unique_name = amplitude->unique_name;
                fixture.aliases.push_back(alias);
                edi::ParameterConstraint rule;
                rule.id = "mode_rule";
                rule.expression = "mode_target = 0";
                rule.enabled = false;
                fixture.constraints.push_back(rule);
            }
        }
        for (const auto& slot : edi::named_slots(fixture)) slot.parameter->free = false;
        edi::clear_fit_result(fixture);
        edi::save_project_as(fixture, dir.toStdString());

        const QString scale = background ? "experiment.linked_structures[cosio].scale" : "experiment.linked_structures[lbco].scale";
        const QJsonArray subset{scale, "experiment.background[3].intensity"};
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"},
                                           {"arguments", QJsonObject{{"givens", QJsonObject{{"subset", subset}}}}}}};
        const auto snapshot = [](edi::Project& project, int precision) {
            auto rows = stagedState(project, precision);
            for (const auto& structure : project.structures) {
                rows.append("structure " + QString::fromStdString(structure->name.value()));
                rows.append(edi::structure_magnetic(*structure) ? "magnetic" : "crystal");
                for (const auto& family : structure->mode_families) rows.append(QString::fromStdString(family));
                for (const auto& site : structure->atom_sites) rows.append(QString::fromStdString(site->id.value()));
            }
            for (const auto& constraint : project.constraints)
                rows.append("constraint id " + QString::fromStdString(constraint->id.value()));
            const auto& experiment = project.experiment();
            for (const auto& link : experiment.linked_structures)
                rows.append("link " + QString::fromStdString(link->structure_id.value()));
            rows.append(QString::fromStdString(edi::background_estimate_mode(experiment)));
            rows.append(QString::number(qulonglong(experiment.background_estimate_inputs)));
            rows.append(QString::number(qulonglong(experiment.background_estimate_points)));
            // The project writer stores fixed background positions at round-trip precision.
            for (const auto& point : experiment.background)
                rows.append(QString::fromStdString(edi::edit_text(point->position.get())));
            return rows;
        };
        const auto visibleItem = [](QQuickWindow& window, const QString& name) -> QQuickItem* {
            QList<QQuickItem*> candidates;
            namedItems(window.contentItem(), name, candidates);
            for (auto* item : candidates)
                if (item->isVisible()) return item;
            return nullptr;
        };
        QString controlName = control;
        const auto prepareControl = [&](QQuickWindow& window) {
            auto* tab = visibleItem(window, "appBar.tab." + page);
            if (!tab || !tab->isEnabled()) return false;
            auto* loader = tab->property("page").value<QObject*>();
            auto* panel = loader ? loader->property("item").value<QObject*>() : nullptr;
            if (!panel) return false;
            if (!panel->property("current").toBool())
                QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, sceneBox(*tab).center().toPoint());
            if (!panel->property("current").toBool()) return false;
            const auto sidebarTab = page == "analysis" ? "sideBar.tab.extras" : "sideBar.tab.basic";
            if (auto* sidebar = visibleItem(window, sidebarTab); sidebar && !sidebar->property("checked").toBool()) {
                if (!QMetaObject::invokeMethod(panel, "showSidebarTab", Q_ARG(QVariant, QVariant(page == "analysis"))))
                    return false;
            }
            if (!group.isEmpty())
                if (auto* section = visibleItem(window, "group." + group); section && section->property("collapsed").toBool())
                    section->setProperty("collapsed", false);
            auto* item = visibleItem(window, controlName);
            return item && item->isEnabled();
        };
        int replacementIndex = -1;
        const auto requestControl = [&](QQuickItem* item) {
            // Deliver the existing controls' activation signals during the fit gap. No input event can retire the
            // fit before the QML handler has offered the edit.
            if (action == "retarget-linked-phase")
                return QMetaObject::invokeMethod(item, "activated", Q_ARG(int, replacementIndex));
            if (action == "rename-linked-structure")
                return QMetaObject::invokeMethod(item, "committed", Q_ARG(QString, QStringLiteral("renamed")));
            if (action == "toggle-symmetry-mode")
                return QMetaObject::invokeMethod(item, "tokenToggled", Q_ARG(QString, QStringLiteral("mag")), Q_ARG(bool, false));
            if (action == "convert-to-crystal")
                return QMetaObject::invokeMethod(item, "chosen", Q_ARG(QString, QStringLiteral("crystal")));
            return QMetaObject::invokeMethod(item, "clicked");
        };
        const auto offer = [&](edi::Project& live, std::size_t aliasIndex, std::size_t constraintIndex) {
            if (action == "add-relation") {
                edi::ParameterConstraint rule;
                rule.id = "added_rule";
                rule.expression = "original_scale = 3";
                rule.enabled = false;
                return edi::Edit::append(live.constraints, rule);
            }
            if (action == "remove-relation") return edi::Edit::erase_constraint(live, constraintIndex);
            if (action == "change-alias-target")
                return edi::Edit::alias_parameter(live, *live.aliases[aliasIndex], "lbco.cell.length_a");
            if (action == "change-constraint-expression")
                return edi::Edit::constraint_expression(live, *live.constraints[constraintIndex], "original_scale = 3");
            if (action == "change-constraint-enabled")
                return edi::Edit::constraint_enabled(live, *live.constraints[constraintIndex], true);
            if (action == "replace-project") {
                edi::Project replacement = live;
                replacement.metadata.title = "Replacement project";
                return edi::Edit::replace_project(live, std::move(replacement));
            }
            // A write with no admitted kind. Giving it the metadata footprint of a title edit must confer no permission.
            return edi::Edit::timestamps(live, "03 Feb 2001 04:05:06").within(edi::Footprint::project({edi::Section::Metadata}));
        };
        QObject observer;
        QTimer poll;
        std::unique_ptr<QSignalSpy> presses, projectRefusals, pageRefusals, conversionQuestions;
        QStringList before, savedBefore, beforeAction, afterAction, visibleReasons;
        QString oldTitle, userParameter;
        const QString userTitle = QStringLiteral("Saved user title");
        const QString redoTitle = QStringLiteral("Older redone title");
        const QString editedTitle = QStringLiteral("Title edited during playback");
        constexpr double userValue = 0.04;
        bool tried = false, started = false, sawEstimate = false, applied = false, metadataUnchanged = false;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* model = session.project();
            auto* fit = model->fit();
            oldTitle = model->title();
            model->setTitle(userTitle);
            model->setTitle(redoTitle);
            model->undo();
            QCOMPARE(model->title(), userTitle);
            QVERIFY2(model->canUndo() && model->canRedo(), "Seed an older user step on each side of the current revision");
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating() && model->viewSettled(), 30000);
            auto& opened = *model->assistantProject();
            int structureIndex = -1;
            if (modes || action == "rename-linked-structure" || action == "duplicate-atom") {
                const auto* name = modes ? replacementPhase : fittedPhase;
                structureIndex = rowOf(opened.structures, &edi::Structure::name, name);
                QVERIFY2(structureIndex >= 0, "Resolve the structure shown in the table after reopening");
                if (action == "duplicate-atom")
                    model->setCurrentStructureIndex(structureIndex);
                else
                    controlName += "." + QString::number(structureIndex);
            }
            if (action == "remove-linked-phase" || action == "retarget-linked-phase") {
                const auto row = rowOf(opened.experiment().linked_structures, &edi::LinkedStructure::structure_id, fittedPhase);
                QVERIFY2(row >= 0, "The linked-phase control must address the fitted phase");
                controlName += "." + QString::number(row);
            }
            before = snapshot(opened, 17);
            savedBefore = snapshot(opened, 9);
            if (!control.isEmpty())
                QTRY_VERIFY2_WITH_TIMEOUT(prepareControl(window), qPrintable("Expose the production control " + controlName), 10000);
            if (action == "convert-to-crystal") {
                auto* confirm = window.findChild<QObject*>("structures.typeDialog.confirm");
                QVERIFY2(confirm && !confirm->property("visible").toBool(), "The real conversion question starts closed");
                conversionQuestions = std::make_unique<QSignalSpy>(confirm, SIGNAL(aboutToShow()));
                QVERIFY2(conversionQuestions->isValid(), "Observe any opening of the real conversion question");
            }
            if (modes) {
                auto* shownRow = visibleItem(window, "structures.row." + QString::number(structureIndex));
                QVERIFY2(shownRow && shownRow->property("name").toString() == replacementPhase &&
                             shownRow->isAncestorOf(visibleItem(window, controlName)),
                         "The production control belongs to the named magnetic structure");

                // Run the same change on an unheld copy of the reopened project to prove what it would discard.
                edi::Project unheld = opened;
                const auto row = rowOf(unheld.structures, &edi::Structure::name, replacementPhase);
                QVERIFY2(row >= 0, "The unheld copy has the same named structure");
                auto& magnetic = *unheld.structures[static_cast<std::size_t>(row)];
                auto families = magnetic.mode_families;
                QVERIFY2(edi::structure_magnetic(magnetic) && std::erase(families, "mag") == 1,
                         "The selected structure is magnetic and has its magnetic mode family on");
                QVERIFY2(rowOf(unheld.aliases, &edi::ParameterAlias::id, "mode_target") >= 0 &&
                             rowOf(unheld.constraints, &edi::ParameterConstraint::id, "mode_rule") >= 0,
                         "Both relations to be discarded are present after reopening");
                if (action == "toggle-symmetry-mode")
                    edi::set_structure_mode_families(magnetic, families);
                else
                    edi::set_structure_magnetic(magnetic, false);
                QVERIFY2(rowOf(unheld.aliases, &edi::ParameterAlias::id, "mode_target") < 0 &&
                             rowOf(unheld.constraints, &edi::ParameterConstraint::id, "mode_rule") < 0,
                         "This change of the selected structure discards the mode alias and its constraint");
                QVERIFY2(rowOf(unheld.aliases, &edi::ParameterAlias::id, "original_scale") >= 0 &&
                             rowOf(unheld.constraints, &edi::ParameterConstraint::id, "disabled_original") >= 0,
                         "The change outside the fit preserves the unrelated relations");
            }
            if (action == "retarget-linked-phase") {
                const auto* links = model->currentExperiment()->linkedStructures();
                replacementIndex = static_cast<int>(links->structureNames().indexOf(replacementPhase));
                QVERIFY2(replacementIndex >= 0 && links->structureRefusals().value(replacementIndex).isEmpty(),
                         "The proposed phase is compatible apart from the shown fit hold");
            }
            if (admitted) {
                const auto row = rowOf(opened.experiment().linked_structures, &edi::LinkedStructure::structure_id, "second");
                QVERIFY2(row >= 0, "Resolve the phase whose scale stays outside the fit subset");
                const auto& phaseScale = opened.experiment().linked_structures[static_cast<std::size_t>(row)]->scale;
                for (const auto& slot : edi::named_slots(opened))
                    if (slot.parameter == &phaseScale)
                        userParameter = QString::fromStdString(slot.unique_name);
                QVERIFY2(model->parameterNamed(userParameter), "The second phase supplies a value and a Free flag outside the fit subset");
            }
            auto* fitButton = namedItem(window.contentItem(), "statusBar.fit.button");
            QVERIFY2(fitButton, "Observe the press count through the between-stage edit");
            presses = std::make_unique<QSignalSpy>(fitButton, SIGNAL(clicked()));
            QVERIFY2(presses->isValid(), "Count actual presses on the production Fit button");
            projectRefusals = std::make_unique<QSignalSpy>(model, &edi_app::ProjectViewModel::refused);
            pageRefusals = std::make_unique<QSignalSpy>(&session, &edi_app::Session::refused);
            const auto exercise = [&, model, fit] {
                if (tried || !started || fit->running() || model->calculating() || presses->size() != 1) return;
                const QPointer<QQuickItem> stop = visibleItem(window, "assistant.stopVisibleAction");
                if (!stop || !stop->isEnabled()) return;
                if (!control.isEmpty() && !prepareControl(window)) return;
                // The tab click can process a queued exercise that has already activated the control.
                if (tried || fit->running() || presses->size() != 1 || !model->fitHoldsProject()) return;
                tried = true;
                poll.stop();
                auto& live = *model->assistantProject();
                beforeAction = snapshot(live, 17);
                projectRefusals->clear();
                pageRefusals->clear();
                if (background) {
                    const auto& current = live.experiment();
                    sawEstimate = edi::background_estimate_mode(current) == "auto" &&
                                  !current.background.empty() && current.background_estimate_points != 0;
                } else if (admitted) {
                    if (action == "admit-value") model->parameterNamed(userParameter)->setValue(userValue);
                    else if (action == "admit-free-flag") model->parameterNamed(userParameter)->setFree(true);
                    else model->setTitle(editedTitle);
                    return;
                } else {
                    const auto metadata = [](const edi::Project& project) {
                        return std::tuple(project.metadata.title, project.metadata.created, project.metadata.last_modified);
                    };
                    const auto savedMetadata = metadata(live);
                    if (control.isEmpty()) {
                        const auto aliasIndex = rowOf(live.aliases, &edi::ParameterAlias::id, "original_scale");
                        const auto constraintIndex = rowOf(live.constraints, &edi::ParameterConstraint::id, "disabled_original");
                        QVERIFY2(aliasIndex >= 0 && constraintIndex >= 0, "The fixture's original relations must be present");
                        const auto result = model->applyRecordedEdit(
                            offer(live, static_cast<std::size_t>(aliasIndex), static_cast<std::size_t>(constraintIndex)), false);
                        applied = result.applied;
                    } else {
                        if (action == "duplicate-alias" || action == "duplicate-disabled-constraint") {
                            const bool alias = action == "duplicate-alias";
                            const auto row = alias ? rowOf(live.aliases, &edi::ParameterAlias::id, "original_scale")
                                                   : rowOf(live.constraints, &edi::ParameterConstraint::id, "disabled_original");
                            if (!alias)
                                QVERIFY2(row >= 0 && !live.constraints[static_cast<std::size_t>(row)]->enabled.get(),
                                         "Duplicate must address the fixture's disabled constraint");
                            auto* table = visibleItem(window, alias ? "aliases.list" : "constraints.list");
                            QVERIFY2(row >= 0 && table && table->setProperty("currentIndex", row),
                                     "Select the named relation to duplicate");
                        }
                        QVERIFY2(requestControl(visibleItem(window, controlName)),
                                 qPrintable("Activate the production control " + controlName));
                    }
                    metadataUnchanged = metadata(*model->assistantProject()) == savedMetadata;
                    visibleReasons = takeVisibleEditRefusals(window);
                }
                afterAction = snapshot(*model->assistantProject(), 17);
                QVERIFY2(model->fitHoldsProject(), "A refused edit leaves the shown fit for the user to Stop");
                QVERIFY2(stop && QMetaObject::invokeMethod(stop, "clicked"), "The shown Stop control must end the current fit");
            };
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, exercise, fit] {
                if (fit->running()) started = true;
                else QTimer::singleShot(0, &observer, exercise);
            });
            connect(model, &edi_app::ProjectViewModel::recalculated, &observer, [&, exercise] {
                QTimer::singleShot(0, &observer, exercise);
            });
            connect(&poll, &QTimer::timeout, &observer, exercise);
            poll.start(10);
            if (background) {
                const auto& current = model->project().experiment();
                QCOMPARE(edi::background_estimate_mode(current), std::string("auto"));
                QCOMPARE(current.background.empty(), createdBackground);
            }
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fitHoldsProject() && !model->calculating(), 30000);
            QVERIFY2(tried && beforeAction != before, "Exercise the gap with a live playback change after the first press");
            QCOMPARE(presses->size(), 1);
            if (admitted) {
                QStringList expected = before;
                if (action != "admit-plain-setting") {
                    const QString originalScale = QString::fromStdString(edi::edit_text(0.02));
                    const QString original = userParameter + " " + originalScale + " 0";
                    const auto at = expected.indexOf(original);
                    QVERIFY2(at >= 0, "The fixture starts with a fixed second-phase scale of 0.02");
                    expected[at] = userParameter + " " +
                        (action == "admit-value" ? QString::fromStdString(edi::edit_text(userValue)) + " 0" : originalScale + " 1");
                }
                QCOMPARE(model->title(), action == "admit-plain-setting" ? editedTitle : userTitle);
                QCOMPARE(snapshot(*model->assistantProject(), 17), expected);
                QVERIFY2(!model->canRedo() && model->canUndo(), "The admitted edit replaces the old redo branch");
                model->undo();
                QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
                QCOMPARE(model->title(), userTitle);
                QCOMPARE(snapshot(*model->assistantProject(), 17), before);
                model->redo();
                QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
                QCOMPARE(model->title(), action == "admit-plain-setting" ? editedTitle : userTitle);
                QCOMPARE(snapshot(*model->assistantProject(), 17), expected);
                return;
            }
            if (background) {
                QVERIFY2(sawEstimate, "An automatic estimate must be present in the shown fit before Stop");
            } else {
                QVERIFY2(!applied && metadataUnchanged, "The project must refuse the edit without writing the document");
                if (conversionQuestions)
                    QVERIFY2(conversionQuestions->isEmpty(), "The structure conversion must be refused before its question opens");
                QCOMPARE(visibleReasons.size(), 1);
                QVERIFY2(visibleReasons.front().contains("Stop"), qPrintable(visibleReasons.front()));
                // Repeated delivery can present an already open popup. Count the deliveries to both display routes.
                QCOMPARE(projectRefusals->size() + pageRefusals->size(), 1);
                QVERIFY2(afterAction == beforeAction, "The refused structural action must change no live project state");
            }
            const auto after = snapshot(*model->assistantProject(), 17);
            QVERIFY2(after == before, qPrintable(stagedDifference(before, after)));
            QCOMPARE(model->title(), userTitle);
            model->redo();
            QCOMPARE(model->title(), redoTitle);
            QVERIFY2(!model->canRedo(), "Redo reaches the user's existing redo step and ends there");
            model->undo();
            QCOMPARE(model->title(), userTitle);
            model->undo();
            QCOMPARE(model->title(), oldTitle);
            QVERIFY2(!model->canUndo(), "Undo reaches the original project without a playback or refused edit step");
            model->redo();
            QCOMPARE(model->title(), userTitle);
            QVERIFY2(model->canRedo(), "The user's older redo remains available after walking both directions");
            const QString projectFile = QDir(dir).filePath("project.edi");
            const QString beforeSave = fileText(projectFile);
            QVERIFY2(!beforeSave.isEmpty() && !beforeSave.contains(userTitle),
                     "The user's redone title must be unsaved on disk before the request");
            QSignalSpy settledSave(&session, &edi_app::Session::deferredSaveSettled);
            if (!session.save()) {
                QVERIFY2(session.saveGoesOn() || !settledSave.isEmpty(), qPrintable(session.lastError()));
                QTRY_VERIFY2_WITH_TIMEOUT(!settledSave.isEmpty(), "The deferred ordinary Save must finish", 30000);
                QVERIFY2(settledSave.first().first().toBool(), qPrintable(session.lastError()));
            }
            QTRY_VERIFY2_WITH_TIMEOUT(!model->modified() && !model->saving() && !model->calculating(),
                                      "The redone revision must be marked saved after calculation", 30000);
            const QString afterSave = fileText(projectFile);
            QVERIFY2(afterSave != beforeSave && afterSave.contains(userTitle),
                     "Save must publish new project bytes containing the user's redone title");
            QVERIFY2(session.openProject(QUrl::fromLocalFile(dir)), qPrintable(session.lastError()));
            model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating() && model->viewSettled(), 30000);
            QCOMPARE(model->title(), userTitle);
            const auto reopened = snapshot(*model->assistantProject(), 9);
            QVERIFY2(reopened == savedBefore, qPrintable(stagedDifference(savedBefore, reopened)));
            QVERIFY2(!model->canUndo() && !model->canRedo(), "A stopped fit leaves no saved history entry to reopen");
        };
        QList<QJsonObject> out;
        toolAnswers(dir, storage.filePath("stop"), tools, true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(out.size(), 1);
        QVERIFY2(!out.front().value("adopted").toBool(), "Stopping or taking over playback must not adopt a fit");
    }

    // A tie the project already has, switched off, is switched on again for a shown sequence: Stop switches it off, and
    // the apertures and their boxes are as they were.
    void visibleFitSequenceStopSwitchesAReusedTieOff() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QString dir = storage.filePath("released");
        edi::FitSequenceOptions both;
        {
            auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lab6-11b-echidna_tch-fcj/project");
            for (const auto& entry : edi::parameter_entries(project)) {
                if (!entry.parameter) continue;
                entry.parameter->free = false;
                if (entry.name.starts_with("asym_fcj_")) both.subset.push_back(entry.path);
            }
            QCOMPARE(both.subset.size(), std::size_t{2});
            edi::FitSequenceRun first(project, both);
            first.begin();
            const auto inputs = first.next_inputs();
            if (!inputs) QFAIL("the begun stage has inputs");
            auto adopted = *inputs->project;
            QCOMPARE(adopted.constraints.size(), std::size_t{1});
            adopted.constraints.front()->enabled = false;
            edi::save_project_as(adopted, dir.toStdString());
        }
        QJsonArray subset;
        for (const auto& path : both.subset) subset << QString::fromStdString(path);
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"}, {"arguments", QJsonObject{{"givens", QJsonObject{{"subset", subset}}}}}}};
        QStringList before, after;
        bool tied = false;
        int stopped = 0;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            before = stagedState(*model->assistantProject());
            auto* fit = model->fit();
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, fit, model] {
                if (!fit->running() || stopped) return;
                ++stopped;
                tied = model->assistantProject()->constraints.front()->enabled.get();
                QTimer::singleShot(0, fit, [fit] { fit->cancel(); });
            });
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating(), 30000);
            after = stagedState(*model->assistantProject());
        };
        QList<QJsonObject> out;
        toolAnswers(dir, storage.filePath("tie"), tools, true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(stopped, 1);
        QVERIFY2(tied, "The project's own tie is on for the fit");
        QVERIFY2(after == before, qPrintable(stagedDifference(before, after)));
    }
    // With nothing else to fit, a magnetic scale is not tied to its nuclear phase and nothing runs (ADR-0171 rule 8).
    void visibleFitSequenceTiesNothingAlone() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QString dir = storage.filePath("ceb6");
        QJsonArray fixed, subset;
        {
            auto project = edi::load_project(EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_ceb6-d20/project");
            for (auto& link : project.experiment().linked_structures) link->enabled = true;
            for (auto& structure : project.structures)
                if (structure->name.value() == "ceb6") structure->scattering_lengths_fm = std::map<std::string, double>{{"Ce", 4.84}, {"B", 6.65}};
            for (const auto& entry : edi::parameter_entries(project)) {
                if (!entry.parameter) continue;
                entry.parameter->free = false;
                if (entry.category == "linked_structure" && entry.name == "scale")
                    (entry.row_label == "ceb6" ? fixed : subset) << QString::fromStdString(entry.path);
            }
            edi::save_project_as(project, dir.toStdString());
        }
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"},
                                           {"arguments", QJsonObject{{"givens", QJsonObject{{"fixed", fixed}, {"subset", subset}}}}}}};
        QPointF pointer;
        int fitClicks = 0;
        std::size_t before = 0, after = 0;
        bool follows = false;
        QStringList opened, left;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            before = session.project()->assistantProject()->constraints.size();
            opened = stagedState(*session.project()->assistantProject());
            connect(session.assistant(), &edi_app::AssistantViewModel::actionPointerMoved, &observer, [&](const QPointF& point) { pointer = point; });
            connect(session.assistant(), &edi_app::AssistantViewModel::actionPointerPressed, &observer, [&, contentItem = window.contentItem()] {
                auto* button = namedItem(contentItem, "statusBar.fit.button");
                fitClicks += int(button && button->isVisible() && sceneBox(*button).contains(pointer));
            });
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating(), 30000);
            after = model->assistantProject()->constraints.size();
            left = stagedState(*model->assistantProject());
            for (const auto& entry : edi::parameter_entries(*model->assistantProject()))
                if (entry.parameter && QString::fromStdString(entry.path) == subset.at(0).toString())
                    follows = entry.parameter->dependence == edi::Dependence::Constrained;
        };
        QList<QJsonObject> out;
        toolAnswers(dir, storage.filePath("relation"), tools, true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(out.size(), 1);
        qInfo().noquote() << QJsonDocument(out.at(0)).toJson(QJsonDocument::Compact).left(600);
        // Before: the refusal was looked for in a report. After: in the answer itself, with its words, since a fit refused
        // before its first step has no report. The moments depend on the magnetic scale, so the answer names its phase.
        QCOMPARE(out.at(0).value("status").toString(), QString("refused"));
        QCOMPARE(subset.size(), 1);
        QVERIFY(subset.at(0).toString().contains("ceb6_55_360"));
        const QString message = out.at(0).value("message").toString();
        QVERIFY2(message.startsWith("There is nothing to fit."), qPrintable(message));
        QVERIFY2(message.contains("scale of the magnetic phase ceb6_55_360 is held"), qPrintable(message));
        QCOMPARE(after, before);
        QVERIFY(!follows);
        QVERIFY2(left == opened, qPrintable(stagedDifference(opened, left)));
        QCOMPARE(fitClicks, 0);
    }
    // A box the user ticks after the sequence starts and before the assistant's own click on it is the user's: the
    // sequence, which no longer fits what it read, refuses and leaves the tick and its ordinary Undo step.
    void visibleFitSequenceKeepsAFlagTheUserTicked() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"},
                                           {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}};
        QStringList before, ticked, after, undone;
        QString name;
        bool tickedFirst = false, freeAfter = false;
        QObject observer;
        QTimer poll;
        const ToolRunHook watch = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            unfreeAll(*model);
            if (QTest::currentTestFailed()) return;
            before = stagedState(*model->assistantProject());
            // The first box the sequence will tick, by its unique name.
            auto& live = *model->assistantProject();
            const auto plan = edi::plan_fit_sequence(live, {});
            const auto stage = std::find_if(plan.stages.begin(), plan.stages.end(),
                                            [](const auto& s) { return s.skipped.empty() && !s.paths.empty(); });
            QVERIFY(stage != plan.stages.end());
            const auto entries = edi::parameter_entries(live);
            const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return e.path == stage->paths.front(); });
            QVERIFY(entry != entries.end() && entry->parameter);
            for (const auto& slot : edi::named_slots(live))
                if (slot.parameter == entry->parameter) name = QString::fromStdString(slot.unique_name);
            QVERIFY(!name.isEmpty());
            // Once the sequence holds the project, before its first click lands: the user ticks that box.
            poll.setInterval(5);
            connect(&poll, &QTimer::timeout, &observer, [&, model] {
                if (tickedFirst || !model->saveRefusal().contains("Auto fit")) return;
                tickedFirst = true;
                poll.stop();
                auto* item = model->parameterNamed(name);
                QVERIFY(item && !item->isFree());
                item->setFree(true);
                ticked = stagedState(*model->assistantProject());
            });
            poll.start();
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating(), 30000);
            after = stagedState(*model->assistantProject());
            freeAfter = model->parameterNamed(name) && model->parameterNamed(name)->isFree();
            QVERIFY(model->canUndo());
            model->undo();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
            undone = stagedState(*model->assistantProject());
        };
        QList<QJsonObject> out;
        toolAnswers(untied_lbco(), storage.filePath("tick"),
                    tools, true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        QVERIFY(tickedFirst);
        QVERIFY2(stagedDifference(before, ticked).count('\n') == 1, qPrintable(stagedDifference(before, ticked)));
        QVERIFY2(freeAfter, qPrintable(name + " lost the user's tick"));
        QVERIFY2(after == ticked, qPrintable(stagedDifference(ticked, after)));
        // The next Undo is the user's tick.
        QVERIFY2(undone == before, qPrintable(stagedDifference(before, undone)));
    }
    // The assistant ticks a box, then the user changes that parameter's value before the next stage: the value is
    // the user's and stays, the tick was the assistant's and goes, and Undo of the value brings no tick back.
    void visibleFitSequenceKeepsAValueButNotItsTick() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"},
                                           {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}};
        QStringList before, after, undone;
        QString name;
        double typed = 0.0;
        bool edited = false, freeAfter = true;
        double valueAfter = 0.0;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            unfreeAll(*model);
            if (QTest::currentTestFailed()) return;
            before = stagedState(*model->assistantProject());
            auto& live = *model->assistantProject();
            const auto plan = edi::plan_fit_sequence(live, {});
            const auto stage = std::find_if(plan.stages.begin(), plan.stages.end(),
                                            [](const auto& s) { return s.skipped.empty() && !s.paths.empty(); });
            QVERIFY(stage != plan.stages.end());
            const auto entries = edi::parameter_entries(live);
            // Not a cell length, which the symmetry would set on the other axes too.
            const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto& e) {
                return e.category != "cell" && std::find(stage->paths.begin(), stage->paths.end(), e.path) != stage->paths.end();
            });
            QVERIFY(entry != entries.end() && entry->parameter);
            for (const auto& slot : edi::named_slots(live))
                if (slot.parameter == entry->parameter) name = QString::fromStdString(slot.unique_name);
            QVERIFY(!name.isEmpty());
            // After the first stage has ended, with its box ticked by the assistant: the user types a new value.
            auto* fit = model->fit();
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, fit, model] {
                if (edited || fit->running() || !fit->stagedSequenceOpen()) return;
                edited = true;
                QTimer::singleShot(0, &observer, [&, model] {
                    auto* item = model->parameterNamed(name);
                    QVERIFY(item && item->isFree());
                    typed = item->value() * 1.25 + 0.01;
                    item->setValue(typed);
                });
            });
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating(), 30000);
            after = stagedState(*model->assistantProject());
            auto* item = model->parameterNamed(name);
            QVERIFY(item);
            freeAfter = item->isFree();
            valueAfter = item->value();
            QVERIFY(model->canUndo());
            model->undo();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
            undone = stagedState(*model->assistantProject());
        };
        QList<QJsonObject> out;
        toolAnswers(untied_lbco(), storage.filePath("value"),
                    tools, true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        QVERIFY(edited);
        QVERIFY2(!freeAfter, qPrintable(name + " kept the assistant's tick"));
        QCOMPARE(valueAfter, typed);
        QVERIFY2(stagedDifference(before, after).count('\n') == 1, qPrintable(stagedDifference(before, after)));
        // The next Undo is the user's value, and it brings no tick back.
        QVERIFY2(undone == before, qPrintable(stagedDifference(before, undone)));
    }
    // A shown fit that ends with a result is one Undo step: the first Undo goes back to where it began, and the next
    // is the user's step before it, never one of the playback's ticks.
    void visibleFitSequenceIsOneUndoStep() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"},
                                           {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}};
        QStringList initial, before, after, first, second;
        bool more = true;
        const ToolRunHook watch = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            initial = stagedState(*model->assistantProject());
            unfreeAll(*model);
            before = stagedState(*model->assistantProject());
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating(), 30000);
            after = stagedState(*model->assistantProject());
            QVERIFY(model->canUndo());
            model->undo();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
            first = stagedState(*model->assistantProject());
            QVERIFY(model->canUndo());
            model->undo();
            QTRY_VERIFY_WITH_TIMEOUT(!model->calculating(), 30000);
            second = stagedState(*model->assistantProject());
            more = model->canUndo();
        };
        QList<QJsonObject> out;
        toolAnswers(untied_lbco(), storage.filePath("one"),
                    tools, true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        QVERIFY2(after != before, "The shown fit changed nothing");
        QVERIFY2(first == before, qPrintable(stagedDifference(before, first)));
        QVERIFY2(second == initial, qPrintable(stagedDifference(initial, second)));
        QVERIFY(!more);
    }
    // A fit the user starts after a shown Auto fit is the user's own: New session and Disconnect leave it running, and
    // the assistant can be connected again and takes the next message.
    void aShownFitThatEndedLetsTheNextFitGo_data() {
        QTest::addColumn<bool>("disconnect");
        QTest::newRow("New session") << false;
        QTest::newRow("Disconnect") << true;
    }
    void aShownFitThatEndedLetsTheNextFitGo() {
        QFETCH(bool, disconnect);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] {
            qunsetenv("EDI_UI_RECORD_RESULTS");
            qunsetenv("EDI_UI_TURN_END");
        });
        const QString receipt = storage.filePath("peer");
        // Nothing free at the start and one parameter to fit keep the shown Auto fit short.
        const QJsonArray offset{QStringLiteral("experiment.instrument.calib_twotheta_offset")};
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"},
                                           {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"},
                                                                     {"givens", QJsonObject{{"subset", offset}}}}}}};
        const ToolRunHook settled = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* assistant = session.assistant();
            auto* fit = session.project()->fit();
            QTRY_VERIFY_WITH_TIMEOUT(!fit->running() && !session.project()->calculating(), 30000);
            QQuickItem *tab = nullptr, *button = nullptr;
            QTRY_VERIFY(take(tab, namedItem(window.contentItem(), "appBar.tab.analysis")) && tab->isEnabled());
            QTRY_VERIFY2_WITH_TIMEOUT(takesPresses(window), "The chat has slid back before the user presses", 2000);
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, sceneBox(*tab).center().toPoint());
            QTRY_VERIFY(take(button, namedItem(window.contentItem(), "statusBar.fit.button")) && button->isVisible() && button->isEnabled());
            QTRY_VERIFY2_WITH_TIMEOUT(takesPresses(window), "The page stands before the user presses", 2000);
            // A short fit may end before the next look, so its start is heard.
            bool started = false;
            const auto hears = connect(fit, &edi_app::FitViewModel::runningChanged, this, [&] { started = started || fit->running(); });
            const auto deaf = qScopeGuard([&] { QObject::disconnect(hears); });
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, sceneBox(*button).center().toPoint());
            QTRY_VERIFY2(started, "The user's own fit starts");
            // A connection made after this ends each turn without a tool call.
            qputenv("EDI_UI_TURN_END", R"({"status":"completed","error":null})");
            if (disconnect) assistant->disconnectAccount();
            else assistant->clearHistory();
            QTRY_VERIFY_WITH_TIMEOUT(!fit->running(), 60000);
            QCOMPARE(fit->outcome(), QString("success"));
            if (!disconnect) return;
            assistant->signIn();
            QTRY_VERIFY2_WITH_TIMEOUT(assistant->connected() && assistant->draftAdmissionReady(), qPrintable(assistant->lastError()), 10000);
            const auto turns = [&] { return fileText(receipt + ".turns").count('\n'); };
            const auto before = turns();
            assistant->send("Hello again.");
            QTRY_VERIFY2_WITH_TIMEOUT(turns() > before, qPrintable(assistant->lastError()), 10000);
        };
        QList<QJsonObject> out;
        const ToolRunHook watch = [&](QQuickWindow&, edi_app::Session& session) { unfreeAll(*session.project()); };
        toolAnswers(untied_lbco(), receipt, tools, true, out, watch, settled, 300000);
    }
    // A description typed while a stage calculates waits in its field through the pauses between the stages. It ends no
    // shown fit, and is written once the fit has its result, or has been stopped and taken back.
    void visibleFitSequenceKeepsAWaitingDescription_data() {
        QTest::addColumn<bool>("stop");
        QTest::newRow("result") << false;
        QTest::newRow("stopped and taken back") << true;
    }
    void visibleFitSequenceKeepsAWaitingDescription() {
        QFETCH(bool, stop);
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"},
                                           {"arguments", QJsonObject{{"purpose", "Fit the model in the standard stages"}}}}};
        const QString typed("Typed while the standard fit runs.");
        QStringList before, after;
        QString early, written;
        bool waiting = false, stopped = false;
        int pauses = 0, told = 0;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow& window, edi_app::Session& session) {
            auto* tab = namedItem(window.contentItem(), "appBar.tab.project");
            QVERIFY(tab);
            QTest::mouseClick(&window, Qt::LeftButton, {}, sceneBox(*tab).center().toPoint());
            QQuickItem* field = nullptr;
            const auto described = [&] {
                field = namedItem(window.contentItem(), "project.description");
                return field && field->isVisible() && !field->property("text").toString().isEmpty();
            };
            QTRY_VERIFY_WITH_TIMEOUT(described(), 20000);
            auto* model = session.project();
            auto* fit = model->fit();
            before = stagedState(*model->assistantProject());
            // The user reads each refusal and closes it: a shown fit waits while a window is open (ADR-0057).
            auto* reader = new QTimer(&observer);
            connect(reader, &QTimer::timeout, &observer, [&, view = QPointer(&window)] {
                auto* refusal = view ? view->findChild<QObject*>("refusal.dialog") : nullptr;
                if (!refusal || !refusal->property("opened").toBool()) return;
                ++told;
                QMetaObject::invokeMethod(refusal, "close");
            });
            reader->start(200);
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, model, fit, field] {
                if (!fit->running()) {
                    if (waiting && fit->stagedSequenceOpen()) ++pauses;
                    return;
                }
                QTimer::singleShot(0, &observer, [&, model, fit, field] {
                    if (!fit->running()) return;
                    if (waiting) {
                        // Stopped at a stage after the one it was typed in.
                        if (stop && !stopped && pauses > 0) {
                            stopped = true;
                            fit->cancel();
                        }
                        return;
                    }
                    field->setProperty("text", typed);
                    QMetaObject::invokeMethod(field, "editingFinished");
                    waiting = model->description() != typed && field->property("text").toString() == typed;
                });
            });
            connect(model, &edi_app::ProjectViewModel::descriptionChanged, &observer, [&, model, fit] {
                if (fit->stagedSequenceOpen()) early = model->description();
            });
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating(), 30000);
            QTRY_COMPARE_WITH_TIMEOUT(model->description(), typed, 10000);
            written = model->description();
            after = stagedState(*model->assistantProject());
        };
        QList<QJsonObject> out;
        toolAnswers(untied_lbco(), storage.filePath("waiting"), tools, true, out, watch, settled, 300000, {"idle", "interrupted"});
        if (QTest::currentTestFailed()) return;
        QVERIFY2(waiting, "The description was refused during a stage and stayed in its field");
        QVERIFY(pauses > 0);
        QCOMPARE(told, 1);  // when the field was left, and not again at each stage
        QVERIFY2(early.isEmpty(), "written between the stages");
        QCOMPARE(out.size(), 1);
        const auto answer = QJsonDocument(out.at(0)).toJson(QJsonDocument::Compact).left(600);
        QCOMPARE(stopped, stop);
        if (stop) QVERIFY2(after == before, qPrintable(stagedDifference(before, after)));
        else QVERIFY2(out.at(0).value("status").toString() == "done" && after != before, answer.constData());
    }
    // While a shown sequence is open its ticks are on the project: Save waits until it has adopted or taken them back.
    void visibleFitSequenceHoldsSaveUntilItEnds() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        qputenv("EDI_UI_RECORD_RESULTS", "1");
        const auto unset = qScopeGuard([] { qunsetenv("EDI_UI_RECORD_RESULTS"); });
        const QJsonArray tools{QJsonObject{{"tool", "run_fit_sequence"},
                                           {"arguments", QJsonObject{{"purpose", "Fit the model with Auto fit"}}}}};
        QString between, ended;
        bool seen = false;
        QObject observer;
        const ToolRunHook watch = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            unfreeAll(*model);
            if (QTest::currentTestFailed()) return;
            auto* fit = model->fit();
            connect(fit, &edi_app::FitViewModel::runningChanged, &observer, [&, model, fit] {
                // The first stage has ended; the next is not pressed yet.
                if (fit->running() || seen) return;
                seen = true;
                between = model->saveRefusal();
            });
        };
        const ToolRunHook settled = [&](QQuickWindow&, edi_app::Session& session) {
            auto* model = session.project();
            QTRY_VERIFY_WITH_TIMEOUT(!model->fit()->running() && !model->calculating(), 30000);
            // The results files are written once the sequence is adopted; then Save is free.
            QTRY_VERIFY_WITH_TIMEOUT(model->saveRefusal().isEmpty(), 10000);
            ended = model->saveRefusal();
        };
        QList<QJsonObject> out;
        toolAnswers(untied_lbco(), storage.filePath("save"),
                    tools, true, out, watch, settled, 300000);
        if (QTest::currentTestFailed()) return;
        QVERIFY(seen);
        QVERIFY2(between.contains("Auto fit"), qPrintable("Save between stages: '" + between + "'"));
        QVERIFY2(ended.isEmpty(), qPrintable("Save after the sequence: '" + ended + "'"));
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
                               const char* source = EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project") {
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
        open(write("independent", true, EDI_SOURCE_DIR "/" EDI_TEST_FIXED_EXAMPLES_DIR "/sc-neut-cwl_cosio-heidi/project"));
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
        QObject* fonts = engine.singletonInstance<QObject*>("EasyApplication.Gui.Style", "Fonts");
        QObject* clock = engine.singletonInstance<QObject*>("edi.app", "AssistantWorkingClock");
        QVERIFY(fonts && clock);
        const std::pair<int, const char*> themes[] = {{0, "light"}, {1, "dark"}};
        for (const auto& [theme, name] : themes) {
            if (shots.isEmpty()) break;
            QVERIFY(colors->setProperty("theme", theme));
            for (const QString& style : fonts->property("iconStyles").toStringList())
                for (int variant = 0; variant < 3; ++variant) {
                    QVERIFY(fonts->setProperty("iconStyle", style));
                    QVERIFY(clock->setProperty("variant", variant));
                    QTest::qWait(300);
                    QVERIFY(window->grabWindow().save(QDir(shots).filePath(QString("working-%1-%2-%3.png").arg(name, style).arg(variant))));
                }
        }
        // The robot is the app bar's own icon in each icon style, inside the cue's square at rest and not cut while it turns.
        QVERIFY(clock->setProperty("variant", 2));
        for (const QString& style : fonts->property("iconStyles").toStringList()) {
            QVERIFY(fonts->setProperty("iconStyle", style));
            QVariant icon;
            QVERIFY(QMetaObject::invokeMethod(fonts, "icon", Q_RETURN_ARG(QVariant, icon), Q_ARG(QVariant, QStringLiteral("ed:assistant"))));
            if (icon.canConvert<QJSValue>()) icon = icon.value<QJSValue>().toVariant();
            auto* robot = bar->findChild<QQuickItem*>("assistant.working.robot");
            QVERIFY(robot && robot->isVisible());
            QCOMPARE(robot->property("text").toString(), icon.toMap().value("text").toString());
            QCOMPARE(robot->property("font").value<QFont>().family(), icon.toMap().value("family").toString());
            const auto* ink = robot->parentItem();
            QVERIFY(std::max(ink->width(), ink->height()) * ink->scale() <= bar->property("rotationExtent").toReal() + 0.01);
        }
        QVERIFY(fonts->setProperty("iconStyle", "ed-solid"));
        QVERIFY(!bar->clip() && !chat->clip());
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
#ifndef __EMSCRIPTEN__
int connection_services_tests(int argc, char** argv);  // connection_services_tests.cpp
int copilot_follow_up_tests(int argc, char** argv);    // copilot_follow_up_tests.cpp
#endif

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
        if (argc > 1 && QByteArray(argv[1]) == "--companion-suites") {
            std::vector<char*> rest(argv, argv + argc + 1);
            rest.erase(rest.begin() + 1);
            return run_suites(argc - 1, rest.data(), {connection_services_tests, copilot_follow_up_tests});
        }
#endif
        // A shown fit can take Qt's limit of 5 minutes, and that limit ends the whole program. A wait inside a test is
        // shorter than 8 minutes, so with 15 it fails that test alone.
        if (!qEnvironmentVariableIsSet("QTEST_FUNCTION_TIMEOUT")) qputenv("QTEST_FUNCTION_TIMEOUT", "900000");
        AssistantUiTests tests;
        QTEST_SET_MAIN_SOURCE_PATH  // cppcheck-suppress unknownMacro ; Qt Test's own macro
        int failed = QTest::qExec(&tests, argc, argv);
#ifndef __EMSCRIPTEN__
        // A function named on the command line is one of this file's.
        if (argc == 1) failed += connection_services_tests(argc, argv) + copilot_follow_up_tests(argc, argv);
#endif
        return failed;
    } catch (const std::exception& error) {
        qCritical("assistant UI tests stopped: %s", error.what());
    } catch (...) {
        qCritical("assistant UI tests stopped");
    }
    return 1;
}
#include "assistant_ui_tests.moc"

