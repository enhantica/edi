// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <functional>
#include <optional>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include "assistant_process.hpp"
#include "assistant_runtime_session.hpp"

namespace edi_app {

/// GitHub Copilot through the Copilot CLI's Agent Client Protocol server (ADR-0108 §5): one process per account,
/// one ACP session per thread, JSON-RPC 2.0 over stdio. Construct and call on the owner thread.
class CopilotSession final : public AssistantRuntimeSession {
    Q_OBJECT
public:
    /// `accountsRoot` is edi's accounts folder (`<AppLocalData>/assistant/accounts`); sign-out deletes only an
    /// account home directly under its `copilot` folder. Empty means that default location.
    explicit CopilotSession(QString accountsRoot = {}, QObject* parent = nullptr);
    ~CopilotSession() override;

    /// The closed tool list: the skill loader and `edi-<name>` for each of edi's tools. Without `expectedTools`
    /// the static catalogue and `request_user_input` stand in, since the process may start before the thread's
    /// catalogue is known.
    static QStringList availableTools(const QStringList& expectedTools);
    /// The app's variables the child may inherit: platform basics, proxies and certificates. `LC_*` is taken too.
    static const QStringList& allowedEnvironment();
    /// The runtime's arguments for a prepared workspace.
    static QStringList arguments(const QString& workspace, const QStringList& availableTools, const QString& logDir = {});
    /// The CLI's working folder, beside the workspace: AGENTS.md and no skills of its own.
    static QString workingFolder(const QString& workspace);
    /// The child's environment for an account, built from the allow-list and edi's settings; also used for
    /// `copilot login`. Empty with `explanation` set when the account home or the empty GitHub CLI folder cannot
    /// be used.
    static std::optional<QProcessEnvironment> environment(const AssistantRuntimeLaunch& launch,
                                                          QString* explanation);

    bool start(const AssistantRuntimeLaunch& launch) override;
    void retire() override;
    quint64 generation() const noexcept override;

    void signIn(const AssistantRuntimeLaunch& launch) override;
    void cancelSignIn() override;
    /// Yes or no for the CLI's question whether to keep the token in a plain file (No when nobody answers);
    /// any other input goes to the sign-in process as one line.
    void answerSignIn(const QString& input) override;
    void signOut(const AssistantRuntimeLaunch& launch) override;
    void removeAccount(const AssistantRuntimeLaunch& launch) override;

    void openThread(const QString& resumeId, const QString& model, const QString& effort) override;
    void sendMessage(const QString& thread, const QString& clientMessageId, const QString& text) override;
    void cancelTurn(const QString& thread) override;
    void selectModel(const QString& thread, const QString& model, const QString& effort) override;
    // The plan quota, from the CLI's server mode (readQuota).
    bool reportsUsage() const noexcept override { return true; }

private:
    using Reply = std::function<void(const QJsonObject& result, const QJsonObject& error)>;
    struct ToolCall {
        QString name;
        QJsonObject arguments;
        bool reported = false;
        bool completed = false;  // its completion was reported (toolCompleted)
        bool named = false;          // `name` came from ACP's own field, not guessed from the title or input
        bool titled = false;         // an update carried a title
        bool unnamedLogged = false;  // a started call whose updates name no tool, logged once
        bool seen = false;           // its first update logged
    };
    struct Thread {
        QString id;
        bool loading = false, running = false, cancelling = false;
        bool prompted = false;  // the running turn's prompt was written
        QString turn;
        QStringList queue;
        QString messageId, messageText, thoughtId, thoughtText;
        int items = 0;
        QHash<QString, ToolCall> tools;
        QJsonArray configOptions;
    };

    bool request(const QString& method, const QJsonObject& params, Reply reply);
    bool notify(const QString& method, const QJsonObject& params);
    void answer(const QJsonValue& id, const QJsonObject& result);
    void receive(const QJsonObject& record);
    void serverRequest(const QJsonValue& id, const QString& method, const QJsonObject& params);
    void commandsUpdate(const QString& session, const QJsonObject& update);
    void messageChunk(Thread& thread, const QString& session, const QString& messageId,
                      const QJsonObject& content);
    void thoughtChunk(Thread& thread, const QString& session, const QString& messageId,
                      const QJsonObject& content);
    void sessionUpdate(const QJsonObject& params);
    void fail(const QString& explanation, AssistantProvider::FailureKind kind);
    void refuse(const QJsonObject& error, const QString& fallback);
    QString withNotices(const QString& message);

