// SPDX-License-Identifier: BSD-3-Clause
// One run of the assistant example matrix (tools/assistant_matrix.py, edi ADR-0124 §5): the desktop app opens one CLI
// example, connects the signed-in ChatGPT account with the chosen model, asks the built-in assistant to fit the example
// with Show actions on or off, waits for the turn to end and writes what happened. A developer tool, never shipped.
//
// The run's environment:
//   EDI_MATRIX_DIR      where the run's record goes (created)
//   EDI_MATRIX_PROJECT  the CLI example, a folder name under docs/user/cli
//   EDI_MATRIX_SHOW     1: Show actions on
//   EDI_MATRIX_MODEL    the model's id or listed name (default gpt-6.2-sol)
//   EDI_MATRIX_EFFORT   the reasoning effort (default medium)
//   EDI_MATRIX_PROMPT   the request (default: fit this project)
//   EDI_MATRIX_APPROVE  1: approve sending the project to ChatGPT; without it the run stops before connecting
//   EDI_MATRIX_LIMIT    seconds the turn may take (default 1800)
//   EDI_MATRIX_ANSWER   the reply to a question card with no recommended choice (default: no constraints)
//   EDI_MATRIX_ATTACH   intake run: data and structure files, separated by ';'. No project is opened; the files are
//                       attached to the request as a person would attach them.
//   EDI_MATRIX_ANSWERS  intake run: the person's answers, separated by ';'. A card takes the first option whose label
//                       contains one of them; a free-text card takes the next answer written as text:<reply>.
//   EDI_MATRIX_STEPS    a JSON file of later turns, each sent when the previous one ends: {"prompt": ..., "attach":
//                       [files], "answers": ..., "reset": true to press Reset project first}.
//
// A question card is answered as an unattended user would: its recommended choice, else EDI_MATRIX_ANSWER. The
// record lists each question and the answer given.
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSet>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QtQml/qqmlextensionplugin.h>
#include <cstdio>
#include <exception>
#include <string_view>
#include <utility>

#include "app_info.hpp"
#include "assistant_view_model.hpp"
#include "codex_agent.hpp"
#include "demo_driver.hpp"
#include "engine_setup.hpp"
#include "neutral_formats.hpp"
#include "project_view_model.hpp"
#include "row_table_model.hpp"
#include "online_fetch.hpp"
#include "run_log.hpp"
#include "scan_downloader.hpp"
#include "session.hpp"
#include "edi/assistant.hpp"
#include "edi/version.hpp"

Q_IMPORT_QML_PLUGIN(edi_appPlugin)

namespace edi_app {
namespace {

QString setting(const char* name, const QString& fallback) {
    const QString value = qEnvironmentVariable(name);
    return value.isEmpty() ? fallback : value;
}

QString sha256(const QByteArray& bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

QJsonObject project_inputs(const QString& path) {
    const QDir root(path);
    QDirIterator files(path, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                       QDirIterator::Subdirectories);
    QJsonObject hashes;
    while (files.hasNext()) {
        const auto info = files.nextFileInfo();
        if (info.isSymLink()) return {};
        if (info.isDir()) continue;
        QFile file(info.filePath());
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!info.isFile() || !file.open(QIODevice::ReadOnly) || !hash.addData(&file)) return {};
        hashes.insert(root.relativeFilePath(info.filePath()), QString::fromLatin1(hash.result().toHex()));
    }
    return hashes;
}

QJsonObject runtime_identity() {
    const QString executable = CodexAgent::executable();
    QFile file(executable);
    if (executable.isEmpty() || !file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) return {};
    QProcess version;
    version.start(executable, {QStringLiteral("--version")});
    if (!version.waitForFinished(3000) || version.exitStatus() != QProcess::NormalExit || version.exitCode()) return {};
    return {{"version", QString::fromUtf8(version.readAllStandardOutput()).trimmed()},
            {"sha256", QString::fromLatin1(hash.result().toHex())}};
}

class MatrixRun : public QObject {
   public:
    explicit MatrixRun(QQuickWindow& window) : QObject(&window), window_(window), dir_(qEnvironmentVariable("EDI_MATRIX_DIR")) {}

