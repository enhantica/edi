// SPDX-License-Identifier: BSD-3-Clause
#include "copilot_session.hpp"
#include "assistant_guard_launch.hpp"
#include "assistant_providers.hpp"
#include "engine_setup.hpp"
#include <QPointer>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>
#include <utility>
#if defined(Q_OS_WIN)
#include "../../core/src/windows_sdk.hpp"
#include <tlhelp32.h>
#elif defined(Q_OS_MACOS)
#include <libproc.h>
#endif
#include "assistant_native_tools.hpp"
#include "edi/assistant_limits.hpp"

namespace edi_app {
namespace {

constexpr int readback_ms = 60'000;
constexpr int login_ms = 15 * 60'000;  // a device code lives 15 minutes
constexpr int login_answer_ms = 5 * 60'000;
constexpr int auth_required = -32000;  // ACP: authentication required
constexpr int method_not_found = -32601;
constexpr int process_account_tries = 60;  // 15 s of 250 ms reads of the process's log
constexpr qint64 log_clock_slack_ms = 2000;  // a log's start time may read a little before edi's launch time
// Each prompt is one text block starting with this header, so a message starting with `/` never runs a CLI command.
const QString prompt_header = QStringLiteral("Message from the edi user:");

// The CLI's skill loader (`skill`) stays available: Copilot reads the bundled skills through it (ADR-0108 §6, §7).
const QString skill_tool = QStringLiteral("skill");
const QString web_fetch_tool = QStringLiteral("web_fetch");

QString normalizedHost(QString host) {
    host = host.trimmed().toLower();
    if (host.startsWith(QStringLiteral("https://"))) host = host.mid(8);
    while (host.endsWith(QLatin1Char('/'))) host.chop(1);
    return host.isEmpty() ? QStringLiteral("github.com") : host;
}

// The one child of the lifetime guard `guard`: the runtime itself, whose id the CLI puts in its log's name.
qint64 guardChild(qint64 guard) {
    if (guard <= 0) return 0;
#if defined(Q_OS_LINUX)
    const QDir tasks(QStringLiteral("/proc/%1/task").arg(guard));
    for (const auto& task : tasks.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile children(tasks.filePath(task + QStringLiteral("/children")));
        if (!children.open(QIODevice::ReadOnly)) continue;
        for (const auto& id : children.readAll().split(' '))
            if (const auto pid = id.trimmed().toLongLong(); pid > 0) return pid;
    }
    return 0;
#elif defined(Q_OS_MACOS)
    pid_t pids[16] = {};
    const auto count = proc_listchildpids(static_cast<pid_t>(guard), pids, sizeof(pids));
    return count > 0 ? pids[0] : 0;
#elif defined(Q_OS_WIN)
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    qint64 found = 0;
    for (bool more = Process32FirstW(snapshot, &entry); more && !found; more = Process32NextW(snapshot, &entry))
        if (entry.th32ParentProcessID == DWORD(guard)) found = entry.th32ProcessID;
    CloseHandle(snapshot);
    return found;
#else
    return 0;
#endif
}

QString errorText(const QJsonObject& error) {
    auto message = error.value(QStringLiteral("message")).toString().trimmed();
    const auto data = error.value(QStringLiteral("data"));
    if (data.isString() && !data.toString().trimmed().isEmpty() && data.toString() != message)
        message += (message.isEmpty() ? QString() : QStringLiteral(": ")) + data.toString().trimmed();
    return message;
}

bool writeOwnerOnly(const QString& path, const QByteArray& bytes) {
    constexpr auto owner = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    QFile file(path);
    if (file.exists() && !file.setPermissions(owner)) return false;
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate, owner)) return false;
    const bool written = file.write(bytes) == bytes.size();
    file.close();
    return written && file.error() == QFileDevice::NoError && file.setPermissions(owner);
}

// The MCP stdio entry's env, as an object of strings; an array of {name, value} is taken too.
std::optional<QJsonObject> serverEnvironment(const QJsonValue& value) {
    QJsonObject env;
    if (value.isUndefined() || value.isNull()) return env;
    if (value.isObject()) env = value.toObject();
    else if (value.isArray()) {
        for (const auto& item : value.toArray())
            env.insert(item.toObject().value(QStringLiteral("name")).toString(),
                       item.toObject().value(QStringLiteral("value")));
    } else return std::nullopt;
    for (auto it = env.begin(); it != env.end(); ++it) {
        // The CLI expands `$VAR` in config values and documents no escape, so a `$` would change the value.
        if (it.key().isEmpty() || !it.value().isString() || it.value().toString().contains(QLatin1Char('$')))
            return std::nullopt;
    }
    return env;
}

// Values of a select option, groups flattened.
QJsonArray selectValues(const QJsonObject& option) {
    QJsonArray values;
    for (const auto& entry : option.value(QStringLiteral("options")).toArray()) {
        const auto object = entry.toObject();
        if (object.contains(QStringLiteral("group"))) {
            for (const auto& inner : object.value(QStringLiteral("options")).toArray()) values.append(inner);
        } else values.append(object);
    }
    return values;
}

QJsonObject optionOf(const QJsonArray& configOptions, const QString& category) {
    for (const auto& value : configOptions) {
        const auto option = value.toObject();
        if (option.value(QStringLiteral("category")).toString() == category &&
            option.value(QStringLiteral("type")).toString() == QStringLiteral("select"))
            return option;
    }
    return {};
}

QString stripTerminal(QString text) {
    static const QRegularExpression csi(QStringLiteral("\x1B\\[[0-9;?]*[ -/]*[@-~]"));
    static const QRegularExpression osc(QStringLiteral("\x1B\\][^\x07\x1B]*(\x07|\x1B\\\\)"));
    text.remove(osc);
    text.remove(csi);
    text.remove(QLatin1Char('\r'));
    return text;
}

}  // namespace

CopilotSession::CopilotSession(QString accountsRoot, QObject* parent)
    : AssistantRuntimeSession(parent), accounts_root_(std::move(accountsRoot)) {
    if (accounts_root_.isEmpty()) {
        const auto base = edi_app::app_local_data_location();
        if (!base.isEmpty()) accounts_root_ = base + QStringLiteral("/assistant/accounts");
    }
    if (!accounts_root_.isEmpty()) accounts_root_ = QDir::cleanPath(accounts_root_);
    readback_timer_.setSingleShot(true);
    login_timer_.setSingleShot(true);
    login_answer_timer_.setSingleShot(true);
    connect(&readback_timer_, &QTimer::timeout, this, &CopilotSession::readbackExpired);
    connect(&login_timer_, &QTimer::timeout, this, [this] {
        if (login_) login_->kill();
        endSignIn(false, QStringLiteral("The GitHub sign-in timed out."));
    });
    connect(&login_answer_timer_, &QTimer::timeout, this, [this] { answerSignIn(QStringLiteral("no")); });
    connect(&process_, &AssistantProcess::started, this, [this] {
        // No fs and no terminal: the agent gets no file or command access through edi.
        const QJsonObject capabilities{{"session", QJsonObject{{"notices", QJsonObject{}}}}};
        request(QStringLiteral("initialize"),
                {{"protocolVersion", 1},
                 {"clientCapabilities", capabilities},
                 {"clientInfo", QJsonObject{{"name", "edi"},
                                            {"version", QCoreApplication::applicationVersion()}}}},
                [this](const QJsonObject& result, const QJsonObject& error) {
                    if (!error.isEmpty()) {
                        fail(QStringLiteral("GitHub Copilot did not start: %1").arg(errorText(error)),
                             AssistantProvider::FailureKind::Other);
                        return;
                    }
                    initialized(result);
                });
    });
    connect(&process_, &AssistantProcess::record, this, &CopilotSession::receive);
    connect(&process_, &AssistantProcess::failed, this, &CopilotSession::fail);
}

CopilotSession::~CopilotSession() {
    process_.disconnect(this);
    process_.retire();
    stopQuota();
    if (login_) {
        login_->disconnect(this);
        login_->kill();
        login_->waitForFinished(1000);
    }
}

QStringList CopilotSession::availableTools(const QStringList& expectedTools) {
    QStringList names = expectedTools;
    if (names.isEmpty()) {
        for (const auto& name : assistant_native_tool_names()) names.append(name.toString());
        names.append(QStringLiteral("request_user_input"));
    }
    // Copilot's own page reading is on (edi ADR-0124 §2); GitHub's web search joins once a signed-in session shows the
    // name it is offered under.
    QStringList tools{skill_tool, web_fetch_tool};
    for (const auto& name : names) {
        const auto tool = assistant_provider_tool_name(AssistantProviderId::Copilot, name);
        if (!tool.isEmpty() && !tools.contains(tool)) tools.append(tool);
    }
    return tools;
}

const QStringList& CopilotSession::allowedEnvironment() {
    static const QStringList names{
        // Path, home, user, temporary folder, locale and display.
        QStringLiteral("PATH"), QStringLiteral("HOME"), QStringLiteral("USER"), QStringLiteral("LOGNAME"),
        QStringLiteral("TMPDIR"), QStringLiteral("TMP"), QStringLiteral("TEMP"), QStringLiteral("LANG"),
        QStringLiteral("LANGUAGE"), QStringLiteral("TZ"), QStringLiteral("DISPLAY"), QStringLiteral("WAYLAND_DISPLAY"),
        QStringLiteral("XDG_RUNTIME_DIR"), QStringLiteral("XDG_CACHE_HOME"), QStringLiteral("XDG_CONFIG_HOME"),
        QStringLiteral("XDG_DATA_HOME"),
        // The Linux keychain (libsecret) is reached over the session bus.
        QStringLiteral("DBUS_SESSION_BUS_ADDRESS"),
        // Windows system folders and basics.
        QStringLiteral("USERPROFILE"), QStringLiteral("USERNAME"), QStringLiteral("USERDOMAIN"),
        QStringLiteral("HOMEDRIVE"), QStringLiteral("HOMEPATH"), QStringLiteral("SystemRoot"),
        QStringLiteral("SystemDrive"), QStringLiteral("WINDIR"), QStringLiteral("APPDATA"),
        QStringLiteral("LOCALAPPDATA"), QStringLiteral("ProgramData"), QStringLiteral("ProgramFiles"),
        QStringLiteral("ProgramFiles(x86)"), QStringLiteral("ProgramW6432"), QStringLiteral("COMSPEC"),
        QStringLiteral("PATHEXT"), QStringLiteral("COMPUTERNAME"), QStringLiteral("OS"),
        QStringLiteral("NUMBER_OF_PROCESSORS"), QStringLiteral("PROCESSOR_ARCHITECTURE"),
        // Proxies and certificates.
        QStringLiteral("HTTP_PROXY"), QStringLiteral("HTTPS_PROXY"), QStringLiteral("NO_PROXY"),
        QStringLiteral("ALL_PROXY"), QStringLiteral("http_proxy"), QStringLiteral("https_proxy"),
        QStringLiteral("no_proxy"), QStringLiteral("all_proxy"), QStringLiteral("SSL_CERT_FILE"),
        QStringLiteral("SSL_CERT_DIR"), QStringLiteral("NODE_EXTRA_CA_CERTS")};
    return names;
}

