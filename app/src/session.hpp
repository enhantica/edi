// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_SESSION_HPP
#define EDI_APP_SESSION_HPP

#include <QVariantMap>
#include <QPair>
#include <QByteArray>
#include <QFile>
#include <QJSValue>
#include <QList>
#include <QObject>
#include <QTemporaryDir>
#include <QPointer>
#include <QScopeGuard>
#include <chrono>
#include <optional>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QtQml/qqmlregistration.h>
#include <functional>
#include <memory>
#include <vector>

#include "assistant_values.hpp"
#include "assistant_work_report.hpp"
#include "example_list_model.hpp"
#include "online_search.hpp"
#include "online_sources.hpp"
#include "collection_examples.hpp"
#include "label_registry.hpp"
#include "project_view_model.hpp"
#include "recovery_copy.hpp"
#include "row_table_model.hpp"
#include "save_as_request.hpp"
#include "untitled_operation.hpp"
// The assistant, in a build that carries it (EDI_APP_ASSISTANT, ADR-0023 §6); its reset inputs type is named here
// so the replacement contract reads the same either way.
#if EDI_APP_ASSISTANT
#include "assistant_view_model.hpp"
#else
class QNetworkAccessManager;

namespace edi_app {
class AssistantViewModel;
struct SessionResetInputs;  // never made in a build without the assistant
}
#endif

class QQmlEngine;
class QJSEngine;
namespace edi {
struct ProjectFiles;
}
#include "web_storage.hpp"

namespace edi_app {

class LoadAttempt;

// A program the core imports projects from or exports them to (edi ADR-0098), as the Load and Save project menus list
// it: `key` for object names, `program`, `hint` (a suffix) and, for an importer, `nameFilter` for a file chooser.
struct ProjectProgram {
    Q_GADGET
    QML_VALUE_TYPE(projectProgram)
    Q_PROPERTY(QString key MEMBER key CONSTANT)
    Q_PROPERTY(QString program MEMBER program CONSTANT)
    Q_PROPERTY(QString hint MEMBER hint CONSTANT)
    Q_PROPERTY(QString nameFilter MEMBER nameFilter CONSTANT)
    Q_PROPERTY(QString webAccept MEMBER webAccept CONSTANT)
    Q_PROPERTY(bool webSeveral MEMBER webSeveral CONSTANT)

   public:
    QString key, program, hint, nameFilter;
    // The browser's chooser: the suffixes it offers (empty: any file) and whether it takes several files, a project's
    // data files with it.
    QString webAccept = {};
    bool webSeveral = false;
    bool operator==(const ProjectProgram&) const = default;
};

// One calibration value read back from a saved experiment for a tutorial.
struct SavedInstrumentTerm {
    Q_GADGET
    QML_VALUE_TYPE(savedInstrumentTerm)
    Q_PROPERTY(QString experimentName MEMBER experimentName CONSTANT)
    Q_PROPERTY(QString tag MEMBER tag CONSTANT)
    Q_PROPERTY(double value MEMBER value CONSTANT)

   public:
    QString experimentName, tag;
    double value = 0.0;
    bool operator==(const SavedInstrumentTerm&) const = default;
};

// The app's one list of messages (edi ADR-0017 §14): the warnings the last open reported and the errors the
// views used to show in red — a calculation refusal, one row per distinct refusal — and information entries (why an
// estimate subtracted or ignored the calculated peaks). Roles `message` and `severity` ("warning", "error" or
// "information"). The one source of the status bar's warnings item and its popup.
class WarningListModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the session")
    // How many of the listed warnings and errors have not been viewed yet, information notes left out (the status
    // bar's Messages alert; edi ADR-0017 §14, whose number is now every listed row, owner record 2026-11-29): all of a fresh
    // open's, none once the Messages dialog has shown them, and a message raised later again. Each message carries its own viewed state and the count is derived from them, so
    // removing one (a dismissal, a withdrawn refusal) takes away exactly its own share.
    Q_PROPERTY(int unviewedCount READ unviewedCount NOTIFY unviewedCountChanged)

   public:
    explicit WarningListModel(QObject* parent);
    // Replace every message with the open's warnings (a new open), each with its project file when it has one.
    void setMessages(const QStringList& messages, const QStringList& sources = {});
    // The key of a file's warning: its origin (`load-file:` from the open, `text-apply:` from a Text-tab state), the
    // file, then the text. With an empty text, the start every key of that file and origin shares.
    static QString fileKey(const QString& origin, const QString& file, const QString& text);
    // List a message under `key` unless one is listed there already (a dismissed one is listed again);
    // withdraw the one under `key`; the keys listed that start with `prefix`.
    void post(const QString& key, const QString& text, const QString& severity);
    void withdraw(const QString& key);
    void withdrawText(const QString& text);
    QStringList keys(const QString& prefix) const;
    // Whether a message is listed under exactly `key`.
    bool lists(const QString& key) const;
    int unviewedCount() const { return unviewed_; }
    Q_INVOKABLE void markViewed();
    // Remove one warning (by its row) or all of them.
    Q_INVOKABLE void dismiss(int row);
    Q_INVOKABLE void dismissAll();

   signals:
    void unviewedCountChanged();

   private:
    struct Message {
        int id = 0;  // the row's key while it is listed
        QString key;
        QString text;
        QString severity;
        bool viewed = false;
    };
    // After any change of the list: its rows to the table, then the count.
    void changed();
    void publish();
    void recount();
    std::vector<Message> messages_;
    int next_id_ = 1;
    int unviewed_ = 0;
};