    void start() {
        auto* engine = qmlEngine(window_.contentItem());
        session_ = engine ? engine->singletonInstance<Session*>("edi.app", "Session") : nullptr;
        assistant_ = session_ ? session_->assistant() : nullptr;
        if (!assistant_ || dir_.path().isEmpty() || !dir_.mkpath(QStringLiteral(".")))
            return finish(QStringLiteral("refused"), QStringLiteral("no assistant or no EDI_MATRIX_DIR"));
        // Sending a project to a provider needs the person running the matrix to say so.
        if (qEnvironmentVariableIntValue("EDI_MATRIX_APPROVE") != 1)
            return finish(QStringLiteral("refused"), QStringLiteral("EDI_MATRIX_APPROVE=1 is not set"));
        runtime_ = runtime_identity();
        if (runtime_.isEmpty()) return finish(QStringLiteral("refused"), QStringLiteral("cannot identify the ChatGPT runtime"));
        window_.requestActivate();
        assistant_->setActionWindow(&window_);
        assistant_->setShowActions(qEnvironmentVariableIntValue("EDI_MATRIX_SHOW") != 0);
        const QString project = qEnvironmentVariable("EDI_MATRIX_PROJECT");
        intake_ = !qEnvironmentVariable("EDI_MATRIX_ATTACH").isEmpty();
        if (!read_steps()) return finish(QStringLiteral("refused"), QStringLiteral("cannot read EDI_MATRIX_STEPS"));
        if (intake_) return start_intake();
        const QString copy = copies_.isValid() ? copy_cli_project(project, QDir(copies_.path())) : QString();
        if (project.isEmpty() || copy.isEmpty())
            return finish(QStringLiteral("refused"), QStringLiteral("cannot copy ") + project);
        project_inputs_ = project_inputs(copy);
        QFile expected(dir_.filePath(QStringLiteral("project-inputs.json")));
        if (project_inputs_.isEmpty() || !expected.open(QIODevice::ReadOnly) ||
            QJsonDocument::fromJson(expected.readAll()).object() != project_inputs_)
            return finish(QStringLiteral("refused"), QStringLiteral("copied project inputs differ from the matrix checkout"));
        if (!session_->openProject(QUrl::fromLocalFile(copy)))
            return finish(QStringLiteral("refused"), QStringLiteral("cannot open ") + project);
        begin();
    }