QString CopilotSession::workingFolder(const QString& workspace) {
    // The CLI reads project skills (`.agents/skills`) from its working folder and every folder above it, and edi's
    // staged skills in the workspace are the ones written for ChatGPT; so its folder sits beside the workspace, in the
    // same prepared folder, and holds only AGENTS.md (ADR-0108 §7).
    return QDir(QFileInfo(workspace).absolutePath()).absoluteFilePath(QStringLiteral("copilot"));
}

QStringList CopilotSession::arguments(const QString& workspace, const QStringList& availableTools, const QString& logDir) {
    return {QStringLiteral("--acp"),
            QStringLiteral("--stdio"),
            QStringLiteral("--no-auto-update"),
            QStringLiteral("--disable-builtin-mcps"),
            QStringLiteral("--disable-mcp-server"),
            QStringLiteral("computer-use"),
            // A closed list: shell, file, agent and question tools are not available at all.
            QStringLiteral("--available-tools"),
            availableTools.join(QLatin1Char(',')),
            QStringLiteral("--allow-tool"),
            skill_tool,
            QStringLiteral("--allow-tool"),
            web_fetch_tool,
            // Public pages without a prompt per address, as Claude's page reading; web_fetch keeps its own refusal of
            // local and private addresses.
            QStringLiteral("--allow-all-urls"),
            QStringLiteral("--allow-tool"),
            QStringLiteral("edi"),
            QStringLiteral("--additional-mcp-config"),
            QLatin1Char('@') + QDir(workspace).absoluteFilePath(QStringLiteral(".edi/copilot-mcp.json")),
            // The CLI's own account of its MCP servers and policy, which ACP does not carry (see scanCliLog).
            QStringLiteral("--log-level"),
            QStringLiteral("debug"),
            QStringLiteral("--log-dir"),
            logDir.isEmpty() ? QDir(workspace).absoluteFilePath(QStringLiteral(".edi/copilot-logs")) : logDir};
}

QString CopilotSession::policyBlocksTools() {
    return QStringLiteral("Your GitHub Copilot policy does not allow edi's tools. An organization admin can enable MCP "
                          "servers for Copilot.");
}