    void initialized(const QJsonObject& result);
    void probeOpened(const QJsonObject& result);
    void checkSkills();
    struct User {
        QString login;
        QStringList hosts;
        bool signedOut = false;
    };
    static User parseUser(const QString& text);
    /// Run one CLI command in a session and hand over its text, or the refusal.
    void runCommand(const QString& session, const QString& command,
                    const std::function<void(const QJsonObject&, const QString&)>& done);
    /// The login `/user show` answered with when it can be the account's; empty once `refused` heard why not.
    static QString shownLogin(const QJsonObject& error, const QString& text, const QString& expected,
                              const QString& email, const std::function<void(const QString&, bool)>& refused);
    /// Select the account's login with `/user switch`, then compare `/user show` with the account. `refused`
    /// defaults to `accountRefused` and a retire.
    void checkIdentity(const QString& session, const std::function<void(const QString&)>& pass,
                       std::function<void(const QString&, bool)> refused = {});
    void finishStart(const QString& login);
    // The CLI's own auth status from its server mode (`auth.getStatus`); empty when it did not answer.
    void readAuthStatus(const std::function<void(const QJsonObject&)>& done);
    // Waits (re-reading the process's log) until the conversation process has named its account, then calls `done`.
    void awaitProcessAccount(int tries, const std::function<void()>& done);
    // The plan's premium-request quota, read by a one-shot run of the CLI's server mode (account.getQuota).
    void readQuota();
    // Ends the quota and auth status helpers and waits briefly for them to exit.
    void stopQuota();
    void readbackExpired();
    // Copies the CLI log's MCP and policy lines to edi's log; false when the policy blocks edi's tools.
    bool scanCliLog();
    static QString policyBlocksTools();

    void logout();
    void unconfirmed(const QString& reason);
    void removeHome(const AssistantAccountRef& account);

    void configure(const QString& session, const QString& model, const QString& effort, bool open, bool verify);
    void emitModels(const QJsonArray& configOptions, bool effortsRead = false);
    QString toolForInput(const QJsonObject& input) const;
    void readModelEfforts(const QJsonArray& models);
    void startTurn(const QString& session, const QString& text);
    void finishTurn(const QString& session, const QString& status, const QJsonObject& error);
    void flushMessage(Thread& thread);
    void flushThought(Thread& thread);
    static void logFirstUpdate(ToolCall& call, const QString& id, const QJsonObject& update);
    void nameCall(ToolCall& call, const QJsonObject& update) const;
    static void logUnnamedCall(ToolCall& call, const QString& status, const QJsonObject& update);
    void toolUpdate(Thread& thread, const QJsonObject& update);

    void loginOutput();
    void loginFinished(int exitCode, QProcess::ExitStatus status);
    void endSignIn(bool success, const QString& message);

    QString accounts_root_;
    AssistantProcess process_;
    AssistantRuntimeLaunch launch_;
    QStringList available_tools_;
    quint64 failed_generation_ = 0;
    bool has_failed_ = false;
    qint64 next_id_ = 0;
    QHash<qint64, Reply> pending_;
    QHash<QString, Thread> threads_;
    QStringList notices_;

    // The start's readbacks.
    QTimer readback_timer_;
    bool ready_ = false, can_load_ = false, can_logout_ = false;
    QString probe_;
    bool probe_listed_ = false, checking_start_ = false;
    QStringList commands_;
    QHash<QString, QStringList> identity_text_;
    QJsonArray probe_options_;
    int turns_ = 0;

    // `copilot login`.
    QPointer<QProcess> login_;
    QPointer<QProcess> quota_;
    QString launch_log_dir_;  // this launch's own log folder, under .edi/copilot-logs
    qint64 runtime_pid_ = 0;  // this launch's runtime, the guard's child, once found (scanCliLog)
    qint64 launch_started_ms_ = 0;  // when this launch started its process, ms since the epoch (scanCliLog)
    QStringList process_accounts_;  // "host/login" as the conversation process's own log named its account
    QList<QPointer<QProcess>> auth_readers_;  // the auth status readers still running (readAuthStatus)
    QHash<QString, qint64> cli_log_offsets_;  // how far each CLI log file was read
    bool cli_mcp_blocked_ = false;
    QHash<QString, QJsonArray> model_efforts_;  // each model's effort choices, as the CLI reported them for it
    QHash<QString, QString> model_default_efforts_;
    QStringList complete_model_ids_;
    QJsonArray listed_options_;  // the config options the model list was last made from
    bool models_emitted_ = false;  // the start's model list has been reported
    qint64 quota_read_at_ = 0;  // when the quota was last asked for, ms since the epoch
    bool quota_reported_ = false;
    QTimer login_timer_, login_answer_timer_;
    QString login_buffer_, login_url_, login_code_, login_last_line_, login_host_;
    // The login the last sign-in in this home named on success.
    QString signed_in_login_;
    QSet<QString> notice_messages_;  // the CLI's own notice messages, logged rather than shown
    bool signed_in_ = false;  // a sign-in in this home finished in this session
    bool login_browser_opened_ = false;  // the CLI opened the sign-in page itself
    bool login_asked_ = false;
};

}  // namespace edi_app