   private:
    void begin() {
        // Every error dialog the window declares; the run records each one that opens.
        for (auto* object : window_.findChildren<QObject*>())
            if (QString::fromLatin1(object->metaObject()->className()).startsWith(QLatin1String("ErrorDialog")))
                dialogs_.append(object);
        clock_.start();
        step_.setInterval(250);
        connect(&step_, &QTimer::timeout, this, [this] { advance(); });
        step_.start();
    }
    // The files go to a scratch folder first, so the assistant's work never touches the checkout's copies.
    void start_intake() {
        const QDir scratch(copies_.path());
        for (const auto& path : qEnvironmentVariable("EDI_MATRIX_ATTACH").split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
            const QString target = scratch.filePath(QFileInfo(path).fileName());
            if (!copies_.isValid() || !QFile::copy(path, target))
                return finish(QStringLiteral("refused"), QStringLiteral("cannot copy ") + path);
            attachments_.append(QUrl::fromLocalFile(target));
        }
        project_inputs_ = project_inputs(copies_.path());
        QFile expected(dir_.filePath(QStringLiteral("project-inputs.json")));
        if (project_inputs_.isEmpty() || !expected.open(QIODevice::ReadOnly) ||
            QJsonDocument::fromJson(expected.readAll()).object() != project_inputs_)
            return finish(QStringLiteral("refused"), QStringLiteral("copied files differ from the matrix checkout"));
        add_answers(qEnvironmentVariable("EDI_MATRIX_ANSWERS"));
        begin();
    }
    void add_answers(const QString& answers) {
        for (const auto& answer : answers.split(QLatin1Char(';'), Qt::SkipEmptyParts))
            if (answer.startsWith(QLatin1String("text:"))) texts_.append(answer.mid(5).trimmed());
            else choices_.append(answer.trimmed());
    }
    // The later turns, their files copied beside the first turn's under turn-<n>.
    bool read_steps() {
        const QString path = qEnvironmentVariable("EDI_MATRIX_STEPS");
        if (path.isEmpty()) return true;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || !copies_.isValid()) return false;
        const auto steps = QJsonDocument::fromJson(file.readAll()).array();
        for (int at = 0; at < steps.size(); ++at) {
            const auto step = steps[at].toObject();
            Step next{step.value("prompt").toString(), step.value("answers").toString(), step.value("reset").toBool(), {}};
            const QDir folder(QDir(copies_.path()).filePath(QStringLiteral("turn-%1").arg(at + 1)));
            if (next.prompt.isEmpty() || !folder.mkpath(QStringLiteral("."))) return false;
            for (const auto& attached : step.value("attach").toArray()) {
                const QString source = attached.toString();
                const QString target = folder.filePath(QFileInfo(source).fileName());
                if (!QFile::copy(source, target)) return false;
                next.attach.append(QUrl::fromLocalFile(target));
            }
            steps_.append(next);
        }
        return !steps_.isEmpty();
    }
    // A turn ended: send the next one, after Reset project when it asks for one.
    bool next_turn() {
        if (steps_.isEmpty()) return false;
        const Step step = steps_.takeFirst();
        add_answers(step.answers);
        attachments_ = step.attach;
        attaching_ = false;
        next_prompt_ = step.prompt;
        resetting_ = step.reset;
        if (resetting_)
            if (QQuickItem* reset = find(QStringLiteral("appBar.button.reset"))) QMetaObject::invokeMethod(reset, "click");
        stage_ = 3;
        waited_ = 0;
        return true;
    }
    // Attach the files through the composer's own selection, then wait until every one is listed.
    bool attach_files() {
        auto* files = assistant_->selectedFiles();
        if (!attaching_) {
            const QString token = assistant_->beginFileSelection(true);
            if (token.isEmpty() || !assistant_->addSelectedFiles(token, attachments_)) {
                finish(QStringLiteral("error"), QStringLiteral("cannot attach the files: ") + assistant_->lastError());
                return false;
            }
            attaching_ = true;
        }
        return files && files->rowCount() >= attachments_.size();
    }
    void advance() {
        waited_ += step_.interval();
        for (const auto& dialog : std::as_const(dialogs_)) {
            const bool open = dialog && dialog->property("opened").toBool();
            if (open && !open_dialogs_.contains(dialog.data()))
                error_dialogs_.append(QJsonObject{{"title", dialog->property("title").toString()},
                                                  {"message", dialog->property("message").toString()},
                                                  {"seconds", static_cast<double>(clock_.elapsed()) / 1000.0}});
            if (open) open_dialogs_.insert(dialog.data());
            else open_dialogs_.remove(dialog.data());
        }
        const qint64 limit = 1000LL * setting("EDI_MATRIX_LIMIT", QStringLiteral("1800")).toLongLong();
        if (stage_ < 3 && waited_ > 120000) return finish(QStringLiteral("error"), QStringLiteral("could not connect: ") + assistant_->lastError());
        if (stage_ == 3 && waited_ > 15000) {
            if (assistant_->state() == QLatin1String("connecting"))
                return finish(QStringLiteral("error"), QStringLiteral("the selected ChatGPT model settings did not settle"));
            return finish(QStringLiteral("refused"), QStringLiteral("the requested ChatGPT model or effort is unavailable"));
        }
        switch (stage_) {
        case 0:  // the project open and calculated; an intake run starts with none
            if (auto* project = session_->project();
                !intake_ && (!project || project->calculating() || !project->viewSettled())) break;
            if (QQuickItem* tab = find(QStringLiteral("appBar.tab.project"))) QMetaObject::invokeMethod(tab, "click");
            assistant_->signIn();
            next();
            break;
        case 1:  // the outgoing-context offer, approved by EDI_MATRIX_APPROVE
            if (!assistant_->contextConsentIdentity().isEmpty() && !assistant_->connected())
                assistant_->acceptConnectionOffer(assistant_->contextConsentIdentity());
            if (!assistant_->connected() || !assistant_->draftAdmissionReady()) break;
            next();
            break;
        case 2:
            if (!assistant_->draftAdmissionReady() || waited_ < 1000) break;
            next();
            break;
        case 3:
            if (!approve_selection()) break;
            if (resetting_ && waited_ < 3000) break;
            if (!attachments_.isEmpty() && !attach_files()) break;
            // Attached files change what goes out, so the context is approved again, as the person would.
            if (assistant_->contextConsentRequired()) {
                if (!assistant_->contextConsentIdentity().isEmpty()) assistant_->acceptConnectionOffer(assistant_->contextConsentIdentity());
                break;
            }
            prompt_ = next_prompt_.isEmpty() ? setting("EDI_MATRIX_PROMPT", QStringLiteral("Fit this project.")) : next_prompt_;
            prompts_.append(prompt_);
            model_ = assistant_->selectedModel();
            effort_ = assistant_->selectedEffort();
            assistant_->send(prompt_);
            next();
            break;
        default:
            if (waited_ > limit) return finish(QStringLiteral("timeout"), QStringLiteral("the turn did not end"));
            if (answer_open_question()) break;
            if (waited_ < 3000 || assistant_->state() == QLatin1String("agent_active") ||
                assistant_->state() == QLatin1String("connecting"))
                break;
            if (assistant_->lastError().isEmpty() && next_turn()) break;
            finish(assistant_->lastError().isEmpty() ? QStringLiteral("ended") : QStringLiteral("error"), assistant_->lastError());
        }
    }
    bool approve_selection() {
        // Changing a model or effort restarts thread policy negotiation. Wait for its
        // acknowledgement before changing another setting or submitting the prompt.
        if (!assistant_->connected() || assistant_->state() != QLatin1String("idle") ||
            !assistant_->draftAdmissionReady()) return false;
        const auto requested = setting("EDI_MATRIX_MODEL", QStringLiteral("gpt-6.2-sol"));
        const auto effort = setting("EDI_MATRIX_EFFORT", QStringLiteral("medium"));
        const auto* models = assistant_->models();
        for (int i = 0; models && i < models->count(); ++i) {
            if (!models->get(i, QStringLiteral("available")).toBool()) continue;
            const auto id = models->text(i, QStringLiteral("id"));
            const auto title = models->text(i, QStringLiteral("displayName"));
            if (id != requested && title.compare(requested, Qt::CaseInsensitive) != 0) continue;
            if (assistant_->selectedModel() != id) {
                assistant_->setSelectedModel(id);
                return false;
            }
            if (!assistant_->availableEfforts().contains(effort)) return false;
            if (assistant_->selectedEffort() != effort) {
                assistant_->setSelectedEffort(effort);
                return false;
            }
            return true;
        }
        return false;
    }
    bool answer_open_question() {
        if (!assistant_->questionOpen()) return false;
        const auto question = assistant_->pendingQuestion();
        if (question.question_id.isEmpty() || question.sending || answered_.contains(question.question_id)) return true;
        answered_.insert(question.question_id);
        QString answer;
        // An intake run answers as the person did: a listed choice they named, else their next typed reply.
        for (const auto& option : question.options)
            for (const auto& choice : std::as_const(choices_))
                if (answer.isEmpty() && option.label.contains(choice, Qt::CaseInsensitive)) {
                    assistant_->chooseQuestionOption(question.question_id, option.id);
                    answer = option.label;
                }
        if (answer.isEmpty() && !texts_.isEmpty() && (question.allow_free_text || question.options.isEmpty())) {
            answer = texts_.takeFirst();
            assistant_->answerQuestion(question.question_id, answer);
        }
        for (const auto& option : question.options)
            if (answer.isEmpty() && !question.recommended.isEmpty() && (option.id == question.recommended || option.label == question.recommended)) {
                assistant_->chooseQuestionOption(question.question_id, option.id);
                answer = option.label;
            }
        if (answer.isEmpty()) {
            answer = setting("EDI_MATRIX_ANSWER", QStringLiteral("No constraints: use the defaults."));
            if (question.allow_free_text || question.options.isEmpty())
                assistant_->answerQuestion(question.question_id, answer);
            else if (!question.options.isEmpty()) {
                assistant_->chooseQuestionOption(question.question_id, question.options.constFirst().id);
                answer = question.options.constFirst().label;
            }
        }
        QJsonArray labels;
        for (const auto& option : question.options) labels.append(option.label);
        questions_.append(QJsonObject{{"question", question.text}, {"options", labels}, {"answer", answer}});
        return true;
    }
    void next() {
        ++stage_;
        waited_ = 0;
    }
    QQuickItem* find(const QString& name) const {
        QList<QQuickItem*> all{window_.contentItem()};
        for (int at = 0; at < all.size(); ++at) {
            if (all[at]->objectName() == name) return all[at];
            all.append(all[at]->childItems());
        }
        return nullptr;
    }
    // The conversation as the panel holds it: each row's kind, text, status and payload.
    QJsonArray transcript() const {
        QJsonArray rows;
        auto* model = assistant_ ? assistant_->messages() : nullptr;
        if (!model) return rows;
        const auto roles = model->roleNames();
        for (int row = 0; row < model->rowCount(); ++row) {
            QJsonObject item;
            for (auto role = roles.cbegin(); role != roles.cend(); ++role)
                item.insert(QString::fromUtf8(role.value()), QJsonValue::fromVariant(model->index(row, 0).data(role.key())));
            rows.append(item);
        }
        return rows;
    }
    void write(const QString& name, const QByteArray& bytes) const {
        QFile file(dir_.filePath(name));
        if (file.open(QIODevice::WriteOnly)) file.write(bytes);
    }
    void finish(const QString& outcome, const QString& message) {
        step_.stop();
        QJsonObject record{{"outcome", outcome},
                           {"message", message},
                           {"project", qEnvironmentVariable("EDI_MATRIX_PROJECT")},
                           {"project_inputs", project_inputs_},
                           {"show_actions", qEnvironmentVariableIntValue("EDI_MATRIX_SHOW") != 0},
                           {"edi_revision", QString::fromUtf8(edi::build_commit())},
                           {"instructions_sha256", sha256(QByteArray::fromStdString(edi::assistant::instructions()))},
                           {"runtime", runtime_},
                           {"model", model_},
                           {"effort", effort_},
                           {"submitted_prompt", prompt_},
                           {"prompts", QJsonArray::fromStringList(prompts_)},
                           {"seconds", clock_.isValid() ? static_cast<double>(clock_.elapsed()) / 1000.0 : 0.0},
                           {"state", assistant_ ? assistant_->state() : QString()},
                           {"questions", questions_},
                           {"error_dialogs", error_dialogs_}};
        if (assistant_) {
            write(QStringLiteral("transcript.json"), QJsonDocument(transcript()).toJson(QJsonDocument::Indented));
            write(QStringLiteral("work-report.json"), assistant_->workReportDocument().toUtf8());
        }
        write(QStringLiteral("record.json"), QJsonDocument(record).toJson(QJsonDocument::Indented));
        std::fprintf(stdout, "assistant-matrix: %s %s\n", qPrintable(outcome), qPrintable(message));
        const int code = outcome == QLatin1String("ended") ? 0 : 1;
        QTimer::singleShot(0, this, [code] { QCoreApplication::exit(code); });
    }