bool CopilotSession::scanCliLog() {
    // Lines about MCP servers and the account's Copilot policy go to edi's log; the rest of the CLI's log stays in
    // the workspace. Returns false when the policy blocks third-party MCP servers, so edi's tools never reach the model.
    static const QRegularExpression relevant(
        QStringLiteral("managedSettings|policy|Third-party MCP|blocked|mcp_server_tools_loaded|mcp_server_status|"
                       "\\[(WARNING|ERROR)\\].*(MCP|mcp|edi)|Failed to.*(MCP|mcp)"));
    static const QRegularExpression blocked(
        QStringLiteral("Third-party MCP servers are disabled|MCP servers? (was|were) blocked by policy"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression processAccount(
        QStringLiteral("\\[managedSettings\\] self-fetch (?:starting for account|complete for) https://([A-Za-z0-9.-]+)/"
                       "([A-Za-z0-9][A-Za-z0-9-]{0,38})(?![A-Za-z0-9-])"));
    // A GitHub token never belongs in edi's log, whatever a CLI line holds.
    static const QRegularExpression token(QStringLiteral("\\b(gh[opsu]|github_pat)_[A-Za-z0-9_]+"));
    const QDir logs(launch_log_dir_);
    // The runtime is the guard's one child; its id names the log the CLI writes (process-<start ms>-<pid>.log).
    if (runtime_pid_ <= 0) runtime_pid_ = guardChild(process_.processId());
    int copied = 0;
    // The CLI names each log process-<start time in ms>-<pid>.log; only a log this launch's process started counts.
    static const QRegularExpression logName(QStringLiteral("^process-(\\d+)-(\\d+)\\.log$"));
    for (const auto& name : logs.entryList({QStringLiteral("process-*.log")}, QDir::Files, QDir::Time | QDir::Reversed)) {
        const auto named = logName.match(name);
        if (!named.hasMatch() || named.captured(1).toLongLong() < launch_started_ms_ - log_clock_slack_ms ||
            runtime_pid_ <= 0 || named.captured(2).toLongLong() != runtime_pid_)
            continue;
        QFile file(logs.filePath(name));
        if (!file.open(QIODevice::ReadOnly)) continue;
        auto& offset = cli_log_offsets_[name];
        if (file.size() < offset) offset = 0;
        file.seek(offset);
        const auto chunk = file.read(qint64{4} * 1024 * 1024);
        const auto end = chunk.lastIndexOf('\n');
        if (end < 0) continue;
        offset += end + 1;
        for (const auto& raw : chunk.left(end).split('\n')) {
            auto line = QString::fromUtf8(raw).trimmed();
            // The process names the account it signed in with as it fetches that account's managed settings:
            // "[managedSettings] self-fetch starting for account https://github.com/<login>" (CLI 1.0.116).
            if (const auto own = processAccount.match(line); own.hasMatch()) {
                const auto account = own.captured(1).toLower() + QLatin1Char('/') + own.captured(2);
                if (!process_accounts_.contains(account, Qt::CaseInsensitive)) process_accounts_.append(account);
            }
            if (line.contains(QLatin1StringView("load gate")) || line.contains(QLatin1StringView("[rust:otel]")) ||
                !relevant.match(line).hasMatch())
                continue;
            line.replace(token, QStringLiteral("[token]"));
            if (blocked.match(line).hasMatch()) cli_mcp_blocked_ = true;
            if (copied++ < 40) qInfo().noquote() << "copilot log:" << line.left(400);
        }
    }
    return !cli_mcp_blocked_;
}

std::optional<QProcessEnvironment> CopilotSession::environment(const AssistantRuntimeLaunch& launch,
                                                               QString* explanation) {
    const auto deny = [explanation](const QString& text) {
        if (explanation) *explanation = text;
        return std::optional<QProcessEnvironment>{};
    };
    const auto home = launch.account.home;
    if (home.isEmpty() || !QFileInfo(home).isAbsolute() || !QFileInfo(home).isDir())
        return deny(QStringLiteral("The GitHub Copilot account folder is missing."));
    // An empty folder edi owns, so the CLI finds no GitHub CLI login to fall back on.
    const auto emptyGh = QDir::cleanPath(QFileInfo(home).absolutePath() + QStringLiteral("/.empty-gh"));
    if (!QDir().mkpath(emptyGh))
        return deny(QStringLiteral("The folder edi keeps empty for the GitHub CLI could not be created."));
    QFile::setPermissions(emptyGh, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    if (!QDir(emptyGh).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
        return deny(QStringLiteral("The folder edi keeps empty for the GitHub CLI is not empty: %1").arg(emptyGh));

    QProcessEnvironment env;
    for (const auto& name : allowedEnvironment()) {
        if (launch.environment.contains(name)) env.insert(name, launch.environment.value(name));
    }
    for (const auto& name : launch.environment.keys()) {
        if (name.startsWith(QStringLiteral("LC_"))) env.insert(name, launch.environment.value(name));
    }
    env.insert(QStringLiteral("COPILOT_HOME"), home);
    env.insert(QStringLiteral("COPILOT_AUTO_UPDATE"), QStringLiteral("false"));
    if (!launch.skillsDir.isEmpty()) env.insert(QStringLiteral("COPILOT_SKILLS_DIRS"), launch.skillsDir);
    // The CLI moves a tool result above 20 KiB to a file the model cannot open; edi's results stay under this.
    env.insert(QStringLiteral("COPILOT_LARGE_OUTPUT_THRESHOLD_BYTES"),
               QString::number(edi::assistant::Limits::context_bytes));
    env.insert(QStringLiteral("GH_CONFIG_DIR"), emptyGh);
    return env;
}

bool CopilotSession::start(const AssistantRuntimeLaunch& launch) {
    retire();
    has_failed_ = false;
    launch_ = launch;
    const auto deny = [this](const QString& text) {
        fail(text, AssistantProvider::FailureKind::Other);
        return false;
    };
    if (launch.executable.isEmpty()) return deny(QStringLiteral("GitHub Copilot is not installed."));
    if (launch.guard.isEmpty()) return deny(QStringLiteral("The assistant lifetime guard is unavailable."));
    if (launch.workspace.isEmpty() || !QFileInfo(launch.workspace).isDir())
        return deny(QStringLiteral("The assistant workspace is missing."));
    QString explanation;
    const auto env = environment(launch, &explanation);
    if (!env) return deny(explanation);

    const auto ediDir = QDir(launch.workspace).absoluteFilePath(QStringLiteral(".edi"));
    if (!QDir().mkpath(ediDir)) return deny(QStringLiteral("The assistant workspace could not be prepared."));
    QFile::setPermissions(ediDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    const auto serverEnv = serverEnvironment(launch.toolServer.value(QStringLiteral("env")));
    const auto command = launch.toolServer.value(QStringLiteral("command")).toString();
    if (command.isEmpty() || !serverEnv || !launch.toolServer.value(QStringLiteral("args")).isArray())
        return deny(QStringLiteral("edi's tool server could not be described to GitHub Copilot."));
    QJsonObject server{{"type", "local"},
                       {"command", command},
                       {"args", launch.toolServer.value(QStringLiteral("args"))},
                       {"env", *serverEnv},
                       {"tools", QJsonArray{"*"}},
                       // Always loaded, never behind the CLI's tool search, and from live discovery.
                       {"deferTools", "never"},
                       {"disableToolCache", true}};
    if (launch.toolTimeoutMs > 0) server.insert(QStringLiteral("timeout"), double(launch.toolTimeoutMs));
    const QJsonObject config{{"mcpServers", QJsonObject{{"edi", server}}}};
    if (!writeOwnerOnly(QDir(ediDir).absoluteFilePath(QStringLiteral("copilot-mcp.json")),
                        QJsonDocument(config).toJson(QJsonDocument::Compact)))
        return deny(QStringLiteral("The tool configuration for GitHub Copilot could not be written."));
    // AGENTS.md is the CLI's custom instructions file in the working folder.
    const auto folder = workingFolder(launch.workspace);
    if (!QDir().mkpath(folder)) return deny(QStringLiteral("The assistant workspace could not be prepared."));
    if (!writeOwnerOnly(QDir(folder).absoluteFilePath(QStringLiteral("AGENTS.md")),
                        launch.instructions.toUtf8()))
        return deny(QStringLiteral("The assistant instructions could not be written."));

    // Each launch logs into a folder of its own, new and never reused, so a retiring process (which keeps its own
    // folder) can never write where this one is read (checkIdentity). Earlier launches' folders go when they can.
    const QDir logs(QDir(ediDir).absoluteFilePath(QStringLiteral("copilot-logs")));
    for (const auto& earlier : logs.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) QDir(logs.filePath(earlier)).removeRecursively();
    launch_log_dir_ = logs.filePath(QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (QFileInfo::exists(launch_log_dir_) || !QDir().mkpath(launch_log_dir_))
        return deny(QStringLiteral("GitHub Copilot's log folder could not be prepared."));
    launch_started_ms_ = QDateTime::currentMSecsSinceEpoch();
    runtime_pid_ = 0;
    cli_log_offsets_.clear();
    cli_mcp_blocked_ = false;
    process_accounts_.clear();
    readback_timer_.start(readback_ms);
    available_tools_ = availableTools(launch.expectedTools);
    if (!process_.start(launch.guard, launch.executable, arguments(launch.workspace, available_tools_, launch_log_dir_),
                        folder, *env)) {
        readback_timer_.stop();
        return deny(QStringLiteral("GitHub Copilot could not be started."));
    }
    return true;
}

void CopilotSession::stopQuota() {
    auto helpers = auth_readers_;
    auth_readers_.clear();
    helpers.append(quota_);
    for (const auto& helper : helpers) {
        if (!helper) continue;
        helper->disconnect(this);
        helper->kill();
        helper->waitForFinished(1000);
        helper->deleteLater();
    }
}

void CopilotSession::retire() {
    process_.retire();
    stopQuota();
    readback_timer_.stop();
    pending_.clear();
    threads_.clear();
    notices_.clear();
    ready_ = can_load_ = can_logout_ = false;
    probe_.clear();
    probe_listed_ = checking_start_ = false;
    commands_.clear();
    identity_text_.clear();
    probe_options_ = {};
    listed_options_ = {};
    model_efforts_.clear();
    model_default_efforts_.clear();
    complete_model_ids_.clear();
    models_emitted_ = false;
    quota_read_at_ = 0;
    quota_reported_ = false;
}

quint64 CopilotSession::generation() const noexcept { return process_.generation(); }

// JSON-RPC ---------------------------------------------------------------------------------------------------------

bool CopilotSession::request(const QString& method, const QJsonObject& params, Reply reply) {
    const auto id = ++next_id_;
    pending_.insert(id, std::move(reply));
    if (!process_.write({{"jsonrpc", "2.0"}, {"id", double(id)}, {"method", method}, {"params", params}})) {
        pending_.remove(id);
        fail(QStringLiteral("GitHub Copilot could not be reached."), AssistantProvider::FailureKind::Other);
        return false;
    }
    return true;
}

bool CopilotSession::notify(const QString& method, const QJsonObject& params) {
    return process_.write({{"jsonrpc", "2.0"}, {"method", method}, {"params", params}});
}

void CopilotSession::answer(const QJsonValue& id, const QJsonObject& result) {
    process_.write({{"jsonrpc", "2.0"}, {"id", id}, {"result", result}});
}

void CopilotSession::receive(const QJsonObject& record) {
    const auto method = record.value(QStringLiteral("method"));
    const auto id = record.value(QStringLiteral("id"));
    if (method.isString()) {
        const auto params = record.value(QStringLiteral("params")).toObject();
        if (id.isUndefined() || id.isNull()) {
            if (method.toString() == QStringLiteral("session/update")) sessionUpdate(params);
        } else serverRequest(id, method.toString(), params);
        return;
    }
    if (!id.isDouble()) return;
    const auto it = pending_.find(qint64(id.toDouble()));
    if (it == pending_.end()) return;
    const auto reply = std::move(it.value());
    pending_.erase(it);
    const auto error = record.value(QStringLiteral("error"));
    if (error.isObject()) reply({}, error.toObject().isEmpty() ? QJsonObject{{"message", ""}} : error.toObject());
    else reply(record.value(QStringLiteral("result")).toObject(), {});
}

void CopilotSession::serverRequest(const QJsonValue& id, const QString& method, const QJsonObject& params) {
    if (method == QStringLiteral("session/request_permission")) {
        // Never a JSON-RPC error: reject this once, or report the turn cancelled while Stop runs. Each request is
        // logged: a tool of edi's that asks shows the CLI did not take `--allow-tool edi` for it.
        const auto asked = params.value(QStringLiteral("toolCall")).toObject();
        qInfo().noquote() << "copilot: declined a permission request; title" << asked.value(QStringLiteral("title")).toString().left(80)
                          << "kind" << asked.value(QStringLiteral("kind")).toString();
        const auto it = threads_.constFind(params.value(QStringLiteral("sessionId")).toString());
        QString reject;
        for (const auto* kind : {"reject_once", "reject_always"}) {
            for (const auto& value : params.value(QStringLiteral("options")).toArray()) {
                const auto option = value.toObject();
                if (option.value(QStringLiteral("kind")).toString() == QLatin1String(kind)) {
                    reject = option.value(QStringLiteral("optionId")).toString();
                    break;
                }
            }
            if (!reject.isEmpty()) break;
        }
        if ((it != threads_.constEnd() && it->cancelling) || reject.isEmpty())
            answer(id, {{"outcome", QJsonObject{{"outcome", "cancelled"}}}});
        else
            answer(id, {{"outcome", QJsonObject{{"outcome", "selected"}, {"optionId", reject}}}});
        return;
    }
    if (method == QStringLiteral("elicitation/create")) {
        answer(id, {{"action", "decline"}});
        return;
    }
    process_.write({{"jsonrpc", "2.0"},
                    {"id", id},
                    {"error", QJsonObject{{"code", method_not_found}, {"message", "Method not found"}}}});
}

void CopilotSession::fail(const QString& explanation, AssistantProvider::FailureKind kind) {
    const auto generation = process_.generation();
    if (has_failed_ && failed_generation_ == generation) return;
    has_failed_ = true;
    failed_generation_ = generation;
    retire();
    emit failed(explanation, kind);
}

QString CopilotSession::withNotices(const QString& message) {
    auto lines = notices_;
    notices_.clear();
    if (!message.isEmpty()) lines.prepend(message);
    return lines.join(QLatin1Char('\n'));
}

void CopilotSession::refuse(const QJsonObject& error, const QString& fallback) {
    const bool signedOut = error.value(QStringLiteral("code")).toInt() == auth_required;
    auto reason = signedOut ? QStringLiteral("This GitHub account is signed out.") : errorText(error);
    if (reason.isEmpty()) reason = fallback;
    emit accountRefused(withNotices(reason), signedOut);
}

// Start and readbacks --------------------------------------------------------------------------------------------

void CopilotSession::initialized(const QJsonObject& result) {
    if (result.value(QStringLiteral("protocolVersion")).toInt() != 1) {
        fail(QStringLiteral("This GitHub Copilot release speaks another protocol version."),
             AssistantProvider::FailureKind::Other);
        return;
    }
    const auto capabilities = result.value(QStringLiteral("agentCapabilities")).toObject();
    can_load_ = capabilities.value(QStringLiteral("loadSession")).toBool();
    can_logout_ = capabilities.value(QStringLiteral("auth")).toObject().value(QStringLiteral("logout")).isObject();
    // ACP reports skills only per session (`available_commands_update`), so the readback opens one session.
    request(QStringLiteral("session/new"), {{"cwd", workingFolder(launch_.workspace)}, {"mcpServers", QJsonArray{}}},
            [this](const QJsonObject& reply, const QJsonObject& error) {
                if (!error.isEmpty()) {
                    const auto generation = process_.generation();
                    refuse(error, QStringLiteral("GitHub Copilot refused to open a session."));
                    if (process_.generation() == generation) retire();
                    return;
                }
                probeOpened(reply);
            });
}

void CopilotSession::probeOpened(const QJsonObject& result) {
    probe_ = result.value(QStringLiteral("sessionId")).toString();
    if (probe_.isEmpty()) {
        fail(QStringLiteral("GitHub Copilot opened a session without an id."), AssistantProvider::FailureKind::Other);
        return;
    }
    probe_options_ = result.value(QStringLiteral("configOptions")).toArray();
    checkSkills();
}

void CopilotSession::checkSkills() {
    if (ready_ || probe_.isEmpty() || checking_start_ || !probe_listed_) return;
    for (const auto& skill : launch_.skills) {
        if (!commands_.contains(skill)) return;  // a later update may still bring it
    }
    checking_start_ = true;
    checkIdentity(probe_, [this](const QString& login) { finishStart(login); });
}

CopilotSession::User CopilotSession::parseUser(const QString& text) {
    // `/user show` prints the signed-in account in a format the CLI does not document; these patterns read the
    // login, the hosts it names and a signed-out answer, and anything they cannot read counts as unreadable.
    static const QRegularExpression hostPattern(
        QStringLiteral("\\b((?:[a-z0-9-]+\\.)*ghe\\.com|github\\.com)\\b"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression loginPattern(
        QStringLiteral("(?:\\b(?:as|user(?:name)?:|login:|account:)\\s+@?|(?<![\\w.])@)"
                       "([A-Za-z0-9][A-Za-z0-9-]{0,38})\\b"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression signedOutPattern(
        QStringLiteral("\\bnot (?:currently )?(?:signed|logged) in\\b|"
                       "\\bno (?:signed-in |logged-in )?(?:users?|accounts?)\\b|"
                       "\\b(?:signed|logged) out\\b"),
        QRegularExpression::CaseInsensitiveOption);
    User user;
    for (auto it = hostPattern.globalMatch(text); it.hasNext();) {
        const auto host = it.next().captured(1).toLower();
        if (!user.hosts.contains(host)) user.hosts.append(host);
    }
    user.signedOut = signedOutPattern.match(text).hasMatch();
    if (!user.signedOut) {
        if (const auto match = loginPattern.match(text); match.hasMatch()) user.login = match.captured(1);
    }
    return user;
}

void CopilotSession::runCommand(const QString& session, const QString& command,
                                const std::function<void(const QJsonObject&, const QString&)>& done) {
    identity_text_.insert(session, {});
    request(QStringLiteral("session/prompt"),
            {{"sessionId", session}, {"prompt", QJsonArray{QJsonObject{{"type", "text"}, {"text", command}}}}},
            // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the lambda; the analyzer does not follow libc++'s release of it
            [this, session, done](const QJsonObject&, const QJsonObject& error) {
                const auto text = identity_text_.take(session).join(QString());
                done(error, text);
            });
}

// Whether the conversation's own process named one account, and it is `login` on `expected`; `refused` hears why not.
static bool processUsesAccount(const QStringList& accounts, const QString& expected, const QString& login,
                               const std::function<void(const QString&, bool)>& refused) {
    if (accounts.isEmpty()) {
        refused(QStringLiteral("GitHub Copilot did not report which account this conversation uses."), false);
        return false;
    }
    if (accounts.size() > 1) {
        refused(QStringLiteral("GitHub Copilot reported more than one account for this conversation: %1.")
                    .arg(accounts.join(QStringLiteral(", "))),
                false);
        return false;
    }
    const auto own = accounts.constFirst();
    const auto slash = own.indexOf(QLatin1Char('/'));
    const auto ownHost = normalizedHost(own.left(slash));
    const auto ownLogin = own.mid(slash + 1);
    if (ownHost != expected || ownLogin.compare(login, Qt::CaseInsensitive) != 0) {
        refused(QStringLiteral("This GitHub Copilot conversation uses %1 on %2, not %3 on %4.")
                    .arg(ownLogin, ownHost, login, expected),
                false);
        return false;
    }
    return true;
}

// The login the auth status names when it is the account's on `expected`; empty once `refused` heard why not.
static QString provenLogin(const QJsonObject& status, const QString& expected, const QString& email,
                           const QString& shown, const std::function<void(const QString&, bool)>& refused) {
    if (status.isEmpty()) {
        refused(QStringLiteral("GitHub Copilot did not report which account is signed in."), false);
        return {};
    }
    if (!status.value(QStringLiteral("isAuthenticated")).toBool()) {
        refused(QStringLiteral("This GitHub account is signed out."), true);
        return {};
    }
    const auto login = status.value(QStringLiteral("login")).toString().trimmed();
    auto rawHost = status.value(QStringLiteral("host")).toString().trimmed().toLower();
    if (rawHost.startsWith(QStringLiteral("https://"))) rawHost = rawHost.mid(8);
    while (rawHost.endsWith(QLatin1Char('/'))) rawHost.chop(1);
    if (login.isEmpty() || rawHost.isEmpty()) {
        refused(QStringLiteral("GitHub Copilot did not report which account is signed in."), false);
        return {};
    }
    const auto host = normalizedHost(rawHost);
    if (host != expected) {
        refused(QStringLiteral("GitHub Copilot is signed in to %1, not %2.").arg(host, expected), false);
        return {};
    }
    // The account's login, or for a first sign-in the one its sign-in or `/user show` named: never whichever
    // login the auth status happens to report.
    const auto wanted = email.isEmpty() ? shown : email;
    if (wanted.isEmpty()) {
        refused(QStringLiteral("GitHub Copilot did not say which account signed in."), false);
        return {};
    }
    if (wanted.compare(login, Qt::CaseInsensitive) != 0) {
        refused(QStringLiteral("GitHub Copilot is signed in as %1, not %2.").arg(login, wanted), false);
        return {};
    }
    return login;
}

QString CopilotSession::shownLogin(const QJsonObject& error, const QString& text, const QString& expected,
                                   const QString& email,
                                   const std::function<void(const QString&, bool)>& refused) {
    if (!error.isEmpty()) {
        const bool signedOut = error.value(QStringLiteral("code")).toInt() == auth_required;
        const auto message = errorText(error);
        const auto fallback = QStringLiteral("GitHub Copilot did not report the signed-in account.");
        refused(signedOut || message.isEmpty() ? fallback : message, signedOut);
        return {};
    }
    const auto user = parseUser(text);
    if (user.signedOut) {
        refused(QStringLiteral("This GitHub account is signed out."), true);
        return {};
    }
    if (user.login.isEmpty()) {
        refused(QStringLiteral("GitHub Copilot did not report which account is signed in."), false);
        return {};
    }
    // A reply naming another host, or several, is not this account's; the host itself is proven by the auth status.
    if (!user.hosts.isEmpty() && user.hosts != QStringList{expected}) {
        refused(QStringLiteral("GitHub Copilot is signed in to %1, not %2.")
                    .arg(user.hosts.join(QStringLiteral(", ")), expected),
                false);
        return {};
    }
    if (!email.isEmpty() && email.compare(user.login, Qt::CaseInsensitive) != 0) {
        refused(QStringLiteral("GitHub Copilot is signed in as %1, not %2.").arg(user.login, email), false);
        return {};
    }
    return user.login;
}

// Whether `email` can be compared with what the CLI reports; `refused` hears why not.
static bool loginCanBeChecked(const QString& email, bool signedIn,
                              const std::function<void(const QString&, bool)>& refused) {
    // An account without a login has never signed in through edi: the CLI may be using a login of the user's own
    // from the system keychain, so it signs in first (the device code and GitHub's page), never connecting silently.
    if (email.isEmpty() && !signedIn) {
        refused(QStringLiteral("Sign in to GitHub to use this account."), true);
        return false;
    }
    static const QRegularExpression loginShape(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9-]{0,38}$"));
    if (!email.isEmpty() && !loginShape.match(email).hasMatch()) {
        refused(QStringLiteral("The saved GitHub login is not valid: %1").arg(email), false);
        return false;
    }
    return true;
}

void CopilotSession::checkIdentity(const QString& session, const std::function<void(const QString&)>& pass,
                                   std::function<void(const QString&, bool)> refused) {
    // The login lives in the system keychain and the home does not choose it, so an account's login comes from edi's
    // own sign-in in its home. The CLI's account command, when ACP offers it, selects that login in the session that
    // takes the input; the CLI's own auth status, read in the same home and environment, must then name that login and
    // the account's host together (ADR-0108 §5). Anything less refuses.
    if (!refused) {
        refused = [this](const QString& reason, bool signedOut) {
            const auto generation = process_.generation();
            emit accountRefused(withNotices(reason), signedOut);
            if (process_.generation() == generation) retire();
        };
    }
    const auto expected = normalizedHost(launch_.account.host);
    // The account's login: the saved one, or the one edi's own sign-in in this home just named.
    const auto email = launch_.account.email.isEmpty() ? signed_in_login_ : launch_.account.email;
    if (!loginCanBeChecked(email, signed_in_, refused)) return;
    const auto generation = process_.generation();
    // The CLI's auth status: the active login and the host it signs in to, both required and both the account's.
    const auto prove = [this, pass, refused, expected, email, generation](const QString& shown) {
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the lambda; the analyzer does not follow libc++'s release of it
        readAuthStatus([this, pass, refused, expected, email, shown, generation](const QJsonObject& status) {
            if (process_.generation() != generation) return;
            const auto login = provenLogin(status, expected, email, shown, refused);
            if (login.isEmpty()) return;
            // The auth status is another process's; the conversation's own process must name the same account.
            awaitProcessAccount(0, [this, pass, refused, expected, login, generation] {
                if (process_.generation() != generation) return;
                if (!processUsesAccount(process_accounts_, expected, login, refused)) return;
                pass(login);
            });
        });
    };
    if (!commands_.contains(QStringLiteral("user"))) {
        prove({});
        return;
    }
    const auto compare = [refused, prove, expected, email](const QJsonObject& error, const QString& text) {
        const auto login = shownLogin(error, text, expected, email, refused);
        if (login.isEmpty()) return;
        prove(login);
    };
    const auto show = [this, session, compare] { runCommand(session, QStringLiteral("/user show"), compare); };
    // The sign-in finished without naming its login: the readback names it.
    if (email.isEmpty()) {
        show();
        return;
    }
    runCommand(session, QStringLiteral("/user switch ") + email,
               [refused, show, email](const QJsonObject& error, const QString&) {
                   if (!error.isEmpty()) {
                       const auto message = errorText(error);
                       refused(message.isEmpty()
                                   ? QStringLiteral("GitHub Copilot could not switch to %1.").arg(email)
                                   : message,
                               error.value(QStringLiteral("code")).toInt() == auth_required);
                       return;
                   }
                   show();
               });
}

void CopilotSession::awaitProcessAccount(int tries, const std::function<void()>& done) {
    // The process logs its account shortly after it starts; read its log again for a few seconds before giving up.
    scanCliLog();
    if (!process_accounts_.isEmpty() || tries >= process_account_tries) {
        done();
        return;
    }
    const auto generation = process_.generation();
    QTimer::singleShot(250, this, [this, tries, done, generation] {
        if (process_.generation() == generation) awaitProcessAccount(tries + 1, done);
    });
}

void CopilotSession::readAuthStatus(const std::function<void(const QJsonObject&)>& done) {
    // The CLI's server mode answers `auth.getStatus` for the account's home and environment (the same ones the ACP
    // process runs with): whether it is signed in, the login and the host. The reply carries no token.
    const auto env = environment(launch_, nullptr);
    if (launch_.executable.isEmpty() || !env) {
        done({});
        return;
    }
    auto* process = new QProcess(this);
    auth_readers_.append(process);
    try {
        // In the conversation process's own working folder, home and environment.
        const auto folder = workingFolder(launch_.workspace);
        assistant_guard_prepare(*process, launch_.guard, launch_.executable,
                                {QStringLiteral("--headless"), QStringLiteral("--stdio"), QStringLiteral("--no-auto-update"),
                                 QStringLiteral("--disable-builtin-mcps")},
                                QFileInfo(folder).isDir() ? folder : launch_.account.home, &*env);
    } catch (...) {
        auth_readers_.removeAll(process);
        process->deleteLater();
        done({});
        return;
    }
    auto* timer = new QTimer(process);
    timer->setSingleShot(true);
    // Answered once: the reply, an exit or the deadline, whichever comes first.
    const auto finish = [this, process, timer, done](const QJsonObject& status) {
        if (!auth_readers_.contains(process)) return;
        auth_readers_.removeAll(process);
        timer->stop();
        process->disconnect(this);
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
        if (process->state() == QProcess::NotRunning) process->deleteLater();
        else process->kill();
        done(status);
    };
    connect(process, &QProcess::started, process, [process] {
        const auto body = QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "auth.getStatus"},
                                                    {"params", QJsonObject{}}}).toJson(QJsonDocument::Compact);
        process->write("Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
    });
    connect(process, &QProcess::readyReadStandardOutput, this, [process, finish] {
        auto buffer = process->property("ediBuffer").toByteArray() + process->readAllStandardOutput();
        while (true) {
            const auto end = buffer.indexOf("\r\n\r\n");
            if (end < 0) break;
            qsizetype length = -1;
            for (const auto& line : buffer.left(end).split('\n'))
                if (line.trimmed().toLower().startsWith("content-length:")) length = line.mid(line.indexOf(':') + 1).trimmed().toLongLong();
            if (length < 0 || buffer.size() < end + 4 + length) break;
            const auto message = QJsonDocument::fromJson(buffer.mid(end + 4, length)).object();
            buffer.remove(0, end + 4 + length);
            if (message.value(QStringLiteral("id")).toInt() != 1) continue;
            if (!message.value(QStringLiteral("error")).isUndefined())
                qInfo().noquote() << "copilot: the auth status could not be read:"
                                  << message.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString().left(200);
            finish(message.value(QStringLiteral("result")).toObject());
            return;
        }
        process->setProperty("ediBuffer", buffer);
    });
    connect(process, &QProcess::finished, this, [finish] { finish({}); });
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) finish({});
    });
    connect(timer, &QTimer::timeout, this, [finish] { finish({}); });
    timer->start(20000);
    process->start();
}

void CopilotSession::finishStart(const QString& login) {
    ready_ = true;
    readback_timer_.stop();
    const auto generation = process_.generation();
    // The models are reported once the server mode's model list has added every model's efforts (readQuota), so the
    // catalogue edi reads once already has them; without that list, at the helper's end.
    listed_options_ = probe_options_;
    models_emitted_ = false;
    const bool distinguishable = commands_.contains(QStringLiteral("user"));
    // ACP lists no tools; edi's tool server reports what the runtime listed through it, and the CLI's log says whether
    // its policy lets them reach the model.
    if (!scanCliLog()) {
        fail(policyBlocksTools(), AssistantProvider::FailureKind::Other);
        return;
    }
    readQuota();
    if (process_.generation() != generation) return;
    if (!quota_) emitModels(listed_options_);
    if (process_.generation() != generation) return;
    emit ready(QJsonObject{{"email", login},
                           {"plan", ""},
                           {"host", normalizedHost(launch_.account.host)},
                           {"login", login},
                           {"accountsDistinguishable", distinguishable},
                           {"identityProven", !login.isEmpty()}},
               QStringList{}, launch_.skills);
}

void CopilotSession::readQuota() {
    // ACP carries no quota, but the same CLI's server mode answers `account.getQuota` for the signed-in account, in the
    // account's own home and environment; the reply holds quota figures only, never a token.
    const auto now = QDateTime::currentMSecsSinceEpoch();
    if (quota_ || !ready_ || launch_.executable.isEmpty() || (quota_read_at_ > 0 && now - quota_read_at_ < 60000)) return;
    const auto env = environment(launch_, nullptr);
    if (!env) return;
    quota_read_at_ = now;
    auto* process = new QProcess(this);
    quota_ = process;
    // Under edi's lifetime guard, as the session's own process: it ends with edi even if edi is killed.
    try {
        assistant_guard_prepare(*process, launch_.guard, launch_.executable,
                                {QStringLiteral("--headless"), QStringLiteral("--stdio"), QStringLiteral("--no-auto-update"),
                                 QStringLiteral("--disable-builtin-mcps")},
                                launch_.account.home, &*env);
    } catch (...) {
        quota_ = nullptr;
        process->deleteLater();
        return;
    }
    auto* timer = new QTimer(process);
    timer->setSingleShot(true);
    const auto unsupported = [this] {
        if (quota_reported_) return;
        quota_reported_ = true;
        emit usageChanged({{QStringLiteral("available"), false}, {QStringLiteral("unsupported"), true},
                           {QStringLiteral("stale"), false}, {QStringLiteral("buckets"), QJsonArray{}}});
    };
    const auto finish = [this, process, timer] {
        if (!models_emitted_ && ready_) emitModels(listed_options_);
        timer->stop();
        process->disconnect();
        // Deleted once it has exited: Qt warns when a running process is destroyed.
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
        if (process->state() == QProcess::NotRunning) process->deleteLater();
        else process->kill();
    };
    // `models.list` names every model's effort levels, which ACP reports for the current model only.
    connect(process, &QProcess::started, process, [process] {
        for (const auto& [id, method] : {std::pair{1, "account.getQuota"}, std::pair{2, "models.list"}}) {
            const auto body = QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"method", method},
                                                        {"params", QJsonObject{}}}).toJson(QJsonDocument::Compact);
            process->write("Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        }
    });
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process, finish, unsupported] {
        auto buffer = process->property("ediBuffer").toByteArray() + process->readAllStandardOutput();
        while (true) {
            const auto end = buffer.indexOf("\r\n\r\n");
            if (end < 0) break;
            qsizetype length = -1;
            for (const auto& line : buffer.left(end).split('\n'))
                if (line.trimmed().toLower().startsWith("content-length:")) length = line.mid(line.indexOf(':') + 1).trimmed().toLongLong();
            if (length < 0 || buffer.size() < end + 4 + length) break;
            const auto message = QJsonDocument::fromJson(buffer.mid(end + 4, length)).object();
            buffer.remove(0, end + 4 + length);
            const auto replyId = message.value(QStringLiteral("id")).toInt();
            if (replyId == 2) {
                readModelEfforts(message.value(QStringLiteral("result")).toObject().value(QStringLiteral("models")).toArray());
                process->setProperty("ediModels", true);
                if (process->property("ediQuota").toBool()) {
                    finish();
                    return;
                }
                continue;
            }
            if (replyId != 1) continue;
            const auto premium = message.value(QStringLiteral("result")).toObject().value(QStringLiteral("quotaSnapshots"))
                                     .toObject().value(QStringLiteral("premium_interactions")).toObject();
            const auto remaining = premium.value(QStringLiteral("remainingPercentage"));
            if (premium.isEmpty() || premium.value(QStringLiteral("isUnlimitedEntitlement")).toBool() || !remaining.isDouble()) {
                if (!message.value(QStringLiteral("error")).isUndefined())
                    qInfo().noquote() << "copilot: the plan's quota could not be read:"
                                      << message.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString().left(200);
                unsupported();
            } else {
                QJsonObject bucket{{QStringLiteral("window"), QStringLiteral("plan")},
                                   {QStringLiteral("usedPercent"), qBound(0, qRound(100.0 - remaining.toDouble()), 100)}};
                const auto resets = QDateTime::fromString(premium.value(QStringLiteral("resetDate")).toString(), Qt::ISODateWithMs);
                if (resets.isValid()) bucket.insert(QStringLiteral("resetsAt"), resets.toSecsSinceEpoch());
                quota_reported_ = true;
                qInfo().noquote() << "copilot: plan" << bucket.value(QStringLiteral("usedPercent")).toInt() << "% used";
                emit usageChanged({{QStringLiteral("available"), true}, {QStringLiteral("stale"), false},
                                   {QStringLiteral("buckets"), QJsonArray{bucket}},
                                   {QStringLiteral("observedAt"), QDateTime::currentSecsSinceEpoch()}});
            }
            process->setProperty("ediQuota", true);
            if (process->property("ediModels").toBool()) {
                finish();
                return;
            }
        }
        process->setProperty("ediBuffer", buffer);
    });
    connect(process, &QProcess::finished, this, [finish, unsupported] { unsupported(); finish(); });
    connect(process, &QProcess::errorOccurred, this, [finish, unsupported](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        unsupported();
        finish();
    });
    connect(timer, &QTimer::timeout, this, [finish, unsupported] { unsupported(); finish(); });
    timer->start(20000);
    process->start();
}

void CopilotSession::readbackExpired() {
    if (ready_) return;
    QStringList missing;
    for (const auto& skill : launch_.skills) {
        if (!commands_.contains(skill)) missing.append(skill);
    }
    if (!probe_.isEmpty() && !missing.isEmpty())
        fail(QStringLiteral("GitHub Copilot did not load edi's skills: %1.").arg(missing.join(QStringLiteral(", "))),
             AssistantProvider::FailureKind::OperationDeadline);
    else
        fail(QStringLiteral("GitHub Copilot did not answer in time."),
             AssistantProvider::FailureKind::OperationDeadline);
}

// Threads --------------------------------------------------------------------------------------------------------

void CopilotSession::readModelEfforts(const QJsonArray& models) {
    // ACP's own answer stays for the current model: it is the one that sets the effort.
    const auto current = optionOf(listed_options_, QStringLiteral("model")).value(QStringLiteral("currentValue")).toString();
    if (models.isEmpty()) return;
    QHash<QString, QString> defaults;
    QHash<QString, QJsonArray> efforts_by_model;
    int offered = 0;
    for (const auto& value : models) {
        const auto model = value.toObject();
        const auto id = model.value(QStringLiteral("id")).toString();
        const auto levels = model.value(QStringLiteral("supportedReasoningEfforts"));
        if (id.isEmpty() || (!levels.isUndefined() && !levels.isArray())) return;
        const auto efforts = levels.toArray();
        if (std::any_of(efforts.cbegin(), efforts.cend(), [](const auto& level) {
            return !level.isString() || level.toString().isEmpty();
        })) return;
        if (!efforts.isEmpty()) ++offered;
        defaults.insert(id, model.value(QStringLiteral("defaultReasoningEffort")).toString());
        if (id != current) efforts_by_model.insert(id, efforts);
    }
    model_default_efforts_ = std::move(defaults);
    model_efforts_ = std::move(efforts_by_model);
    qInfo().noquote() << "copilot:" << offered << "of" << models.size() << "models offer a reasoning effort";
    if (ready_) emitModels(listed_options_, true);
}

void CopilotSession::emitModels(const QJsonArray& configOptions, bool effortsRead) {
    const auto model = optionOf(configOptions, QStringLiteral("model"));
    if (model.isEmpty()) return;
    listed_options_ = configOptions;
    models_emitted_ = true;
    // ACP reports the effort choices of the current model only; the server mode's model list (readModelEfforts) gives
    // the others, so the effort column shows as soon as a model that takes one is selected.
    QJsonArray efforts;
    for (const auto& value : selectValues(optionOf(configOptions, QStringLiteral("thought_level"))))
        efforts.append(value.toObject().value(QStringLiteral("value")));
    const auto current = model.value(QStringLiteral("currentValue")).toString();
    if (!current.isEmpty()) model_efforts_.insert(current, efforts);
    QJsonArray rows;
    bool effortsKnown = true;
    QStringList seen, names;
    for (const auto& value : selectValues(model)) {
        const auto option = value.toObject();
        const auto id = option.value(QStringLiteral("value")).toString();
        auto name = option.value(QStringLiteral("name")).toString();
        // The CLI may list a model in more than one group ("Auto" twice): each model once.
        if (id.isEmpty() || seen.contains(id) || (!name.isEmpty() && names.contains(name))) continue;
        seen.append(id);
        names.append(name);
        if (id != current && !model_efforts_.contains(id)) effortsKnown = false;
        // A few names come as slugs ("MAI-Code-1.1-Flash"); they read like the others with spaces.
        if (!name.contains(QLatin1Char(' ')) && name.count(QLatin1Char('-')) >= 2) name.replace(QLatin1Char('-'), QLatin1Char(' '));
        rows.append(QJsonObject{{"id", id},
                                {"displayName", name},
                                {"efforts", model_efforts_.value(id)},
                                // Only a default that is one of the model's levels.
                                {"defaultEffort", model_efforts_.value(id).contains(model_default_efforts_.value(id))
                                                      ? model_default_efforts_.value(id) : QString()}});
    }
    seen.sort();
    if (effortsRead && effortsKnown) complete_model_ids_ = seen;
    emit modelsListed(rows, effortsKnown && !seen.isEmpty() && seen == complete_model_ids_);
}

void CopilotSession::openThread(const QString& resumeId, const QString& model, const QString& effort) {
    if (!ready_) {
        fail(QStringLiteral("GitHub Copilot is not ready."), AssistantProvider::FailureKind::Other);
        return;
    }
    // Each thread opens its own session, never the start's probe: the CLI reads AGENTS.md as a session opens, and
    // the thread's instructions are written after the probe opened (edi-feedback 139).
    if (resumeId.isEmpty()) {
        request(QStringLiteral("session/new"), {{"cwd", workingFolder(launch_.workspace)}, {"mcpServers", QJsonArray{}}},
                [this, model, effort](const QJsonObject& result, const QJsonObject& error) {
                    const auto session = result.value(QStringLiteral("sessionId")).toString();
                    if (!error.isEmpty() || session.isEmpty()) {
                        refuse(error, QStringLiteral("GitHub Copilot refused to open a session."));
                        return;
                    }
                    threads_[session].id = session;
                    threads_[session].configOptions = result.value(QStringLiteral("configOptions")).toArray();
                    configure(session, model, effort, true, true);
                });
        return;
    }
    if (!can_load_) {
        emit accountRefused(QStringLiteral("This GitHub Copilot release cannot reopen conversations."), false);
        return;
    }
    // The replayed updates are dropped: edi's history file holds the rows.
    threads_[resumeId].id = resumeId;
    threads_[resumeId].loading = true;
    request(QStringLiteral("session/load"),
            {{"sessionId", resumeId}, {"cwd", workingFolder(launch_.workspace)}, {"mcpServers", QJsonArray{}}},
            [this, resumeId, model, effort](const QJsonObject& result, const QJsonObject& error) {
                const auto it = threads_.find(resumeId);
                if (it == threads_.end()) return;
                if (!error.isEmpty()) {
                    threads_.erase(it);
                    refuse(error, QStringLiteral("GitHub Copilot could not reopen the conversation."));
                    return;
                }
                it->loading = false;
                if (result.contains(QStringLiteral("configOptions")))
                    it->configOptions = result.value(QStringLiteral("configOptions")).toArray();
                configure(resumeId, model, effort, true, true);
            });
}

void CopilotSession::configure(const QString& session, const QString& model, const QString& effort, bool open,
                               bool verify) {
    const auto it = threads_.constFind(session);
    if (it == threads_.constEnd()) return;
    const auto modelOption = optionOf(it->configOptions, QStringLiteral("model"));
    const auto modelId = modelOption.value(QStringLiteral("id")).toString(QStringLiteral("model"));
    // A change settles only on the CLI's own answer, which must show exactly the selection asked for; until then the
    // translator holds the next message (settingsApplied). A new or reloaded conversation is held the same way.
    const auto settle = [this, session, open](const QString& error) {
        if (open) {
            if (!error.isEmpty()) refuse({}, error);
            return;
        }
        const auto found = threads_.constFind(session);
        const auto options = found == threads_.constEnd() ? QJsonArray{} : found->configOptions;
        emit settingsApplied(session,
                             optionOf(options, QStringLiteral("model")).value(QStringLiteral("currentValue")).toString(),
                             optionOf(options, QStringLiteral("thought_level")).value(QStringLiteral("currentValue")).toString(),
                             error);
    };
    // `target` is the effort the conversation must now show: the one asked for, Auto's reset target, or none to check.
    const auto done = [this, session, open, verify, model, settle](const QString& target) {
        if (!threads_.contains(session)) return;
        const auto options = threads_.value(session).configOptions;
        const auto shownModel = optionOf(options, QStringLiteral("model")).value(QStringLiteral("currentValue")).toString();
        const auto shownEffort = optionOf(options, QStringLiteral("thought_level")).value(QStringLiteral("currentValue")).toString();
        if (!model.isEmpty() && shownModel != model) {
            settle(shownModel.isEmpty() ? QStringLiteral("GitHub Copilot did not report its model.")
                                        : QStringLiteral("GitHub Copilot kept the model %1, not %2.").arg(shownModel, model));
            return;
        }
        if (!target.isEmpty() && shownEffort != target) {
            settle(shownEffort.isEmpty() ? QStringLiteral("GitHub Copilot did not report its reasoning effort.")
                                         : QStringLiteral("GitHub Copilot kept the reasoning effort %1, not %2.").arg(shownEffort, target));
            return;
        }
        if (!open) {
            settle({});
            return;
        }
        if (!verify) {
            emit threadOpened(session);
            return;
        }
        checkIdentity(session, [this, session](const QString&) {
            if (threads_.contains(session)) emit threadOpened(session);
        });
    };
    // Each reply must carry the configuration options it applied; one without them proves nothing.
    const auto stored = [this, session, settle](const QJsonObject& result) {
        if (!result.value(QStringLiteral("configOptions")).isArray()) {
            settle(QStringLiteral("GitHub Copilot did not report the settings it applied."));
            return false;
        }
        if (const auto t = threads_.find(session); t != threads_.end())
            t->configOptions = result.value(QStringLiteral("configOptions")).toArray();
        return true;
    };
    // Read once the model is set: the effort option belongs to the model, and Auto has none. Auto (no effort) is the
    // model's default: written when the CLI lists one, so an effort chosen earlier does not stay; refused when the
    // model has an effort choice but no listed default.
    const auto setEffort = [this, session, effort, done, settle, stored] {
        const auto found = threads_.constFind(session);
        if (found == threads_.constEnd()) return;
        const auto option = optionOf(found->configOptions, QStringLiteral("thought_level"));
        const auto effortId = option.value(QStringLiteral("id")).toString();
        if (effortId.isEmpty()) {
            if (!effort.isEmpty()) settle(QStringLiteral("This GitHub Copilot model takes no reasoning effort."));
            else done({});
            return;
        }
        auto target = effort;
        if (target.isEmpty()) {
            const auto current = optionOf(found->configOptions, QStringLiteral("model")).value(QStringLiteral("currentValue")).toString();
            const auto fallback = model_default_efforts_.value(current);
            bool listed = false;
            for (const auto& value : selectValues(option))
                listed = listed || value.toObject().value(QStringLiteral("value")).toString() == fallback;
            // Without a listed default the effort Auto leaves is whatever the conversation last had (this process's
            // choice, or a reopened conversation's): unproved, so it refuses.
            if (!listed) {
                settle(QStringLiteral("GitHub Copilot names no default reasoning effort for this model, so Auto cannot "
                                      "be confirmed. Choose an effort."));
                return;
            }
            target = fallback;
        }
        if (target.isEmpty() || option.value(QStringLiteral("currentValue")).toString() == target) {
            done(target);
            return;
        }
        request(QStringLiteral("session/set_config_option"),
                {{"sessionId", session}, {"configId", effortId}, {"value", target}},
                [done, settle, stored, target](const QJsonObject& result, const QJsonObject& error) {
                    if (!error.isEmpty()) {
                        const auto reason = errorText(error);
                        settle(reason.isEmpty() ? QStringLiteral("GitHub Copilot refused the reasoning effort.") : reason);
                        return;
                    }
                    if (stored(result)) done(target);
                });
    };
    if (model.isEmpty()) {
        setEffort();
        return;
    }
    request(QStringLiteral("session/set_config_option"),
            {{"sessionId", session}, {"configId", modelId}, {"value", model}},
            [setEffort, settle, stored](const QJsonObject& result, const QJsonObject& error) {
                if (!error.isEmpty()) {
                    const auto reason = errorText(error);
                    settle(reason.isEmpty() ? QStringLiteral("GitHub Copilot refused the model.") : reason);
                    return;
                }
                if (stored(result)) setEffort();
            });
}

void CopilotSession::selectModel(const QString& thread, const QString& model, const QString& effort) {
    if (!threads_.contains(thread)) {
        emit settingsApplied(thread, {}, {}, QStringLiteral("This conversation is not open in GitHub Copilot."));
        return;
    }
    configure(thread, model, effort, false, false);
}

void CopilotSession::sendMessage(const QString& thread, const QString& clientMessageId, const QString& text) {
    Q_UNUSED(clientMessageId);  // ACP prompts carry no client id
    const auto it = threads_.find(thread);
    if (it == threads_.end() || it->loading) {
        emit turnFinished(thread, {}, QStringLiteral("failed"),
                          {{"message", QStringLiteral("This conversation is not open in GitHub Copilot.")}});
        return;
    }
    if (!scanCliLog()) {
        emit turnFinished(thread, {}, QStringLiteral("failed"), {{"message", policyBlocksTools()}});
        return;
    }
    // ACP has no steer: a message sent during a turn waits for the turn to end.
    if (it->running) {
        it->queue.append(text);
        return;
    }
    startTurn(thread, text);
}

void CopilotSession::startTurn(const QString& session, const QString& text) {
    auto& thread = threads_[session];
    thread.running = true;
    thread.cancelling = false;
    thread.prompted = false;
    thread.turn = QStringLiteral("turn-%1").arg(++turns_);
    thread.items = 0;
    thread.tools.clear();
    const auto turn = thread.turn;
    const auto generation = process_.generation();
    emit turnStarted(session, turn);
    if (process_.generation() != generation) return;
    const auto announced = threads_.find(session);
    if (announced == threads_.end() || announced->turn != turn || !announced->running) return;
    if (announced->cancelling) {
        // Cancelled as it was announced: nobody watches this turn, so its prompt is never written.
        finishTurn(session, QStringLiteral("interrupted"), {});
        return;
    }
    announced->prompted = true;
    request(QStringLiteral("session/prompt"),
            {{"sessionId", session},
             {"prompt", QJsonArray{QJsonObject{{"type", "text"}, {"text", prompt_header + QStringLiteral("\n\n") + text}}}}},
            [this, session, turn](const QJsonObject& result, const QJsonObject& error) {
                const auto t = threads_.constFind(session);
                if (t == threads_.constEnd() || t->turn != turn || !t->running) return;
                if (!error.isEmpty()) {
                    auto message = errorText(error);
                    if (message.isEmpty()) message = QStringLiteral("GitHub Copilot stopped the turn.");
                    QJsonObject failure{{"message", withNotices(message)}};
                    if (error.value(QStringLiteral("code")).toInt() == auth_required)
                        failure.insert(QStringLiteral("signedOut"), true);
                    finishTurn(session, QStringLiteral("failed"), failure);
                    return;
                }
                const auto reason = result.value(QStringLiteral("stopReason")).toString();
                if (reason == QStringLiteral("end_turn")) finishTurn(session, QStringLiteral("completed"), {});
                else if (reason == QStringLiteral("cancelled"))
                    finishTurn(session, QStringLiteral("interrupted"), {});
                else
                    finishTurn(session, QStringLiteral("failed"),
                               {{"message", withNotices(QStringLiteral("GitHub Copilot stopped the turn (%1).")
                                                            .arg(reason.isEmpty() ? QStringLiteral("no reason")
                                                                                  : reason))}});
            });
}

void CopilotSession::finishTurn(const QString& session, const QString& status, const QJsonObject& error) {
    const auto it = threads_.find(session);
    if (it == threads_.end()) return;
    const auto generation = process_.generation();
    flushThought(*it);
    if (process_.generation() != generation) return;
    if (const auto t = threads_.find(session); t != threads_.end()) flushMessage(*t);
    if (process_.generation() != generation) return;
    const auto t = threads_.find(session);
    if (t == threads_.end()) return;
    const auto turn = t->turn;
    const auto next = t->queue.isEmpty() ? std::optional<QString>{} : std::optional(t->queue.takeFirst());
    t->running = false;
    t->cancelling = false;
    t->tools.clear();
    emit turnFinished(session, turn, status, error);
    readQuota();
    if (!next || process_.generation() != generation) return;
    if (const auto after = threads_.constFind(session); after != threads_.constEnd() && !after->running)
        startTurn(session, *next);
}

void CopilotSession::cancelTurn(const QString& thread) {
    const auto it = threads_.find(thread);
    if (it == threads_.end() || !it->running) return;
    // Every permission request from here on is answered `cancelled` (requests are never left open).
    it->cancelling = true;
    it->queue.clear();
    // Without a prompt there is nothing to cancel, and the CLI might apply a cancel to the next prompt.
    if (it->prompted) notify(QStringLiteral("session/cancel"), {{"sessionId", thread}});
}

// Updates --------------------------------------------------------------------------------------------------------

void CopilotSession::flushMessage(Thread& thread) {
    if (thread.messageId.isEmpty()) return;
    const QJsonObject item{{"type", "agentMessage"}, {"id", thread.messageId}, {"text", thread.messageText}};
    thread.messageId.clear();
    thread.messageText.clear();
    emit itemCompleted(thread.id, thread.turn, item);
}

void CopilotSession::flushThought(Thread& thread) {
    if (thread.thoughtId.isEmpty()) return;
    const QJsonObject item{{"type", "reasoning"}, {"id", thread.thoughtId}, {"text", thread.thoughtText}};
    thread.thoughtId.clear();
    thread.thoughtText.clear();
    emit itemCompleted(thread.id, thread.turn, item);
}

void CopilotSession::commandsUpdate(const QString& session, const QJsonObject& update) {
    // The update may come before the session/new reply that names the probe session.
    if (ready_ ? session != probe_ : (!probe_.isEmpty() && session != probe_)) return;
    commands_.clear();
    for (const auto& value : update.value(QStringLiteral("availableCommands")).toArray()) {
        auto name = value.toObject().value(QStringLiteral("name")).toString();
        if (name.startsWith(QLatin1Char('/'))) name.remove(0, 1);
        commands_.append(name);
    }
    if (!probe_listed_) qInfo().noquote() << "copilot: commands" << commands_.join(QStringLiteral(", "));
    probe_listed_ = true;
    checkSkills();
}

void CopilotSession::messageChunk(Thread& thread, const QString& session, const QString& messageId,
                                  const QJsonObject& content) {
    const auto generation = process_.generation();
    if (content.value(QStringLiteral("type")).toString() != QStringLiteral("text")) return;
    if (!messageId.isEmpty() && notice_messages_.contains(messageId)) return;
    flushThought(thread);
    if (process_.generation() != generation) return;
    auto& current = threads_[session];
    if (!current.messageId.isEmpty() && !messageId.isEmpty() && messageId != current.messageId) {
        flushMessage(current);
        if (process_.generation() != generation) return;
    }
    auto& open = threads_[session];
    if (open.messageId.isEmpty())
        open.messageId =
            messageId.isEmpty() ? QStringLiteral("%1-m%2").arg(open.turn).arg(++open.items) : messageId;
    const auto delta = content.value(QStringLiteral("text")).toString();
    // The CLI's own notices ("Info: Disabled tools: ..." from the closed tool list) open a message of their own;
    // they are the runtime's, not the model's, so they go to the log.
    if (open.messageText.isEmpty() && delta.startsWith(QStringLiteral("Info: "))) {
        qInfo().noquote() << "copilot:" << delta.left(300);
        if (!messageId.isEmpty()) notice_messages_.insert(messageId);
        open.messageId.clear();
        return;
    }
    open.messageText += delta;
    emit textDelta(session, open.turn, open.messageId, delta);
}

void CopilotSession::thoughtChunk(Thread& thread, const QString& session, const QString& messageId,
                                  const QJsonObject& content) {
    const auto generation = process_.generation();
    if (content.value(QStringLiteral("type")).toString() != QStringLiteral("text")) return;
    flushMessage(thread);
    if (process_.generation() != generation) return;
    auto& open = threads_[session];
    if (!open.thoughtId.isEmpty() && !messageId.isEmpty() && messageId != open.thoughtId) {
        flushThought(open);
        if (process_.generation() != generation) return;
    }
    auto& current = threads_[session];
    if (current.thoughtId.isEmpty())
        current.thoughtId =
            messageId.isEmpty() ? QStringLiteral("%1-r%2").arg(current.turn).arg(++current.items) : messageId;
    current.thoughtText += content.value(QStringLiteral("text")).toString();
}

void CopilotSession::sessionUpdate(const QJsonObject& params) {
    const auto session = params.value(QStringLiteral("sessionId")).toString();
    const auto update = params.value(QStringLiteral("update")).toObject();
    const auto kind = update.value(QStringLiteral("sessionUpdate")).toString();

    if (kind == QStringLiteral("notice")) {
        auto text = update.value(QStringLiteral("title")).toString();
        const auto detail = update.value(QStringLiteral("description")).toString();
        if (!detail.isEmpty()) text += QStringLiteral(": ") + detail;
        // The CLI's notices (an MCP server that failed to start, a policy) go to the session log too.
        qInfo().noquote() << "copilot: notice:" << text.left(300);
        if (!text.isEmpty()) notices_.append(text);
        while (notices_.size() > 5) notices_.removeFirst();
        return;
    }
    if (kind == QStringLiteral("available_commands_update")) {
        commandsUpdate(session, update);
        return;
    }
    if (kind == QStringLiteral("config_option_update")) {
        const auto options = update.value(QStringLiteral("configOptions")).toArray();
        if (session == probe_) probe_options_ = options;
        if (const auto it = threads_.find(session); it != threads_.end()) it->configOptions = options;
        // A changed model brings its own effort choices.
        if (ready_) emitModels(options);
        return;
    }
    if (const auto text = identity_text_.find(session); text != identity_text_.end()) {
        if (kind == QStringLiteral("agent_message_chunk"))
            text->append(update.value(QStringLiteral("content")).toObject().value(QStringLiteral("text")).toString());
        return;
    }
    const auto it = threads_.find(session);
    if (it == threads_.end() || it->loading || !it->running) return;
    auto& thread = *it;
    const auto generation = process_.generation();
    const auto messageId = update.value(QStringLiteral("messageId")).toString();
    const auto content = update.value(QStringLiteral("content")).toObject();

    if (kind == QStringLiteral("agent_message_chunk")) {
        messageChunk(thread, session, messageId, content);
        return;
    }
    if (kind == QStringLiteral("agent_thought_chunk")) {
        thoughtChunk(thread, session, messageId, content);
        return;
    }
    if (kind == QStringLiteral("tool_call") || kind == QStringLiteral("tool_call_update")) {
        flushThought(thread);
        if (process_.generation() != generation) return;
        flushMessage(threads_[session]);
        if (process_.generation() != generation) return;
        toolUpdate(threads_[session], update);
    }
}

QString CopilotSession::toolForInput(const QJsonObject& input) const {
    QString found;
    for (const auto& value : assistant_native_mcp_tools(assistant_native_tool_specs())) {
        const auto tool = value.toObject();
        const auto name = assistant_provider_tool_name(AssistantProviderId::Copilot, tool.value(QStringLiteral("name")).toString());
        if (!available_tools_.contains(name)) continue;
        const auto schema = tool.value(QStringLiteral("inputSchema")).toObject();
        const auto properties = schema.value(QStringLiteral("properties")).toObject();
        bool fits = true;
        for (const auto& key : input.keys()) fits = fits && properties.contains(key);
        for (const auto& key : schema.value(QStringLiteral("required")).toArray()) fits = fits && input.contains(key.toString());
        if (!fits) continue;
        if (!found.isEmpty()) return {};  // more than one fits: not named
        found = name;
    }
    return found;
}

void CopilotSession::logFirstUpdate(ToolCall& call, const QString& id, const QJsonObject& update) {
    if (call.seen) return;
    // What the CLI sends for a call, without its arguments: ACP's `name` is optional, so this is what edi has to
    // tell edi's tools from others by.
    call.seen = true;
    qInfo().noquote() << "copilot: tool call" << id.right(8) << "kind" << update.value(QStringLiteral("kind")).toString()
                      << "title" << update.value(QStringLiteral("title")).toString().left(80) << "fields"
                      << update.keys().join(QLatin1Char(',')) << "meta"
                      << QString::fromUtf8(QJsonDocument(update.value(QStringLiteral("_meta")).toObject()).toJson(QJsonDocument::Compact)).left(300);
}

void CopilotSession::nameCall(ToolCall& call, const QJsonObject& update) const {
    // ACP's optional `name` is the one exact name: it replaces any guess, at whatever update it arrives, and only a
    // tool it names can stop the turn as not edi's.
    if (const auto name = update.value(QStringLiteral("name")).toString(); !name.isEmpty() && (!call.named || name != call.name)) {
        if (name != call.name) call.reported = false;
        call.name = name;
        call.named = true;
    }
    // Without it the name is a guess, for showing the step only. CLI 1.0.116 sends the tool as the title, `edi-<tool>`,
    // for most of edi's tools, but for some a sentence of its own ("Fit LBCO structure from ...", kind `edit`), with
    // `rawInput`, no `_meta` and later updates without a title; such a call is named by the one edi tool whose input
    // fits, once its input has arrived, in this update or a later one. The skill loader comes as "Using skill: <name>".
    if (!call.named) {
        const auto title = update.value(QStringLiteral("title")).toString().trimmed();
        if (!title.isEmpty()) call.titled = true;
        if (!assistant_provider_edi_tool(AssistantProviderId::Copilot, title).isEmpty() && !title.contains(QLatin1Char(' ')))
            call.name = title;
        else if (title.startsWith(QStringLiteral("Using skill: ")))  // the skill loader, as 1.0.116 titles it
            call.name = skill_tool;
        else if (call.name.isEmpty() && call.titled && !call.arguments.isEmpty())
            call.name = toolForInput(call.arguments);
    }
}

void CopilotSession::logUnnamedCall(ToolCall& call, const QString& status, const QJsonObject& update) {
    // ACP's `name` is optional and the pinned CLI may send a call with neither it nor a title; the closed tool
    // list keeps every other tool out, so such a call is logged, not stopped, and a later update that names a
    // foreign tool still stops the turn.
    call.unnamedLogged = true;
    qInfo().noquote() << "copilot: a tool call names no tool; status" << status << "kind"
                      << update.value(QStringLiteral("kind")).toString() << "fields"
                      << update.keys().join(QLatin1Char(',')) << "input"
                      << call.arguments.keys().join(QLatin1Char(','));
}

void CopilotSession::toolUpdate(Thread& thread, const QJsonObject& update) {
    const auto id = update.value(QStringLiteral("toolCallId")).toString();
    if (id.isEmpty()) return;
    auto& call = thread.tools[id];
    logFirstUpdate(call, id, update);
    if (const auto input = update.value(QStringLiteral("rawInput")); input.isObject())
        call.arguments = input.toObject();
    nameCall(call, update);
    const auto status = update.value(QStringLiteral("status")).toString();
    const bool ended = status == QStringLiteral("completed") || status == QStringLiteral("failed");
    const bool started = ended || status == QStringLiteral("in_progress");
    const auto session = thread.id, turn = thread.turn;
    // The runtime's own word that edi's call is done: it has read edi's result.
    const auto completedTool = status == QStringLiteral("completed") && !call.completed && available_tools_.contains(call.name)
                                   ? assistant_provider_edi_tool(AssistantProviderId::Copilot, call.name)
                                   : QString();
    if (!completedTool.isEmpty()) call.completed = true;

    if (call.name.isEmpty()) {
        if (started && !call.unnamedLogged) logUnnamedCall(call, status, update);
        return;
    }
    if (call.reported) {
        if (!completedTool.isEmpty()) emit toolCompleted(session, turn, completedTool, id);
        return;
    }
    if (call.name == skill_tool || call.name == web_fetch_tool) {
        call.reported = true;
        return;
    }
    if (const auto tool = assistant_provider_edi_tool(AssistantProviderId::Copilot, call.name);
        !tool.isEmpty() && available_tools_.contains(call.name)) {
        if (!started && !update.value(QStringLiteral("rawInput")).isObject()) return;  // input still streaming
        call.reported = true;
        const auto arguments = call.arguments;
        const QPointer<CopilotSession> self(this);
        emit toolUse(session, turn, tool, arguments, id);
        if (self && !completedTool.isEmpty()) emit toolCompleted(session, turn, completedTool, id);
        return;
    }
    if (available_tools_.contains(assistant_provider_tool_name(AssistantProviderId::Copilot, call.name))) {
        // One of edi's tools named without its server prefix: the closed list has no tool by that name, so the CLI
        // refuses it and nothing runs.
        call.reported = true;
        qWarning().noquote() << "copilot: the model called" << call.name << "without edi's prefix; Copilot refused it";
        return;
    }
    call.reported = true;
    if (call.named) {
        // A tool the update names that is not edi's.
        emit foreignTool(session, turn, call.name);
        return;
    }
    qInfo().noquote() << "copilot: a tool call titled" << call.name.left(80) << "is not one of edi's tools by its title";
}

// Sign-in and sign-out --------------------------------------------------------------------------------------------

void CopilotSession::signIn(const AssistantRuntimeLaunch& launch) {
    cancelSignIn();
    QString explanation;
    const auto env = environment(launch, &explanation);
    if (launch.executable.isEmpty()) explanation = QStringLiteral("GitHub Copilot is not installed.");
    if (!env || launch.executable.isEmpty()) {
        emit signInFinished(false, explanation);
        return;
    }
    QStringList args{QStringLiteral("login")};
    if (const auto host = normalizedHost(launch.account.host); host != QStringLiteral("github.com"))
        args << QStringLiteral("--host") << QStringLiteral("https://") + host;
    login_buffer_.clear();
    login_url_.clear();
    login_code_.clear();
    login_last_line_.clear();
    signed_in_login_.clear();
    login_browser_opened_ = false;
    login_asked_ = false;
    login_host_ = normalizedHost(launch.account.host);
    auto* process = new QProcess(this);
    login_ = process;
    process->setProgram(launch.executable);
    process->setArguments(args);
    process->setProcessEnvironment(*env);
    process->setWorkingDirectory(launch.account.home);
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, &QProcess::readyRead, this, [this, process] {
        if (login_ == process) loginOutput();
    });
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) {
        if (login_ == process) loginFinished(code, status);
        process->deleteLater();
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (login_ != process || error != QProcess::FailedToStart) return;
        endSignIn(false, QStringLiteral("GitHub Copilot could not be started for the sign-in."));
        process->deleteLater();
    });
    login_timer_.start(login_ms);
    process->start();
}