// The app's one session: opens, creates and closes the project. The project is replaced only by
// those three calls (I5); a refused open leaves the open project untouched and names the refusal
// in `lastError`.
class Session : public QObject {
    Q_OBJECT
#if EDI_APP_ASSISTANT
    // The assistant's project reset inputs, named by the replacement contract either way.
    using SessionResetInputs = AssistantViewModel::ProjectResetInputs;
#endif
    QML_ELEMENT
    QML_SINGLETON
#if EDI_APP_ASSISTANT
    Q_PROPERTY(edi_app::AssistantViewModel* assistant READ assistant CONSTANT)
#endif
    Q_PROPERTY(bool assistantWorkReportsAutomatic READ assistantWorkReportsAutomatic CONSTANT)
    Q_PROPERTY(edi_app::ProjectViewModel* project READ project NOTIFY projectChanged)
    Q_PROPERTY(bool hasProject READ hasProject NOTIFY hasProjectChanged)
    /// An example from an online collection is being fetched; its project opens, or loadFailed fires, when this clears.
    Q_PROPERTY(bool openingExample READ openingExample NOTIFY openingExampleChanged)
    /// A project is being opened: an example fetched, or a browser open waiting for its file. Saving every dataset's
    /// pattern waits for it (edi ADR-0145).
    Q_PROPERTY(bool opening READ opening NOTIFY openingChanged)
    /// Bytes transferred for the current example request; a negative total means unknown.
    Q_PROPERTY(qint64 exampleDownloadReceived READ exampleDownloadReceived NOTIFY exampleDownloadReceivedChanged)
    Q_PROPERTY(qint64 exampleDownloadTotal READ exampleDownloadTotal NOTIFY exampleDownloadTotalChanged)
    /// Why no example project can be opened: every online source holding projects failed. Empty otherwise.
    Q_PROPERTY(QString examplesNotice READ examplesNotice NOTIFY examplesNoticeChanged)
    // A project set aside while a tutorial works in its own (edi ADR-0064), and whether it has unsaved changes.
    Q_PROPERTY(bool hasProjectSetAside READ hasProjectSetAside NOTIFY projectSetAsideChanged)
    Q_PROPERTY(bool projectSetAsideModified READ projectSetAsideModified NOTIFY projectSetAsideModifiedChanged)
    // The set-aside project's name; empty when no project was open (edi ADR-0064).
    Q_PROPERTY(QString projectSetAsideName READ projectSetAsideName NOTIFY projectSetAsideNameChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(edi_app::ExampleListModel* examples READ examples CONSTANT)
    Q_PROPERTY(edi_app::OnlineSourcesModel* onlineSources READ onlineSources CONSTANT)
    Q_PROPERTY(edi_app::OnlineSearch* onlineSearch READ onlineSearch CONSTANT)
    Q_PROPERTY(edi_app::WarningListModel* loadWarnings READ loadWarnings CONSTANT)
    // The bundled example the open project came from, empty for a project opened from its directory
    // or created (its extracted location is a temporary directory, not the user's).
    Q_PROPERTY(QString openedExample READ openedExample NOTIFY openedExampleChanged)
    // The .zip the open project was unpacked from, by file name, until it is saved somewhere (edi ADR-0052).
    Q_PROPERTY(QString openedArchive READ openedArchive NOTIFY openedArchiveChanged)
    // Where the project is, as the Project page shows it (edi ADR-0052): its folder or .zip, or, when it has none of
    // its own yet, what it came from ("Not saved yet: …"); never an internal temporary path.
    Q_PROPERTY(QString locationText READ locationText NOTIFY locationTextChanged)
    // Where the open project is, as the Description tab shows it: its directory, for an example the working
    // copy a save writes (edi ADR-0017 §9). The demo shows the working copy's temporary root as
    // "<temporary>", so its images do not change with the run's directory.
    Q_PROPERTY(QString projectLocation READ projectLocation NOTIFY projectLocationChanged)
    // Whether Save must ask where (edi ADR-0017 §13): a project with no directory yet, or a bundled example's
    // temporary working copy, is saved as.
    Q_PROPERTY(bool needsSaveAs READ needsSaveAs NOTIFY needsSaveAsChanged)
    // An untitled project (the owner, 2026-11-19): the one the Project page holds in memory before the user names it.
    // Structure and Experiment work on it at once; its first Save opens Create project, which names and saves it.
    Q_PROPERTY(bool untitled READ untitled NOTIFY untitledChanged)
    // The recovery copies of untitled projects a stop left on the desktop, newest first: each {id, written}, its lock
    // held by this app until it is opened, discarded or kept for later (edi ADR-0052, "The recovery copy").
    Q_PROPERTY(QList<edi_app::RecoveryOffer> recoveryOffers READ recoveryOffers NOTIFY recoveryOffersChanged)
    // The open untitled operation's id (ADR-0100), 0 when none is open.
    Q_PROPERTY(quint64 untitledOperationId READ untitledOperationId NOTIFY untitledOperationChanged)
    // The selected figure palette (Preferences): a project created or opened takes its first colour positions in it
    // (ADR-0038), so it opens as it would if the palette had been chosen with it open.
    Q_PROPERTY(QString colourScheme READ colourScheme WRITE setColourScheme NOTIFY colourSchemeChanged)

   public:
    explicit Session(QObject* parent, AssistantWorkReportOptions options = {});
    static Session* create(QQmlEngine* engine, QJSEngine* script_engine);
#if EDI_APP_ASSISTANT
    AssistantViewModel* assistant() const { return assistant_; }
#endif
    bool assistantWorkReportsAutomatic() const { return work_report_options_.automatic; }
#if EDI_APP_ASSISTANT && !defined(__EMSCRIPTEN__)
    Session(edi::assistant::native::NativeDependencies, QObject* parent=nullptr, AssistantWorkReportOptions options={});
#endif
    ~Session() override;

    ProjectViewModel* project() const { return project_; }
    bool hasProject() const { return project_ != nullptr; }
    bool openingExample() const { return opening_example_; }
    bool opening() const { return opening_example_ || web_opens_ > 0; }
    /// The session the app runs, for code with no path to it; none before it is made or after it is gone.
    static Session* current() { return current_; }
    qint64 exampleDownloadReceived() const { return example_download_received_; }
    qint64 exampleDownloadTotal() const { return example_download_total_; }
    QString examplesNotice() const;
    /// Make a temporary folder for a tutorial action. Include the collection inputs for a step that reads them:
    /// the files named in `names`, or the onboarding tutorials' two when it is empty.
    /// tutorialFilesStaged brings the folder, tutorialFilesFailed the reason, each with the returned request number.
    Q_INVOKABLE int stageTutorialFiles(bool includeInputs = true, const QStringList& names = {});
    /// The same files written where the user chose, or handed to the browser to download; tutorialFilesSaved or
    /// tutorialFilesFailed follows with the request number returned here.
    Q_INVOKABLE int saveTutorialFiles(const QUrl& folder, const QStringList& names = {});
    /// A Stop, a new tutorial run or the panel closing: no earlier staging or saving request writes or answers.
    Q_INVOKABLE void cancelTutorialFiles();
    QString lastError() const { return last_error_; }
    ExampleListModel* examples() const { return examples_; }
    OnlineSourcesModel* onlineSources() const { return online_sources_; }
    OnlineSearch* onlineSearch() const { return online_search_; }
    WarningListModel* loadWarnings() const { return warnings_; }
    QString openedExample() const { return opened_example_; }
    QString openedArchive() const { return opened_archive_; }
    QString locationText() const;
    // The folder holding `path` when it exists, else empty: the folder of the last project opened, where a new project
    // goes unless one was chosen.
    Q_INVOKABLE QString existingParentFolder(const QString& path) const;
    /// Whether a file, folder or link already sits at `path` (a new project's location, before it is written).
    Q_INVOKABLE bool locationExists(const QString& path) const;
    QString projectLocation() const;
    bool needsSaveAs() const;
    bool untitled() const { return untitled_; }
    // Opens an untitled project when none is open (the Project page does, as it opens): false when one is open
    // already or it cannot be made. `suRule` and `reportLibraries` are the new-project preferences.
    Q_INVOKABLE bool startUntitledProject(const QString& suRule = QStringLiteral("iucr_99"), bool reportLibraries = false);
    // Naming the untitled project as one operation (ADR-0100). `beginUntitled` opens one for `origin`
    // ("manual-create" or "save") and returns its id, which the Create dialog carries: a second request of the same
    // origin for the same project while one asks is that one (0 when there is no untitled project). Only an answer for
    // the open id counts: `acceptUntitled` names the project and saves it at `location` (empty: the browser),
    // `replace` only over the folder `approveUntitledReplace` recorded for that id when the user confirmed Replace;
    // `rejectUntitled` is the dialog's Cancel. The result is `untitledSettled(id, state)`, once per id.
    Q_INVOKABLE quint64 beginUntitled(const QString& origin, const QString& action = QString());
    quint64 beginUntitledWith(UntitledOperation::Origin origin, std::function<void()> continuation,
                              const QString& action = QString());
    Q_INVOKABLE bool acceptUntitled(quint64 id, const QString& name, const QString& description,
                                    const QString& location = QString(), const QString& title = QString(),
                                    const QString& authors = QString(), bool replace = false,
                                    const QString& webFolder = QString());
    Q_INVOKABLE void rejectUntitled(quint64 id);
    // The Replace confirmation for operation `id`: records which folder at `location` the user agreed to replace (its
    // identity, and its project.edi's). False, with nothing recorded, when that cannot be read.
    Q_INVOKABLE bool approveUntitledReplace(quint64 id, const QString& location);
    quint64 untitledOperationId() const;
    // The open operation's id while its dialog asks, else 0: a Create dialog opening binds to it.
    Q_INVOKABLE quint64 askingUntitledId() const;
    // Counts the projects published, a close included. A page's queued work notes it when queued and does nothing
    // once it has moved: the project that work was for is gone.
    Q_INVOKABLE double projectGeneration() const { return static_cast<double>(project_generation_); }
    /// Canonical source of the current project, when it was opened through openProject.
    Q_INVOKABLE QString openedProjectLocation() const;
    QString colourScheme() const { return colour_scheme_; }
    void setColourScheme(const QString& scheme);

    // Open a project from its folder, its project.edi or a .zip of the folder; only `file:` URLs (edi ADR-0052). An
    // archive unpacks into a temporary folder: the project has no folder of its own until Save asks where to keep it.
    // The file the last reported load failure carried (loadFailed), empty when it carried none. Forgotten once asked for.
    Q_INVOKABLE QString takeFailedFile();
    Q_INVOKABLE bool openProject(const QUrl& location);
    // openProject for a scripted capture: a folder runs in a temporary copy, as a read-only one does, so a fit never
    // writes into it.
    bool openProjectCopy(const QUrl& location);
    // Whether `path` lies in the system's temporary folder, where downloaded examples and working copies go: such a
    // place is never a recent project (the owner, 2026-11-16).
    Q_INVOKABLE bool isTemporaryPath(const QString& path) const;
    // Open a bundled example: extracted to this session's temporary directory, then opened whole.
    Q_INVOKABLE bool openExample(const QString& exampleId);
    // A new empty project; with a `location` it is saved there at once, so it is that folder's project from the start
    // and Save writes in place (the owner, 2026-10-08). A refused save keeps the project, unsaved, and says why.
    // `suRule` is the preference's rule for standard uncertainties, "iucr_19" or "iucr_99". A title
    // and authors go into `_metadata` as the Project page writes them; an empty title keeps the default one.
    // `reportLibraries` is the preference for whether its saved HTML reports embed their chart libraries, written into
    // the new project's `_report.html_offline` (ADR-0036 §7); no other project takes the preference.
    /// `replace` writes the new project over a project folder already at `location`, through the ordinary save
    /// (the user confirmed the prompt); without it an existing location is refused.
    Q_INVOKABLE bool createProject(const QString& name, const QString& description, const QString& location = QString(),
                                   const QString& suRule = QStringLiteral("iucr_99"), const QString& title = QString(),
                                   const QString& authors = QString(), bool reportLibraries = false, const QString& assistantIntent = QString(),
                                   bool replace = false);
    // `untitledId`: the untitled operation the Create dialog answered; 0 for a Create that came without one.
    // `webFolder`: the key of the folder the dialog picked in the browser (pickWebFolder).
    Q_INVOKABLE edi_app::ProjectCreationResult createProjectWithOutcome(const QString&,const QString&,const QString&,const QString&,const QString&,const QString&,bool,const QString&,bool replace = false,quint64 untitledId = 0,const QString& webFolder = QString());
    Q_INVOKABLE bool creationOutcomeCurrent(const edi_app::ProjectCreationResult&) const;
    Q_INVOKABLE void closeProject();
    // A tutorial's project (edi ADR-0064): the open project, unsaved changes and all, is set aside rather than closed
    // while a bundled example or a new empty project opens. False, with nothing set aside, when that fails.
    Q_INVOKABLE bool openExampleAside(const QString& exampleId);
    Q_INVOKABLE bool createProjectAside(const QString& name, const QString& description);
    // Sets the open project aside, as the two above do, and leaves no project open: a tutorial whose user creates its
    // project (edi ADR-0064).
    Q_INVOKABLE bool setProjectAside();
    // The set-aside project back in place of the tutorial's, which is closed; with none set aside, no project. True
    // only when what was set aside is open at the end, the empty workspace included: false when nothing was set
    // aside, or when a save holding the open project refused it (`lastError` says why) or another project took its
    // place meanwhile.
    Q_INVOKABLE bool restoreProjectSetAside();
    // The tutorial's project is kept: the set-aside project is closed.
    Q_INVOKABLE void dropProjectSetAside();
    bool hasProjectSetAside() const { return aside_.has_value(); }
    bool projectSetAsideModified() const;
    QString projectSetAsideName() const;
    // The open project's calculation refusals into the message list, after each recalculation (§14).
    void syncCalculationMessages();
    void syncFitMessages();
    void syncTextMessages();
    // Save the open project to its directory, or into `directory` (a `file:` URL), which then is its
    // directory. False, with `lastError` the core's message, when the write is refused; `save` refuses
    // when the project must be saved as.
    Q_INVOKABLE bool save();
    // Whether the user's last save has neither ended nor been refused: it waits for a change to be calculated, for the
    // answer about its data or for the plan made again. It ends with `deferredSaveSettled`.
    Q_INVOKABLE bool saveGoesOn() const { return save_open_; }
    /// The answer to saveDataChoiceNeeded `request`: "copy", "linked" or "cancel". The save that asked runs again with
    /// it, unless another question was asked since or the project was replaced: then nothing is saved.
    Q_INVOKABLE void answerSaveData(int request, const QString& choice);
    /// The answer to saveOverwriteNeeded `request`: the save goes on over the files it named, or ends with nothing
    /// written. A question of a project replaced since has no answer.
    Q_INVOKABLE void answerSaveOverwrite(int request, bool overwrite);
    /// Save as's Measured data row (edi ADR-0088 point 5): the next save copies linked data into the project ("copy") or
    /// keeps it linked ("linked"), answering its question in advance; anything else clears it. Used by that save only.
    // How a replaced file goes to the system's trash; a test puts its own here.
    static inline std::function<bool(const QString&)> trashFile = [](const QString& file) { return QFile::moveToTrash(file); };
    Q_INVOKABLE void setNextSaveData(const QString& choice);
    /// Export a FullProf copy under the selected parent directory and keep the EDI project open.
    Q_INVOKABLE bool exportFullProf(const QUrl& parentDirectory, bool fixed);
    /// The core's project importers (edi ADR-0098), in the Load project menu's order; `hint` is the first suffix.
    Q_INVOKABLE QList<edi_app::ProjectProgram> projectImporters() const;
    // The answer to a browser chooser that copied a project into `root` in memory: opens it there, or frees `root`.
    // Public for the app's tests, which answer it without a browser.
    WebStorage::Answer webOpenAnswer(const QString& root, bool fromFile = true, bool recovery = false,
                                     const QJSValue& tutorialOwnsChooser = {});
    /// The browser was asked (WebFiles.openFiles) for `program`'s project to import over the project open now.
    Q_INVOKABLE void expectImport(int request, const QString& program);
    /// The files of `request`, the data files a project names among them. Another project opened since, or a newer open,
    /// takes the request's place; edits made since refuse it. The copies go once the project is read or refused.
    Q_INVOKABLE void importUploaded(int request, const QList<QUrl>& files);
    /// The core's project exporters, in the Save project as menu's order; no `nameFilter`.
    Q_INVOKABLE QList<edi_app::ProjectProgram> projectExporters() const;
    /// Export a copy for `program` as `<project>-<key>` under the selected parent directory; the project stays open.
    Q_INVOKABLE bool exportProjectCopy(const QString& program, const QUrl& parentDirectory);
    // saveProjectAs into a folder.
    Q_INVOKABLE bool saveAs(const QUrl& directory);
    // Save as (edi ADR-0052): into the folder or the .zip `target` (a `file:` URL), as `zip` says. A project saved as a
    // .zip keeps the archive as its location and every later Save rewrites it. With `copy` the project is written
    // there as it stands and stays where it is: a copy. `target` is a name
    // nothing has yet (ADR-0052). False, with `lastError` saying why, when it cannot be written.
    Q_INVOKABLE bool saveProjectAs(const QUrl& target, bool zip, bool copy);
    // The same for a place a person chooses in the system's dialog and, where a file is there, confirms replacing: a
    // .zip or .h5 file is replaced, and the project's own place is a Save. The request begins as the dialog opens and
    // takes the answer to the data question given before.
    Q_INVOKABLE int beginSaveAs(bool copy);
    // Whether `request` is still the last one, for the open project.
    Q_INVOKABLE bool saveAsCurrent(int request) const;
    // The dialog's answer; `ending` is added to a name without one. The path to ask about, when that names a file the
    // dialog did not ask about; else empty.
    Q_INVOKABLE QString answerSaveAs(int request, const QUrl& target, bool zip, const QString& ending);
    Q_INVOKABLE bool finishSaveAs(int request);
    // Ends `request`; false when it had ended.
    Q_INVOKABLE bool cancelSaveAs(int request);
    // A project opened from or saved as a .zip keeps its reports inside it: after Save report wrote them into the folder
    // the project works in, the archive is rewritten from that folder (the owner, 2026-10-27). Nothing to do for a
    // folder project. An empty string, else why the archive could not be written.
    Q_INVOKABLE QString writeBackReports();
    Q_INVOKABLE void clearError();
    // A change a page could not make (the owner, 2026-11-19): said in the app's error popup (`refused`) and kept as an
    // error in the Messages center; the page keeps its previous value.
    Q_INVOKABLE void reportRefusal(const QString& message);
    // Where Save project as starts, with the name filled in (owner, 2026-10-25): the project's own folder or .zip
    // name (the project's name for one with neither), `.zip` for an archive, in the folder the project is in, else in
    // the user's documents.
    Q_INVOKABLE QUrl suggestedSaveTarget(bool zip) const;
    Q_INVOKABLE bool assistantSaveAsCurrent(const QString& token) const;
    Q_INVOKABLE QUrl assistantSaveAsTarget(const QString& token, bool zip) const;
    Q_INVOKABLE bool completeAssistantSaveAs(const QString& token, const QUrl& target, bool zip, bool copy);
    Q_INVOKABLE void cancelAssistantSaveAs(const QString& token);

    // The web app (edi ADR-0052 §9). Every project there has a place: the browser's own storage, or in Chrome and Edge
    // a folder or a .zip on the disk; Save writes into it, never a download.
    // Asks for a project "folder" or "zip" and opens it: from the disk where the browser can write it back, else as a
    // copy kept in the browser.
    Q_INVOKABLE void openWebProject(const QString& kind, const QJSValue& tutorialOwnsChooser = {});
    // The same Open with unsaved changes: the browser allows its picker only on the click, so the project is picked
    // first and `picked` gets a number for it. It opens with openPickedWebProject once the changes are saved or let
    // go, or goes with dropPickedWebProject.
    Q_INVOKABLE void pickWebProject(const QString& kind, const QJSValue& picked);
    Q_INVOKABLE void openPickedWebProject(int pick);
    Q_INVOKABLE void dropPickedWebProject(int pick);
    // The browser chooses a name and a memory copy, not a local canonical path. Both values are empty after a
    // different project opens or the chooser cannot identify the accepted copy.
    Q_INVOKABLE QString openedWebProjectName() const;
    Q_INVOKABLE QString openedWebProjectFingerprint() const;
    // Reopens a stored place, or the unsaved state kept for it (`recovery`).
    Q_INVOKABLE void openStoredProject(const QString& key, bool recovery);
    // Save as onto the disk, where the browser can write it: a "folder" or a "zip" the user picks becomes the
    // project's place, or with `copy` only receives a copy.
    Q_INVOKABLE void saveWebProjectAs(const QString& kind, bool copy, const QJSValue& tutorialOwnsSave = {});
    // The Create dialog's Location in a browser that can write the disk (ADR-0052): the user picks the folder in which
    // the project folder is made, and `answered` gets its key and name, both empty when none was picked.
    Q_INVOKABLE void pickWebFolder(const QJSValue& answered);
    // Save as where the browser cannot write the disk: a copy of the project, as saved, handed to the browser as a
    // .zip; the project and the browser's storage are left as they are.
    Q_INVOKABLE void downloadWebProject(const QJSValue& tutorialOwnsSave = {}, const QString& tutorialDownloadName = {},
                                        bool h5 = false);
    // The unsaved state kept for the open project is no longer wanted (its changes were discarded).
    Q_INVOKABLE void discardKeptChanges();
    QList<RecoveryOffer> recoveryOffers() const;
    // Opens the offered recovery copy `id` as an untitled, modified project with an empty history; the copy is then
    // that project's own. A copy that does not load stays offered, and the error names its folder.
    Q_INVOKABLE bool openRecovery(const QString& id);
    // Deletes the offered recovery copy `id`.
    // False, with lastError saying so, when the copy could not be marked deleted: a later start may offer it again.
    Q_INVOKABLE bool discardRecovery(const QString& id);
    // Lets go of the offered recovery copy `id`: it stays, and the next start offers it again.
    Q_INVOKABLE void keepRecoveryForLater(const QString& id);
    /// Whether a saved project directory is present on disk.
    Q_INVOKABLE bool projectDirectoryExists(const QString& path) const;
    /// Turn a native directory path into the file URL accepted by openProject.
    Q_INVOKABLE QUrl projectDirectoryUrl(const QString& path) const;
    // The instrument terms of every experiment of a saved project folder, read back from its files.
    // Empty when the folder cannot be read.
    Q_INVOKABLE QList<edi_app::SavedInstrumentTerm> savedInstrumentTerms(const QString& folder) const;
    // The same for the last browser download a tutorial asked for, read from its staged copy before it was archived.
    Q_INVOKABLE QList<edi_app::SavedInstrumentTerm> webSavedInstrumentTerms() const { return web_saved_terms_; }

    // Every name and number a page shows, from crysta's dictionary through the core's display bridge: an item's
    // label, units and tooltip (the label and the `.edi` name it labels), a selector option's name, a category's
    // title, and a value in the item's display format. `uid` is `category.name`; `variant` the token its label or
    // format depends on (an ADP's type). An item the dictionary lacks shows its uid, so the page still reads.
    Q_INVOKABLE QString label(const QString& uid, const QString& variant = QString()) const;
    // An option's tag chip (app/examples/tags.json); `family` a tags.json family
    // ("sampleForm", "probe", ...) and `token` the option. The type popups show the label beside each option.
    Q_INVOKABLE edi_app::TagChip tag(const QString& family, const QString& token) const;
    // An irrep label as the app shows it (irrep_label.hpp).
    Q_INVOKABLE QString irrepLabel(const QString& irrep) const;
    Q_INVOKABLE QString units(const QString& uid, const QString& variant = QString()) const;
    // A fittable parameter's tooltip is its full name (app/data/parameter_names.tsv); any other item's is its label and
    // `.edi` name.
    Q_INVOKABLE QString tooltip(const QString& uid, const QString& variant = QString()) const;
    // A fittable parameter's sidebar title (Fractional x, Moment |M|), the long form of its column's header; empty for
    // an item with no row in app/data/parameter_names.tsv.
    Q_INVOKABLE QString parameterTitle(const QString& uid, const QString& variant = QString()) const;
    // The dictionary's description of the item, for a tooltip that explains more than the name.
    Q_INVOKABLE QString description(const QString& uid) const;
    Q_INVOKABLE QString optionLabel(const QString& uid, const QString& token) const;
    Q_INVOKABLE QString optionTooltip(const QString& uid, const QString& token) const;
    Q_INVOKABLE QUrl documentationUrl(const QString& uid) const;
    Q_INVOKABLE QString categoryTitle(const QString& id) const;
    // A category's Font Awesome icon name from crysta's dictionary; empty for an id it does not hold.
    Q_INVOKABLE QString categoryIcon(const QString& id) const;
    // A label's forms from the label registry (app/data/labels.tsv): {long, short, icon}. An item's, a variant's, an
    // option's and a category's long form is the dictionary's, as label(), optionLabel() and categoryTitle() give it;
    // any other key's is the registry's. Empty for a key neither holds.
    Q_INVOKABLE ShownLabel labelForms(const QString& key, const QString& variant = QString()) const;
    // A value of item `uid` as a save writes it, for an input field or an editable cell (edi ADR-0051).
    Q_INVOKABLE QString written(const QString& uid, double value, bool exact = false) const;
    Q_INVOKABLE QString display(const QString& uid, double value, const QString& variant = QString()) const;
    // The number `display` writes, a ratio shown in percent times a hundred, for a shorter or a fuller text of it.
    Q_INVOKABLE double displayNumber(const QString& uid, double value) const;
    // A statistic of item `uid` with its units, or the one undefined text when `value` is not finite
    // (edi::statistic_text).
    Q_INVOKABLE QString statisticText(const QString& uid, double value) const;
    // A read-only value of item `uid` and its s.u. as a table shows them apart: rounded by the s.u. under the project's
    // rule (edi::fitted_text), or without one by the item's display format, the s.u. then empty.
    Q_INVOKABLE QString valueText(const QString& uid, double value, double su) const;
    Q_INVOKABLE QString suText(const QString& uid, double value, double su) const;

   signals:
    // As a replacement (or a close) starts, before anything of it shows: the page's own dialogs close (edi ADR-0052).
    void projectReplacing();
    // Just before the open project is replaced (or closed): the pages let go of it first (edi ADR-0052).
    void projectAboutToChange();
    void projectChanged();
    void assistantSaveAsRequested(const QString& token);
    void projectDirectoryUsed(const QString& path);
    /// The canonical destination a successful local save adopted for the current project.
    void localProjectSaved(const QString& path);
    void hasProjectChanged();
    void openingExampleChanged();
    void openingChanged();
    // One change signal per property (app-lint); the progress signal follows either.
    void exampleDownloadReceivedChanged();
    void exampleDownloadTotalChanged();
    void exampleDownloadProgressChanged();
    void examplesNoticeChanged();
    /// An example requested through openExample or openExampleAside has opened, or not; loadFailed names why.
    void exampleOpenFinished(const QString& exampleId, bool opened);
    void tutorialFilesStaged(int request, const QUrl& folder);
    void tutorialFilesSaved(int request);
    void tutorialFilesFailed(int request, const QString& message);
    /// The online sources changed while tutorial files were fetched: those requests ended without an answer, and the
    /// files are to be asked for again.
    void tutorialFilesOutdated();
    void projectSetAsideChanged();
    void projectSetAsideNameChanged();
    void projectSetAsideModifiedChanged();
    void openedExampleChanged();
    void openedArchiveChanged();
    void locationTextChanged();
    void projectLocationChanged();
    void needsSaveAsChanged();
    void untitledChanged();
    void recoveryOffersChanged();
    void untitledOperationChanged();
    // An untitled operation ended (ADR-0100): `state` is "saved", "refused", "rejected" or "superseded".
    void untitledSettled(quint64 id, const QString& state);
    // A save that went on after its call ended, once: `saved` says it wrote the project, or in the browser that the
    // write began, which webSaveFinished ends. When it did not, `lastError` says why, or is empty after a Cancel.
    void deferredSaveSettled(bool saved);
    // A save asks first (edi ADR-0069): it writes `bytes` in `files`, `large` says it passes 100 MB and `linked` that a
    // scan reads files outside the project. answerSaveData(`request`, ...) continues it.
    void saveDataChoiceNeeded(int request, qint64 bytes, int files, bool large, bool linked);
    // A save stops before it writes over what another program changed (edi ADR-0137): `text` names the files.
    // answerSaveOverwrite(`request`, ...) continues it.
    void saveOverwriteNeeded(int request, const QString& text);
    void colourSchemeChanged();
    void lastErrorChanged();
    void refused(const QString& message);
    // A project or an example could not be opened: every refused open says why (the window shows it), never a silent
    // no-op. `file` is a copy of the project member whose reading failed, for the error popup to attach when the user
    // sends the problem; empty when no single file is to blame. takeFailedFile returns the same path.
    void loadFailed(const QString& message, const QString& file);
    // The web app wrote the project into its place (`kind`: "browser", "folder" or "zip"), or downloaded it as `name`.
    void webSaved(const QString& kind);
    // A tutorial Save As wrote or downloaded this exact snapshot under the given browser name.
    void webProjectSaved(const QString& name, const QString& fingerprint, double generation);
    // `fromFile`: the project came from a file the user may want to replace.
    void webDownloaded(const QString& name, bool fromFile);
    // Save found that the browser keeps nothing for the app (a private window may not): nothing was saved.
    void webStorageUnavailable();
    // A write to the project's place, or a download, failed: why.
    void webSaveFailed(const QString& message, const QString& details = {});
    // A Save or a moving Save as in the web app finished: `saved` once its place holds the project. A replacement
    // or a quit waiting on the Save goes on only then.
    void webSaveFinished(bool saved);

   private:
    /// Opens a project folder, a project.edi or a project archive; `example` names the catalogue example a downloaded
    /// archive is, so it is not taken for a project of the user's own (no recent entry, Save asks where).
    bool openProjectAt(const QUrl& directory, const QString& example = QString());
    bool openExampleNamed(const QString& exampleId);
    bool open(const QString& directory,const QString& example,const std::function<bool()>& afterOpen = {},
              const std::function<bool(const QString&)>& beforeAdoption = {});
    // Opens `source` (a read-only folder) from a writable copy at `target`: the project and its results are copied, and
    // a scan's data files linked, not duplicated.
    bool openCopy(const QString& source,const QString& target,const QString& example,const std::function<bool()>& afterOpen = {},
                  const std::shared_ptr<RecoveryEntry>& recovery = {});
    // Loads `source`, copies its folder to `target` and gives the project that works there, with the load's warnings
    // and the file of each; a `recovery` copy comes back modified and with no history. Throws what stops it.
    QPointer<ProjectViewModel> loadCopy(const QString& source,const QString& target,bool recovery,QStringList& warnings,QStringList& sources);
    bool replaceProject(ProjectViewModel* project, const QStringList& warnings, const QString& example, bool nativePrepared=false, bool* committed=nullptr, quint64* committedReplacement=nullptr, bool ordinaryEmptyCreate=false, const QString& openedFrom={}, const std::shared_ptr<SessionResetInputs>& resetInputs={}, const QStringList& warningSources={});
    // Gives the open project its readers of linked data and listens to its messages; nothing without a project.
    void connectOpenProject();
    void setLastError(const QString& error);
    void setOpenedArchive(const QString& name);
    // edi ADR-0069: a save is an operation. Each public save route makes one at its start: it belongs to the project and
    // replacement it was made for, and carries the data-on-save decision and the plan it was made from. Every route the
    // save goes through takes it explicitly; a nested or later save makes its own and never takes another's.
    struct SaveOperation {
        quint64 id = 0;
        QPointer<ProjectViewModel> project;
        quint64 replacement = 0;
        bool include = false;  // a linked scan's files and linked experiment files go into what is written
        SaveDataPlan plan;     // ProjectViewModel::saveDataPlan, as the decision read it
        // The state the decision and the plan were made from, which the writer writes: the saved model, its revision
        // and the linked inputs as found then. A changed project is planned again; changed linked inputs refuse.
        std::shared_ptr<const edi::Project> snapshot;
        quint64 revision = 0;
        QString inputs;
        // The scan frames as the save started, by place: of a carried one its SHA-256 (linkedInputsKey), of a linked one
        // that the save may copy its state (noteLinkedFrames).
        QJsonObject frames;
        bool wholeTree = false;
        // The receipt covers every carried file (every save is staged whole).
        bool treeReceipt = true;
        bool stores = false;  // its writer stores what links to files reach (beginSave)
        std::function<bool()> replan;  // the save started again, planned from the project as it is now
        bool begun = true;  // false while it only waits for a change to be calculated: its replan is then its start
        quint64 untitled = 0;          // the untitled operation this save writes for, if any (ADR-0100)
        // The project held from the plan until every copy of the operation that can still write is gone. A question
        // or a browser picker waiting on the user drops it; the answer takes it again and the save checks its plan.
        std::shared_ptr<ProjectViewModel::OperationHold> hold;
    };
    using SaveContinuation = std::function<void(const SaveOperation&)>;
    // Holds the open project, and keeps the assistant's work report out of its folder meanwhile.
    std::shared_ptr<ProjectViewModel::OperationHold> holdProject();
    // After a Save as: the project is no longer an example's, an archive's or a read-only tree's temporary copy.
    void leaveTemporaryOrigin();
    // `replace`: Create over a project folder the user chose to replace; it is swapped for the new one only once that
    // is staged whole (publishStaged), so a refused save leaves it as it was.
    bool saveProjectAsFresh(const QUrl& target,bool zip,bool copy,bool notify = true,bool replace = false,
                            const std::shared_ptr<const SaveAsRequest>& asked = {});

    const AssistantWorkReportOptions work_report_options_;
    void initializeSession();
    struct ProjectCreationOutcome;
    bool createProjectImpl(const QString&,const QString&,const QString&,const QString&,const QString&,const QString&,bool,const QString&,ProjectCreationOutcome*,bool replace = false,quint64 untitledId = 0,const QString& webFolder = QString());
    // The new empty project of a Create; null, with the reason in `lastError` and `outcome`, when it cannot be made.
    ProjectViewModel* buildEmptyProject(const QString& name, const QString& description, const QString& suRule,
                                        const QString& title, const QString& authors, bool reportLibraries,
                                        ProjectCreationOutcome* outcome);
    // Saves the project just created at `location`, with `replace` in place of the project folder there.
    bool saveCreatedAt(const QString& location, bool replace, const std::function<bool()>& current);
    // A Create while the open project is untitled: names and saves that project.
    bool nameUntitledByCreate(const QString& name, const QString& description, const QString& location,
                              const QString& title, const QString& authors, ProjectCreationOutcome* outcome, bool replace,
                              quint64 untitledId, const QString& webFolder);
    friend class AssistantViewModel;
    friend class TrialLockTests;
    quint64 assistantEpoch() const noexcept { return assistant_epoch_; }
    bool assistantOwner(quint64 epoch,ProjectViewModel* expected) const noexcept;
    bool emptyAssistantOwner(quint64 epoch) const noexcept;
    void retireAssistantIntent() noexcept;
    std::unique_ptr<ProjectViewModel> prepareAssistantNativeModel(edi::Project, quint64, const std::function<bool()>&);
    bool commitAssistantNativeModel(std::unique_ptr<ProjectViewModel>, quint64, const std::function<bool()>&, bool&);
    quint64 assistant_epoch_=0, replacement_generation_=0, project_generation_=0;
    quint64 opened_location_generation_ = 0;
    QString opened_project_location_;
    quint64 opened_web_generation_ = 0;
    QString opened_web_name_, opened_web_fingerprint_;
    int tutorial_files_request_ = 0;  // the newest staging or saving request; replies carry their own
    // A tutorial files request: its number and the folder it alone writes. Only the current one writes or answers.
    struct TutorialFilesOperation {
        int request = 0;
        QString folder;
    };
    std::shared_ptr<TutorialFilesOperation> tutorial_staging_, tutorial_saving_;
    bool assistant_epoch_exhausted_=false;
    std::uint64_t assistant_save_origin_=0;
    struct AssistantSaveChoice {
        QString token, suggestion;
        QPointer<ProjectViewModel> owner;
        quint64 epoch=0;
        std::function<bool()> current;
        std::function<bool(const QUrl&,bool,bool)> accepted;
        std::function<void()> cancelled;
    };
    std::unique_ptr<AssistantSaveChoice> assistant_save_choice_;
    bool requestAssistantSaveAs(const QString&, const QString&, ProjectViewModel*, quint64,
        std::function<bool()>, std::function<bool(const QUrl&,bool,bool)>, std::function<void()>);
    friend void configure_engine(QQmlEngine&, std::unique_ptr<Session>);
    bool engine_bound_ = false;
    AssistantViewModel* assistant_ = nullptr;  // null in a build without the assistant
    // The assistant's say in a project's lifetime; without the assistant each answers as if it had none.
    bool assistantRetainsProject(ProjectViewModel*) const;
    bool assistantPrepareRestore(ProjectViewModel*, const QString& source, const std::function<bool()>& commit);
    bool assistantSaveNotified(ProjectViewModel*) const;
    ProjectViewModel* project_ = nullptr;
    QString last_error_;
    QList<SavedInstrumentTerm> web_saved_terms_;
    QString report(LoadAttempt* attempt);
    QString failed_file_;  // the last reported failure's file (takeFailedFile)
    std::vector<std::unique_ptr<QTemporaryDir>> failed_copies_;  // every reported failure's copy (report)
    ExampleListModel* examples_;
    OnlineSourcesModel* online_sources_ = nullptr;
    OnlineSearch* online_search_ = nullptr;
    CollectionExamples* collection_examples_ = nullptr;
    // The network a project's web-address links are downloaded through (ADR-0130), made on first use.
    QNetworkAccessManager* link_network_ = nullptr;
    bool opening_example_ = false;
    int web_opens_ = 0;  // browser opens whose answer has not yet been taken or dropped
    // The project picked for an Open that waits for the unsaved changes, and its copy's folder.
    struct PickedWebProject {
        int pick = 0;
        QString root;
        WebStorageAnswer answer;
        quint64 request = 0;               // the Open it is, in the order of every Open
        QPointer<ProjectViewModel> owner;  // the project it was picked over
    };
    std::optional<PickedWebProject> picked_web_;
    int web_picks_ = 0;
    // Whether a pick still stands: no Open or replacement came after it, and its project is still the open one.
    bool pickStands(const PickedWebProject& picked) const;
    void dropStaging(const QString& root);
    // Held by a browser open's answer: counts it as opening until the answer has run or been dropped.
    std::shared_ptr<void> webOpening();
    static inline Session* current_ = nullptr;
    qint64 example_download_received_ = 0;
    qint64 example_download_total_ = -1;
    quint64 example_request_ = 0;
    void fetchTutorialFiles(const QStringList& names,
                            const std::function<void(const QList<QPair<QString, QByteArray>>&, const QString&)>& done);
    WarningListModel* warnings_;
    int project_messages_ = 0;  // the keys of the project's messages
    QString opened_example_;
    QString opened_archive_;
    QString colour_scheme_ = QStringLiteral("main");
    // The .zip the project was saved as: its location, rewritten by every Save from the working folder.
    QString archive_location_;
    // A question belongs to the save operation that asked it; its answer makes that operation and runs it.
    struct SaveQuestion {
        int request = 0;
        SaveOperation operation;
        SaveContinuation again;
        quint64 untitled = 0;  // the untitled operation this save belongs to, if any (ADR-0100)
        bool followed = false;  // the save saveGoesOn() is about
    };
    std::optional<SaveQuestion> save_question_;
    // The question whether to save over another program's changes, and the files it was asked about.
    struct OverwriteQuestion {
        int request = 0;
        std::shared_ptr<const edi::ProjectFiles> seen;
        QString data;  // the save's own answer about its linked data
    };
    std::optional<OverwriteQuestion> overwrite_question_;
    // The file another program put at the archive's place, once the user let a save replace it, and the
    // replacement_generation_ of that answer: the save that replaces it keeps it as a Save as does.
    std::shared_ptr<const edi::ProjectFiles> confirmed_file_;
    quint64 confirmed_for_ = 0;
    // The untitled operation (ADR-0100): at most one, its ids counted per session.
    std::shared_ptr<UntitledOperation> current_untitled_;
    quint64 untitled_ids_ = 0;
    // Whether a callback for `id` may still act: the session and the operation alive, the id its own, the operation
    // open and its project still the open one. Otherwise the operation (if open) settles superseded.
    bool resumeUntitled(const std::shared_ptr<UntitledOperation>& op, quint64 id);
    // The same test without settling anything.
    bool untitledOwns(const std::shared_ptr<UntitledOperation>& op, quint64 id) const;
    // Whether operation `id` saved the open project and nothing has moved on since: it is still the session's last
    // operation, settled saved, for the same project and replacement. What waited for it runs only then.
    bool untitledSaveCurrent(quint64 id) const;
    // Desktop: names and saves `id` at `location`, as a folder or a .zip (`zip`, never over an existing file).
    bool acceptUntitledAt(quint64 id, const UntitledOperation::Form& form, bool replace, bool zip,
                          const std::shared_ptr<const SaveAsRequest>& asked = {});
    // A Save as of untitled work: the project is named and saved by an untitled operation of its own, never by the
    // generic Save as handoff.
    bool saveUntitledAs(const QUrl& target, bool zip, const std::shared_ptr<const SaveAsRequest>& asked);
    void settleUntitled(const std::shared_ptr<UntitledOperation>& op, UntitledOperation::State state);
    // The open operation gives way (a newer request, the project replaced or the session gone).
    void supersedeUntitled();
    void supersedeUntitled(const std::shared_ptr<UntitledOperation>& op);
    void untitledSave(const std::shared_ptr<UntitledOperation>& op);
    void untitledWrite(const std::weak_ptr<UntitledOperation>& weak, quint64 id, const SaveOperation& operation);
    // `adopted` false: the project changed after its snapshot was published, so nothing that waited for it runs.
    void untitledSaved(const std::shared_ptr<UntitledOperation>& op, bool adopted = true);
    QString next_save_data_;  // setNextSaveData's answer for the next save, then cleared
    bool saveAnswered(const QString& choice, const std::function<bool()>& save);  // `save` with `choice` for it alone
    std::optional<SaveAsRequest> save_as_;
    int save_as_requests_ = 0;
    int save_questions_ = 0;
    quint64 save_operations_ = 0;
    // The operation for a save starting now, or none when it stops here: asked (no message) or refused (`lastError`).
    // `wholeTree` is a save that writes the whole project (another place, a .zip, a browser place).
    // `stores`: its writer stores what links to files reach (a .zip, a browser place, a download) instead of keeping
    // the links, so its plan counts those bytes and its stage is frozen before that writer reads it.
    // `untitled`: the untitled operation planning this save; it stops here when that operation gave way meanwhile.
    std::optional<SaveOperation> beginSave(bool wholeTree, bool stores, SaveContinuation again,
                                           std::function<bool()> replan, quint64 untitled = 0);

    // Whether the project is still as `operation` planned it (its revision and linked inputs), and whether at least
    // its linked inputs are.
    bool planned(const SaveOperation& operation) const;
    bool sameInputs(const SaveOperation& operation) const;
    // Whether `operation` is still the open project's: a save writes nothing for a project that replaced its own.
    bool owns(const SaveOperation& operation) const;
    // Holds the operation's project again after it waited on the user; false (with `lastError`) while another save
    // holds it or the project changed hands.
    bool hold(SaveOperation& operation);
    // Why the open project cannot be replaced or closed now (a save holds it), else empty.
    QString replacementRefusal() const;
    // An untitled operation's save is marked replanning for that operation, so its writer can tell a replan from a
    // refusal.
    void queueReplan(const SaveOperation& operation);
    // The replan queued last, if it has not run yet: whoever takes it runs it, and the queue no longer does. The
    // assistant's save takes its own, so its answer is the replanned save's. Never an untitled operation's.
    std::function<bool()> takeReplan();
    std::shared_ptr<std::function<bool()>> queued_replan_;
    // What a save may still wait for a report being written (edi ADR-0069), its retry included.
    std::chrono::milliseconds folder_wait_left_{0};
    // The newest save that waits for a change to be calculated: a followed one (see `follow`), and any other.
    quint64 save_waits_ = 0, other_save_waits_ = 0;
    // Runs one step of a user's Save or Save as: what waits for that save hears its end, however many steps it takes.
    bool follow(const std::function<bool()>& step);
    void settleSave(bool saved);
    bool following_ = false;       // such a step runs
    bool save_continues_ = false;  // the step left the save to go on
    bool save_open_ = false;
    quint64 save_open_untitled_ = 0;  // the untitled operation that ends it, for a Save as that names the project
    bool replanning_ = false;
    bool saveNow();
    // Why a save of `saved` into the project's own archive would lose files the archive holds; empty when it would not.
    // Whether a link turned since the opening leads the project elsewhere; the last error then says so.
    bool leadsElsewhere();
    QString lossRefusal(const edi::Project& saved) const;
    bool rowAsksFirst();
    bool saveProjectAsNow(const QUrl& destination, bool zip, bool copy, bool notify, bool replace,
                          const std::shared_ptr<const SaveAsRequest>& asked);
    bool saveWith(const SaveOperation& operation);
    // Save into the folder the project already works in, the one save that replaces a folder's files.
    bool saveOwnFolder(const SaveOperation& operation, const QUrl& directory);
    // ADR-0137: settles what a stopped save of `path` left (its earlier project comes back) before a save decides
    // whether the destination is fresh; false with the error set when it cannot.
    bool settleDestination(const QString& path);
    // Tells everyone the project's place is `where`; false as soon as `current` no longer holds after a signal.
    bool announcePlace(const QString& where, const std::function<bool()>& current);
    void noteLocalProjectSaved(const QString& path);
    // `untitled`: an untitled operation's write (ADR-0100), which may replace the folder it approved and leaves naming
    // the project to the operation.
    bool saveProjectAsFreshWith(const SaveOperation& operation, const QUrl& target, bool zip, bool copy, bool notify,
                                const std::shared_ptr<UntitledOperation>& untitled = nullptr, bool replace = false,
                                const std::shared_ptr<const SaveAsRequest>& asked = {});
    void downloadWebProjectWith(const SaveOperation& operation, const QJSValue& tutorialOwnsSave,
                                const QString& tutorialDownloadName, bool h5);
    void noteWebProjectSaved(const QString& name, const QString& fingerprint, quint64 generation, const QJSValue& tutorialOwnsSave);
    // The read-only folder a temporary working copy was made from.
    QString read_only_source_;
    // The temporary folder the project works in (an unpacked archive), removed when it is no longer the project's.
    QString temporary_folder_;
    void releaseTemporaryFolder();
    // Cleanup authority only: never an inherited origin/Save destination.
    QStringList retained_temporary_roots_;
    QString prepareCopyRoot(const char* kind);
    void retainTemporaryRoots(const QStringList& candidates);
    struct PendingOpenSource;
    QStringList pending_open_sources_;
    quint64 path_generation_=0;
    // Gives `add` every folder and file the project of `owner` works with.
    static void addProjectFiles(ProjectViewModel* owner, const std::function<void(const QString&)>& add);
    // Every path a pending open, the open project `target`, one set aside or one still ending works with.
    QStringList pathsInUse(const QPointer<ProjectViewModel>& target, const QString& openedFrom) const;
    void releaseTemporaryRoots(const QStringList& candidates, const QString& openedFrom = {}) noexcept;
    // The open project is a temporary copy of a folder this user may not write: Save As is its way out.
    bool read_only_copy_ = false;
    bool copy_folder_ = false;  // during openProjectCopy
    // Copies every file under `source` to `target`, writable by the owner; those under `linked` are hard links.
    bool copyTree(const QString& source, const QString& target, const QString& linked);

    // The web app's place of the open project: its key in the browser's records, its kind and its name.
    struct WebPlace {
        QString key;
        QString kind;
        QString name;
    };
    WebPlace web_place_;
    // The place of a project folder `name` to be made in the picked folder `parentKey` by its first write.
    static WebPlace newWebFolder(const QString& parentKey, const QString& name);
    // Saves the project just created into a folder of its own in the picked one.
    void saveNewWebProject(const QString& webFolder);
    // Writes the project, or with `copy` a copy of it, to the place the user chose.
    void saveWebProjectInto(const SaveOperation& operation, const WebPlace& place, bool copy, const QJSValue& tutorialOwnsSave);
    // The project a tutorial set aside, with everything the session knew of it, its browser copy and place included, so
    // it comes back exactly as it was (edi ADR-0064).
    struct SetAside {
        QPointer<ProjectViewModel> project;
        QString example, temporary_folder, archive_location, opened_archive, read_only_source;
        bool read_only_copy = false;
        QString web_copy;
        WebPlace web_place;
        bool web_from_file = false;
        // Nothing was open when it was set aside: restoring it leaves no project open, which is its success.
        bool empty = false;
        bool untitled = false;
        std::shared_ptr<RecoveryEntry> recovery;
    };
    std::optional<SetAside> aside_;
    bool aside_next_ = false;  // the next replaceProject sets the open project aside
    // The open project's place is the browser's own storage until a Save as onto the disk.
    void setWebPlace(const WebPlace& place);
    // Opens the project folder or archive the browser copied into memory at `path`, from the place `place`.
    bool openWebCopy(const QString& path, const WebPlace& place,
                     const std::function<bool(const QString&)>& beforeAdoption);
    // Saves to the place picked, once the save may begin; saveWebProjectInto then writes it. A `place` without a key is
    // a file still to be picked, under the name it suggests.
    void saveWebProjectTo(const WebPlace& place, bool copy, const QJSValue& tutorialOwnsSave);
    // Writes `folder` into `place`; `done` hears whether it was written.
    void writeWebPlace(const WebPlace& place, const QString& folder, const std::function<void(bool)>& done);
    // A browser Save, Save as or copy is being written to a place: another waits until it is, whatever project is open
    // by then. Only the write's own completion releases it.
    bool web_writing_ = false;
    // A save staged on a copy: its folder inside a new `root` and the metadata it wrote.
    struct Staged {
        QString root;
        QString folder;
        std::shared_ptr<edi::Project> project;  // the staged copy: what the open project takes once published
        ProjectViewModel::StagedScan scan;             // what a scan project reads there, read before publication
        bool replaces_project = false;  // it takes the place of the open project's own folder
        bool leaves_set_aside = false;  // a copy elsewhere: results set aside stay with the project they belong to
        QStringList written;  // what the save wrote itself into the stage (included data), not a carried file
        // The scan frames as the last look before the swap must find them: as the save noted them, a copied one again
        // after its copy (freezeCarriedFrames).
        QJsonObject frames;
    };
    // After a zip is written the project works on from its stage: moved to where an opened zip's folder is, so nothing of
    // it is left beside the zip in the user's folder (a crash would leave it there for good). A stage whose linked data
    // is declared relative to it stays where it is, since those declarations would name other files elsewhere.
    void keepWorkFolder(Staged& staged);
    // Whether linked data the stage declares would name another file once the stage is at `where`.
    static bool linkedDataMoves(const Staged& staged, const QString& where);
    // After a fresh save to `where`: the project takes what was written and works there, or for a .zip in its stage.
    // False as soon as `current` no longer holds.
    bool adoptFresh(ProjectViewModel* target, const Staged& staged, const QString& where, bool zip,
                    const std::function<bool()>& current);
    // The stage checked again against the save's receipt right before it is published, by whichever writer publishes
    // it: false (with `lastError`, the stage removed) when a carried file or a link's target changed since.
    bool sealed(const SaveOperation& operation, const Staged& staged);
    // The stage sealed again and, for a writer that stores what links reach, frozen: false (with `lastError`, the
    // stage removed) when anything differs from the receipt or a link cannot be stored.
    bool readyToWrite(const SaveOperation& operation, const Staged& staged);
    // Puts the checked stage in place by renaming it, so what was checked is what is published. A fresh destination
    // takes it directly (`replace` false refuses an existing one); an existing folder is moved aside first, and put
    // back if the stage cannot take its place.
    // With `approved` (an untitled operation's Replace, ADR-0100) the folder moved aside must be the one the user
    // confirmed, or it is moved back and nothing is replaced; only that folder is removed after.
    // `source`: the folder whose permissions a new one takes (accessSource).
    bool publishStaged(const QString& stage, const QString& destination, bool replace, const std::string& source,
                       const UntitledOperation::Destination* approved = nullptr, const QString& receipt = {},
                       const QJsonObject& frames = {});
    // `receipt` and `frames` (Staged::frames): the save's record of its inputs, when the folder replaced is the project's
    // own: what another program put or changed there since is not removed with it, the save is refused.
    bool publishStagedOrThrow(const QString& stage, const QString& destination, bool replace,
                              const std::string& source, const UntitledOperation::Destination* approved,
                              const QString& receipt, const QJsonObject& frames);
    // The folder the project was opened from or last saved to, whose permissions a copy at a new name takes (ADR-0137);
    // for a new `archive` also the archive it was opened from or saved to. Empty for a project that has none of its own.
    std::string accessSource(bool archive) const;
    // What a Save writes (round, adopt, recalculate, write), done on a copy in `name` inside a new folder (the folder
    // itself for an empty name), once the project may be saved; the open project is left as it is.
    // `archive`: the copy is written into a .zip or .h5, so it records its outside linked files' checksums first.
    bool stageCopy(const SaveOperation& operation, const char* purpose, const QString& name, Staged& staged,
                   const QString& parent = {}, bool admitted = false, bool archive = false);
    // Writes the staged snapshot into the .zip `archive`, then the project takes it and works in its folder.
    bool publishArchive(Staged& staged, const QString& archive);
    // What a save to the project's own place would destroy: files another program changed there since the project was
    // opened or last saved, and files its archive holds beside the project (edi ADR-0137). Empty when there is nothing.
    // `seen` receives the place's files as they are now. Throws when they cannot be read.
    QString foreignFiles(std::shared_ptr<const edi::ProjectFiles>* seen = nullptr) const;
    // Stops a save that would: the user is asked, the assistant and the browser get the refusal. Whether it stopped.
    // `operation`: the save under way, whose answer about linked data stays when it goes on.
    bool askAboutForeignFiles(const SaveOperation* operation = nullptr);
    // The browser's place holds the staged snapshot: the project takes it and works in its folder, unless it was
    // edited since `revision` or a fit started. `Taken` when it did, `Refused` when it did not (the stage is the
    // caller's to remove), `Lost` when the session or its project went away while it took it (the stage is no longer
    // the caller's).
    enum class WebTake { Refused, Taken, Lost };
    WebTake takeWebSave(const Staged& staged, quint64 revision);
    // A web open request: its answer replaces the project only if no later request or open came meanwhile, and the
    // project was not edited while it was read.
    std::function<bool(const WebStorageAnswer&)> openRequest(const QString& root);
    quint64 open_request_ = 0;
    // The import a browser upload is awaited for, and what it would replace.
    struct AwaitedImport {
        int request = 0;
        QString program;
        quint64 open = 0;
        QPointer<ProjectViewModel> project;
        quint64 revision = 0;
    };
    AwaitedImport awaited_import_;
    bool openImport(const AwaitedImport& import, const QList<QUrl>& files);
    // The name a .zip of the project is offered under: the place's own name, or the project's.
    QString downloadName(bool h5) const;
    // Whether the project's place is the browser's own storage (not a folder or .zip on the disk).
    bool webPlaceInBrowser() const;
    // The open project was uploaded from a file or folder on the disk.
    bool web_from_file_ = false;
    // Keeps the open project's unsaved state in the browser, a few seconds after its last edit.
    void keepChanges();
    QTimer* keep_timer_ = nullptr;
    // The desktop's recovery copy of the open untitled project, written a few seconds after its last edit.
    void keepRecoveryCopy();
    // Deletes the open project's recovery copy (a naming save, Don't save, Discard).
    void closeRecovery();
    QTimer* recovery_timer_ = nullptr;
    std::shared_ptr<RecoveryEntry> recovery_;
    // A recovery copy being opened, and the model it opens as: the replacement that publishes that model takes it.
    struct OpeningRecovery {
        QPointer<ProjectViewModel> model;
        std::shared_ptr<RecoveryEntry> entry;
    } opening_recovery_;
    std::vector<std::shared_ptr<RecoveryEntry>> recovery_offers_, recovery_closed_;
    bool retireRecovery(std::shared_ptr<RecoveryEntry> entry);
    bool recovery_discarded_ = false;  // Don't save: nothing more is written, and a quit deletes the copy
    bool untitled_ = false;
    // False when the session went away or the value changed again while it was announced.
    bool setUntitled(bool untitled);
    // The memory folder the browser copied the open project into, released with it.
    QString web_copy_;
    QString web_source_path_; // Current Open/staged input dependency, never a displayed origin.
};

}  // namespace edi_app

#endif  // EDI_APP_SESSION_HPP