    QQuickWindow& window_;
    QDir dir_;
    QPointer<Session> session_;
    QPointer<AssistantViewModel> assistant_;
    QTemporaryDir copies_;
    QTimer step_;
    QElapsedTimer clock_;
    int stage_ = 0, waited_ = 0;
    QSet<QString> answered_;
    QJsonArray questions_;
    QJsonObject runtime_;
    QJsonObject project_inputs_;
    QString prompt_, model_, effort_;
    bool intake_ = false, attaching_ = false;
    QList<QUrl> attachments_;
    QStringList choices_, texts_, prompts_;
    struct Step {
        QString prompt, answers;
        bool reset = false;
        QList<QUrl> attach;
    };
    QList<Step> steps_;
    QString next_prompt_;
    bool resetting_ = false;
    QList<QPointer<QObject>> dialogs_;
    QSet<QObject*> open_dialogs_;
    QJsonArray error_dialogs_;
};

int run(int argc, char** argv) {
    finish_each_garbage_collection();
    select_freetype_engine(argc, argv);
    QGuiApplication app(argc, argv);
    edi_app::use_neutral_formats();
    QGuiApplication::setOrganizationName(settings_organisation());
    QGuiApplication::setApplicationName(QStringLiteral("EasyDiffraction"));
    use_design_font();
    require_freetype_engine();
    QSurfaceFormat format = QSurfaceFormat::defaultFormat();
    format.setRedBufferSize(8);
    format.setGreenBufferSize(8);
    format.setBlueBufferSize(8);
    QSurfaceFormat::setDefaultFormat(format);
    // The person's own settings and accounts stay untouched: the run keeps its settings in its own folder.
    use_fresh_settings();
    RunLog run_log({run_log_directory()});
    RunLog::install(&run_log);
    run_log.start(run_log_header());
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &run_log, &RunLog::finish);
    const auto settled = qScopeGuard([] { ScanDownloader::settle(); });  // last, as in the app
    QQmlApplicationEngine engine;
    configure_engine(engine);
    engine.loadFromModule("edi.app", "Main");
    auto* window = engine.rootObjects().isEmpty() ? nullptr : qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
    if (window == nullptr) return 1;
    window->resize(1280, 768);
    auto* matrix = new MatrixRun(*window);
    QTimer::singleShot(1000, matrix, [matrix] { matrix->start(); });
    const int code = QGuiApplication::exec();
    stop_worker_reads();  // before the wait, as in the app
    QThreadPool::globalInstance()->clear();
    QThreadPool::globalInstance()->waitForDone();
    return code;
}

}  // namespace
}  // namespace edi_app

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--build-revision") {
        std::puts(edi::build_commit());
        return 0;
    }
    try {
        return edi_app::run(argc, argv);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "edi_app_assistant_matrix: %s\n", error.what());
        return 1;
    }
}