void CopilotSession::loginOutput() {
    const auto output = stripTerminal(QString::fromUtf8(login_->readAll()));
    login_buffer_ += output;
    static const QRegularExpression urlPattern(QStringLiteral("https?://[^\\s'\"<>]+"));
    static const QRegularExpression codePattern(QStringLiteral("\\b[A-Z0-9]{4}-[A-Z0-9]{4}\\b"));
    const auto scan = [this](const QString& line) {
        bool changed = false;
        for (auto it = urlPattern.globalMatch(line); it.hasNext();) {
            auto url = it.next().captured();
            while (!url.isEmpty() && QStringLiteral(".,;:)]").contains(url.back())) url.chop(1);
            // Offered only for GitHub's device page or the account's own GHE.com host.
            const QUrl parsed(url);
            const auto host = parsed.host().toLower();
            const bool device = host == QStringLiteral("github.com") &&
                                parsed.path() == QStringLiteral("/login/device") && login_host_ == host;
            const bool ghe = host.endsWith(QStringLiteral(".ghe.com")) && host == login_host_;
            // The CLI's browser sign-in (GitHub's authorize page), which the CLI opens itself.
            const bool web = host == login_host_ && parsed.path().startsWith(QStringLiteral("/login/oauth"));
            if (parsed.scheme() != QStringLiteral("https") || !(device || ghe || web)) continue;
            if (login_url_.isEmpty()) {
                login_url_ = url;
                login_browser_opened_ = web;
                changed = true;
            }
        }
        if (const auto match = codePattern.match(line); match.hasMatch() && login_code_.isEmpty()) {
            login_code_ = match.captured();
            changed = true;
        }
        if (changed) emit signInOpened(login_url_, login_code_, {}, login_browser_opened_);
    };
    qsizetype newline;
    while ((newline = login_buffer_.indexOf(QLatin1Char('\n'))) >= 0) {
        const auto line = login_buffer_.left(newline).trimmed();
        login_buffer_.remove(0, newline + 1);
        if (!line.isEmpty()) login_last_line_ = line;
        scan(line);
        if (!login_) return;
    }
    // The plain-file question waits for an answer on its own line, without a newline.
    const auto partial = login_buffer_.trimmed();
    if (!login_asked_ && partial.contains(QStringLiteral("plain"), Qt::CaseInsensitive) &&
        (partial.endsWith(QLatin1Char('?')) || partial.contains(QStringLiteral("y/n"), Qt::CaseInsensitive) ||
         partial.endsWith(QLatin1Char(':')))) {
        login_asked_ = true;
        login_answer_timer_.start(login_answer_ms);
        emit signInOpened({}, {}, partial);
    }
}

