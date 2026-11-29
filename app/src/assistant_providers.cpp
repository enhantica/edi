// SPDX-License-Identifier: BSD-3-Clause
#include "assistant_providers.hpp"
#include <algorithm>
#include <functional>
#include "assistant_native_tools.hpp"
#include <stdexcept>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include "claude_runtime_config.hpp"
#include "copilot_runtime_config.hpp"
#include "assistant_accounts.hpp"
#include "assistant_runtime_translator.hpp"
#include "claude_session.hpp"
#include "copilot_session.hpp"
#include "codex_agent.hpp"

namespace edi_app {

QString assistant_provider_key(AssistantProviderId id) {
    switch (id) {
        case AssistantProviderId::ChatGpt: return QStringLiteral("chatgpt");
        case AssistantProviderId::Claude: return QStringLiteral("claude");
        case AssistantProviderId::Copilot: return QStringLiteral("copilot");
    }
    return {};
}

QString assistant_provider_name(AssistantProviderId id) {
    switch (id) {
        case AssistantProviderId::ChatGpt: return QStringLiteral("ChatGPT");
        case AssistantProviderId::Claude: return QStringLiteral("Claude");
        case AssistantProviderId::Copilot: return QStringLiteral("GitHub Copilot");
    }
    return {};
}

QString assistant_provider_company(AssistantProviderId id) {
    switch (id) {
        case AssistantProviderId::ChatGpt: return QStringLiteral("OpenAI");
        case AssistantProviderId::Claude: return QStringLiteral("Anthropic");
        case AssistantProviderId::Copilot: return QStringLiteral("GitHub");
    }
    return {};
}

namespace {
QString development_override(const char* variable) {
    if (!qEnvironmentVariableIsSet(variable)) return {};
    const QFileInfo file(qEnvironmentVariable(variable));
    // An explicit developer composition, never a silent fallback to another runtime.
    if (!file.isAbsolute() || !file.isFile() || !file.isExecutable())
        throw std::runtime_error("The explicit development agent executable is unavailable");
    return file.absoluteFilePath();
}
// The bundled runtime when its package was staged and its identity file names this build's pin, else empty.
QString bundled_runtime(const char* runtime, bool available, const char* buildAppDir, const char* buildDir,
                        const char* installRelative, const char* version, const char* entrypoint) {
    if (!available) return {};
    const auto app = QDir::cleanPath(QCoreApplication::applicationDirPath());
    const auto root = app == QDir::cleanPath(QString::fromUtf8(buildAppDir))
                          ? QString::fromUtf8(buildDir)
                          : QDir(app).absoluteFilePath(QString::fromUtf8(installRelative));
    QFile identity(root + QStringLiteral("/edi-runtime.json"));
    if (!identity.open(QIODevice::ReadOnly) || identity.size() > qint64{64} * 1024) return {};
    QJsonParseError error;
    const auto parsed = QJsonDocument::fromJson(identity.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !parsed.isObject()) return {};
    const auto metadata = parsed.object();
    if (metadata.value("runtime") != QLatin1StringView(runtime) || metadata.value("version") != QLatin1StringView(version) ||
        metadata.value("entrypoint") != QString::fromUtf8(entrypoint))
        return {};
    const auto executable = root + QLatin1Char('/') + QString::fromUtf8(entrypoint);
    const QFileInfo file(executable);
    return file.isFile() && file.isExecutable() ? executable : QString();
}
}  // namespace

QString assistant_provider_executable(AssistantProviderId id) {
    switch (id) {
        case AssistantProviderId::ChatGpt: return CodexAgent::executable();
        case AssistantProviderId::Claude:
            if (qEnvironmentVariableIsSet("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE"))
                return development_override("EDI_CLAUDE_DEVELOPMENT_EXECUTABLE");
            return bundled_runtime("claude", EDI_CLAUDE_RUNTIME_AVAILABLE, EDI_CLAUDE_BUILD_APP_DIR,
                                   EDI_CLAUDE_RUNTIME_BUILD_DIR, EDI_CLAUDE_INSTALL_RELATIVE,
                                   EDI_CLAUDE_RUNTIME_VERSION, EDI_CLAUDE_RUNTIME_ENTRYPOINT);
        case AssistantProviderId::Copilot:
            if (qEnvironmentVariableIsSet("EDI_COPILOT_DEVELOPMENT_EXECUTABLE"))
                return development_override("EDI_COPILOT_DEVELOPMENT_EXECUTABLE");
            return bundled_runtime("copilot", EDI_COPILOT_RUNTIME_AVAILABLE, EDI_COPILOT_BUILD_APP_DIR,
                                   EDI_COPILOT_RUNTIME_BUILD_DIR, EDI_COPILOT_INSTALL_RELATIVE,
                                   EDI_COPILOT_RUNTIME_VERSION, EDI_COPILOT_RUNTIME_ENTRYPOINT);
    }
    return {};
}

namespace {
QString tool_prefix(AssistantProviderId provider) {
    switch (provider) {
        case AssistantProviderId::ChatGpt: return {};
        // Claude Code: mcp__<server>__<tool>.
        case AssistantProviderId::Claude: return QStringLiteral("mcp__edi__");
        // Copilot CLI: <server>-<tool>.
        case AssistantProviderId::Copilot: return QStringLiteral("edi-");
    }
    return {};
}
}  // namespace

QString assistant_provider_tool_name(AssistantProviderId provider, const QString& tool) {
    return tool.isEmpty() ? QString() : tool_prefix(provider) + tool;
}

QString assistant_provider_edi_tool(AssistantProviderId provider, const QString& name) {
    const auto prefix = tool_prefix(provider);
    if (name.size() <= prefix.size() || !name.startsWith(prefix)) return {};
    return name.mid(prefix.size());
}

QString assistant_provider_text(AssistantProviderId provider, const QString& text) {
    if (provider == AssistantProviderId::ChatGpt) return text;
    // Every edi tool name, longest first so one name inside another is never split, after any character but a word
    // character or a hyphen (a slash, backtick, parenthesis or line start included); a name already spelled for a
    // provider (edi-..., mcp__edi__...) or part of a longer word is left alone.
    static const QRegularExpression names = [] {
        QStringList all{QStringLiteral("request_user_input")};
        for (const auto& name : assistant_native_tool_names()) all.append(QRegularExpression::escape(name.toString()));
        std::sort(all.begin(), all.end(), [](const QString& a, const QString& b) { return a.size() > b.size(); });
        return QRegularExpression(QStringLiteral("(?<![\\w-])(%1)(?![\\w-])").arg(all.join(QLatin1Char('|'))));
    }();
    // Codex's request_user_input_async has no counterpart outside ChatGPT.
    auto spelled = QString(text).replace(QStringLiteral("never request_user_input_async or plain text"), QStringLiteral("never plain text"));
    QString result;
    qsizetype at = 0;
    for (auto it = names.globalMatch(spelled); it.hasNext();) {
        const auto match = it.next();
        result += spelled.mid(at, match.capturedStart() - at);
        result += assistant_provider_tool_name(provider, match.captured(1));
        at = match.capturedEnd();
    }
    return result + spelled.mid(at);
}

QString assistant_provider_instructions(AssistantProviderId provider, const QString& text) {
    if (provider == AssistantProviderId::ChatGpt) return text;
    // Claude and Copilot run with edi's tools only, without web search or page reading, so the research paragraphs
    // written for ChatGPT give way to one sentence that names no tool.
    static const QRegularExpression research(QStringLiteral("Use hosted public search/read .*?No research detour is required to repeat a known native fact\\.\\n\\n"),
                                             QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression sources(QStringLiteral("\\nConsult bundled skills first\\. For uncovered usage .*?private paths are not search queries\\.\\n"),
                                            QRegularExpression::DotMatchesEverythingOption);
    auto local = QString(text).remove(research);
    local.replace(sources, QStringLiteral("\nConsult bundled skills first. This session cannot search the web or open web pages: work from the "
                                          "bundled skills, edi's tools and what you know, and say plainly when a question needs a source you "
                                          "cannot open here.\n"));
    return assistant_provider_text(provider, local);
}

QJsonArray assistant_provider_tools(AssistantProviderId provider, const QJsonArray& tools) {
    // Each description, the input schema's included, names other edi tools as the provider calls them.
    std::function<QJsonValue(const QJsonValue&)> spell = [&](const QJsonValue& value) -> QJsonValue {
        if (value.isArray()) {
            QJsonArray array;
            for (const auto& item : value.toArray()) array.append(spell(item));
            return array;
        }
        if (!value.isObject()) return value;
        auto object = value.toObject();
        for (auto it = object.begin(); it != object.end(); ++it) {
            if (it.key() == QStringLiteral("description") && it->isString())
                *it = assistant_provider_text(provider, it->toString());
            else if (it.key() != QStringLiteral("name"))
                *it = spell(*it);
        }
        return object;
    };
    return spell(tools).toArray();
}

bool assistant_provider_available(AssistantProviderId id) noexcept {
    try {
        return !assistant_provider_executable(id).isEmpty();
    } catch (...) {
        return false;
    }
}

std::unique_ptr<AssistantProvider> make_assistant_provider(const AssistantAccountRef& account, QObject* parent,
                                                           std::shared_ptr<const void> releaseOwner) {
    switch (account.provider) {
        case AssistantProviderId::ChatGpt: {
            auto agent = std::make_unique<CodexAgent>(parent, std::move(releaseOwner));
            agent->setAccountHome(account.home);
            return agent;
        }
        case AssistantProviderId::Claude: {
            if (!assistant_provider_available(AssistantProviderId::Claude)) return nullptr;
            auto session = std::make_unique<ClaudeSession>();
            session->setAccountRecord(account.email.isEmpty() ? QJsonObject{}
                                                              : QJsonObject{{QStringLiteral("email"), account.email}});
            AssistantRuntimeLaunch launch;
            launch.account = account;
            launch.environment = QProcessEnvironment::systemEnvironment();
            launch.toolTimeoutMs = assistant_tool_timeout_ms;
            launch.executable = assistant_provider_executable(account.provider);
            return std::make_unique<AssistantRuntimeTranslator>(AssistantProviderId::Claude, std::move(session),
                                                                std::move(launch), parent, std::move(releaseOwner));
        }
        case AssistantProviderId::Copilot: {
            if (!assistant_provider_available(AssistantProviderId::Copilot)) return nullptr;
            AssistantRuntimeLaunch launch;
            launch.account = account;
            launch.environment = QProcessEnvironment::systemEnvironment();
            launch.toolTimeoutMs = assistant_tool_timeout_ms;
            launch.executable = assistant_provider_executable(account.provider);
            return std::make_unique<AssistantRuntimeTranslator>(AssistantProviderId::Copilot,
                                                                std::make_unique<CopilotSession>(AssistantAccounts::defaultAccountsRoot()), std::move(launch),
                                                                parent, std::move(releaseOwner));
        }
    }
    return nullptr;
}

}  // namespace edi_app