void CopilotSession::answerSignIn(const QString& input) {
    if (!login_) return;
    if (!login_asked_) {
        login_->write((input + QLatin1Char('\n')).toUtf8());
        return;
    }
    const auto answer = input.trimmed().toLower();
    const bool yes = answer == QStringLiteral("yes") || answer == QStringLiteral("y");
    login_answer_timer_.stop();
    login_asked_ = false;
    login_buffer_.clear();
    login_->write(yes ? "y\n" : "n\n");
}

void CopilotSession::loginFinished(int exitCode, QProcess::ExitStatus status) {
    loginOutput();
    if (!login_buffer_.trimmed().isEmpty()) login_last_line_ = login_buffer_.trimmed();
    if (status == QProcess::NormalExit && exitCode == 0) {
        // The CLI's last line names the account it signed in; that login is the one this account's sessions use.
        const auto user = parseUser(login_last_line_);
        signed_in_login_ = user.signedOut ? QString() : user.login;
        signed_in_ = true;
        endSignIn(true, login_last_line_);
    }
    else endSignIn(false, login_last_line_.isEmpty() ? QStringLiteral("The GitHub sign-in did not finish.")
                                                     : login_last_line_);
}

void CopilotSession::endSignIn(bool success, const QString& message) {
    if (!login_) return;
    login_timer_.stop();
    login_answer_timer_.stop();
    login_->disconnect(this);
    if (login_->state() != QProcess::NotRunning) {
        connect(login_.data(), &QProcess::finished, login_.data(), &QObject::deleteLater);
        login_->kill();
    } else login_->deleteLater();
    login_ = nullptr;
    login_asked_ = false;
    emit signInFinished(success, message);
}

void CopilotSession::cancelSignIn() {
    if (!login_) return;
    endSignIn(false, QStringLiteral("The GitHub sign-in was cancelled."));
}

void CopilotSession::signOut(const AssistantRuntimeLaunch& launch) {
    // ACP's own `logout`, sent only after `/user switch` and `/user show` proved this process uses the account.
    // Without that proof edi offers removal instead (`removeAccount`).
    if (!ready_ || launch_.account.id != launch.account.id || probe_.isEmpty()) {
        emit signOutUnconfirmed(QStringLiteral("GitHub Copilot can sign out only the account that is in use."));
        return;
    }
    if (!can_logout_) {
        emit signOutUnconfirmed(QStringLiteral("This GitHub Copilot release cannot sign out from edi."));
        return;
    }
    if (!commands_.contains(QStringLiteral("user")) || launch_.account.email.isEmpty()) {
        emit signOutUnconfirmed(QStringLiteral("GitHub Copilot cannot show which account it would sign out."));
        return;
    }
    checkIdentity(
        probe_, [this](const QString&) { logout(); },
        [this](const QString& reason, bool) { unconfirmed(reason); });
}

void CopilotSession::logout() {
    request(QStringLiteral("logout"), {}, [this](const QJsonObject&, const QJsonObject& error) {
        if (!error.isEmpty()) {
            const auto reason = errorText(error);
            unconfirmed(reason.isEmpty() ? QStringLiteral("GitHub Copilot could not sign out.") : reason);
            return;
        }
        // Confirmed only by the CLI itself: a new session now needs a sign-in (ACP's auth_required).
        request(QStringLiteral("session/new"), {{"cwd", workingFolder(launch_.workspace)}, {"mcpServers", QJsonArray{}}},
                [this](const QJsonObject&, const QJsonObject& refusal) {
                    if (refusal.value(QStringLiteral("code")).toInt() != auth_required) {
                        unconfirmed(QStringLiteral("GitHub Copilot did not confirm the sign-out."));
                        return;
                    }
                    retire();
                    emit signedOut();
                });
    });
}

void CopilotSession::unconfirmed(const QString& reason) {
    // After a sign-out attempt the runtime's state is unknown, so it is not used again.
    retire();
    emit signOutUnconfirmed(withNotices(reason));
}

void CopilotSession::removeAccount(const AssistantRuntimeLaunch& launch) {
    retire();
    removeHome(launch.account);
}

void CopilotSession::removeHome(const AssistantAccountRef& account) {
    const auto copilotRoot = accounts_root_.isEmpty() ? QString() : accounts_root_ + QStringLiteral("/copilot");
    const QFileInfo home(account.home);
    const bool plainId = !account.id.isEmpty() && !account.id.contains(QLatin1Char('/')) &&
                         !account.id.contains(QLatin1Char('\\')) && account.id != QStringLiteral(".") &&
                         account.id != QStringLiteral("..");
    const auto canonicalRoot = QFileInfo(copilotRoot).canonicalFilePath();
    const bool inside = plainId && !copilotRoot.isEmpty() && !canonicalRoot.isEmpty() &&
                        QDir::cleanPath(account.home) == QDir::cleanPath(copilotRoot + QLatin1Char('/') + account.id) &&
                        !home.isSymLink() && QFileInfo(home.absolutePath()).canonicalFilePath() == canonicalRoot;
    if (!inside) {
        emit accountRefused(QStringLiteral("edi removes only accounts whose folder it created."), false);
        return;
    }
    if (home.exists() && !QDir(account.home).removeRecursively()) {
        emit accountRefused(QStringLiteral("The GitHub Copilot account folder could not be removed."), false);
        return;
    }
    emit removedOnly();
}

}  // namespace edi_app
