// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Shapes
import QtQuick.Templates as T

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// A running tutorial's written steps (ADR-0064), one at a time in a callout that leaves the page usable: the step's
// text and what should be seen after it, next to the control the step names (found by object name, ADR-0066) with a
// pointer toward it, and outlined. A tutorial with a scientific project works in a temporary one: the user's own
// project is set aside at the start and comes back on Stop or Discard; Keep goes on with the tutorial's project,
// unsaved until the user saves it.
Popup {
    id: panel

    property var tutorial: null
    property int step: 0
    // The last step offers the end's choices in place of Next.
    readonly property bool atEnd: steps.length > 0 && step === steps.length - 1
    // The card seen is the last step's. What a user reads or presses follows the card, not the step on its way.
    readonly property bool shownAtEnd: steps.length > 0 && shownStep === steps.length - 1
    property bool temporary: false
    // A temporary project the user may keep at the end (`completion` offers it), in every tutorial, the Getting around tour's
    // LBCO example included.
    readonly property bool offersKeep: temporary && tutorial !== null && tutorial.completion.includes("keep")
    readonly property var steps: tutorial ? tutorial.steps : []
    readonly property var current: step < steps.length ? steps[step] : null
    // What this card and the next ones on its page point at (AppState.tutorialFields).
    readonly property list<string> cardFields: {
        const names = [], from = panel.leaving ? panel.shownStep : panel.step;
        for (let at = from; at < panel.steps.length && panel.steps[at].page === panel.steps[from].page; ++at)
            names.push(panel.steps[at].target ?? "");
        return names;
    }
    onCardFieldsChanged: AppState.tutorialFields = panel.cardFields
    // Every tutorial opens with the same introduction (app/tutorials/introduction.json), told by its kind: it is not
    // counted as a step, so the steps keep the numbers the documentation gives them.
    readonly property int firstStep: steps.length > 0 && steps[0].kind === "introduction" ? 1 : 0
    readonly property int stepCount: steps.length - firstStep
    // The introduction waits for Start or Close; nothing of the project has changed yet.
    property bool introducing: false
    // Start was pressed: the tutorial's project is being put in place, the callout hidden until its first step.
    property bool starting: false
    // The tutorial's steps are under way, past its introduction.
    readonly property bool underway: tutorial !== null && !introducing && !starting
    // The callout shows the introduction: Start and Close in place of the step buttons.
    readonly property bool introShown: shown !== null && shown.kind === "introduction"
    // What the callout and the status bar's strip count: Introduction, then Step n of N.
    readonly property string progressText: introShown ? qsTr("Introduction") : qsTr("Step %1 of %2").arg(shownStep + 1 - firstStep).arg(stepCount)
    // The running tutorial's title, as a dialog has one.
    readonly property string title: tutorial ? tutorial.title : ""
    // Next was pressed before the step's state held; cleared when the step changes.
    // The background estimates made since the tutorial started (a change of the background points of the experiment).
    property int backgroundEstimates: 0
    // The online entries loaded since the tutorial started, as "kind:id".
    property var loadedEntries: []
    // The download a step's Next started: its kind, entry and progress (downloading).
    property var download: null
    // Whether the step's state already held when it showed: such a step only explains and waits for Next.
    property bool heldAtStart: true
    // The step's own control was not made yet when it began, so its value could not be read: read once it is there.
    property bool unread: false
    // "N<tab>check" for each step that already held when the tutorial came to it (the replay's no-op check).
    property var doneOnArrival: []
    // Reached by going on (Next, or a step done by itself), not by Back or the start.
    property bool arrivedForward: false
    // The same for the step on its way (show): said once, so that a direct jump after it carries nothing.
    property bool cameForward: false
    // Its state held before its last card went: what came true since then counts for no step.
    property bool heldBefore: false
    // Whether the following step's state already held when this step showed and has held since: done before, not done
    // ahead now. On a step that only explains, a state counts as not held only where its control is there to say so: one
    // that a page still being made brings late is not the user's doing.
    property bool followingHeld: true
    // The following step's control was used since this step began, for a state that is that control's own value.
    property bool followingUsed: false
    // The step a fit was started on. It counts on that step, and on the one after it if that asks for something.
    property int fitBegunStep: -1
    // The step's action was done while the step before it showed, the user a step ahead of the callout (Start, then
    // Create at once): it goes on as if done after it showed. A state that already held then, or one found on Back,
    // waits for Next.
    property bool doneAhead: false
    // The tutorial's files were saved (a step's "Save tutorial files" link).
    property bool filesSaved: false
    // The tutorial waiting for its example's project to open aside (start), if any.
    property var pendingStart: null
    // The tutorial's files staged from the collection, as a folder URL string; empty until staged.
    property string stagedFolder: ""
    property string projectSaveFolder: ""
    // The action waiting for a folder, owned by the tutorial run, step and project that asked for it.
    property var afterStaging: null
    // A new run on every start, Stop and close, so a late answer finds its owner gone.
    property int run: 0
    property double projectAtStep: 0
    property var savedProjects: ({})
    // The instrument files a step exported, by name: where each was written, for the step that loads it back.
    property var savedInstruments: ({})
    // The request number of the newest Save files, whose reply alone says the files were saved.
    property int savingRequest: 0
    property url savingFolder
    // The run, step and project that save was asked for in, and why it did not finish, the card's reason until it is
    // asked for again.
    property var savingFor: null
    property string saveFailure: ""
    // The fits and background estimates made before the step showed: a step asking for one waits for one more.
    property int fitsAtStep: 0
    property int resultsAtStep: 0
    // The value of the parameter a `changed:` step changes, when the step showed.
    property var valueAtStep: null
    property int estimatesAtStep: 0
    // The fits finished since the tutorial started, for the steps that ask for a fit.
    property int fitsDone: 0
    // Fits the user stopped (a scan stopped part way, whose rows stay), and their count when the step showed.
    property int fitsStopped: 0
    property int fitsStoppedAtStep: 0
    // The side of the control occupied by the callout, or an empty string for a callout without an arrow.
    property string side: ""
    // The same for the last step's control, until the next one is placed: the card keeps the edge it pointed with.
    property string leavingSide: ""
    // Why Next stayed on this step, shown on the card until the step changes (the owner, 2026-12-01: Next that does
    // nothing says why).
    property string waitText: ""
    // The step the reason belongs to: it shows until the step changes, through every placing of the card.
    property int waitStep: -1
    readonly property bool waiting: waitText !== "" && waitStep === step
    // A step has been left and its card has not gone yet: nothing of the next one is there (arrive).
    property bool leaving: false
    Binding {
        target: AppState
        property: "cardMoving"
        value: panel.opened && (panel.leaving || panel.settling)
    }
    Connections {
        target: AppState
        // The change of cards ends with it: the new card shows as soon as it has its place.
        function onContextChanged() {
            if (AppState.stepOpensPage)
                return;
            // The tutorial has ended and the user's own project is open again: no step begins over it.
            if (panel.temporary && !Session.hasProjectSetAside)
                return;
            if (panel.leaving) {
                panel.arriveNow();
                Qt.callLater(panel.change);
            } else if (panel.fadingIn) {
                panel.fade = 1;
            }
        }
    }
    // Next found a Free or Fixed for all already in effect: its menu closes as the choice would have closed it.
    property bool closesFreeMenu: false
    // The reason on a card still fading out: without it the card would get lower on its way.
    property string leavingWait: ""
    // Next asked for a fit that has neither started nor been refused yet.
    property bool fitAsked: false
    // Why that fit was refused, the card's reason until a fit can run.
    property string fitRefusal: ""
    // Why the files this step loads did not arrive, the card's reason until Next asks for them again.
    property string filesFailure: ""
    // Along the callout's edge facing the control, where the pointer points from.
    property point arrowAnchor: Qt.point(0, 0)
    readonly property real pointerAt: panel.side === "above" || panel.side === "below" ? panel.arrowAnchor.x - panel.x : panel.arrowAnchor.y - panel.y
    // Reaches the compact buttons inset in the app bar and dialog footer at this scale.
    readonly property real arrowReach: EaStyle.Sizes.fontPixelSize * 0.9
    readonly property real arrowHalfBase: EaStyle.Sizes.fontPixelSize * 0.6
    readonly property real cardRadius: 4
    readonly property real arrowMargin: panel.cardRadius + 0.5 + panel.arrowHalfBase
    readonly property real arrowTipTolerance: 2
    property real placedWidth: 0
    property real placedHeightLimit: Infinity
    // The header row's small text and the instruction's larger one.
    readonly property real headerSize: Math.round(EaStyle.Sizes.fontPixelSize * 0.86)
    // The instruction at the app's own text size (the owner, 2026-12-02); only the header row is smaller.
    readonly property real instructionSize: EaStyle.Sizes.fontPixelSize
    // The callout's colours: the theme's amber tokens (AppColors.callout*).
    readonly property color fill: AppColors.calloutBackground
    readonly property color edge: AppColors.calloutBorder
    readonly property color progressColor: AppColors.calloutHeader
    // The step's control as revealed, shown or not.
    property Item revealed: null
    // The step's table row has been brought into view. It is done once for a step: from then on the user scrolls the
    // table, and the callout only follows the row while it shows.
    property bool rowBrought: false
    // When that row was first made and where it was last seen: until it stays in sight it is brought again, for 10 s.
    property real rowSince: 0
    property string rowPlace: ""
    // Whether the callout has been placed, with or without a target.
    property bool anchored: false
    // The step's control is in a dialog or popup, which can close under it.
    property bool revealedInPopup: false
    // The pointer's point stops this short of its control.
    // From a step's start until its reveal has run: the callout stays where it was meanwhile.
    property bool revealing: false
    // Keep the previous card in place while the next step's page and controls settle.
    property bool settling: false
    // The step the callout and the status bar's strip show: the step until the callout fades in with it.
    property int shownStep: 0
    readonly property var shown: shownStep >= 0 && shownStep < steps.length ? steps[shownStep] : null
    // How often the reveal has waited for the step's page to be shown and to rest.
    property int revealTries: 0
    // The pages are on their way to another one: a control of the page that comes can still be outside the window.
    property bool pagesSlide: false
    onPagesSlideChanged: if (!panel.pagesSlide && revealLater.running)
        Qt.callLater(panel.reveal)
    // The workflow page the step has opened; another one is the user's choice.
    property int pageOpened: -1
    // The step's own control is still to be opened (`open`), once it is in sight.
    property bool toOpen: false
    // The window's tab the step is about is still to be chosen: Preferences opens on the tab used last.
    property bool tabToOpen: false
    // The tab bars of the step's page with the tab each had when the step came, `{bar, index}`.
    property var tabsFound: []
    readonly property var pages: ({
            "home": AppState.Page.Home,
            "project": AppState.Page.Project,
            "structure": AppState.Page.Structure,
            "experiment": AppState.Page.Experiment,
            "analysis": AppState.Page.Analysis,
            "report": AppState.Page.Report
        })

    function start(chosen) {
        // One tutorial at a time: a second start would set aside the first tutorial's project in place of the user's.
        if (panel.tutorial !== null || Session.hasProjectSetAside)
            return;
        // The introduction first, at every start: the user's project stays as it is until its Start.
        if (chosen.steps.length > 0 && chosen.steps[0].kind === "introduction") {
            RunLog.note(`tutorial introduced: ${chosen.id}`);
            ++panel.run;
            panel.tutorial = chosen;
            panel.step = 0;
            panel.shownStep = 0;
            panel.introducing = true;
            panel.anchored = false;
            panel.fade = 0;
            panel.open();
            panel.show();
            return;
        }
        panel.setUp(chosen);
    }
    // The introduction's Start: it fades out, the tutorial's project is put in place, then the first step shows.
    function startSteps() {
        if (!panel.introducing)
            return;
        panel.introducing = false;
        panel.starting = true;
        // The introduction goes at once; the first step's text never shows in its place.
        panel.leaving = false;
        panel.fade = 0;
        settled.stop();
        panel.setUp(panel.tutorial);
    }
    // The tutorial's project put in place, then its first step.
    function setUp(chosen) {
        // An unapplied Text-tab edit joins the project before that project is set aside.
        if (AppState.textEdit !== null) {
            AppState.textEdit.settleEdit(() => panel.setUp(chosen));
            return;
        }
        const temporary = chosen.project === "temporary";
        // A scientific tutorial never works in the user's project: it is set aside, unsaved changes and all, and comes
        // back on Stop or Discard, or before anything else replaces the tutorial's project or quits
        // (AppState.afterChanges).
        if (temporary) {
            if (chosen.start !== "aside" && chosen.start !== "new") {
                // The example's project downloads first; the tutorial begins once it has opened aside.
                // A bundled one opens within the call, so it is awaited before.
                panel.pendingStart = chosen;
                if (!Session.openExampleAside(String(chosen.start).replace(/^example:/, ""))) {
                    panel.pendingStart = null;
                    panel.close();
                }
                return;
            }
            const started = chosen.start === "aside" ? Session.setProjectAside() : Session.createProjectAside("tutorial", chosen.title);
            if (!started) {
                panel.close();
                return;
            }
        }
        panel.begin(chosen, temporary);
    }
    // The tutorial chosen, with its project in place.
    function begin(chosen, temporary) {
        RunLog.note(`tutorial started: ${chosen.id}`);
        panel.retireFilesPicker();
        ++panel.run;
        // A request of an earlier run neither writes nor answers (Session.cancelTutorialFiles).
        Session.cancelTutorialFiles();
        panel.afterStaging = null;
        panel.stagedFolder = "";
        panel.projectSaveFolder = "";
        panel.savedProjects = ({});
        panel.savedInstruments = ({});
        panel.clearWait();
        // An earlier tutorial still fading out has not dropped the reason of its last card yet.
        panel.leavingWait = "";
        panel.savingRequest = 0;
        panel.temporary = temporary;
        panel.tutorial = chosen;
        panel.introducing = false;
        panel.starting = false;
        // No card before the first one has its place.
        panel.anchored = false;
        panel.fade = 0;
        panel.arrivedForward = false;
        panel.foundUpTo = -1;
        panel.groupsFound = {};
        panel.step = panel.firstStep;
        panel.shownStep = panel.firstStep;
        panel.asked = [];
        panel.fitBegunStep = -1;
        panel.fitsDone = 0;
        panel.fitsStopped = 0;
        panel.filesSaved = false;
        panel.backgroundEstimates = 0;
        panel.loadedEntries = [];
        AppState.tutorialRunning = true;
        // Start on the workflow sidebar. A connected account stays connected for any later assistant step.
        Session.assistant?.dismissChatReveal();
        Preferences.assistantShown = false;
        // Each tutorial starts Examples clean, without an earlier tutorial's search: the catalogue itself, so it holds
        // whether or not the Examples group is built yet.
        if (Session.examples) {
            Session.examples.searchText = "";
            Session.examples.clearFacets();
        }
        // The field too, where it exists: typing into it ends its binding to the catalogue's text.
        const window = Overlay.overlay ? Overlay.overlay.Window.window : null;
        const searchField = window ? ItemLocator.findAnywhere(window, "examples.search") as TextInput : null;
        if (searchField !== null)
            searchField.text = "";
        panel.open();
        panel.show();
    }
    // Back to the user's own project, as it was before the tutorial.
    function restoreUserProject() {
        if (panel.temporary && Session.hasProjectSetAside)
            Session.restoreProjectSetAside();
    }
    // The last step's Keep working: the tutorial's project stays open as the user's, unsaved until they save it.
    function keepWorking() {
        RunLog.note("tutorial finished, its project kept");
        Session.dropProjectSetAside();
        panel.temporary = false;
        panel.close();
    }
    function stop() {
        RunLog.note(panel.introducing ? "tutorial closed at its introduction" : panel.atEnd ? "tutorial finished" : `tutorial stopped at step ${panel.step + 1 - panel.firstStep}`);
        panel.restoreUserProject();
        panel.close();
    }
    // Whether the callout shows Stop: a temporary project's last step asks Keep or Discard there instead.
    readonly property bool canGoOn: !(shownAtEnd && offersKeep)
    // Next: what the callout's forward button, the right arrow key and the status bar's strip do. The last step has no
    // Next (its button is off); Stop, or Keep and Discard, end the tutorial there.
    function forward() {
        if (!panel.atEnd)
            panel.next();
    }
    // Goes on. On a step asking for an action not done yet, Next does it first (the owner, 2026-11-02): one done at
    // once goes on at once; one that takes time (a fit, a folder to choose) goes on by itself once it is done.
    function next() {
        panel.arriveNow();
        // The introduction has no check: Next is its Start.
        if (panel.current && panel.current.kind === "introduction") {
            panel.startSteps();
            return;
        }
        if (panel.current && !panel.holds(panel.current.check)) {
            // An action Next does waits until the project takes edits: one asked while the last edit or fit is still
            // being published is refused with a message (a scan's Free · all after its fit).
            if (Session.project && !Session.project.readyForEdit() && readyAgain.tries < 40) {
                ++readyAgain.tries;
                readyAgain.restart();
                return;
            }
            readyAgain.tries = 0;
            // A dialog opened within this call is Next's.
            panel.perform(panel.current.check);
            panel.ask(panel.step);
            const done = panel.holds(panel.current.check);
            const passed = done ? "" : panel.takenAway();
            if (!done && passed === "") {
                panel.waitStep = panel.step;
                panel.updateWait();
                panel.place();
                RunLog.note(`tutorial ${panel.tutorial.id}: step ${panel.step + 1 - panel.firstStep} waits for ${panel.current.check} (fits ${panel.fitsDone - panel.fitsAtStep}, results shown ${AppState.fitResultsShown - panel.resultsAtStep}, results open ${AppState.fitResultsOpen}${panel.groupState()})`);
                return;
            }
            if (!done)
                RunLog.note(`tutorial ${panel.tutorial.id}: step ${panel.step + 1 - panel.firstStep} passed without ${panel.current.check}, ${passed}`);
        } else if (panel.current && (panel.current.check ?? "").startsWith("free-choice")) {
            // A Free · all (Fixed · all) already in effect: the menu closes as the choice would have closed it.
            panel.closesFreeMenu = true;
        } else if (panel.current) {
            panel.closeLoadedSearch(panel.current.check ?? "");
        }
        if (panel.step + 1 < panel.steps.length) {
            ++panel.step;
            panel.arrivedForward = true;
            panel.show();
        }
    }
    // The online database opened again after Back, by these cards, would stay over the later ones once Next leaves the
    // card of an entry loaded before. Closed only while it holds that entry's search and nothing else the user entered.
    function closeLoadedSearch(check) {
        const spec = check.match(/^(?:web-row|load-options):([^=;]+)/)?.[1];
        const dialog = panel.onlineDialog();
        if (!spec || dialog === null || !panel.heldBefore || panel.loadOptionsShown())
            return;
        const at = spec.indexOf(":"), kind = spec.slice(0, at), entry = spec.slice(at + 1);
        // The cards of one search begin with the one that opens its menu, just before the one that opens the dialog.
        const opens = panel.steps.slice(0, panel.step).map(one => one.check === "web-dialog:" + kind).lastIndexOf(true);
        if (opens < 0 || panel.onlineOpenedAt < opens - 1 || panel.onlineOpenedAt > panel.step)
            return;
        // A source chosen again brings its last search back, with the loaded row selected: the first one (searchedFor).
        const entered = Object.entries(dialog.values).filter(([, value]) => value !== "");
        if (panel.searchedFor(kind, entry) && dialog.selectedRows.every(row => row === 0) && entered.every(([key, value]) => key === "id" && value === entry))
            dialog.close();
    }
    // A project kept as one file: a .zip, or a NeXus .h5 (ADR-0130). Anything else names a folder.
    function isArchiveName(name) {
        return /\.(zip|h5)$/i.test(name ?? "");
    }
    function ownsProjectChooser(zip) {
        if (!panel.opened || !panel.temporary || !panel.current)
            return false;
        if (panel.current.target === (zip ? "project.load.zip" : "project.load.folder"))
            return true;
        return panel.checkClauses(panel.current.check).some(clause => {
            if (WebFiles.available && clause.startsWith("opened-local:"))
                return true;
            if (!clause.startsWith("opened:"))
                return false;
            const name = clause.slice("opened:".length);
            const browserName = WebFiles.available ? panel.savedProjects[name]?.name : null;
            return panel.isArchiveName(browserName ?? name) === zip;
        });
    }

    // The browser chooser may outlive the card that opened it. Only the exact visit and
    // its paired menu-to-chooser card may accept the result.
    property int projectChooserVisit: 0
    property int projectChooserContinuation: -1
    property int projectSaveContinuation: -1
    function browserChooserGuard(zip) {
        if (!panel.ownsProjectChooser(zip))
            return null;
        const run = panel.run;
        const step = panel.step;
        const visit = panel.projectChooserVisit;
        const kind = zip ? "zip" : "folder";
        const paired = panel.current.check === "menu-closed:project.load." + kind && panel.checkClauses(panel.steps[step + 1]?.check).some(clause => clause.startsWith("opened:"));
        const checks = panel.checkClauses(paired ? panel.steps[step + 1]?.check : panel.current.check);
        const reopened = checks.find(clause => clause.startsWith("opened:"))?.slice("opened:".length);
        const local = checks.find(clause => clause.startsWith("opened-local:"))?.slice("opened-local:".length);
        const saved = panel.savedProjects[reopened];
        return (name, fingerprint) => {
            const current = panel.run === run && panel.ownsProjectChooser(zip) && (panel.projectChooserVisit === visit || (paired && panel.projectChooserContinuation === visit + 1 && panel.projectChooserVisit === visit + 1 && panel.step === step + 1));
            if (!current || name === undefined)
                return current;
            if (!fingerprint)
                return false;
            if (reopened !== undefined)
                return name === saved?.name && fingerprint === saved?.fingerprint;
            return local !== undefined && (name === local || (!panel.isArchiveName(local) && name === local + ".zip"));
        };
    }

    function browserSaveRequest() {
        if (!panel.opened || !panel.temporary || !panel.current)
            return null;
        const run = panel.run;
        const step = panel.step;
        const visit = panel.projectChooserVisit;
        const paired = /^menu-closed:project\.saveAs\.(folder|zip|h5)$/.test(panel.current.check ?? "") && panel.checkClauses(panel.steps[step + 1]?.check).some(clause => clause.startsWith("saved-as:"));
        const checks = panel.checkClauses(paired ? panel.steps[step + 1]?.check : panel.current.check);
        const name = checks.find(clause => clause.startsWith("saved-as:"))?.slice("saved-as:".length);
        if (!name)
            return null;
        return {
            downloadName: /\.(zip|h5)$/.test(name) ? name : name + ".zip",
            ownsSave: () => panel.opened && panel.run === run && (panel.projectChooserVisit === visit || (paired && panel.projectSaveContinuation === visit + 1 && panel.projectChooserVisit === visit + 1 && panel.step === step + 1))
        };
    }

    // The tutorial's files, fetched from the collection into a temporary folder of their own, for Next on a step that
    // saves or loads them: on the disk, or in the browser's memory where its file chooser puts the files it opens, so
    // Next loads them as a chosen file is loaded. The folder's URL, empty until Session.stageTutorialFiles has brought
    // it (tutorialFilesStaged).
    function tutorialFolder() {
        return panel.stagedFolder;
    }
    // Whether the action needs inputs from the collection.
    function needsFiles(name) {
        if (name === "files-saved")
            return !WebFiles.available;
        return name === "structure-file" || name === "data";
    }
    // A parameter path with its keys as dotted parts, as a step names it: atom_sites[La].adp_iso is atom_sites.La.adp_iso.
    function dotted(path) {
        return String(path).replace(/\[([^\]]*)\]/g, ".$1");
    }
    // The parameter whose path ends with `suffix` ("cell.length_a", "La.adp_iso"), from the project's parameter list.
    function parameterNamed(suffix) {
        const parameters = Session.project ? Session.project.parameters : null;
        if (parameters === null || !suffix)
            return null;
        for (let row = 0; row < parameters.rowCount(); ++row) {
            if (panel.dotted(parameters.text(row, "path")).endsWith(suffix))
                return parameters.item(row, "parameter") as ParameterItem;
        }
        return null;
    }
    // `text` without Markdown's emphasis and code markers.
    // Bold and code markers dropped; underscores stay, as in names such as wish_1_10.
    function plain(text) {
        return String(text).replace(/(\*\*|`)(.+?)\1/g, "$2");
    }
    // Whether the open From web… dialog has searched EasyDiffraction's collection for `entry` as `kind` and shows it
    // first: remembered results of another search, source or kind never count.
    function searchedFor(kind, entry) {
        const dialog = panel.onlineDialog();
        if (dialog === null || dialog.kind !== kind || dialog.search.busy || !dialog.search.searched)
            return false;
        const first = panel.locate("onlineLoad.id.0");
        return dialog.search.sourceId === "easydiffraction" && dialog.search.field("id") === entry && dialog.search.results.count > 0 && first !== null && first.text === entry;
    }
    // Each append or create button's list, whose rows a `rows` step counts.
    readonly property var buttonLists: ({
            "atomSites.append": "atomSites.list",
            "background.append": "background.list",
            "excludedRegions.append": "excludedRegions.list",
            "structures.create": "structures.list",
            "structures.createDialog.create": "structures.list",
            "experiments.create": "experiments.list",
            "experiments.createDialog.create": "experiments.list",
            "background.appendTerm": "background.terms",
            "linkedStructure.append": "linkedStructure.list"
        })
    function rowCount(button) {
        // A relation edit can rebuild the table while the next card is arriving. The active
        // project still owns the count, even when the sidebar's list is being laid out.
        if (button === "aliases.append" || button === "constraints.append") {
            const project = Session.project;
            const analysis = project?.readyForEdit() ? project.analysis : null;
            const relations = button === "aliases.append" ? analysis?.aliases : analysis?.constraints;
            return relations?.count ?? -1;
        }
        const list = panel.locate(panel.buttonLists[button] ?? button);
        return list !== null && list.count !== undefined ? list.count : -1;
    }
    // The option of `box` whose text starts with `text`, else the first that holds it; -1 for none.
    function optionIndex(box, text) {
        for (let i = 0; i < box.count; ++i) {
            if (box.textAt(i).startsWith(text))
                return i;
        }
        for (let i = 0; i < box.count; ++i) {
            if (box.textAt(i).includes(text))
                return i;
        }
        return -1;
    }
    // A field's value set as a commit sets it: a parameter cell's parameter, a text cell's commit, a form field's text.
    function setField(field, value) {
        if (field === null)
            return;
        // Focused first, as a click on it would be: a table row's editors write to the row their focus makes current.
        if (typeof field.forceActiveFocus === "function")
            field.forceActiveFocus();
        if (field.item !== undefined && field.item !== null && field.item.value !== undefined) {
            field.item.value = Number(value);
        } else if (field.committed !== undefined) {
            // A table cell's finished edit: its commit() needs a draft only typing makes, so Next writes the value as
            // the edit's end does.
            field.committed(value);
        } else if (typeof field.commit === "function") {
            field.text = value;
            field.commit();
        } else if (typeof field.insert === "function") {
            // Typed as a user types, so a field bound to a filter keeps its binding (an assignment would cut it loose).
            if (field.text !== value) {
                field.clear();
                field.insert(0, value);
            }
            if (field.editingFinished !== undefined)
                field.editingFinished();
        } else if (field.text !== undefined) {
            field.text = value;
        }
    }
    // Equal but for rounding, whatever the size of the numbers: a strain coefficient is of the order of 1e-9.
    function sameNumber(one: real, other: real): bool {
        return Math.abs(one - other) <= 1e-9 * Math.max(Math.abs(one), Math.abs(other));
    }
    function fieldHolds(field, value) {
        if (field === null)
            return false;
        if (field.item !== undefined && field.item !== null && field.item.value !== undefined)
            return panel.sameNumber(field.item.value, Number(value));
        if (field.value !== undefined && typeof field.value !== "object" && String(field.value) === value)
            return true;
        return field.text !== undefined && field.text === value;
    }
    // Whether an excluded region from `start` to `end` is in the table.
    function hasRegion(regions, start, end) {
        for (let row = 0; row < regions.rowCount(); ++row) {
            if (Number(regions.text(row, "start")) === start && Number(regions.text(row, "end")) === end)
                return true;
        }
        return false;
    }
    // Whether the fit's results window is closed, and closing it as its OK does.
    function resultsClosed() {
        return !AppState.fitResultsOpen;
    }
    function closeResults() {
        AppState.fitResultsCloseRequested();
    }
    // The tutorial files this tutorial's steps read: an instrument file a step loads, with the onboarding structure and
    // pattern when a step reads those. Empty asks for the onboarding pair, as every tutorial without an instrument file
    // did before.
    function inputFiles() {
        const instruments = [];
        let structure = false, data = false;
        for (const entry of panel.steps) {
            for (const clause of panel.checkClauses(entry.check)) {
                const colon = clause.indexOf(":");
                const name = colon < 0 ? clause : clause.slice(0, colon);
                if (name === "instrument-file" && !instruments.includes(clause.slice(colon + 1)))
                    instruments.push(clause.slice(colon + 1));
                structure = structure || name === "structure-file";
                data = data || name === "data";
            }
        }
        if (instruments.length === 0)
            return [];
        return (structure ? ["lbco.cif"] : []).concat(data ? ["hrpt.xye"] : [], instruments);
    }
    // A tutorial file's URL in that folder, empty if it could not be written.
    function tutorialFile(name) {
        const folder = panel.tutorialFolder();
        return folder !== "" ? `${folder}/${name}` : "";
    }
    // Does what a step's `check` asks, as the step's own control would: the counterpart of `holds`.
    function perform(check) {
        if (!check)
            return;
        if (check.includes(";")) {
            for (const clause of panel.checkClauses(check)) {
                if (!panel.holds(clause))
                    panel.perform(clause);
            }
            return;
        }
        const colon = check.indexOf(":");
        const name = colon < 0 ? check : check.slice(0, colon);
        const argument = colon < 0 ? "" : check.slice(colon + 1);
        // An exported instrument file goes where a saved project goes, the tutorial's own folder.
        const savingProject = name === "saved-as" || name === "instrument-exported";
        // An instrument file this run did not export is the tutorial files' copy (lesson 3.17).
        const stagedInstrument = name === "instrument-file" && !panel.savedInstruments[argument];
        if ((savingProject && panel.projectSaveFolder === "") || ((panel.needsFiles(name) || stagedInstrument) && panel.stagedFolder === "")) {
            // Files already asked for by this step in this project come by themselves; asked for in a project that has
            // been replaced, they would be dropped, so they are asked for again.
            if (panel.afterStaging !== null && panel.afterStaging.project === Session.project)
                return;
            const waiting = {
                run: panel.run,
                step: panel.step,
                project: Session.project,
                check: check,
                savingProject: savingProject
            };
            waiting.request = Session.stageTutorialFiles(!savingProject, panel.inputFiles());
            panel.afterStaging = waiting;
            panel.filesFailure = "";
            panel.saveFailure = "";
            return;
        }
        const project = Session.project;
        const structure = project ? project.currentStructure : null;
        const experiment = project ? project.currentExperiment : null;
        switch (name) {
        case "page":
            AppState.open(panel.pages[argument]);
            return;
        // The creation goes through the page's own Create button and the dialog's own OK: what the
        // user typed in the form, name, title, authors and description, is what the project gets.
        case "creating":
            (panel.locate("project.create") as T.AbstractButton)?.click();
            return;
        case "project":
            {
                const accept = panel.locate("createProject.accept") as T.AbstractButton;
                if (accept === null || !accept.visible) {
                    panel.perform("creating");
                    return;
                }
                // A name first, as the name step gives one, when the field is still empty.
                panel.perform("text:createProject.name=" + (argument !== "" ? argument : "lbco"));
                accept.click();
            }
            return;
        case "saved-as":
            {
                // "lbco_copy", "lbco.zip" or "lbco.h5": saved as a user saves it in the file dialog, into the
                // tutorial's own folder, which a later "opened" step reads back (the dialog itself Next cannot fill in).
                const zip = panel.isArchiveName(argument);
                if (!Session.saveProjectAs(panel.projectSaveFolder + "/" + argument, zip, false) && Session.lastError !== "")
                    RunLog.note(`tutorial save ${argument}: ${Session.lastError}`);
                return;
            }
        case "opened-local":
            // The learner chooses an outside result. A staged file cannot satisfy this action.
            return;
        // "lemans.irf": the shown experiment's instrument exported as the user exports it, into the tutorial's
        // folder; "instrument-file:lemans.irf" loads that file back (edi ADR-0129), or the tutorial files'
        // copy when this run exported none.
        case "instrument-exported":
            if (experiment !== null)
                experiment.exportInstrument(ApplicationInfo.localPath(panel.projectSaveFolder + "/" + argument));
            return;
        case "instrument-file":
            {
                const saved = panel.savedInstruments[argument];
                const staged = panel.tutorialFile(argument);
                const path = saved ? saved.path : staged !== "" ? ApplicationInfo.localPath(staged) : "";
                if (experiment !== null && path !== "")
                    experiment.loadInstrumentFile(path, "");
                return;
            }
        case "opened":
            {
                const saved = panel.savedProjects[argument];
                if (saved)
                    Session.openProject(Session.projectDirectoryUrl(saved.path));
            }
            return;
        case "files-saved":
            // No folder to choose: a temporary one, which the later steps load from.
            if (WebFiles.available)
                panel.saveFiles("");
            else
                panel.filesSaved = panel.tutorialFolder() !== "" || panel.filesSaved;
            return;
        case "structures":
            while (project !== null && project.structures.rowCount() < Number(argument) && project.createStructure()) {}
            return;
        case "structure-file":
            {
                const file = panel.tutorialFile(`${argument}.cif`);
                if (project !== null && file !== "")
                    project.loadStructure(file);
                return;
            }
        case "structure":
            if (structure !== null)
                structure.name = argument;
            return;
        case "space-group":
            if (structure !== null)
                structure.spaceGroup.itNumber = Number(argument);
            return;
        case "cell-a":
        case "cell-a-not":
            if (structure !== null && structure.cell.lengthA !== null)
                structure.cell.lengthA.value = Number(argument) + (name === "cell-a-not" ? 0.01 : 0);
            return;
        case "sites":
            if (structure !== null)
                panel.placeSites(structure.atomSites, argument);
            return;
        case "experiment":
            // "hrpt": a new experiment, given that name as the user types it.
            if (project !== null && project.experiments.rowCount() === 0) {
                // Through the Create experiment dialog when a step opened it, so it closes as a click on Create closes it.
                const create = panel.locate("experiments.createDialog.create") as T.AbstractButton;
                if (create !== null && ItemLocator.shown(create)) {
                    if (!create.enabled)
                        return;
                    create.click();
                } else
                    project.createExperiment();
            }
            if (argument !== "" && project !== null && project.currentExperiment !== null)
                project.currentExperiment.name = argument;
            return;
        case "data":
            {
                const file = panel.tutorialFile("hrpt.xye");
                if (project !== null && file !== "")
                    project.loadData(0, file);
                return;
            }
        case "param":
            {
                const [path, value] = argument.split("=");
                const [list, item] = path.split(".");
                const parameters = experiment !== null ? (list === "peak" ? experiment.peak : experiment.instrument) : null;
                const parameter = parameters !== null ? parameters.parameterNamed(item) : null;
                if (parameter !== null)
                    parameter.value = Number(value);
                return;
            }
        case "scale":
            {
                const scale = experiment !== null && experiment.linkedStructures.rowCount() > 0 ? experiment.linkedStructures.item(0, "scale") as ParameterItem : null;
                if (scale !== null)
                    scale.value = Number(argument);
                return;
            }
        case "background-estimated":
            // "points=6,model=chebyshev": the Background estimation settings the step gives, then Estimate.
            if (project !== null) {
                for (const [key, value] of argument.split(",").filter(Boolean).map(entry => entry.split("="))) {
                    if (experiment !== null && key === "points")
                        experiment.backgroundEstimatePoints = Number(value);
                    else if (experiment !== null && key === "model")
                        experiment.backgroundEstimateUseModel = value;
                }
                project.estimateBackground();
            }
            return;
        case "value":
            {
                // "atom_sites.Co1.adp_iso=0.5": the parameter whose path ends so takes the value.
                const equals = argument.lastIndexOf("=");
                const parameter = panel.parameterNamed(panel.dotted(argument.slice(0, equals)));
                if (parameter !== null)
                    parameter.value = Number(argument.slice(equals + 1));
                return;
            }
        case "excluded":
            {
                // "0:10,165:180": the experiment's excluded regions, each a start and an end, added as the table adds them.
                const regions = experiment !== null ? experiment.excludedRegions : null;
                for (const [start, end] of argument.split(",").map(pair => pair.split(":").map(Number))) {
                    if (regions === null || panel.hasRegion(regions, start, end))
                        continue;
                    regions.append();
                    regions.setStart(regions.rowCount() - 1, start);
                    regions.setEnd(regions.rowCount() - 1, end);
                }
                return;
            }
        case "background-named":
            if (project !== null)
                project.namePointsByPosition();
            return;
        case "free":
            {
                // The free column's Free · all, as the step asks: it frees the rows the filters show, and only them.
                // Rows the filters hide stay as they are, so a stage filtered wrongly does not hold.
                const header = panel.locate("parameters.freeHeader");
                const menu = header !== null ? header.menu as FreeHeaderMenu : null;
                if (menu !== null && header.interactionEnabled)
                    menu.apply(true);
                return;
            }
        case "tick":
        case "untick":
            {
                // "experiment.instrument.calib_twotheta_offset": one parameter's Free box ticked or cleared in
                // its own row, as a person sets a single parameter.
                const found = panel.parameterNamed(argument);
                if (found !== null && Session.project)
                    Session.project.setParametersFree([found], name === "tick");
                return;
            }
        case "share":
        case "unshare":
            {
                // One parameter's Shared box, in its own row, as its checkbox sets it.
                const found = panel.parameterNamed(argument);
                if (found !== null)
                    found.shared = name === "share";
                return;
            }
        case "results-open":
            {
                const outcome = panel.locate("statusBar.fit.outcome") as FitStatusItem;
                if (outcome !== null && outcome.clickable && project !== null && !project.fit.outdated)
                    outcome.clicked();
                return;
            }
        case "results-closed":
            panel.closeResults();
            return;
        case "selected":
            {
                const table = panel.locate("group.parameters");
                const found = panel.parameterNamed(argument);
                if (table !== null && found !== null)
                    table.selected = found;
                return;
            }
        case "changed":
            {
                const [path, value] = argument.split("=");
                const found = panel.parameterNamed(path);
                if (found !== null)
                    found.value = Number(value);
                return;
            }
        case "category":
            {
                const box = panel.locate("parameters.category") as T.ComboBox;
                if (box === null)
                    return;
                for (let i = 0; i < box.count; ++i) {
                    if (panel.parameterCategoryMatches(box.textAt(i), argument)) {
                        box.activated(i);
                        return;
                    }
                }
                return;
            }
        case "name-filter":
            {
                const field = panel.locate("parameters.nameFilter") as TextInput;
                // Typed as a user types, so the field keeps showing the filter (an assignment would cut it loose).
                if (field !== null) {
                    field.remove(0, field.length);
                    field.insert(0, argument);
                    field.textEdited();
                }
                return;
            }
        case "filters-clear":
            (panel.locate("parameters.clearFilters") as T.AbstractButton)?.click();
            return;
        case "fit-running":
            if (project !== null && !project.fit.running)
                panel.askFit();
            return;
        case "fit-stopped":
            if (project !== null && project.fit.running)
                project.fit.cancel();
            return;
        case "fit-done":
        case "fitted":
            // Fitted already: a step that wants the results closed has Next close them; one that leaves them open for
            // the step after it, about the results, has nothing more to do.
            if (panel.fitsDone > panel.fitsAtStep) {
                if (name === "fitted")
                    panel.closeResults();
                return;
            }
            // While the project still recalculates the fit is asked for again, until it runs or is refused.
            if (project !== null && !project.fit.running) {
                panel.askFit();
                if (panel.fitAsked && !project.fit.waitingForData) {
                    fitAgain.tries = 0;
                    fitAgain.start();
                }
            }
            return;
        case "aliases":
            if (project !== null)
                panel.addAliases(project.analysis.aliases, argument);
            return;
        case "constraint":
            if (project !== null) {
                const constraints = project.analysis.constraints;
                const wanted = panel.namedConstraint(argument);
                if (wanted.id !== "") {
                    // The row the cards filled in: its own question is answered with OK, and no other one.
                    const row = panel.constraintRow(constraints, wanted, true);
                    if (row < 0)
                        return;
                    constraints.leaveRow(row);
                    const ok = panel.locate("entry.question.ok", false) as T.AbstractButton;
                    if (constraints.askingRow() === row && ok !== null && ok.visible)
                        ok.click();
                    return;
                }
                constraints.append();
                constraints.setText(constraints.rowCount() - 1, "expression", argument);
            }
            return;
        case "text":
            {
                // Typed into the field, where the user sees it, and only into an empty one: a name typed stays.
                const [name, value] = argument.split("=");
                const field = panel.locate(name) as TextInput;
                if (field !== null && field.text === "") {
                    field.insert(0, value ?? "");
                    field.forceActiveFocus();
                }
                return;
            }
        // The step kinds a generated tutorial uses (edi ADR-0082).
        case "example":
            // The tutorial already holds the user's project aside: the example replaces the tutorial's own project.
            if (Session.hasProjectSetAside)
                Session.openExample(argument);
            else
                Session.openExampleAside(argument);
            return;
        case "download":
        case "web-row":
        case "web-search":
        case "load-options":
            {
                // Measured data wait in the load popup for the user's options: OK, with what it proposes, loads them.
                if ((name === "web-row" || name === "download") && argument.startsWith("data:") && panel.loadOptionsShown()) {
                    const ok = panel.loadOptionsOk();
                    if (ok !== null && ok.enabled)
                        panel.press(ok);
                    return;
                }
                // `structure:<entry>=<name>`: the entry's first result loaded, as a click on its row loads it; a search
                // step (`web-search`) searches the entry by its id and stops there. Whatever the earlier steps left
                // undone (the Load menu, From web…) is done first.
                const [spec] = argument.split("=");
                const at = spec.indexOf(":");
                const dialog = panel.onlineDialog();
                const searched = panel.searchedFor(spec.slice(0, at), spec.slice(at + 1));
                panel.download = {
                    kind: spec.slice(0, at),
                    entry: spec.slice(at + 1),
                    run: panel.run,
                    step: panel.step,
                    stage: name !== "web-search" && searched ? 3 : dialog !== null ? 2 : 0,
                    until: name === "web-search" ? 3 : 4,
                    since: 0
                };
                downloading.tries = 0;
                downloading.start();
                return;
            }
        case "menu":
            {
                // "structures.load.web": the Load ▾ menu holding that entry, opened by its button.
                const button = panel.menuButton(argument);
                panel.unfold(button);
                if (button !== null && button.enabled)
                    panel.press(button);
                return;
            }
        case "web-asked":
        case "web-dialog":
            {
                // "structure", "experiment" or "data": the menu's From online database… entry chosen, or "address": the
                // data menu's From web address….
                // Over measured data the app asks first (edi ADR-0149): "web-asked" is done once that question is up,
                // and "web-dialog" then agrees to it with its OK, as the user does.
                const asked = panel.replaceQuestion();
                if (asked !== null) {
                    if (check.startsWith("web-dialog:"))
                        asked.click();
                    return;
                }
                const entry = panel.locate(panel.webEntries[argument]) as T.AbstractButton;
                if (entry !== null && entry.visible && entry.enabled) {
                    entry.click();
                    return;
                }
                // The status bar's Next is a press outside the menu, which closes it, and a closing menu takes no click:
                // the menu is opened again and its entry chosen, as the download step does.
                panel.download = {
                    kind: argument,
                    entry: "",
                    run: panel.run,
                    step: panel.step,
                    stage: 0,
                    until: 2,
                    since: 0
                };
                downloading.tries = 0;
                downloading.start();
                return;
            }
        case "menu-closed":
            {
                // The menu holding the entry closed again, as Escape closes it; an entry in no menu is the button
                // that closes its dialog, pressed.
                const entry = panel.locate(argument);
                if (entry !== null && entry.visible && entry.menu)
                    entry.menu.close();
                else if (entry !== null && entry.visible && (entry as T.AbstractButton) !== null)
                    (entry as T.AbstractButton).click();
                return;
            }
        // One control at a time, as the plan's actions name them (owner record 59bd5f473).
        case "field":
            {
                // "atomSite.label.0=La": a text or number typed into that field and committed.
                const equals = argument.indexOf("=");
                panel.setField(panel.locate(argument.slice(0, equals)), argument.slice(equals + 1));
                return;
            }
        case "pick":
            {
                // "atomSite.typeSymbol.0=La": the option whose text starts with (or holds) that text chosen.
                const equals = argument.indexOf("=");
                const box = panel.locate(argument.slice(0, equals)) as T.ComboBox;
                const index = box !== null ? panel.optionIndex(box, argument.slice(equals + 1)) : -1;
                if (box !== null)
                    box.forceActiveFocus();
                if (index >= 0 && box.currentIndex !== index) {
                    box.currentIndex = index;
                    box.activated(index);
                }
                return;
            }
        case "undo":
            {
                const button = panel.locate("appBar.button.undo");
                if (button && button.enabled)
                    panel.press(button);
                return;
            }
        case "token":
            {
                // "minimizer.stopRule=shift_su": a selector's option chosen by its token.
                const equals = argument.indexOf("=");
                const selector = panel.locate(argument.slice(0, equals));
                const token = argument.slice(equals + 1);
                if (selector instanceof ChipMenuCell && selector.token !== token)
                    selector.chosen(token);
                else if (selector !== null && selector.token !== token)
                    selector.selected(token);
                return;
            }
        case "rows":
            {
                // "aliases.append=2": the button pressed until its list has that many rows.
                const equals = argument.indexOf("=");
                const name = argument.slice(0, equals);
                const wanted = Number(argument.slice(equals + 1));
                // Pressed only while its list is seen to hold fewer rows: a list not found counts -1, and pressing
                // then would append a row on every Next. A press that adds no row at once ends it.
                for (let before = -1, count = panel.rowCount(name); count > before && count < wanted; ) {
                    const button = panel.locate(name) as T.AbstractButton;
                    if (button === null || !button.enabled)
                        return;
                    button.click();
                    before = count;
                    count = panel.rowCount(name);
                }
                return;
            }
        case "magnetic-group":
        case "shown":
            {
                const button = panel.locate(panel.current.target);
                if (button !== null && button.enabled && !panel.holds(check))
                    panel.press(button);
                return;
            }
        case "hidden":
            {
                // "assistant.panel": the card's own button pressed, which hides it.
                const button = panel.locate(panel.current.target);
                if (button !== null && button.enabled && !panel.holds(check))
                    panel.press(button);
                return;
            }
        case "current":
            {
                // "chart.kVectors=0": the list's row made current, as a click on it makes it.
                const equals = argument.indexOf("=");
                const list = panel.locate(argument.slice(0, equals));
                if (list !== null && list.currentIndex !== undefined)
                    list.currentIndex = Number(argument.slice(equals + 1));
                return;
            }
        case "reflection-excluded":
            {
                // "1 1 1": a single crystal's reflection left out by its indices, as its Fit cell's click leaves it out.
                const [h, k, l] = argument.split(" ").map(Number);
                if (experiment !== null && !experiment.reflectionExcluded(h, k, l))
                    experiment.toggleExcludedReflection(h, k, l);
                return;
            }
        case "rows-at-most":
            {
                // "constraints.append=0": the card's remove button pressed while its list holds more rows.
                const equals = argument.indexOf("=");
                const count = panel.rowCount(argument.slice(0, equals));
                const button = panel.locate(panel.current.target) as T.AbstractButton;
                if (button !== null && button.enabled && count > Number(argument.slice(equals + 1)))
                    button.click();
                return;
            }
        case "checked":
            {
                // "report.embedLibraries=true": the check box clicked when it is not as the step asks.
                const equals = argument.indexOf("=");
                const box = panel.locate(argument.slice(0, equals));
                if (box !== null && box.enabled && box.checked !== (argument.slice(equals + 1) === "true"))
                    panel.press(box);
                return;
            }
        case "free-menu":
            {
                const header = panel.locate("parameters.freeHeader");
                const menu = header !== null ? header.menu as FreeHeaderMenu : null;
                if (menu !== null && header.interactionEnabled && !menu.visible)
                    menu.open();
                return;
            }
        case "free-choice":
            {
                // "free:Cell:hrpt:calib": Free · all (or Fixed · all) chosen in the open menu, on what the filters show.
                const header = panel.locate("parameters.freeHeader");
                const menu = header !== null ? header.menu as FreeHeaderMenu : null;
                // Only on the category the step names: with another one shown, Next would free or fix the wrong rows,
                // so it stays and says which category to choose.
                const box = panel.locate("parameters.category") as T.ComboBox;
                const [state, title, datablock, word] = argument.split(":");
                const filter = panel.parameterFilter();
                if (filter === null || box === null || !panel.parameterCategoryMatches(box.displayText, title) || filter.nameFilter !== (word ?? ""))
                    return;
                const key = panel.datablockKey(filter, datablock ?? "");
                if (key !== "" && !filter.datablocks.includes(key))
                    return;
                if (filter.datablockFilter !== key)
                    filter.datablockFilter = key;
                if (menu !== null && header.interactionEnabled && panel.parameterScopeMatches(filter, box, title, datablock, word)) {
                    // As the menu's own item does: the choice made, then the menu closed once it has taken effect.
                    menu.apply(state === "free");
                    Qt.callLater(() => menu.close());
                }
                return;
            }
        case "examples-search":
            {
                // Typed into the Examples search as a user types it.
                const field = panel.locate("examples.search") as TextInput;
                if (field !== null && field.text !== argument) {
                    field.clear();
                    field.insert(0, argument);
                }
                return;
            }
        case "datablock":
            {
                const filter = panel.parameterFilter();
                if (filter !== null)
                    filter.datablockFilter = panel.datablockKey(filter, argument);
                return;
            }
        case "shown-experiment":
            // "lab": the experiment of the card's own row shown, as a click on the row shows it.
            if (project !== null && !panel.holds(check))
                project.selectExperimentGroup(Number(panel.current.target.split(".").pop()));
            return;
        case "fitting-mode":
            if (project !== null)
                project.analysis.fittingMode = argument;
            return;
        case "max-iterations":
            if (project !== null)
                project.analysis.maxIterations = Number(argument);
            return;
        case "stop-rule":
            if (project !== null)
                project.analysis.stopRule = argument;
            return;
        case "descent":
            if (project !== null)
                project.analysis.descent = argument;
            return;
        case "chi-tolerance":
            if (project !== null)
                project.analysis.chiSquareTolerance = Number(argument);
            return;
        case "group":
            {
                // `free:Peak profile[:datablock][:word]`: the filters on the group, then Free · all (or Fixed · all).
                const [state, title, datablock, word] = argument.split(":");
                const filter = panel.parameterFilter();
                const key = filter !== null ? panel.datablockKey(filter, datablock ?? "") : null;
                if (key === null || (key !== "" && !filter.datablocks.includes(key)))
                    return;
                filter.datablockFilter = key;
                panel.perform("category:" + title);
                panel.perform("name-filter:" + (word ?? ""));
                const header = panel.locate("parameters.freeHeader");
                const menu = header !== null ? header.menu as FreeHeaderMenu : null;
                const box = panel.locate("parameters.category") as T.ComboBox;
                if (menu !== null && header.interactionEnabled && panel.parameterScopeMatches(filter, box, title, datablock, word))
                    menu.apply(state === "free");
                return;
            }
        case "adp-iso":
            {
                // Every site's isotropic displacement, as the Structure page's table sets it.
                const adps = structure !== null ? structure.atomSiteAdps : null;
                for (let row = 0; adps !== null && row < adps.rowCount(); ++row) {
                    const iso = adps.item(row, "adpIso") as ParameterItem;
                    if (iso !== null)
                        iso.value = Number(argument);
                }
                return;
            }
        case "background-points":
            {
                // "10=160,30=160": the background points, each a position and its intensity, as the table adds them.
                const points = experiment !== null ? experiment.background : null;
                const wanted = argument.split(",").map(pair => pair.split("=").map(Number));
                while (points !== null && points.rowCount() < wanted.length)
                    points.append();
                wanted.forEach(([position, intensity], row) => {
                    if (points === null)
                        return;
                    points.setPosition(row, position);
                    const item = points.item(row, "intensity") as ParameterItem;
                    if (item !== null)
                        item.value = intensity;
                });
                return;
            }
        case "adp-type":
            {
                const adps = structure !== null ? structure.atomSiteAdps : null;
                for (let row = 0; adps !== null && row < adps.rowCount(); ++row)
                    adps.setType(row, argument);
                return;
            }
        case "atom-type":
            {
                // "0=La": the atom type of site 1. Through the Atom type window when the step's site has it open, typed
                // and taken as Enter takes it, so the window closes as a choice closes it; a window open for another
                // site is closed without a choice. Else set in the structure, as the window's choice sets it.
                const equals = argument.indexOf("=");
                const row = Number(argument.slice(0, equals));
                const type = argument.slice(equals + 1);
                const sites = structure !== null ? structure.atomSites : null;
                if (sites === null || row >= sites.rowCount())
                    return;
                const search = panel.locate("atomType.search", false) as T.TextField;
                const typeWindow = search !== null && search.visible && ItemLocator.shown(search) ? panel.dialogOwner(panel.popupOf(search)) : null;
                if (typeWindow !== null && typeWindow.siteRow === row) {
                    search.text = type;
                    search.accepted();
                } else if (typeWindow !== null) {
                    typeWindow.reject();
                }
                if (!panel.holds(check))
                    sites.setText(row, "typeSymbol", type);
                return;
            }
        case "zoomed":
            {
                const pane = panel.locate("chart.view.main");
                if (pane !== null) {
                    const ends = argument.split(",").map(Number);
                    pane.tutorialChart.showAxisRange(...(argument !== "" ? ends : [NaN, NaN]));
                }
                return;
            }
        case "report-saved":
            {
                // Pressed once: a save under way disables the button.
                const button = panel.locate("report.save");
                if (button !== null && button.enabled)
                    panel.press(button);
                return;
            }
        case "open":
            {
                const item = panel.locate(argument);
                if ((item as EaElements.GroupBox) !== null)
                    item.collapsed = false;
                else
                    (item as T.AbstractButton)?.click();
                return;
            }
        }
    }
    // The atom sites as `sites` wants them, "La 0 0 0,Ba 0 0 0,...": as many rows, each element at its position; two
    // sites sharing a position share it half and half.
    function placeSites(sites, wanted) {
        const specs = wanted.split(",").map(spec => spec.trim().split(/\s+/));
        while (sites.rowCount() < specs.length)
            sites.append();
        while (sites.rowCount() > specs.length)
            sites.remove(sites.rowCount() - 1);
        const set = (row, role, value) => {
            const item = sites.item(row, role) as ParameterItem;
            if (item !== null)
                item.value = value;
        };
        specs.forEach(([element, x, y, z], row) => {
            const shared = specs.filter(other => other[1] === x && other[2] === y && other[3] === z).length;
            sites.setText(row, "label", element);
            sites.setText(row, "typeSymbol", element);
            set(row, "fractX", Number(x));
            set(row, "fractY", Number(y));
            set(row, "fractZ", Number(z));
            set(row, "occupancy", 1 / shared);
        });
    }
    // Aliases as `wanted` names them, "biso_La=La.adp_iso,...": each name for the parameter ending in that path; a bare
    // count adds as many unnamed ones.
    // An alias that already has the name is given the right parameter, as the user would correct it.
    function addAliases(aliases, wanted) {
        const entries = wanted.includes("=") ? wanted.split(",").map(entry => entry.trim().split("=")) : [];
        const count = entries.length > 0 ? entries.length : Number(wanted);
        for (let i = 0; i < count; ++i) {
            if (entries.length === 0) {
                aliases.append();
                continue;
            }
            let row = panel.aliasRow(aliases, entries[i][0]);
            if (row < 0) {
                aliases.append();
                row = aliases.rowCount() - 1;
                aliases.setText(row, "id", entries[i][0]);
            }
            const parameter = aliases.parameterNames.find(candidate => panel.dotted(candidate).endsWith(entries[i][1]));
            if (parameter && aliases.text(row, "parameter") !== parameter)
                aliases.setText(row, "parameter", parameter);
        }
    }
    // The row of the alias named `id`, -1 if there is none.
    function aliasRow(aliases, id) {
        for (let row = 0; row < aliases.rowCount(); ++row) {
            if (aliases.text(row, "id") === id)
                return row;
        }
        return -1;
    }
    // Whether a step's `check` holds in the open project (app/tutorials/manifest.json); a step without one has
    // nothing to wait for.
    // Only looks: it runs from a timer, so it never scrolls a table to what it looks for.
    function holds(check) {
        if (!check)
            return true;
        if (check.includes(";"))
            return check.split(";").every(part => panel.holds(part.trim()));
        const colon = check.indexOf(":");
        const name = colon < 0 ? check : check.slice(0, colon);
        const argument = colon < 0 ? "" : check.slice(colon + 1);
        const project = Session.project;
        const structure = project ? project.currentStructure : null;
        const experiment = project ? project.currentExperiment : null;
        const near = (item, value) => item !== null && Math.abs(item.value - Number(value)) < 0.0005;
        switch (name) {
        case "files-saved":
            return panel.filesSaved;
        case "saved-as":
            return panel.savedProjects[argument]?.generation === Session.projectGeneration();
        case "instrument-exported":
            return !!panel.savedInstruments[argument];
        case "instrument-file":
            return experiment !== null && experiment.instrumentFile === argument;
        case "data-file":
            return experiment !== null && experiment.dataFile === argument;
        case "opened":
            {
                if (Session.projectGeneration() <= panel.projectAtStep)
                    return false;
                const saved = panel.savedProjects[argument];
                if (!WebFiles.available)
                    return Session.openedProjectLocation() === saved?.path;
                return !!saved?.fingerprint && Session.openedWebProjectName() === saved.name && Session.openedWebProjectFingerprint() === saved.fingerprint;
            }
        case "opened-local":
            {
                if (Session.projectGeneration() <= panel.projectAtStep)
                    return false;
                if (!WebFiles.available)
                    return Session.openedProjectLocation().endsWith("/" + argument);
                const name = Session.openedWebProjectName();
                return !!Session.openedWebProjectFingerprint() && (name === argument || (!panel.isArchiveName(argument) && name === argument + ".zip"));
            }
        case "page":
            return EaGlobals.Vars.appBarCurrentIndex === panel.pages[argument];
        case "creating":
            // The new project's dialog is open, or the project is made.
            return EaGlobals.Vars.showProjectDescriptionDialog || project !== null;
        case "project":
            // Any name: the step suggests one, the user may give another.
            return project !== null && (argument === "" || project.name.toLowerCase() === argument);
        case "structures":
            return project !== null && project.structures.rowCount() >= Number(argument);
        case "structure-file":
        case "structure":
            return structure !== null && structure.name.toLowerCase() === argument;
        case "space-group":
            return structure !== null && structure.spaceGroup.itNumber === Number(argument);
        case "magnetic-group":
            return structure?.magneticGroup.number_bns === argument;
        case "cell-a":
            return structure !== null && near(structure.cell.lengthA, argument);
        case "cell-a-not":
            return structure !== null && structure.cell.lengthA !== null && !near(structure.cell.lengthA, argument);
        case "sites":
            return structure !== null && panel.sitesAre(structure.atomSites, argument);
        case "experiment":
            return project !== null && project.experiments.rowCount() >= 1 && (argument === "" || (experiment !== null && experiment.name === argument));
        case "data":
            return project !== null && project.fit.measured;
        case "param":
            {
                // "instrument.calib_twotheta_offset=0.3": a value of the experiment's instrument or peak.
                const [path, value] = argument.split("=");
                const [list, item] = path.split(".");
                const parameters = experiment !== null ? (list === "peak" ? experiment.peak : experiment.instrument) : null;
                return parameters !== null && near(parameters.parameterNamed(item), value);
            }
        case "scale":
            return experiment !== null && experiment.linkedStructures.rowCount() > 0 && near(experiment.linkedStructures.item(0, "scale") as ParameterItem, argument);
        case "background-estimated":
            // An estimate made at this step, with the settings the step gives.
            return panel.backgroundEstimates > panel.estimatesAtStep && argument.split(",").filter(Boolean).every(entry => {
                const [key, value] = entry.split("=");
                return experiment !== null && (key === "points" ? experiment.backgroundEstimatePoints === Number(value) : key === "model" ? experiment.backgroundEstimateUseModel === value : false);
            });
        case "value":
            {
                const equals = argument.lastIndexOf("=");
                const parameter = panel.parameterNamed(panel.dotted(argument.slice(0, equals)));
                const wanted = Number(argument.slice(equals + 1));
                return parameter !== null && panel.sameNumber(parameter.value, wanted);
            }
        case "excluded":
            {
                const regions = experiment !== null ? experiment.excludedRegions : null;
                return regions !== null && argument.split(",").every(pair => {
                    const [start, end] = pair.split(":").map(Number);
                    return panel.hasRegion(regions, start, end);
                });
            }
        case "background-named":
            return experiment !== null && panel.pointsNamedByPosition(experiment.background);
        case "free":
            return project !== null && argument.split(",").every(spec => panel.allFree(project.parameters, spec));
        case "fit-running":
            return project !== null && project.fit.running;
        case "fit-stopped":
            return panel.fitsStopped > panel.fitsStoppedAtStep;
        case "fit-done":
            // Fitted, its results window open when the preferences show it.
            return panel.fitsDone > panel.fitsAtStep && (!Preferences.showFitResults || AppState.fitResultsShown > panel.resultsAtStep);
        case "fitted":
            // Fitted, and its results read and closed.
            return panel.fitsDone > panel.fitsAtStep && (!Preferences.showFitResults || AppState.fitResultsShown > panel.resultsAtStep) && panel.resultsClosed();
        case "tick":
        case "untick":
            {
                const found = panel.parameterNamed(argument);
                return found !== null && found.free === (name === "tick");
            }
        case "share":
        case "unshare":
            {
                const found = panel.parameterNamed(argument);
                return found !== null && found.shared === (name === "share");
            }
        case "results-open":
            {
                const outcome = panel.locate("statusBar.fit.outcome") as FitStatusItem;
                return AppState.fitResultsOpen && outcome !== null && project !== null && !project.fit.outdated;
            }
        case "results-closed":
            return panel.resultsClosed();
        case "selected":
            {
                const table = panel.locate("group.parameters");
                const found = panel.parameterNamed(argument);
                return table !== null && found !== null && table.selected === found;
            }
        case "changed":
            {
                // "cell.length_a=3.95": changed from its value when the step showed (Next sets the value given).
                const found = panel.parameterNamed(argument.split("=")[0]);
                return found !== null && panel.valueAtStep !== null && !panel.sameNumber(found.value, panel.valueAtStep);
            }
        case "category":
            {
                const box = panel.locate("parameters.category") as T.ComboBox;
                return box !== null && panel.parameterCategoryMatches(box.displayText, argument);
            }
        case "name-filter":
            {
                const field = panel.locate("parameters.nameFilter") as TextInput;
                return field !== null && field.text === argument;
            }
        case "undo":
            return panel.holds("pick:" + argument);
        case "filters-clear":
            {
                const box = panel.locate("parameters.category") as T.ComboBox;
                const field = panel.locate("parameters.nameFilter") as TextInput;
                return box !== null && field !== null && box.currentIndex <= 0 && field.text === "";
            }
        case "aliases":
            {
                const aliases = project !== null ? project.analysis.aliases : null;
                if (aliases === null)
                    return false;
                if (!argument.includes("="))
                    return aliases.rowCount() >= Number(argument);
                // Each alias names the parameter it is for, not only its id.
                return argument.split(",").every(entry => {
                    const [id, target] = entry.trim().split("=");
                    const row = panel.aliasRow(aliases, id);
                    return row >= 0 && panel.dotted(aliases.text(row, "parameter")).endsWith(target);
                });
            }
        case "constraint":
            return project !== null && panel.hasConstraint(project.analysis.constraints, argument);
        case "text":
            {
                // "createProject.name=lbco": the field holds a text, the user's or the one Next types.
                const field = panel.locate(argument.split("=")[0], false) as TextInput;
                return field !== null && field.text !== "";
            }
        case "example":
            return project !== null && project.name === argument;
        case "menu":
            {
                const entry = panel.locate(argument, false);
                return entry !== null && entry.visible;
            }
        case "web-asked":
            // The question before measured data are replaced is up; with no data to replace, the window itself.
            return panel.replaceQuestion() !== null || panel.holds("web-dialog:" + argument);
        case "web-dialog":
            {
                if (argument === "address")
                    return panel.locate("webAddress.address") !== null;
                const dialog = panel.onlineDialog();
                return dialog !== null && dialog.kind === argument;
            }
        case "web-search":
            {
                const at = argument.indexOf(":");
                return panel.searchedFor(argument.slice(0, at), argument.slice(at + 1));
            }
        case "menu-closed":
            {
                const entry = panel.locate(argument, false);
                return entry === null || !entry.visible;
            }
        case "examples-search":
            {
                const field = panel.locate("examples.search") as TextInput;
                return field !== null && field.text === argument;
            }
        case "field":
            {
                const equals = argument.indexOf("=");
                const name = argument.slice(0, equals);
                // A parameter's value is its own: its table row need not be made.
                const field = name.includes("@") ? {
                    item: panel.parameterNamed(name.slice(name.indexOf("@") + 1))
                } : panel.locate(name, false);
                return panel.fieldHolds(field, argument.slice(equals + 1));
            }
        case "pick":
            {
                const equals = argument.indexOf("=");
                const box = panel.locate(argument.slice(0, equals), false) as T.ComboBox;
                return box !== null && box.currentIndex >= 0 && box.currentIndex === panel.optionIndex(box, argument.slice(equals + 1));
            }
        case "token":
            {
                const equals = argument.indexOf("=");
                const selector = panel.locate(argument.slice(0, equals), false);
                return selector !== null && selector.token === argument.slice(equals + 1);
            }
        case "rows":
            {
                const equals = argument.indexOf("=");
                return panel.rowCount(argument.slice(0, equals)) >= Number(argument.slice(equals + 1));
            }
        case "shown":
            {
                // A dialog, popup or control on screen.
                const item = panel.locate(argument, false);
                return item !== null && item.visible && ItemLocator.shown(item);
            }
        case "hidden":
            {
                // A panel or control gone from the screen, as a toggle hides it.
                const item = panel.locate(argument, false);
                return item === null || !item.visible || !ItemLocator.shown(item);
            }
        case "current":
            {
                const equals = argument.indexOf("=");
                const list = panel.locate(argument.slice(0, equals), false);
                return list !== null && list.currentIndex === Number(argument.slice(equals + 1));
            }
        case "reflection-excluded":
            {
                const [h, k, l] = argument.split(" ").map(Number);
                return experiment !== null && experiment.reflectionExcluded(h, k, l);
            }
        case "rows-at-most":
            {
                // A list seen, holding at most that many rows: a list not found never counts as emptied.
                const equals = argument.indexOf("=");
                const count = panel.rowCount(argument.slice(0, equals));
                return count >= 0 && count <= Number(argument.slice(equals + 1));
            }
        case "checked":
            {
                const equals = argument.indexOf("=");
                const box = panel.locate(argument.slice(0, equals), false);
                return box !== null && box.checked === (argument.slice(equals + 1) === "true");
            }
        case "free-menu":
            {
                const header = panel.locate("parameters.freeHeader");
                const menu = header !== null ? header.menu as FreeHeaderMenu : null;
                // Open, not still fading out after a close.
                return menu !== null && menu.opened;
            }
        case "free-choice":
            return panel.holds("group:" + argument);
        case "load-options":
            // `data:<entry>`: its row clicked, and the popup asking how to load the data open, or the data already loaded.
            return panel.loadOptionsShown() || (panel.loadedEntries.includes(argument) && project !== null && project.fit.measured);
        case "download":
        case "web-row":
            {
                // The named entry loaded during this tutorial, not a block or data the project already had.
                const [spec, name] = argument.split("=");
                if (!panel.loadedEntries.includes(spec))
                    return false;
                return spec.startsWith("data:") ? project !== null && project.fit.measured : panel.hasBlock(name ?? "");
            }
        case "datablock":
            {
                const filter = panel.parameterFilter();
                return filter !== null && filter.datablockFilter === panel.datablockKey(filter, argument);
            }
        case "shown-experiment":
            return experiment !== null && experiment.name === argument;
        case "fitting-mode":
            return project !== null && project.analysis.fittingMode === argument;
        case "max-iterations":
            return project !== null && project.analysis.maxIterations === Number(argument);
        case "stop-rule":
            return project !== null && project.analysis.stopRule === argument;
        case "descent":
            return project !== null && project.analysis.descent === argument;
        case "chi-tolerance":
            return project !== null && project.analysis.chiSquareTolerance === Number(argument);
        case "group":
            {
                // The filters show the group and every fittable row they show is free (or none is).
                const [state, title, datablock, word] = argument.split(":");
                const filter = panel.parameterFilter();
                const box = panel.locate("parameters.category") as T.ComboBox;
                const header = panel.locate("parameters.freeHeader");
                const menu = header !== null ? header.menu as FreeHeaderMenu : null;
                if (filter === null || box === null || menu === null)
                    return false;
                const filtered = panel.parameterScopeMatches(filter, box, title, datablock, word);
                // Counted from the rows the filters show, not from the menu, whose counts are kept only while it is
                // open: a group freed by its header menu, row by row or in a popup counts the same.
                const counts = panel.shownCounts(filter);
                return filtered && counts.fittable > 0 && (state === "free" ? counts.fittableFree === counts.fittable : counts.free === 0);
            }
        case "adp-iso":
            {
                const adps = structure !== null ? structure.atomSiteAdps : null;
                if (adps === null || adps.rowCount() === 0)
                    return false;
                for (let row = 0; row < adps.rowCount(); ++row) {
                    if (!near(adps.item(row, "adpIso") as ParameterItem, argument))
                        return false;
                }
                return true;
            }
        case "background-points":
            {
                const points = experiment !== null ? experiment.background : null;
                const wanted = argument.split(",").map(pair => pair.split("="));
                if (points === null || points.rowCount() !== wanted.length)
                    return false;
                return wanted.every(([position, intensity], row) => Math.abs(Number(points.text(row, "position")) - Number(position)) < 0.0005 && near(points.item(row, "intensity") as ParameterItem, intensity));
            }
        case "atom-type":
            {
                // The site's type in the structure, however it was chosen: a tile, an isotope row or a typed symbol.
                const equals = argument.indexOf("=");
                const row = Number(argument.slice(0, equals));
                const sites = structure !== null ? structure.atomSites : null;
                return sites !== null && row < sites.rowCount() && sites.text(row, "typeSymbol").toLowerCase() === argument.slice(equals + 1).toLowerCase();
            }
        case "adp-type":
            {
                const adps = structure !== null ? structure.atomSiteAdps : null;
                if (adps === null || adps.rowCount() === 0)
                    return false;
                for (let row = 0; row < adps.rowCount(); ++row) {
                    if (adps.text(row, "adpType") !== argument)
                        return false;
                }
                return true;
            }
        case "zoomed":
            {
                // The pattern's axis shows the named range and little more, or all of it.
                const pane = panel.locate("chart.view.main");
                if (pane === null)
                    return false;
                if (argument === "")
                    return pane.tutorialChart.wholeAxisShown;
                const [low, high] = argument.split(",").map(Number), margin = (high - low) / 3;
                return Math.abs(pane.axisX.min - low) < margin && Math.abs(pane.axisX.max - high) < margin;
            }
        case "report-saved":
            // Every ticked format's file is written and holds the project as it is.
            return ["html", "pdf", "cif"].every(format => {
                const path = panel.locate(`report.path.${format}`);
                return path !== null && (!path.box.checked || (path.shown && path.saved.state === "current"));
            });
        case "open":
            {
                // A group unfolded, or a tab chosen.
                const item = panel.locate(argument, false);
                const group = item as EaElements.GroupBox;
                const tab = item as T.AbstractButton;
                return (group !== null && !group.collapsed) || (tab !== null && (tab.checked || (tab.TabBar.tabBar !== null && tab.TabBar.tabBar.currentIndex === tab.TabBar.index)));
            }
        }
        console.warn(`Tutorial check '${check}' is not known`);
        return true;
    }
    // The atom sites are exactly the ones given, "La 0 0 0,Ba 0 0 0,...": each element at its fractional position, in
    // any order, and with the occupancy placeSites gives it: sites sharing a position share it equally (La and Ba half
    // each), any other site is full.
    function sitesAre(sites, wanted) {
        const specs = wanted.split(",").map(spec => spec.trim().split(/\s+/));
        if (sites.rowCount() !== specs.length)
            return false;
        const at = (row, role, value) => {
            const item = sites.item(row, role) as ParameterItem;
            return item !== null && Math.abs(item.value - Number(value)) < 0.0005;
        };
        const used = [];
        for (const [element, x, y, z] of specs) {
            const shared = specs.filter(other => other[1] === x && other[2] === y && other[3] === z).length;
            let found = -1;
            for (let row = 0; row < sites.rowCount() && found < 0; ++row) {
                if (!used.includes(row) && sites.text(row, "typeSymbol").toLowerCase() === element.toLowerCase() && at(row, "fractX", x) && at(row, "fractY", y) && at(row, "fractZ", z) && at(row, "occupancy", 1 / shared))
                    found = row;
            }
            if (found < 0)
                return false;
            used.push(found);
        }
        return true;
    }
    // Every parameter of `spec` ("category.name") a fit can vary is free, and there is at least one.
    function allFree(parameters, spec) {
        const [category, name] = spec.split(".");
        let found = false;
        for (let row = 0; row < parameters.rowCount(); ++row) {
            const parameter = parameters.item(row, "parameter") as ParameterItem;
            if (parameter === null || !parameter.fittable || parameter.category !== category || parameter.name !== name)
                continue;
            if (!parameter.free)
                return false;
            found = true;
        }
        return found;
    }
    // Every background point is named by its position, rounded (Id from position).
    function pointsNamedByPosition(points) {
        if (points.rowCount() === 0)
            return false;
        // A point's position is a plain number, not a parameter: read as text.
        for (let row = 0; row < points.rowCount(); ++row) {
            // The core rounds a half to even (146.5 is "146"), so any whole number within half of the position.
            const position = Number(points.text(row, "position"));
            const id = points.text(row, "id");
            if (!isFinite(position) || !/^-?\d+$/.test(id) || Math.abs(Number(id) - position) > 0.5)
                return false;
        }
        return true;
    }
    // A constraint reads `expression`, spaces aside.
    // "alias_2 = alias_1", or with the constraint's ID "tie:alias_2 = alias_1".
    function namedConstraint(argument) {
        const colon = argument.indexOf(":");
        return {
            "id": argument.slice(0, Math.max(colon, 0)).trim(),
            "expression": argument.slice(colon + 1).trim()
        };
    }
    // Its enabled row, one that still waits or one in the project; -1 for none.
    function constraintRow(constraints, wanted, waiting) {
        const plain = text => text.replace(/\s+/g, "");
        for (let row = 0; row < constraints.rowCount(); ++row) {
            const named = wanted.id === "" || (constraints.text(row, "id") === wanted.id && constraints.text(row, "enabled") === "true");
            if (named && (constraints.text(row, "waiting") === "true") === waiting && plain(constraints.text(row, "expression")) === plain(wanted.expression))
                return row;
        }
        return -1;
    }
    function hasConstraint(constraints, argument) {
        return panel.constraintRow(constraints, panel.namedConstraint(argument), false) >= 0;
    }
    // Saves the tutorial's files where the user chose, or downloads them in the browser.
    function saveFiles(folder) {
        if (panel.saveFailure !== "" || panel.filesFailure !== "")
            panel.clearWait();
        panel.savingFolder = folder;
        panel.savingFor = {
            run: panel.run,
            step: panel.step,
            project: Session.project
        };
        panel.savingRequest = Session.saveTutorialFiles(folder, panel.inputFiles());
    }
    // The callout's outline, `w` by `h` with rounded corners, with the pointer on the side facing the control, as an
    // SVG path. Drawn on half pixels, so its 1 px border is sharp.
    function outline(w, h) {
        const r = panel.cardRadius;
        const x0 = 0.5, y0 = 0.5, x1 = w - 0.5, y1 = h - 0.5;
        const b = panel.arrowHalfBase;
        const tip = panel.arrowTip(w, h);
        const side = ["right", "left", "below", "above"].includes(panel.side) ? panel.side : "";
        const p = side === "above" || side === "below" ? tip.x : tip.y;
        let d = `M ${x0 + r} ${y0}`;
        if (side === "below")
            d += ` L ${p - b} ${y0} L ${tip.x} ${tip.y} L ${p + b} ${y0}`;
        d += ` L ${x1 - r} ${y0} A ${r} ${r} 0 0 1 ${x1} ${y0 + r}`;
        if (side === "left")
            d += ` L ${x1} ${p - b} L ${tip.x} ${tip.y} L ${x1} ${p + b}`;
        d += ` L ${x1} ${y1 - r} A ${r} ${r} 0 0 1 ${x1 - r} ${y1}`;
        if (side === "above")
            d += ` L ${p + b} ${y1} L ${tip.x} ${tip.y} L ${p - b} ${y1}`;
        d += ` L ${x0 + r} ${y1} A ${r} ${r} 0 0 1 ${x0} ${y1 - r}`;
        if (side === "right")
            d += ` L ${x0} ${p + b} L ${tip.x} ${tip.y} L ${x0} ${p - b}`;
        d += ` L ${x0} ${y0 + r} A ${r} ${r} 0 0 1 ${x0 + r} ${y0} Z`;
        return d;
    }

    // A menu an earlier step opened closes when the tutorial moves on (Next, a click that completes the step, or
    // Back), unless the step now shown chooses in it.
    function closeLeftMenus() {
        const check = panel.current ? panel.current.check ?? "" : "";
        const header = panel.locate("parameters.freeHeader");
        const menu = header !== null ? header.menu : null;
        if (menu && menu.visible && (panel.closesFreeMenu || !check.startsWith("free-choice")))
            menu.close();
        panel.closesFreeMenu = false;
        if (/^(web-asked|web-dialog|menu-closed)/.test(check))
            return;
        for (const name of Object.values(panel.webEntries)) {
            const entry = panel.locate(name);
            if (entry !== null && entry.visible && entry.menu)
                entry.menu.close();
        }
    }
    // A stage that fits one experiment among several shows that experiment in the main view from its first step: the
    // experiment its fit frees beyond the fit before it (a 300 K, then a 55 K, then a 2.5 K lesson).
    function showFittedExperiment() {
        const project = Session.project;
        // The introduction shows over the user's own project, which it leaves as it is.
        if (!project || !panel.steps || project.experiments.count < 2 || (panel.current && panel.current.kind === "introduction"))
            return;
        // A fit's results stay with the experiment just fitted; the next stage switches when it begins.
        if (panel.current && ["results-closed", "fitted"].includes(panel.current.check))
            return;
        const named = paths => new Set((paths ?? []).map(path => (/^experiments\[([^\]]+)\]/.exec(path) ?? [])[1]).filter(name => name));
        let fit = -1;
        for (let at = panel.step; at < panel.steps.length && fit < 0; ++at)
            if (panel.steps[at].check === "fit-done")
                fit = at;
        if (fit < 0)
            return;
        let before = new Set();
        for (let at = fit - 1; at >= 0; --at) {
            if (panel.steps[at].check === "fit-done") {
                before = new Set(panel.steps[at].expectFree ?? []);
                break;
            }
        }
        const added = (panel.steps[fit].expectFree ?? []).filter(path => !before.has(path));
        let names = named(added);
        if (names.size !== 1)
            names = named(panel.steps[fit].expectFree);
        if (names.size !== 1)
            return;
        const name = [...names][0];
        for (let row = 0; row < project.experiments.count; ++row) {
            if (project.experiments.text(row, "name") === name) {
                if (project.currentExperimentIndex !== row)
                    project.currentExperimentIndex = row;
                return;
            }
        }
    }
    // Never back onto the introduction: its Start has already put the tutorial's project in place.
    function back() {
        panel.arriveNow();
        if (panel.step > panel.firstStep) {
            // The dialog of the step left stays open, often over the control of the one before, which opened it: asked
            // for there too, else that card would not show until the dialog is closed (ADR-0064).
            const dialogs = panel.asked.filter(one => one.step === panel.step).map(one => one.dialog);
            dialogs.push(panel.dialogOwner(panel.popupOf(panel.placedTarget)));
            --panel.step;
            panel.asked = panel.asked.concat(dialogs.filter(dialog => dialog?.visible).map(dialog => ({
                        dialog,
                        step: panel.step
                    })));
            panel.show();
        }
    }
    // Leaves the step before: its card fades out over the window as it is, and only then the step begins (arrive), opens
    // its page, reveals its control and places the callout once the page is laid out.
    function show() {
        panel.cameForward = panel.arrivedForward;
        panel.arrivedForward = false;
        // What the step counts from, read as the one before is left.
        panel.fitsAtStep = panel.fitsDone;
        panel.fitsStoppedAtStep = panel.fitsStopped;
        panel.resultsAtStep = AppState.fitResultsShown;
        panel.estimatesAtStep = panel.backgroundEstimates;
        const previous = panel.steps[panel.step - 1];
        const fromChooser = panel.cameForward && /^menu-closed:project\.load\.(folder|zip)$/.test(previous?.check ?? "") && panel.checkClauses(panel.current?.check).some(clause => clause.startsWith("opened:"));
        panel.projectChooserContinuation = fromChooser ? panel.projectChooserVisit : -1;
        const fromSave = panel.cameForward && /^menu-closed:project\.saveAs\.(folder|zip|h5)$/.test(previous?.check ?? "") && panel.checkClauses(panel.current?.check).some(clause => clause.startsWith("saved-as:"));
        panel.projectSaveContinuation = fromSave ? panel.projectChooserVisit : -1;
        if (!fromChooser)
            panel.projectAtStep = Session.projectGeneration();
        panel.heldBefore = panel.current ? panel.holds(panel.current.check) : false;
        if (!panel.settling)
            panel.leavingSide = panel.side;
        panel.leaving = true;
        panel.settling = true;
        panel.revealing = true;
        settled.stop();
        revealLater.stop();
        panel.toOpen = false;
        panel.tabToOpen = false;
        fadeOut.leave();
    }
    // A step left again before its card has gone (never by the user, whose buttons are off): it begins at once.
    function arriveNow() {
        if (!panel.leaving || !panel.opened)
            return;
        panel.fade = 0;
        panel.arrive();
    }
    // The last card is gone: the step begins, all of it.
    function arrive() {
        panel.leaving = false;
        panel.inspectionCardHidden = panel.inspectLayout;
        panel.closeRevealedToolbar();
        panel.outlineBox?.endPulse();
        // The last step's control is not this one's: nothing to point at until the reveal has found it.
        panel.hideOutline();
        panel.side = "";
        panel.revealed = null;
        panel.draggedStep = -1;
        panel.dragOffset = Qt.point(0, 0);
        panel.asked = panel.asked.filter(one => one.step === panel.step);
        cardScroll.contentY = 0;
        panel.closeLeftMenus();
        panel.leaveEntryRow();
        panel.showFittedExperiment();
        panel.revealTries = 0;
        const changing = panel.current && panel.current.check && panel.current.check.startsWith("changed:") ? panel.parameterNamed(panel.current.check.slice(8).split("=")[0]) : null;
        panel.valueAtStep = changing !== null ? changing.value : null;
        // An action step goes on only for what is done after it shows, never because it already held on arrival
        // (Back to a done step stays there), unless it was done ahead, before the last card went.
        const holdsNow = panel.current ? panel.holds(panel.current.check) : false;
        // A step already done when the tutorial reaches it asks for nothing; the replay reports these.
        if (panel.step <= panel.firstStep)
            panel.doneOnArrival = [];
        // A group may already be open, and a project may already have no free marks.
        const check = panel.current?.check ?? "";
        const precaution = check === "free-choice:fixed:All categories" || /^open:group\.[^;]+$/.test(check);
        if (panel.heldBefore && holdsNow && panel.cameForward && panel.current.check && !precaution)
            panel.doneOnArrival = panel.doneOnArrival.concat([`${panel.step + 1 - panel.firstStep}\t${panel.current.check}`]);
        const ahead = !panel.followingHeld && (!!panel.shown?.check || panel.usedFor(check));
        panel.doneAhead = panel.heldBefore && holdsNow && panel.cameForward && ahead && !precaution;
        panel.heldAtStart = holdsNow && !panel.doneAhead;
        panel.unread = panel.ownValue(check) && !holdsNow && panel.locate(panel.current.target, false) === null;
        const following = panel.steps[panel.step + 1];
        // A step that explains reads it once its card stands (readFollowing).
        panel.followingHeld = following && check !== "" ? panel.holds(following.check) : true;
        panel.followingUsed = false;
        panel.rowBrought = false;
        panel.rowSince = 0;
        panel.rowPlace = "";
    }
    // Whether the following step's state holds; seen not holding, whatever makes it hold later is done now.
    function readFollowing(following): bool {
        const done = panel.holds(following.check);
        if (!done && (!following.target || panel.locate(following.target, false) !== null))
            panel.followingHeld = false;
        return done;
    }
    // A state that is a control's own value is the user's choice only where that control was used.
    function usedFor(check): bool {
        return panel.followingUsed || !panel.ownValue(check);
    }
    // Why a step done before has nothing left to do, its control gone since: a later choice took the control away (Size L,
    // once the size model is a shape), or the next step that asks for something is done, as after the OK of the dialog it
    // stood in. Empty where the step is still to be done, and Next waits.
    function takenAway(): string {
        if (panel.step >= panel.foundUpTo || !panel.valueGone(panel.current))
            return "";
        const choices = panel.laterChoices();
        if (choices.some(one => panel.holds(one.check)))
            return "a later choice took its control away";
        // A choice on another page cannot be read from here.
        if (choices.some(one => panel.locate(one.target, false) === null))
            return "a later card chooses it";
        // A parameter no later choice took left the model by the user's own change, and a later fit would miss it.
        if (panel.current.target.startsWith("parameters.") && panel.current.target.includes("@"))
            return "";
        const next = panel.steps.slice(panel.step + 1).find(one => one.check && !panel.valueGone(one));
        return next !== undefined && panel.holds(next.check) ? "its control is gone and the next step is done" : "";
    }
    // Whether a step sets a value, or searches the online database for one, and its control is gone.
    function valueGone(step): bool {
        const check = step.check ?? "";
        return (panel.ownValue(check) || /^(text|web-search):/.test(check)) && panel.isGone(Overlay.overlay.Window.window, step.target);
    }
    // The choices of later steps that can take this step's control away: the selectors in its group or, for a row of the
    // Parameters table, those whose name begins with the parameter's category. That finds the size and strain models of
    // the microstructure, not the peak function, whose parameters are in another category than its own. The table's own
    // filter only hides rows.
    function laterChoices() {
        const group = panel.groupsFound[panel.step] ?? "";
        const category = panel.current.target.split("@")[1]?.split(".")[1];
        return panel.steps.filter((one, step) => step > panel.step && step <= panel.foundUpTo && /^(pick|token):/.test(one.check ?? "") && (category ? one.target.startsWith(category + ".") : group !== "" && panel.groupsFound[step] === group));
    }
    // The later choice that took the step's control away, which can bring it back.
    function takenAwayBy() {
        const choice = panel.isGone(Overlay.overlay.Window.window, panel.current.target) ? panel.laterChoices()[0] : undefined;
        return choice ? panel.locate(choice.target, false) : null;
    }
    function groupOf(item): string {
        return panel.ancestors(item).reverse().find(ancestor => ancestor instanceof SideBarGroup)?.objectName ?? "";
    }
    function ownValue(check): bool {
        return /^(pick|token|field|checked|share|unshare|tick|untick)\b/.test(check);
    }
    // A table row is applied when it is left (EntryRow): a step about something else leaves the one just filled in.
    function leaveEntryRow() {
        const cell = Overlay.overlay?.Window.activeFocusItem as TextCell;
        if (!cell || cell.entryRow === null)
            return;
        for (let item = panel.locate(panel.current?.target ?? ""); item; item = item.parent) {
            if (item === cell.entryRow)
                return;
        }
        cell.entryRow.leave();
    }
    // Open the step's page and reveal its control when the layout is ready. Asked for later, it can come after Stop, which
    // opens nothing, or after Back, whose own change comes once its card has gone.
    function change() {
        if (!panel.opened || panel.leaving)
            return;
        AppState.stepOpensPage = true;
        if (panel.current && panel.current.page in panel.pages)
            AppState.open(panel.pages[panel.current.page]);
        AppState.stepOpensPage = false;
        panel.pageOpened = AppState.pageNow;
        panel.tabsFound = [];
        Qt.callLater(panel.reveal);
    }
    // A step that asks for an action goes on by itself once the action is done (the owner, 2026-11-02); one that only
    // explains, and the Getting around tour, wait for Next.
    function advanceWhenDone() {
        if (panel.revealing || panel.settling || panel.inspectionCardHidden)
            return;
        if (panel.revealedInPopup && !panel.revealing && !panel.settling && (panel.revealed === null || !panel.revealed.visible)) {
            panel.revealedInPopup = false;
            if (panel.current && !panel.holds(panel.current.check)) {
                // Its dialog done another way (OK pressed on the name step): on past the step that follows, which holds.
                const following = panel.steps[panel.step + 1];
                if (following && following.check && panel.holds(following.check) && panel.step + 2 < panel.steps.length) {
                    panel.step += 2;
                    // Read for the step passed over, not for the one after it.
                    panel.followingHeld = true;
                    panel.arrivedForward = true;
                    panel.show();
                    return;
                }
                // The user may have left the page or closed the popup. Keep this card and its pending check.
            }
        }
        const following = panel.steps[panel.step + 1];
        if (!panel.current || !following)
            return panel.nextWhenDone();
        // A step that only explains, and the user already does what the next one asks: on past that one (the owner,
        // 2026-12-31).
        const done = panel.readFollowing(following);
        if (!panel.current.check && !panel.introducing && following.check && done && !panel.followingHeld && panel.usedFor(following.check) && panel.step + 2 < panel.steps.length) {
            RunLog.note(`tutorial ${panel.tutorial.id}: step ${panel.step + 2 - panel.firstStep} done ahead`);
            panel.step += 2;
            panel.followingHeld = true;
            panel.arrivedForward = true;
            panel.show();
            return;
        }
        panel.nextWhenDone();
    }
    function nextWhenDone() {
        if (panel.unread) {
            if (panel.locate(panel.current?.target ?? "", false) === null)
                return;
            panel.unread = false;
            panel.heldAtStart = panel.holds(panel.current.check);
        }
        if (panel.current && panel.current.check && !panel.heldAtStart && panel.holds(panel.current.check))
            panel.next();
    }
    // Set up the page and tab named by the step before placing its card.
    function reveal() {
        const window = Overlay.overlay ? Overlay.overlay.Window.window : null;
        if (!panel.opened || !panel.current || !window)
            return;
        // The last step's card is still going: its end opens the page and comes back here (change).
        if (fadeOut.running)
            return;
        // A step without a control (the introduction) has no page or control to set up: it shows once settled.
        if (!panel.stepTarget()) {
            panel.present("");
            panel.revealed = null;
            panel.revealedInPopup = false;
            panel.revealing = false;
            settled.since = Date.now();
            settled.last = "";
            settled.start();
            panel.place();
            return;
        }
        // A page is built in the background the first time it opens and shows only once it is ready, and then it slides
        // in; until it rests nothing of it can be revealed, and the page still shown must not be touched.
        const there = ["mainContent", "sidebarHost"].some(side => ItemLocator.find(window, `workflow.${panel.current.page}.${side}`));
        const item = panel.locate(panel.current.target, false);
        panel.noteTabs(window, item);
        // The user has gone to another page meanwhile: nothing is opened on the step's.
        const away = AppState.pageNow !== panel.pageOpened;
        if (!away && (!there || panel.pagesSlide) && ++panel.revealTries < 40) {
            revealLater.restart();
            return;
        }
        revealLater.stop();
        if (!there || away) {
            panel.present("");
            panel.revealing = false;
            settled.since = Date.now();
            settled.last = "";
            settled.start();
            return;
        }
        panel.revealTries = 0;
        panel.present(panel.sideOfStep(window));
        panel.openTabs(window, item);
        // An entry of a closed menu is not there, nor a control a later choice took away: the button that opens the menu,
        // or that choice, is brought into view instead.
        const instead = item ? null : /^(structures|experiments)\.(load|instrument)\./.test(panel.current.target) ? panel.menuButton(panel.current.target) : panel.takenAwayBy();
        if (instead) {
            panel.unfold(instead);
            panel.scrollToControl(instead);
        }
        panel.askConstraint();
        panel.toOpen = panel.current.open === true;
        panel.tabToOpen = true;
        panel.openControl();
        panel.revealing = false;
        // Wait for the named page or tab to settle before looking for the target again.
        settled.since = Date.now();
        settled.last = "";
        settled.start();
        panel.place();
    }

    // The step's own control (`open`), opened once: in a small window the sidebar that holds it can still be sliding in.
    function openControl() {
        panel.openWindowTab();
        if (!panel.toOpen || AppState.sideMoving)
            return;
        const item = panel.locate(panel.current.target, false);
        if (!item || !ItemLocator.shown(item))
            return;
        panel.toOpen = false;
        panel.openTab(item as T.AbstractButton);
    }
    // The tab of an open window whose page holds the step's control or the ones it reads, chosen once the window is there:
    // after that the tabs are the user's. Only the page shown is among the window's items, so each page is searched.
    function openWindowTab() {
        if (!panel.tabToOpen || panel.toOpen)
            return;
        const names = [panel.current.target].concat(panel.current.reads ?? []);
        for (const popup of Overlay.overlay.children) {
            const holder = popup.children.find(part => part.children.some(item => item instanceof T.SwipeView));
            const bar = holder?.children.find(item => item instanceof T.TabBar) as T.TabBar;
            if (!bar || !ItemLocator.shown(bar))
                continue;
            const pages = holder.children.find(item => item instanceof T.SwipeView) as T.SwipeView;
            for (let index = 0; index < pages.count; ++index) {
                if (!names.some(name => name && ItemLocator.findUnder(pages.itemAt(index), name)))
                    continue;
                panel.tabToOpen = false;
                if (bar.currentIndex !== index)
                    (bar.itemAt(index) as T.AbstractButton).click();
                return;
            }
        }
    }
    // A tab, or another button, opened for the step, unless the user has chosen a tab in its bar since the step came.
    function openTab(button) {
        const bar = button?.TabBar.tabBar ?? null;
        const found = bar ? panel.tabsFound.find(one => one.bar === bar) : undefined;
        if (!button || found && found.index !== bar.currentIndex)
            return;
        button.click();
        if (found)
            found.index = bar.currentIndex;
    }
    function noteTabs(window, item) {
        const side = ItemLocator.findAnywhere(window, `workflow.${panel.current.page}.sidebarHost`)?.parent ?? null;
        const tab = side ? ItemLocator.findUnder(side, panel.sidebarTabs[0]) : null;
        const view = AppState.mainView as MainView;
        const main = view && view.pageKey === panel.current.page ? view.bar : null;
        for (const bar of [(tab as T.AbstractButton)?.TabBar.tabBar, (item as T.AbstractButton)?.TabBar.tabBar, main]) {
            if (bar && !panel.tabsFound.some(one => one.bar === bar))
                panel.tabsFound = panel.tabsFound.concat([
                    {
                        bar: bar,
                        index: bar.currentIndex
                    }
                ]);
        }
    }

    // A step about the question a new constraint asks: reached by Next, nobody has left the row yet, so it is left here,
    // once. A question the user has closed stays closed until Next.
    function askConstraint() {
        const clause = panel.current.target === "entry.question.ok" ? panel.checkClauses(panel.current.check).find(one => one.startsWith("constraint:")) : undefined;
        if (clause === undefined || !Session.project)
            return;
        const constraints = Session.project.analysis.constraints;
        const row = panel.constraintRow(constraints, panel.namedConstraint(clause.slice("constraint:".length)), true);
        if (row >= 0)
            constraints.leaveRow(row);
    }

    // Where the step shown has its control: in the main view or the sidebar, one of which a small window shows, or in
    // neither (the app bar, the status bar, no control), which asks for nothing. It counts for this run of this tutorial.
    property var presented: null
    Binding {
        target: AppState
        property: "stepAsk"
        value: panel.opened && panel.tutorial !== null && panel.presented !== null && panel.presented.run === panel.run ? panel.presented : null
    }
    function present(side) {
        panel.presented = {
            run: panel.run,
            side: side,
            number: ++AppState.asked
        };
    }
    // Where the control stands, whatever tab the step opens. The tab tells only where one not made yet will be, until it
    // is found (revealControl), or where the menu that holds it is opened.
    function sideOfStep(window) {
        const target = panel.current.target;
        if (target.startsWith("sideBar."))
            return "side";
        if (target.startsWith("mainArea."))
            return "main";
        const item = panel.locate(target, false);
        return item && !panel.popupOf(item) ? panel.sideOf(window, item) : panel.current.tab ? "side" : panel.current.mainTab ? "main" : "";
    }
    function sideOf(window, item) {
        const part = name => ItemLocator.findAnywhere(window, `workflow.${panel.current.page}.${name}`);
        return panel.isWithin(item, part("sidebarHost")) ? "side" : panel.isWithin(item, part("mainContent")) ? "main" : "";
    }

    // The step's sidebar and main-view tabs made current, however the step was reached. A step about a tab leaves that
    // tab as it is: the user opens it, or `open` does. A Text tab with an edit not yet applied stays, since leaving it
    // asks, unless the step's control is on another sidebar tab. The buttons are those of the step's own page: every
    // page has tabs of the same names, and the pages between slide past while it opens.
    function openTabs(window, item) {
        const page = panel.current.page;
        const host = ItemLocator.findAnywhere(window, `workflow.${page}.sidebarHost`);
        const keepsEdit = AppState.textEdit !== null && item && panel.sidebarTabOf(item) < 0;
        const sidebarTab = host && host.parent && panel.current.tab && !keepsEdit ? ItemLocator.findUnder(host.parent, `sideBar.tab.${panel.current.tab}`) : null;
        const view = AppState.mainView as MainView;
        // A tab of the side out of sight opens too: it is there, with its width.
        const there = (button, side) => button.visible || side && !side.visible && button.width > 0;
        const viewShown = view && view.shown && view.pageKey === page && !panel.current.target.startsWith("mainArea.tab.");
        const mainTab = !viewShown ? null : panel.current.mainTab ? view.tabs.find(tab => tab.objectName === panel.current.mainTab) : view.bar?.itemAt(view.ownTab);
        for (const tab of [sidebarTab, mainTab]) {
            const button = tab as T.AbstractButton;
            const bar = button?.TabBar.tabBar ?? null;
            const side = ItemLocator.findAnywhere(window, `workflow.${page}.${tab === sidebarTab ? "sidebarHost" : "mainContent"}`);
            if (bar && button.enabled && there(button, side) && bar.currentIndex !== button.TabBar.index)
                panel.openTab(button);
        }
    }

    // The chart toolbar whose More chart options the step opened, closed when the step ends.
    property ToolbarLines revealedToolbar: null
    function closeRevealedToolbar() {
        panel.revealedToolbar?.closeTutorialControl();
        panel.revealedToolbar = null;
    }

    function placeOf(item) {
        const r = item && ItemLocator.shown(item) ? ItemLocator.visibleRect(item) : null;
        return r ? `${Math.round(r.x)},${Math.round(r.y)},${Math.round(r.width)},${Math.round(r.height)}` : "none";
    }
    // Scroll `table` to its row, which starts the time the step has to bring it into view.
    function bringRow(table, row) {
        const made = table.revealRow(row);
        if (made && panel.rowSince === 0)
            panel.rowSince = Date.now();
        return made;
    }
    // Brought once the row is in sight and has stopped moving.
    function noteRow() {
        const row = panel.tableOf(panel.revealed) !== null;
        if (row && panel.rowSince === 0)
            panel.rowSince = Date.now();
        const place = row ? panel.placeOf(panel.revealed) : "none";
        panel.rowBrought = place !== "none" && place === panel.rowPlace;
        panel.rowPlace = place;
    }
    function tableOf(item) {
        return panel.ancestors(item).find(ancestor => ancestor instanceof DataTable) as DataTable ?? null;
    }
    // A table makes only the rows in its view. For a control of a row not made yet (`atomSite.label.7`), the same
    // control of the nearest row above it, whose table can bring the row into view; null when nothing is missing.
    function nearestRow(window, name) {
        const at = name.lastIndexOf(".") + 1;
        if (!/^\d+$/.test(name.slice(at)) || ItemLocator.findAnywhere(window, name))
            return null;
        for (let row = Number(name.slice(at)) - 1; row >= 0; --row) {
            const item = ItemLocator.findAnywhere(window, name.slice(0, at) + row);
            if (item)
                return panel.tableOf(item) ? item : null;
        }
        return null;
    }

    function revealControl() {
        const window = Overlay.overlay.Window.window;
        const name = panel.current.target;
        const action = panel.checkClauses(panel.current.check).includes(`open:${name}`);
        const examplesRow = name.startsWith("examples.open.");
        const reflection = name.startsWith("singleCrystal.reflections.fitUse:");
        const parameter = name.startsWith("parameters.") && name.includes("@");
        // A virtual row may not exist yet. Open the group through its list, then bring the row into that list's viewport.
        // A folded Aliases or Constraints group has no rows to find: it is opened through its Append button.
        const relation = name.match(/^(alias|constraint)\.remove\./);
        const near = panel.nearestRow(window, name);
        const container = relation ? (relation[1] === "alias" ? "aliases.append" : "constraints.append") : examplesRow ? "examples.list" : reflection ? "singleCrystal.reflections" : parameter ? "parameters.list" : near ? near.objectName : name;
        const visible = panel.locate(container, false);
        const host = ItemLocator.findAnywhere(window, `workflow.${panel.current.page}.sidebarHost`);
        const candidates = host?.parent ? panel.named(host.parent, container) : [];
        const tab = panel.current.tab ? panel.sidebarTabs.indexOf(`sideBar.tab.${panel.current.tab}`) : -1;
        const eligible = item => panel.onCurrentTabs(item) && (tab < 0 || [-1, tab].includes(panel.sidebarTabOf(item)));
        const folded = item => panel.ancestors(item).some(ancestor => ancestor instanceof SideBarGroup && ancestor.visible && ancestor.collapsed);
        const item = visible && eligible(visible) && visible.visible ? visible : candidates.find(candidate => eligible(candidate) && (candidate.visible || folded(candidate))) ?? null;
        if (!item) {
            // A report figure is made only once it comes near the view: its record is scrolled to, and the figure is
            // found at a later look, when it is made.
            const preview = /^report\.(pattern|structure)\.\d+$/.test(name) ? panel.locate("report.preview", false) : null;
            if (preview !== null && typeof preview.showFigure === "function")
                preview.showFigure(name);
            return;
        }

        const ancestors = panel.ancestors(item);
        const toolbar = ancestors.find(ancestor => ancestor instanceof ToolbarLines) as ToolbarLines;
        if (toolbar?.overflow.includes(item)) {
            // Its copy in More chart options is found once they have opened.
            if (toolbar.revealTutorialControl(item))
                panel.revealedToolbar = toolbar;
            return;
        }
        panel.unfold(item, action);
        let target = item;
        if (near) {
            const table = panel.tableOf(near);
            target = panel.bringRow(table, Number(name.split(".").pop())) ? ItemLocator.findUnder(table, name) : null;
        } else if (examplesRow) {
            const table = item as DataTable;
            const id = name.slice("examples.open.".length);
            target = ItemLocator.findUnder(table, name);
            if (!target || !ItemLocator.shown(target)) {
                for (let row = 0; table && row < table.count; ++row) {
                    if (Session.examples.text(row, "exampleId") === id) {
                        panel.bringRow(table, row);
                        target = ItemLocator.findUnder(table, name);
                        break;
                    }
                }
            }
        } else if (reflection || parameter || relation) {
            target = panel.locate(name, true);
        }
        if (!target || !target.visible)
            return;

        panel.scrollToControl(target);
        panel.revealed = target;
        panel.revealedInPopup = panel.popupOf(target) !== null;
        const side = panel.revealedInPopup || /^(sideBar|mainArea)\./.test(name) ? panel.presented.side : panel.sideOf(window, target);
        if (panel.presented.side !== side)
            panel.present(side);
    }

    // The folded groups `item` is in opened, itself too unless the step asks the user to open it.
    function unfold(item, besideItself = false) {
        for (const group of panel.ancestors(item)) {
            if (group instanceof SideBarGroup && group.collapsible && group.collapsed && group.visible && (group !== item || !besideItself))
                group.collapsed = false;
        }
    }
    function scrollToControl(item) {
        for (let parent = item.parent; parent !== null; parent = parent.parent) {
            const viewport = parent as Flickable;
            // Never a tab view's own list: moved, it would stay between two tabs. Compared with the template type, as
            // each style's SwipeView is a type of its own.
            if (!viewport || parent.parent instanceof T.SwipeView || !panel.isWithin(item, viewport.contentItem))
                continue;
            // A sidebar's lines of folded groups and its open group's title stay over the content that scrolls: a control
            // is brought clear of them, and a title in a line is in view as it is.
            const column = viewport as EaComponents.SideBarColumn;
            const group = item as SideBarGroup;
            if (column && group && (group.inLine || group === column.lastTitle))
                continue;
            const above = column && !group ? column.coveredAbove : 0, below = column && !group ? column.coveredBelow : 0;
            const point = item.mapToItem(viewport.contentItem, 0, 0);
            const scroll = (current, start, size, view, origin, content, before, after) => {
                const end = start + Math.min(size, view - before - after);
                const wanted = start < current + before ? start - before : end > current + view - after ? end - view + after : current;
                return Math.max(origin, Math.min(origin + Math.max(0, content - view), wanted));
            };
            const x = scroll(viewport.contentX, point.x, item.width, viewport.width, viewport.originX, viewport.contentWidth, 0, 0);
            const y = scroll(viewport.contentY, point.y, item.height, viewport.height, viewport.originY, viewport.contentHeight, above, below);
            if (viewport.contentX !== x)
                viewport.contentX = x;
            if (viewport.contentY !== y)
                viewport.contentY = y;
        }
    }
    // What the learner still has to do when Next cannot do it for them, in one sentence: every check kind has its own,
    // naming the action (the owner, 2026-12-01; tools/docs/lesson_pages.py refuses a lesson check without one).
    function repeatsInstruction(check, hint) {
        const text = panel.plain(panel.current.text).toLowerCase();
        const normalized = value => value.toLowerCase().replace(/\bfirst\b|[^a-z0-9 ]/g, "").trim();
        const wanted = normalized(hint);
        if (wanted && normalized(text).includes(wanted))
            return true;
        if (check === "results-closed")
            return /\b(?:close|click|press|choose)\b[^.]*\bok\b/.test(text);
        return check.startsWith("undo:") && /\b(?:click|press|choose)\s+undo\b/.test(text);
    }

    function checkClauses(check) {
        return String(check ?? "").split(";").map(clause => clause.trim()).filter(Boolean);
    }

    // Next's fit. Asked for only once the project takes it: an edit still being published would refuse it.
    function askFit() {
        panel.fitAsked = true;
        panel.fitRefusal = "";
        if (Session.project.readyForEdit())
            Session.project.fit.start();
    }
    function endFitAsk() {
        fitAgain.stop();
        panel.fitAsked = false;
    }
    // The refusal of the fit Next asked for is said on the card, so the window shows no popup for it: true then.
    function takeFitRefusal(message) {
        if (!panel.fitAsked)
            return false;
        RunLog.note(`tutorial fit refused: ${message}`);
        panel.endFitAsk();
        panel.fitRefusal = message;
        panel.waitStep = panel.step;
        panel.updateWait();
        return true;
    }

    function clearWait() {
        panel.endFitAsk();
        panel.fitRefusal = "";
        panel.filesFailure = "";
        panel.saveFailure = "";
        panel.waitStep = -1;
        panel.waitText = "";
    }

    // Whether the card that asked for files is still the one shown, in the same project.
    function asksStill(asked: var): bool {
        return panel.opened && asked.run === panel.run && asked.step === panel.step && asked.project === Session.project;
    }
    function showWait() {
        panel.waitStep = panel.step;
        panel.updateWait();
        panel.place();
    }

    function updateWait() {
        if (panel.waitStep !== panel.step || !panel.current)
            return;
        // Also where the step itself asks for nothing more: the user asked for the files.
        if (panel.saveFailure !== "") {
            panel.waitText = panel.saveFailure;
            return;
        }
        const clause = panel.checkClauses(panel.current.check).find(part => !panel.holds(part));
        if (!clause) {
            panel.clearWait();
            return;
        }
        const hint = panel.waitReason(clause);
        panel.waitText = panel.fitRefusal !== "" ? qsTr("The fit did not run. %1").arg(panel.fitRefusal) : panel.filesFailure !== "" ? panel.filesFailure : panel.repeatsInstruction(clause, hint) ? "" : hint;
    }

    function waitReason(check) {
        const colon = check.indexOf(":");
        const kind = colon < 0 ? check : check.slice(0, colon);
        const argument = colon < 0 ? "" : check.slice(colon + 1);
        const equals = argument.indexOf("=");
        const subject = equals < 0 ? argument : argument.slice(0, equals);
        const value = equals < 0 ? argument : argument.slice(equals + 1);
        const target = panel.current.target;
        switch (kind) {
        case "page":
            {
                const label = panel.pageLabel(Overlay.overlay.Window.window, argument) || argument;
                return target === "home.start" && ItemLocator.shown(panel.locate(target, false)) ? qsTr("Click Start to open the %1 page first.").arg(label) : qsTr("Open the %1 page first.").arg(label);
            }
        case "fit-done":
        case "fitted":
            if (Session.project?.fit.running)
                return qsTr("Wait for the fit to finish.");
            if (AppState.fitResultsOpen)
                return qsTr("Close the fit results with OK first.");
            return qsTr("Press Fit in the status bar and wait until it finishes.");
        case "fit-running":
            return qsTr("Press Fit in the status bar first.");
        case "fit-stopped":
            return Session.project?.fit.running ? qsTr("Press Stop in the status bar first.") : qsTr("Press Fit in the status bar, then press Stop while it is running.");
        case "results-open":
            {
                const result = panel.locate("statusBar.fit.outcome", false) as FitStatusItem;
                return result?.clickable && !result.outdated ? qsTr("Click %1 in the status bar to open the saved fit results.").arg(result.valueText) : qsTr("Open the project with a saved fit, then click its fit status in the status bar.");
            }
        case "results-closed":
            return qsTr("Close the fit results with OK first.");
        case "undo":
            return qsTr("Click Undo in the app bar first.");
        case "free-choice":
        case "group":
            {
                const [state, title, datablock, word] = argument.split(":");
                const box = panel.locate("parameters.category") as T.ComboBox;
                if (box !== null && !panel.parameterCategoryMatches(box.displayText, title))
                    return qsTr("Choose %1 as the category filter of the Parameters table first.").arg(title);
                const shownFilter = panel.parameterFilter();
                if (shownFilter !== null && shownFilter.datablockFilter !== panel.datablockKey(shownFilter, datablock ?? ""))
                    return datablock ? qsTr("Choose %1 as the datablock filter of the Parameters table first.").arg(datablock) : qsTr("Choose all datablocks in the datablock filter of the Parameters table first.");
                if (shownFilter !== null && shownFilter.nameFilter !== (word ?? ""))
                    return word ? qsTr("Enter %1 in the Parameters name filter first.").arg(word) : qsTr("Clear the Parameters name filter first.");
                return state === "free" ? qsTr("Choose Free · all from the Free column header.") : qsTr("Choose Fixed · all from the Free column header.");
            }
        case "free-menu":
            return qsTr("Click the Free column header of the Parameters table first.");
        case "free":
            return qsTr("Tick Free for the parameters this step names first.");
        case "tick":
            return qsTr("Tick Free for this parameter first.");
        case "untick":
            return qsTr("Clear Free for this parameter first.");
        case "share":
            return qsTr("Tick the highlighted Shared box first.");
        case "unshare":
            return qsTr("Clear the highlighted Shared box first.");
        case "pick":
            if (subject === "parameters.category")
                return qsTr("Choose %1 in the category filter above Parameters.").arg(value);
            if (subject === "parameters.datablock")
                return qsTr("Choose %1 in the experiment filter above Parameters.").arg(value);
            if (subject === "parameters.variability")
                return qsTr("Choose %1 in the free/fixed filter above Parameters.").arg(value);
            if (subject === "chart.toolbar.xaxis") {
                const box = panel.locate(subject, false) as T.ComboBox;
                const index = box ? panel.optionIndex(box, value) : -1;
                return qsTr("Choose %1 in the x-axis box above the chart.").arg(index >= 0 ? box.textAt(index) : value);
            }
            return qsTr("Choose %1 in the highlighted list first.").arg(value);
        case "token":
            return qsTr("Choose %1 in the highlighted list first.").arg(panel.optionLabel(subject, value));
        case "field":
            if (target === "text.apply")
                return qsTr("Click the save button above the Text editor to apply your edit.");
            if (target === "appBar.button.undo")
                return qsTr("Click Undo in the app bar first.");
            if (subject === "onlineLoad.field.id")
                return qsTr("Enter %1 in the ID field first.").arg(value);
            return value === "" ? qsTr("Clear the highlighted field first.") : qsTr("Enter %1 in the highlighted field first.").arg(value);
        case "text":
        case "value":
        case "param":
            return qsTr("Enter %1 in the highlighted field first.").arg(value);
        case "changed":
            return qsTr("Change the highlighted value first.");
        case "cell-a":
            return qsTr("Enter %1 as the cell length a first.").arg(argument);
        case "cell-a-not":
            return qsTr("Change the cell length a first.");
        case "space-group":
            return qsTr("Choose %1 as the space group first.").arg(argument);
        case "scale":
            return qsTr("Enter %1 as the scale first.").arg(value);
        case "adp-iso":
            return qsTr("Enter %1 as every site's displacement first.").arg(argument);
        case "zoomed":
            return argument === "" ? qsTr("Click Reset axes first.") : qsTr("Drag a box from %1 to %2 first.").arg(argument.split(",")[0]).arg(argument.split(",")[1]);
        case "report-saved":
            return qsTr("Click Save report first.");
        case "adp-type":
            return qsTr("Choose %1 as every site's displacement type first.").arg(argument);
        case "atom-type":
            return qsTr("Choose %1 as the type of the highlighted site first.").arg(value);
        case "sites":
            return qsTr("Enter the atom sites this step lists first.");
        case "background-points":
            return qsTr("Enter the background points this step lists first.");
        case "background-named":
            return qsTr("Name the background points by their positions first.");
        case "background-estimated":
            {
                const experiment = Session.project?.currentExperiment;
                const settings = Object.fromEntries(argument.split(",").filter(Boolean).map(entry => entry.split("=")));
                if (experiment && settings.points && experiment.backgroundEstimatePoints !== Number(settings.points))
                    return qsTr("Enter %1 in Anchor points on the Tools tab before pressing Estimate.").arg(settings.points);
                if (experiment && settings.model && experiment.backgroundEstimateUseModel !== settings.model)
                    return qsTr("Choose %1 for Calculated peaks on the Tools tab before pressing Estimate.").arg(panel.optionLabel("background_estimate.use_model", settings.model));
                return qsTr("Press Estimate in the Background group first.");
            }
        case "excluded":
            return qsTr("Add the excluded regions this step lists first.");
        case "reflection-excluded":
            return qsTr("Leave out reflection %1 with its Fit cell first.").arg(argument);
        case "aliases":
            return qsTr("Add the aliases this step lists first.");
        case "constraint":
            {
                const wanted = panel.namedConstraint(argument);
                const constraints = Session.project ? Session.project.analysis.constraints : null;
                if (wanted.id === "" || constraints === null)
                    return qsTr("Add the constraint this step gives first.");
                const row = panel.constraintRow(constraints, wanted, true);
                if (row < 0)
                    return qsTr("Add constraint %1 with the expression %2 again, then click OK in its question.").arg(wanted.id).arg(wanted.expression);
                if (constraints.question !== "" && constraints.askingRow() !== row)
                    return qsTr("Answer the open question first, then press Next.");
                return qsTr("Click OK in the question first. If it is closed, press Next to open it again.");
            }
        case "rows":
            {
                const button = panel.locate(subject, false) as T.AbstractButton;
                return button?.text ? qsTr("Click %1 to add the row first.").arg(button.text) : qsTr("Click the highlighted button to add the row first.");
            }
        case "rows-at-most":
            return qsTr("Remove the row this step names first.");
        case "structures":
            return qsTr("Add the structure this step names first.");
        case "structure-file":
            return qsTr("Open %1.cif in the file dialog first.").arg(argument);
        case "structure":
            return qsTr("Enter %1 as the highlighted structure name first.").arg(argument);
        case "experiment":
            return qsTr("Name the experiment as this step says first.");
        case "data":
        case "download":
            return qsTr("Load the file this step names first.");
        case "files-saved":
            return qsTr("Save the tutorial files first.");
        case "saved-as":
            return qsTr("Save the project as %1 in the file dialog first.").arg(argument);
        case "instrument-exported":
            return qsTr("Save the instrument file as %1 in the file dialog first.").arg(argument);
        case "instrument-file":
            return qsTr("Load %1 from Instrument file ▾ first.").arg(argument);
        case "data-file":
            return qsTr("Load %1 into the selected experiment first.").arg(argument);
        case "opened":
        case "opened-local":
            return qsTr("Open %1 in the file dialog first.").arg(argument);
        case "example":
            {
                const title = Session.examples.titleOf(argument);
                if (title !== "" && argument.endsWith("_simulation"))
                    return qsTr("Open %1, the row tagged Simulation in Examples.").arg(title);
                return title !== "" ? qsTr("Open %1 from Examples first.").arg(title) : qsTr("Open the highlighted example from Examples first.");
            }
        case "examples-search":
            return qsTr("Type %1 in the Examples search first.").arg(argument);
        case "creating":
            return qsTr("Press Create a new project first.");
        case "project":
            return qsTr("Create the project with OK first.");
        case "web-asked":
        case "web-dialog":
            if (panel.replaceQuestion() !== null)
                return qsTr("Click OK in the question first.");
            if (argument === "address")
                return qsTr("Choose From web address… in the Load menu first.");
            return qsTr("Choose From online database… in the Load menu first.");
        case "web-search":
            {
                const id = argument.slice(argument.indexOf(":") + 1);
                const dialog = panel.onlineDialog();
                if (!dialog)
                    return panel.waitReason("web-dialog:" + argument.split(":")[0]);
                if (dialog.search.busy)
                    return qsTr("Wait for the search to finish.");
                if (dialog.search.sourceId !== "easydiffraction")
                    return qsTr("Choose EasyDiffraction Database in Source first.");
                if (dialog.search.field("id") !== id)
                    return qsTr("Enter %1 in ID, then click Search.").arg(id);
                return qsTr("Click Search and wait for the results.");
            }
        case "load-options":
        case "web-row":
            {
                if (kind === "web-row" && panel.loadOptionsShown())
                    return qsTr("Click OK to load the data with these options.");
                const [sourceKind, id] = subject.split(":");
                if (panel.searchedFor(sourceKind, id))
                    return qsTr("Click the highlighted result row to load it.");
                const dialog = panel.onlineDialog();
                if (!dialog)
                    return panel.waitReason("web-dialog:" + sourceKind);
                return dialog.search.busy ? qsTr("Wait for the search to finish.") : qsTr("Search for the entry named in this step first.");
            }
        case "menu":
            {
                const button = panel.locate(target, false) as T.AbstractButton;
                return button?.text ? qsTr("Click %1 to open its menu.").arg(button.text) : qsTr("Click the highlighted button to open its menu.");
            }
        case "menu-closed":
            {
                const entry = panel.locate(argument, false);
                const button = entry as T.AbstractButton;
                if (entry?.menu)
                    return button?.text ? qsTr("Choose %1 from the open menu first.").arg(button.text) : qsTr("Choose the highlighted entry in the open menu first.");
                return button?.text ? qsTr("Click %1 to close the dialog first.").arg(button.text) : qsTr("Click the highlighted button to close the dialog first.");
            }
        case "open":
            {
                const control = panel.locate(argument, false);
                if (argument === "preferences.tab.interface")
                    return qsTr("Open the Interface tab in Preferences first.");
                if (argument === "preferences.tab.updates")
                    return qsTr("Open the Updates tab in Preferences first.");
                const button = control as T.AbstractButton;
                if (button?.text)
                    return qsTr("Click %1 first.").arg(button.text);
                return control?.collapsible ? qsTr("Expand the highlighted group first.") : qsTr("Click the highlighted control first.");
            }
        case "magnetic-group":
        case "shown":
        case "hidden":
            {
                const control = panel.locate(target, false);
                if (control instanceof T.CheckBox)
                    return control.checked ? qsTr("Clear the highlighted box first.") : qsTr("Tick the highlighted box first.");
                if (target === "assistant.toggle")
                    return kind === "shown" ? qsTr("Click the robot button in the app bar first.") : qsTr("Click the columns button in the app bar first.");
                const button = control as T.AbstractButton;
                return button?.text ? qsTr("Click %1 first.").arg(button.text) : qsTr("Click the highlighted button first.");
            }
        case "current":
            return qsTr("Click the highlighted row first.");
        case "checked":
            if (subject.startsWith("parameters.shared"))
                return value === "true" ? qsTr("Tick the highlighted Shared box first.") : qsTr("Clear the highlighted Shared box first.");
            if (subject.startsWith("magnetic.node."))
                return qsTr("Click the highlighted magnetic group in the graph first.");
            if (subject === "magnetic.listView")
                return qsTr("Click the list button in the magnetic symmetry dialog first.");
            if (subject === "magnetic.graphView")
                return qsTr("Click the graph button in the magnetic symmetry dialog first.");
            return value === "true" ? qsTr("Tick the highlighted box first.") : qsTr("Clear the highlighted box first.");
        case "selected":
            return qsTr("Click the parameter's row in the Parameters table first.");
        case "filters-clear":
            return qsTr("Click the eraser above the Parameters table to clear its filters.");
        case "name-filter":
            return qsTr("Type %1 in the Parameters table's name filter first.").arg(argument);
        case "datablock":
            return qsTr("Choose %1 as the datablock filter first.").arg(argument);
        case "category":
            return qsTr("Choose %1 as the category filter first.").arg(argument);
        case "shown-experiment":
            return qsTr("Click the row of %1 first.").arg(argument);
        case "fitting-mode":
            return qsTr("Choose %1 in the Mode list under Fitting mode.").arg(panel.optionLabel("fittingMode.type", argument));
        case "max-iterations":
            return qsTr("Enter %1 as the iteration limit first.").arg(argument);
        case "stop-rule":
        case "descent":
            return qsTr("Choose %1 in the minimizer settings first.").arg(argument);
        case "chi-tolerance":
            return qsTr("Enter %1 as the χ² tolerance first.").arg(argument);
        default:
            return qsTr("Do what this step asks first.");
        }
    }

    function optionLabel(name, value) {
        const control = panel.locate(name, false);
        if (control instanceof ChipMenuCell && control.options)
            return control.options.labelOf(value) || value;
        const selector = control as SelectorField;
        const index = selector ? selector.indexOfValue(value) : -1;
        if (index >= 0)
            return selector.textAt(index);
        const uid = selector?.uid || (name === "fittingMode.type" ? "fitting_mode.type" : name);
        return Session.optionLabel(uid, value) || value;
    }
    // What a group step's check reads, for the run log when the step stays put.
    function groupState() {
        if (!/(^|;)\s*group:/.test(panel.current.check))
            return "";
        const filter = panel.parameterFilter();
        const box = panel.locate("parameters.category") as T.ComboBox;
        const header = panel.locate("parameters.freeHeader");
        const counts = panel.shownCounts(filter);
        return `, datablock "${filter?.datablockFilter ?? "?"}", category "${box?.displayText ?? "?"}", name "${filter?.nameFilter ?? "?"}", free ${counts.fittableFree} of ${counts.fittable}, header enabled ${header?.interactionEnabled ?? "?"}`;
    }
    // Each kind's From web… entry in its Load ▾ menu.
    readonly property var webEntries: ({
            structure: "structures.load.web",
            experiment: "experiments.load.experimentWeb",
            data: "experiments.load.dataWeb",
            address: "experiments.load.dataAddress"
        })
    // The OK of the question asked before a load replaces measured data or a scan (edi ADR-0149), while it is shown.
    function replaceQuestion() {
        for (const name of ["datasets.replaceData.ok", "datasets.replaceScan.ok"]) {
            const ok = panel.locate(name, false) as T.AbstractButton;
            if (ok !== null && ok.visible && ItemLocator.shown(ok))
                return ok;
        }
        return null;
    }
    // The button whose menu holds `entry`: the group's Load ▾ ("structures.load" of "structures.load.web"); measured
    // Data loads from the selected calculation-only experiment's Load data button.
    function menuButton(entry) {
        const row = Session.project ? Session.project.currentExperimentIndex : -1;
        // The Instrument file menu opens from the row's None button, or its file's name once one is loaded.
        if (entry.startsWith("experiments.instrument.")) {
            const load = panel.locate(`experiments.loadInstrument.${row}`);
            return load !== null && load.visible ? load : panel.locate(`experiments.instrument.${row}`);
        }
        if (!entry.startsWith("experiments.load.data"))
            return panel.locate(entry.split(".").slice(0, 2).join(".")) as T.AbstractButton;
        // The Load… button, or the chip of the data already there.
        const load = panel.locate(`experiments.loadData.${row}`);
        return load !== null && load.visible ? load : panel.locate(`experiments.datasets.${row}`);
    }
    // The sidebar's tabs, in their order.
    // In the sidebar's order (WorkflowPage), as a SwipeView index reads them.
    readonly property var sidebarTabs: ["sideBar.tab.basic", "sideBar.tab.extras", "sideBar.tab.info", "sideBar.tab.text", "sideBar.tab.tools", "sideBar.tab.settings"]
    // Whether `view` is a page's sidebar (inside its `workflow.<page>.sidebarHost`).
    function inSidebar(view) {
        for (let ancestor = view; ancestor !== null; ancestor = ancestor.parent) {
            if (ancestor.objectName.endsWith(".sidebarHost"))
                return true;
        }
        return false;
    }
    // The step's control by name. On the step's page and its sidebar tab: among its copies with content (a copy a tier
    // leaves empty is hidden), the one on the tabs already current, else the first; a copy on a tab beside the current one also counts
    // as shown, so being shown does not choose. Outside the page (the app bar, the status bar): the one shown.
    // The Parameters table's filter model, through its Free column header (ParametersGroup).
    function parameterCategoryMatches(label, title) {
        return label.replace(/ \(\d+\)$/, "") === title;
    }
    function parameterScopeMatches(filter, category, title, datablock, word) {
        if (filter === null || category === null || !panel.parameterCategoryMatches(category.displayText, title) || filter.nameFilter !== (word ?? ""))
            return false;
        const key = panel.datablockKey(filter, datablock ?? "");
        return (key === "" || filter.datablocks.includes(key)) && filter.datablockFilter === key;
    }
    function parameterFilter() {
        const header = panel.locate("parameters.freeHeader");
        const menu = header !== null ? header.menu as FreeHeaderMenu : null;
        return menu !== null ? menu.filter : null;
    }
    // A control pressed as a click presses it: a button's click(), or the clicked signal of one drawn by hand (a chart
    // toolbar's ChartToolButton).
    function press(control) {
        const table = control instanceof TableRow ? control.ListView.view as DataTable : null;
        if (table !== null) {
            // As a click on the row does: the page that holds the current row is told too.
            table.currentIndex = control.index;
            table.rowActivated(control.index);
        } else if (typeof control.click === "function")
            control.click();
        else if (typeof control.clicked === "function")
            control.clicked();
    }
    // The rows the filters show: how many can be fitted, how many of those are free, and how many are free at all.
    function shownCounts(filter) {
        const counts = {
            "fittable": 0,
            "fittableFree": 0,
            "free": 0
        };
        for (let row = 0; filter !== null && row < filter.rowCount(); ++row) {
            const parameter = filter.parameterAt(row);
            if (parameter === null)
                continue;
            if (parameter.fittable) {
                ++counts.fittable;
                if (parameter.free)
                    ++counts.fittableFree;
            }
            if (parameter.free)
                ++counts.free;
        }
        return counts;
    }
    // The filter's key for a datablock named in a step ("kind:name"); empty, all datablocks, for no name.
    function datablockKey(filter, name) {
        return name === "" ? "" : filter.datablocks.find(key => key.endsWith(`:${name}`)) ?? name;
    }
    // Whether the open project has a structure or an experiment of this name.
    function hasBlock(name) {
        const project = Session.project;
        if (project === null || name === "")
            return false;
        for (const list of [project.structures, project.experiments]) {
            for (let row = 0; row < list.rowCount(); ++row) {
                if (list.text(row, "name") === name)
                    return true;
            }
        }
        return false;
    }
    // The More chart options button of the toolbar a control is named after.
    function moreOf(name) {
        return name.includes(".toolbar.") ? name.replace(/[^.]+$/, "more") : "";
    }
    function locate(name, revealParameter = true) {
        const window = Overlay.overlay ? Overlay.overlay.Window.window : null;
        if (!window || !name)
            return null;
        // A browser that cannot write a folder shows that entry disabled and saves a ZIP instead.
        if (name === "project.saveAs.folder") {
            const folder = ItemLocator.find(window, name);
            if (folder && !folder.enabled)
                name = "project.saveAs.zip";
        }
        const reflectionPrefix = "singleCrystal.reflections.fitUse:";
        if (name.startsWith(reflectionPrefix)) {
            const reflections = ItemLocator.find(window, "singleCrystal.reflections") as SingleCrystalTable;
            return reflections !== null ? reflections.fitCell(name.slice(reflectionPrefix.length), revealParameter) : null;
        }
        if (name.includes("@"))
            return panel.locateByParameter(window, name, revealParameter);
        const visibleControl = ItemLocator.find(window, name);
        if (!visibleControl) {
            const menuControl = ItemLocator.find(window, name + ".overflow");
            if (menuControl)
                return menuControl;
            // Moved into its toolbar's More chart options while they are closed: the control itself, kept out of sight.
            const more = panel.moreOf(name);
            const toolbar = more ? ItemLocator.find(window, more)?.parent as ToolbarLines : null;
            const moved = toolbar?.overflow.find(control => control.objectName === name);
            if (moved)
                return moved;
        }
        const host = panel.current ? ItemLocator.findAnywhere(window, `workflow.${panel.current.page}.sidebarHost`) : null;
        if (host && host.parent) {
            // On the step's sidebar tab when it has one (Peak and Background are on Main and on Extra).
            const tab = panel.current.tab ? panel.sidebarTabs.indexOf(`sideBar.tab.${panel.current.tab}`) : -1;
            const copies = panel.named(host.parent, name).filter(item => item.visible && (tab < 0 || [-1, tab].includes(panel.sidebarTabOf(item))));
            const current = copies.find(item => panel.onCurrentTabs(item));
            if (current || copies.length > 0)
                return current ?? copies[0];
        }
        return visibleControl ?? (host && host.parent ? ItemLocator.findUnder(host.parent, name) : ItemLocator.findAnywhere(window, name));
    }
    // The dialog or popup `item` is in (the item under the overlay holding it), or null; never the callout itself.
    function popupOf(item) {
        for (let ancestor = item; ancestor !== null; ancestor = ancestor.parent) {
            if (ancestor.parent === Overlay.overlay)
                return ancestor === panel.contentItem.parent ? null : ancestor;
        }
        return null;
    }
    function dialogOwner(popup) {
        if (!popup)
            return null;
        // Online search supplies its own content item and its own owner reference.
        return ItemLocator.findUnder(popup, "onlineLoad.content")?.owner ?? ItemLocator.findUnder(popup, "tutorial.dialogOwner")?.owner ?? null;
    }

    function labelInkRect(label) {
        const bounds = ItemLocator.visibleRect(label);
        const usedWidth = Math.min(bounds.width, Math.ceil(label.contentWidth + label.leftPadding + label.rightPadding));
        const unused = bounds.width - usedWidth;
        const offset = label.horizontalAlignment === Text.AlignRight ? unused : label.horizontalAlignment === Text.AlignHCenter ? unused / 2 : 0;
        return Qt.rect(bounds.x + offset, bounds.y, usedWidth, bounds.height);
    }

    // The controls of the dialog or popup holding the target, and the text the learner can read in a modeless tool.
    function dialogControls(target, popup, emptyArea) {
        const found = [];
        if (popup === null)
            return found;
        const walk = item => {
            if (!item.visible)
                return;
            const label = emptyArea ? item as T.Label : null;
            const occupied = item.tutorialKeepClear === true || (item as T.AbstractButton) !== null || item instanceof TextInput || item instanceof TextEdit || (item as T.ComboBox) !== null;
            if (item !== target && (occupied || label) && ItemLocator.shown(item)) {
                found.push({
                    name: item.objectName || qsTr("a dialog control"),
                    rect: label && !occupied ? panel.labelInkRect(label) : ItemLocator.visibleRect(item),
                    popup,
                    yieldsLast: !occupied,
                    yieldsToArrow: true
                });
                return;
            }
            for (const child of item.children)
                walk(child);
        };
        walk(popup);
        return found;
    }
    // A control found by the parameters it is about, never by its row (the owner, 2026-11-02): `<cell>@<path>` is that
    // cell of the parameters table's row whose path ends with `<path>` ("parameters.su@La.adp_iso"), and
    // `correlations.cell@<path>|<path>` the Correlations square of the two.
    function locateByParameter(window, spec, revealIfHidden) {
        const [base, wanted] = spec.split("@");
        if (base === "correlations.cell") {
            const chart = ItemLocator.find(window, "correlations");
            if (!chart)
                return null;
            const [first, second] = wanted.split("|");
            const i = chart.labels.findIndex(label => panel.dotted(label).endsWith(first));
            const j = chart.labels.findIndex(label => panel.dotted(label).endsWith(second));
            if (i < 0 || j < 0)
                return null;
            const cells = [panel.named(chart, `correlations.cell.${i}.${j}`)[0], panel.named(chart, `correlations.cell.${j}.${i}`)[0]];
            return cells.find(cell => cell && !isNaN(cell.value)) ?? cells[0] ?? null;
        }
        const host = panel.current ? ItemLocator.findAnywhere(window, `workflow.${panel.current.page}.sidebarHost`) : null;
        const rows = [];
        const walk = root => {
            rows.push(...ItemLocator.namedFrom(root, "parameters.row.").filter(item => item.visible && typeof item.path === "string" && panel.dotted(item.path).endsWith(wanted)));
        };
        walk(host ? host.parent : window.contentItem);
        let built = null;
        for (const row of rows) {
            const cell = base === "parameters.row" ? row : panel.named(row, `${base}.${row.objectName.split(".").pop()}`)[0];
            if (cell && ItemLocator.shown(cell))
                return cell;
            built = built ?? cell ?? null;
        }
        if (!revealIfHidden)
            return null;
        // Its row is not built, the table making rows only as they come into view (DataTable), or it is built but
        // scrolled out of sight. Found by the parameter itself in the rows the filters show, the table is scrolled
        // just enough to show it, and the cell then looked for again. A row the filters hide stays hidden: no header
        // or other row stands in for it.
        const table = panel.locate("parameters.list") as DataTable;
        const parameter = table !== null ? panel.parameterNamed(wanted) : null;
        const shown = parameter !== null && table.sourceModel ? table.sourceModel.rowOf(parameter) : -1;
        if (shown < 0)
            return built;
        panel.bringRow(table, shown);
        rows.length = 0;
        walk(host ? host.parent : window.contentItem);
        for (const row of rows) {
            const cell = base === "parameters.row" ? row : panel.named(row, `${base}.${row.objectName.split(".").pop()}`)[0];
            if (cell)
                return cell;
        }
        return built;
    }
    // Every item named `name` under `root`, in the order they are drawn.
    // The open From web… dialog, or null: found by its content, the dialog itself being no item.
    // The OK of the popup that asks how measured data are loaded, while it is open and waiting; null otherwise.
    function loadOptionsOk() {
        return Overlay.overlay ? panel.named(Overlay.overlay, "dataLoad.options.ok").find(item => item.visible && ItemLocator.shown(item)) ?? null : null;
    }
    function loadOptionsShown() {
        return panel.loadOptionsOk() !== null;
    }
    function onlineDialog() {
        return Overlay.overlay ? panel.named(Overlay.overlay, "onlineLoad.content").find(item => item.visible)?.owner ?? null : null;
    }
    function named(root, name) {
        return ItemLocator.named(root, name);
    }
    // The index of the sidebar tab holding `item`, -1 outside the sidebar.
    function sidebarTabOf(item) {
        for (let ancestor = item; ancestor !== null; ancestor = ancestor.parent) {
            if (ancestor.SwipeView.view && panel.inSidebar(ancestor.SwipeView.view))
                return ancestor.SwipeView.index;
        }
        return -1;
    }
    // Whether every tab holding `item` is its view's current one.
    function onCurrentTabs(item) {
        for (let ancestor = item; ancestor !== null; ancestor = ancestor.parent) {
            if (ancestor.SwipeView.view && !ancestor.SwipeView.isCurrentItem)
                return false;
        }
        return true;
    }
    function isWithin(item, root) {
        for (let ancestor = item; ancestor !== null; ancestor = ancestor.parent) {
            if (ancestor === root)
                return true;
        }
        return false;
    }
    // The item and its ancestors, from the outside in.
    function ancestors(item) {
        const chain = [];
        for (let ancestor = item; ancestor !== null; ancestor = ancestor.parent)
            chain.unshift(ancestor);
        return chain;
    }
    // The page `item` belongs to, "" for one of no page, as in a bar or a dialog. The pages share the names of their views
    // and of their Text tab.
    function pageOf(item) {
        const part = panel.ancestors(item).find(ancestor => /^workflow\..+\.(sidebarHost|mainContent)$/.test(ancestor.objectName));
        return part?.objectName.split(".")[1] ?? "";
    }
    // Whether `item` is not the one the step is about: on another page, or a chart several tabs share, on another of them.
    function elsewhere(item) {
        if (!["", panel.current.page].includes(panel.pageOf(item)))
            return true;
        const view = item.standsForView !== undefined ? panel.mainViewOf(item) : null;
        return view !== null && view.bar?.currentItem !== view.tabs.find((tab, i) => panel.current.mainTab ? tab.objectName === panel.current.mainTab : i === view.ownTab);
    }
    function anchorItem(window) {
        const area = item => panel.framesView(item) ? panel.mainViewOf(item)?.pane ?? null : null;
        const shown = item => item && !panel.elsewhere(item) && (ItemLocator.shown(item) || ItemLocator.shown(area(item))) && panel.onCurrentTabs(item);
        if (shown(panel.revealed) && !panel.current.target.includes("@"))
            return panel.revealed;
        const again = panel.locate(panel.current.target, false);
        if (shown(again)) {
            panel.revealed = again;
            panel.revealedInPopup = panel.popupOf(again) !== null;
            return again;
        }
        // A plot without room, in the tab shown: the search above finds in the main view only what is drawn.
        const view = AppState.mainView as MainView;
        const held = view?.shown && view.pageKey === panel.current.page && view.displayedItem ? panel.named(view.displayedItem, panel.current.target).find(item => shown(item)) ?? null : null;
        if (held) {
            panel.revealed = held;
            panel.revealedInPopup = false;
            return held;
        }
        // Folded away by the user: the header of the nearest group holding it, which unfolds it again (ADR-0064).
        const folded = panel.ancestors(again ?? panel.revealed).reverse().find(ancestor => ancestor instanceof SideBarGroup && ancestor.collapsed && shown(ancestor));
        if (folded)
            return folded;
        // An entry of the Free menu once the menu has closed (chosen by hand, or closed): the menu's header, which
        // opens it again, so the step keeps its callout. The same for a toolbar's More chart options.
        const via = panel.current.via || (panel.current.target.startsWith("parameters.freeHeader.") ? "parameters.freeHeader" : panel.moreOf(panel.current.target));
        const opener = via ? ItemLocator.find(window, via) : panel.takenAwayBy();
        return shown(opener) ? opener : null;
    }

    // Whether `item` is in the side of its page that is not drawn: a small window shows one at a time, and the sidebar can
    // be closed in any.
    function behindOtherSide(item) {
        const chain = panel.ancestors(item);
        if (chain.some(ancestor => /^workflow\..+\.sidebarHost$/.test(ancestor.objectName)))
            return !AppState.sideDrawn;
        return !AppState.mainDrawn && (chain.includes(AppState.mainView) || chain.some(ancestor => /^workflow\..+\.mainContent$/.test(ancestor.objectName)));
    }
    // A button that the app bar of a small window leaves out (ADR-0103 decision 2).
    function leftOutOfAppBar(window, target) {
        return AppSizes.compact && target.startsWith("appBar.") && ItemLocator.findAnywhere(window, target)?.visible === false;
    }
    // The step names a control its page does not have, or keeps hidden: no card until it appears (ADR-0064). The card
    // stays for what the user can bring back (another page, tab or side, a closed menu, a filtered row, a folded group)
    // and while it says why Next waits.
    function isAbsent(window, target) {
        return panel.isGone(window, target) && (panel.step > panel.foundUpTo || panel.locate(target, false) !== null || ItemLocator.findAnywhere(window, target) !== null);
    }
    function isGone(window, target) {
        const control = panel.locate(target, false) ?? ItemLocator.findAnywhere(window, target);
        if (control === null)
            return !(target.startsWith("parameters.") && panel.parameterNamed(target.split("@")[1] ?? "") !== null);
        return !control.visible && panel.onCurrentTabs(control) && !panel.behindOtherSide(control) && !panel.ancestors(control).some(ancestor => ancestor instanceof SideBarGroup && ancestor.collapsed);
    }

    function pageLabel(window, page) {
        return (ItemLocator.findAnywhere(window, `appBar.tab.${page}`) as T.AbstractButton)?.text ?? "";
    }
    // The input a labelled control holds (its text field or combo box), which the pointer aims at; the control itself
    // when it holds none.
    // The box a field or combo box draws (its background), when it has one shown; else null.
    function boxOf(control) {
        const box = control && control.background !== undefined ? control.background : null;
        return box !== null && box.visible && box.height > 0 && ItemLocator.shown(box) ? box : null;
    }
    function inputOf(item) {
        if (item instanceof TextInput || item instanceof T.ComboBox)
            return item;
        for (let i = 0; i < item.children.length; ++i) {
            const child = item.children[i];
            if (!child.visible)
                continue;
            const input = panel.inputOf(child);
            if (input !== child || child instanceof TextInput || child instanceof T.ComboBox)
                return input;
        }
        return item;
    }
    // The chart whose plotted data `item` shows: the item or the nearest ancestor answering tutorialPlotted, else null.
    function plotHolder(item) {
        for (let at = item; at !== null; at = at.parent) {
            if (typeof at.tutorialPlotted === "function")
                return at;
        }
        return null;
    }
    function visualTarget(item) {
        if (item.tutorialFrame && ItemLocator.shown(item.tutorialFrame))
            return item.tutorialFrame;
        if (item.objectName.startsWith("parameters.row.") || item instanceof DataTable || item instanceof Grid)
            return item;
        if (item instanceof T.CheckBox || item instanceof T.Switch)
            return ItemLocator.shown(item.indicator) ? item.indicator : item;
        if (item instanceof T.ToolButton || (item instanceof T.AbstractButton && item.fontIcon && !item.text))
            return panel.ownBox(item) ?? item;
        if ((item as T.AbstractButton) !== null)
            return item;
        if ((item as EaElements.GroupBox) !== null)
            return panel.boxOf(item) ?? item;
        const input = panel.inputOf(item);
        // A table combo has a transparent background. Its fitted width includes the value and both sets of icons.
        if (input instanceof T.ComboBox && input.inTable)
            return input;
        return panel.ownBox(input) ?? (ItemLocator.shown(input) ? input : item);
    }

    function stepTarget() {
        const name = panel.current.target;
        if (["assistant.files.add", "assistant.send"].includes(name) && !Session.assistant?.connected)
            return "";
        if (["assistant.connection.provider", "assistant.connection.accept"].includes(name) && !ItemLocator.shown(panel.locate(name)))
            return "";
        if (name === "assistant.closeAccounts" && panel.holds("menu-closed:assistant.closeAccounts") && !ItemLocator.shown(panel.locate("assistant.connection.cancel")))
            return "";
        return name;
    }

    // Whether a rectangle draws a box of its own, rather than only holding a text or an icon.
    function hasBox(frame) {
        return frame instanceof Rectangle && (frame.color.a > 0 || frame.border.width > 0 && frame.border.color.a > 0);
    }

    // The background of a control that has a box of its own, else null. A background drawn only under the pointer or with the
    // focus is none, whenever the step starts: such a control says so (`backgroundAtRest`), and one whose box is a painted
    // child names it (`tutorialFrame`).
    function ownBox(control) {
        const box = panel.boxOf(control);
        return control?.backgroundAtRest !== false && panel.hasBox(box) ? box : null;
    }

    function widened(a, b) {
        return a === null ? b : {
            left: Math.min(a.left, b.left),
            right: Math.max(a.right, b.right)
        };
    }
    // `span` with the part of `item` from `start` to `end`.
    function spanOf(item, start, end, span) {
        return panel.widened(span, {
            left: item.mapToItem(Overlay.overlay, start, 0).x,
            right: item.mapToItem(Overlay.overlay, end, 0).x
        });
    }
    // The part of a control without a box that what it draws takes across: a table cell is wider than its number. A box
    // round a text, as a chip's, counts with its edges; one that holds no text is a hover colour or a cursor.
    function drawnSpan(item, span) {
        if (!item.visible || item.opacity === 0)
            return span;
        if ((item instanceof Text || item instanceof TextInput) && item.text !== "" && item.contentWidth > 0) {
            const free = item.width - item.leftPadding - item.rightPadding - item.contentWidth;
            const alignment = item.effectiveHorizontalAlignment;
            const start = item.leftPadding + (free <= 0 || alignment === Text.AlignLeft || alignment === Text.AlignJustify ? 0 : alignment === Text.AlignRight ? free : free / 2);
            span = panel.spanOf(item, start, start + item.contentWidth, span);
        }
        let inside = null;
        for (const child of item.children)
            inside = panel.drawnSpan(child, inside);
        const box = inside === null ? null : panel.hasBox(item) ? item : panel.ownBox(item);
        if (box !== null)
            inside = panel.spanOf(box, 0, box.width, inside);
        return inside === null ? span : panel.widened(span, inside);
    }

    // Where the text that names a control is drawn, which its frame holds too: the text beside a tick, the label above a
    // field, or the label its row or the control itself names (`tutorialCaption`); null where there is none.
    function captionRect(item) {
        let label = null;
        if (item instanceof T.CheckBox || item instanceof T.Switch) {
            label = item.text !== "" ? item.contentItem : null;
        } else {
            const field = panel.inputOf(item);
            if (field.topInset > 0)
                label = Array.from(field.children).find(child => child instanceof Text && child.text !== "" && child.y < field.topInset) ?? null;
            for (let at = item, level = 0; at && !label && level < 3; at = at.parent, ++level)
                label = at.tutorialCaption ?? null;
        }
        const span = label && ItemLocator.shown(label) ? panel.drawnSpan(label, null) : null;
        if (!span)
            return null;
        const seen = ItemLocator.visibleRect(label), height = Math.min(seen.height, label.contentHeight);
        const y = label.verticalAlignment === Text.AlignVCenter ? seen.y + (seen.height - height) / 2 : seen.y;
        const left = Math.max(seen.x, span.left), right = Math.min(seen.x + seen.width, span.right);
        return right > left && height > 0 ? Qt.rect(left, y, right - left, height) : null;
    }
    function united(a, b) {
        const x = Math.min(a.x, b.x), y = Math.min(a.y, b.y);
        return Qt.rect(x, y, Math.max(a.x + a.width, b.x + b.width) - x, Math.max(a.y + a.height, b.y + b.height) - y);
    }

    // The frame around what a step shows, the same rule for every element (edi ADR-0120): completely outside it, close to
    // an element with a box of its own, with more room around one that is only text or icons, its corners concentric with
    // the element's.
    readonly property int frameLine: 2
    readonly property int boxClearance: 1
    readonly property int textClearance: 4
    readonly property int textFrameRadius: 5
    // `within`: what holds the frame, the window or the open menu of a row.
    function frameAround(element, boxed, radius, within) {
        const out = panel.frameLine + (boxed ? panel.boxClearance : panel.textClearance);
        const left = Math.floor(element.x) - out, top = Math.floor(element.y) - out;
        const right = Math.ceil(element.x + element.width) + out, bottom = Math.ceil(element.y + element.height) + out;
        return panel.heldInside(within, left, top, right, bottom, boxed ? radius + out : panel.textFrameRadius);
    }
    // At the border of the window or of an open menu a side without room stops there and is drawn whole, over the element's
    // outermost pixels; the other sides stay outside. A held side ends in a square corner, whose line covers nothing further
    // in; in a rounded corner of the window the frame takes that rounding.
    function heldInside(within, left, top, right, bottom, radius) {
        const farRight = within.x + within.width, farBottom = within.y + within.height;
        const atLeft = left <= within.x, atTop = top <= within.y, atRight = right >= farRight, atBottom = bottom >= farBottom;
        const rect = Qt.rect(Math.max(within.x, left), Math.max(within.y, top), 0, 0);
        rect.width = Math.min(farRight, right) - rect.x;
        rect.height = Math.min(farBottom, bottom) - rect.y;
        const own = Math.min(radius, rect.width / 2, rect.height / 2);
        const corner = (one, other) => one && other ? within.cornerRadius : one || other ? 0 : own;
        return {
            rect,
            atLeft,
            atTop,
            atRight,
            atBottom,
            topLeft: corner(atLeft, atTop),
            topRight: corner(atRight, atTop),
            bottomLeft: corner(atLeft, atBottom),
            bottomRight: corner(atRight, atBottom)
        };
    }
    // How round the system draws the corners of a window; one that fills the screen has square ones.
    function cornerRadiusOf(visibility, os) {
        return visibility !== Window.Windowed ? 0 : os === "osx" ? 10 : os === "windows" ? 8 : 0;
    }
    property real windowCornerRadius: panel.cornerRadiusOf(Overlay.overlay?.Window.window?.visibility, Qt.platform.os)

    // The element last framed and whether it has a box, settled once: a button that is only text gets a tint under the
    // pointer, and its frame must not move for that.
    property Item framedItem: null
    property bool framedBox: false

    // The main view `item` is in, else null: the same chart in a report has none.
    function mainViewOf(item) {
        for (let at = item.parent; at; at = at.parent) {
            if (at instanceof MainView)
                return at as MainView;
        }
        return null;
    }
    // Whether `item` stands for its view as a whole: it says so (`standsForView`) and is in no other such view, as a figure
    // of the report is.
    function standsForAll(item) {
        return item.standsForView === true && !panel.ancestors(item).some(ancestor => ancestor !== item && ancestor.standsForView === true);
    }
    // Whether a step on `item` frames its view: it stands for the view, or it is a part (`partOfView`) with less than half
    // of it in sight, as in a window too low for it. A view is there once its area is, whether or not its plot is drawn.
    function framesView(item) {
        if (panel.standsForAll(item))
            return true;
        if (item.partOfView !== true || panel.mainViewOf(item) === null)
            return false;
        const seen = ItemLocator.visibleRect(item);
        return seen.width * seen.height < item.width * item.height / 2 || !ItemLocator.shown(item);
    }
    // Whether a step on `item` has the frame on its view though what it names cannot be read there: less than half of that
    // is in sight, or its plot is lower or narrower than a readable one. An empty plot is not a matter of room.
    function lacksRoom(item) {
        if (!panel.framesView(item) || item.drawsNothing === true)
            return false;
        if (!panel.standsForAll(item))
            return true;
        const seen = ItemLocator.visibleRect(item), plot = item.plotArea ?? seen;
        if (Math.min(seen.width, seen.height, plot.width, plot.height) < AppSizes.readablePlot)
            return true;
        // A text is as long as it is: only its pane has to be in sight.
        const pane = panel.mainViewOf(item)?.pane ?? panel.visualTarget(item);
        return seen.width * seen.height < Math.min(item.width, pane.width) * Math.min(item.height, pane.height) / 2;
    }
    // The part of `element`, a part of a view in `main`, whose frame crosses none of the buttons at the bottom left: it ends
    // above them, or, where that takes more than a third of it, starts at their right.
    function clearOfButtons(main, item, element) {
        const out = panel.frameLine + (panel.framedBox ? panel.boxClearance : panel.textClearance);
        for (const button of main.cornerButtons) {
            if (!ItemLocator.shown(button) || panel.isWithin(item, button))
                continue;
            const box = ItemLocator.visibleRect(button);
            const right = element.x + element.width, bottom = element.y + element.height;
            const apart = right + out <= box.x || element.x - out >= box.x + box.width || bottom + out <= box.y || element.y - out >= box.y + box.height;
            const around = element.x <= box.x && right >= box.x + box.width && element.y <= box.y && bottom >= box.y + box.height;
            if (apart || around)
                continue;
            const height = Math.floor(box.y) - out - element.y, left = Math.ceil(box.x + box.width) + out;
            if (height >= element.height * 2 / 3)
                element = Qt.rect(element.x, element.y, element.width, height);
            else if (left < right)
                element = Qt.rect(left, element.y, right - left, element.height);
        }
        return element;
    }

    // `element`: the visible part of what the step shows; `rect`: the frame around it, which the arrow touches and the card
    // keeps its distance from.
    function targetGeometry(item) {
        // A view as a whole fills its area, with the tabs, the sidebar and the status bar at its edges: they hold the frame.
        // The Text tab and the report have no main view around them and are their area themselves.
        const main = panel.mainViewOf(item);
        const framesView = panel.framesView(item);
        const area = main ? ItemLocator.visibleRect(main.pane) : framesView ? ItemLocator.visibleRect(panel.visualTarget(item)) : null;
        const edges = area ? {
            x: area.x,
            y: area.y,
            width: area.width,
            height: area.height,
            cornerRadius: 0
        } : null;
        if (framesView) {
            const element = area;
            const frame = panel.frameAround(element, true, 0, edges);
            return {
                element,
                rect: frame.rect,
                frame
            };
        }
        const visual = panel.visualTarget(item);
        const box = visual instanceof Rectangle ? visual : panel.ownBox(visual);
        if (panel.framedItem !== visual) {
            panel.framedItem = visual;
            panel.framedBox = panel.hasBox(box);
        }
        let element = ItemLocator.visibleRect(visual);
        if (item.objectName !== panel.current.target && item.collapsible !== undefined)
            element = Qt.rect(element.x, element.y, element.width, Math.min(element.height, EaStyle.Sizes.fontPixelSize * 2.5));
        if (element.width <= 0 || element.height <= 0)
            return {
                element,
                rect: element,
                frame: null
            };
        // A control with a tick or a circle beside its text is framed whole, and so is a row as wide as its menu, whose edge
        // holds the frame: the card's arrow reaches it from outside the menu, over no other row.
        const popup = panel.popupOf(visual);
        const menu = popup && element.width >= ItemLocator.visibleRect(popup).width - 2 ? ItemLocator.visibleRect(popup) : null;
        const whole = menu !== null || (visual as T.AbstractButton)?.indicator?.visible;
        if (!panel.framedBox && !whole && (visual instanceof T.AbstractButton || visual instanceof T.ComboBox || visual instanceof TextInput || visual instanceof Text)) {
            const span = panel.drawnSpan(visual, null);
            const left = span ? Math.max(element.x, span.left) : 0, right = span ? Math.min(element.x + element.width, span.right) : 0;
            if (right > left)
                element = Qt.rect(left, element.y, right - left, element.height);
        }
        const caption = panel.captionRect(item), control = element;
        if (caption)
            element = panel.united(element, caption);
        // A tick with its text is no box, so its frame has a text's room.
        const boxed = panel.framedBox && !(caption && item instanceof T.AbstractButton);
        // A part of a view is held by the view's area too.
        const inView = main !== null && menu === null && element.y >= area.y - 1 && element.y < area.y + area.height;
        if (inView)
            element = panel.clearOfButtons(main, item, element);
        const frame = panel.frameAround(element, boxed, box instanceof Rectangle ? box.radius : 0, inView ? edges : {
            x: menu?.x ?? 0,
            y: menu?.y ?? 0,
            width: menu?.width ?? Overlay.overlay.width,
            height: menu?.height ?? Overlay.overlay.height,
            cornerRadius: menu ? 0 : panel.windowCornerRadius
        });
        // The arrow points at the control itself, not at the middle of it and its text.
        return {
            element,
            rect: frame.rect,
            aim: caption ? Qt.point(control.x + control.width / 2, control.y + control.height / 2) : undefined,
            frame
        };
    }

    function protectedControls(window, item) {
        const dialog = item ? panel.popupOf(item) : null;
        const owner = panel.dialogOwner(dialog);
        const emptyArea = owner?.tutorialAllowsEmptyArea && !owner.modal;
        const controls = item ? panel.dialogControls(item, dialog, emptyArea) : [];
        if (dialog && !emptyArea)
            controls.push({
                name: qsTr("the open dialog"),
                rect: ItemLocator.visibleRect(dialog),
                popup: dialog,
                yieldsLast: true
            });
        const picker = item as T.ComboBox;
        if (picker?.popup?.visible) {
            const listPopup = panel.popupOf(picker.popup.contentItem);
            if (listPopup && listPopup !== dialog)
                controls.push({
                    name: qsTr("the open list"),
                    rect: ItemLocator.visibleRect(listPopup),
                    popup: listPopup
                });
        }
        const disclosure = ItemLocator.find(window, "assistant.contextDisclosureScroll");
        const connectionDialog = disclosure ? panel.popupOf(disclosure) : null;
        if (connectionDialog && (!item || panel.popupOf(item) !== connectionDialog))
            controls.push({
                name: qsTr("Connect assistant"),
                rect: ItemLocator.visibleRect(connectionDialog)
            });
        for (const name of ["appBar", "statusBar", "mainArea.tab.correlations"]) {
            const control = ItemLocator.find(window, name);
            if (control)
                controls.push({
                    name,
                    rect: ItemLocator.visibleRect(control),
                    // A card for one of a bar's own buttons may lie over the rest of the bar.
                    yields: item !== null && (name === "mainArea.tab.correlations" ? item !== control : panel.isWithin(item, control))
                });
        }
        // A tab introduces its contents. A cell or field can also be read alongside the other values in its table or grid.
        const name = item?.objectName ?? "";
        let context = item ? panel.ancestors(item).reverse().find(ancestor => ancestor instanceof DataTable || ancestor.objectName === "correlations" || (ancestor instanceof Grid && ancestor.objectName && name.startsWith(ancestor.objectName + "."))) : null;
        if (name.startsWith("sideBar.tab."))
            context = ItemLocator.find(window, `workflow.${panel.current.page}.sidebarHost`);
        else if (name.startsWith("mainArea.report.tab."))
            context = ItemLocator.find(window, "workflow.report.mainContent");
        if (context) {
            const rect = ItemLocator.visibleRect(context);
            const tab = name.startsWith("sideBar.tab.") || name.startsWith("mainArea.report.tab.");
            const inTable = context instanceof DataTable || context instanceof Grid || name.startsWith("correlations.cell.");
            controls.push({
                name: context.objectName,
                rect,
                yields: tab,
                yieldsLast: !tab
            });
            // A card may lie over other rows of the table, never over the target's own.
            if (inTable) {
                const cell = ItemLocator.visibleRect(panel.visualTarget(item));
                controls.push({
                    name: `${context.objectName} row`,
                    rect: Qt.rect(rect.x, cell.y, rect.width, cell.height)
                });
            }
        }
        // Protect the displayed project name. The editable metadata Title is protected when a step uses it.
        const heading = ItemLocator.find(window, "project.name") as TextInput;
        if (heading) {
            const rect = ItemLocator.visibleRect(heading);
            const usedWidth = Math.min(rect.width, Math.ceil(heading.contentWidth + heading.leftPadding + heading.rightPadding));
            controls.push({
                name: "project.name",
                rect: Qt.rect(rect.x, rect.y, usedWidth, rect.height),
                yields: true
            });
        }
        // The assistant replaces the visible sidebar, but the workflow below it remains laid out.
        // Only automatic parameter obstacles fully behind that pane disappear from placement.
        const assistant = ItemLocator.find(window, "assistant.panel");
        const assistantRect = assistant ? ItemLocator.visibleRect(assistant) : null;
        const coveredByAssistant = rect => assistantRect && rect.width > 0 && rect.height > 0 && rect.x >= assistantRect.x && rect.y >= assistantRect.y && rect.x + rect.width <= assistantRect.x + assistantRect.width && rect.y + rect.height <= assistantRect.y + assistantRect.height;
        for (const name of ["chart.toolbar", "parameters.filters"]) {
            const group = ItemLocator.find(window, name);
            const parts = [];
            panel.placementItems(group, [], parts);
            for (const rect of parts) {
                if (name === "parameters.filters" && coveredByAssistant(rect))
                    continue;
                controls.push({
                    name,
                    rect,
                    yields: true
                });
            }
        }
        const header = ItemLocator.find(window, "parameters.header");
        if (header) {
            for (const child of header.children) {
                const label = child as T.Label;
                if (!label || !label.text || !ItemLocator.shown(label))
                    continue;
                const rect = panel.labelInkRect(label);
                if (!coveredByAssistant(rect))
                    controls.push({
                        name: label.objectName || label.text,
                        rect,
                        yields: true
                    });
            }
        }
        const next = panel.steps[panel.step + 1];
        const reads = (panel.current.reads ?? []).slice();
        if (next && next.page === panel.current.page)
            reads.push(...(next.reads ?? []), next.target);
        for (const name of reads) {
            const control = name ? panel.locate(name, false) : null;
            if (control && control !== item && panel.onCurrentTabs(control) && ItemLocator.shown(control))
                controls.push({
                    name,
                    // The next card moves off its own target.
                    yieldsLast: !(panel.current.reads ?? []).includes(name) && !(next?.reads ?? []).includes(name),
                    // A card never lies over what its own step asks to read: there the pointer gives way.
                    yieldsToArrow: !(panel.current.reads ?? []).includes(name),
                    rect: name === next?.target && next.check === `open:${name}` && !(panel.current.reads ?? []).includes(name) ? panel.groupHeaderRect(control) : ItemLocator.visibleRect(panel.visualTarget(control)),
                    popup: panel.popupOf(control)
                });
        }
        return controls;
    }

    // Where the target's own list opens below it, so that a card placed as a last resort need not move for it. Also
    // while it is open: as it starts to open it has no size yet.
    function listRoom(item) {
        const box = item as T.ComboBox;
        if (!box?.popup)
            return [];
        const at = box.mapToItem(Overlay.overlay, box.popup.x, 0);
        return [
            {
                name: qsTr("the closed list"),
                // A list never opened yet has no height of its own.
                rect: Qt.rect(at.x, at.y, box.popup.width, Math.max(box.popup.height, box.count * EaStyle.Sizes.comboBoxHeight))
            }
        ];
    }

    function groupHeaderRect(control) {
        const rect = ItemLocator.visibleRect(panel.visualTarget(control));
        if (control.collapsible !== undefined)
            return Qt.rect(rect.x, rect.y, rect.width, Math.min(rect.height, EaStyle.Sizes.fontPixelSize * 2.5));
        return rect;
    }

    function intersects(a, b) {
        return a.width > 0 && a.height > 0 && b.width > 0 && b.height > 0 && a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
    }

    function placementItems(root, plots, controls) {
        const found = ItemLocator.cardObstacles(root, EaStyle.Sizes.fontPixelSize * 2.5);
        plots.push(...found.plots);
        controls.push(...found.controls);
    }

    // Closer in a small window whose card has a line more, so that a long last step still fits below its view.
    function bodySpacing(close) {
        return EaStyle.Sizes.fontPixelSize * (close ? 0.5 : 0.75);
    }
    // Measured the same way for the width the card has and for any other, so two places are compared alike. `help` and
    // `close` are its targetHelp and needsRoom, which place() gives it only at the end.
    function heightAtWidth(width, help = panel.targetHelp, close = panel.needsRoom) {
        let height = panel.topPadding + panel.bottomPadding;
        let visibleCount = 0;
        for (const child of cardBody.children) {
            if (child === helpLabel ? help === "" : !child.visible)
                continue;
            const label = child === headingInk ? title : child === waitRow ? waitLabel : child;
            if ([title, instruction, helpLabel, waitLabel, endLabel].includes(label)) {
                const counter = label === title ? progress.implicitWidth + EaStyle.Sizes.fontPixelSize : 0;
                wrapMeasure.font = label.font;
                wrapMeasure.textFormat = label.textFormat;
                wrapMeasure.wrapMode = label.wrapMode;
                wrapMeasure.text = label === helpLabel ? help : label.text;
                wrapMeasure.width = Math.max(1, width - panel.leftPadding - panel.rightPadding - label.x - counter);
                const measuredHeight = Math.ceil(wrapMeasure.implicitHeight);
                height += label === title ? Math.max(measuredHeight, progress.implicitHeight) : measuredHeight;
            } else {
                height += child.height;
            }
            ++visibleCount;
        }
        return height + Math.max(0, visibleCount - 1) * panel.bodySpacing(close);
    }

    // Where the arrow meets the frame's edge: at its middle, or level with `aim`.
    function edgeMidpoint(rect, side, aim) {
        const x = aim?.x ?? rect.x + rect.width / 2, y = aim?.y ?? rect.y + rect.height / 2;
        switch (side) {
        case "above":
            return Qt.point(x, rect.y);
        case "below":
            return Qt.point(x, rect.y + rect.height);
        case "left":
            return Qt.point(rect.x, y);
        default:
            return Qt.point(rect.x + rect.width, y);
        }
    }

    function originAtEdge(side, anchor, along, width, height) {
        const gap = panel.arrowReach - 0.5;
        switch (side) {
        case "above":
            return Qt.point(along, anchor.y - gap - height);
        case "below":
            return Qt.point(along, anchor.y + gap);
        case "left":
            return Qt.point(anchor.x - gap - width, along);
        default:
            return Qt.point(anchor.x + gap, along);
        }
    }

    // The top and bottom edges a card stays between: the window's margins and its two bars.
    function cardReach(protectedControls) {
        const margin = EaStyle.Sizes.fontPixelSize;
        const appBar = protectedControls.find(entry => entry.name === "appBar")?.rect;
        const statusBar = protectedControls.find(entry => entry.name === "statusBar")?.rect;
        return {
            top: Math.max(margin, appBar ? appBar.y + appBar.height : 0),
            bottom: Math.min(Overlay.overlay.height - margin, statusBar ? statusBar.y : Infinity)
        };
    }

    // What the charts said in this placing of their data under a rectangle, which goes through all their points: the same
    // rectangles come again for every width and level the card tries.
    readonly property var plottedSaid: new Map()
    function plottedUnder(plot, outer) {
        const key = `${panel.plottedPlots.indexOf(plot)} ${outer.x} ${outer.y} ${outer.width} ${outer.height}`;
        let said = panel.plottedSaid.get(key);
        if (said === undefined) {
            said = plot.tutorialPlotted(outer);
            panel.plottedSaid.set(key, said);
        }
        return said;
    }
    property var plottedPlots: []

    // What a card there lies over: a chart's data 3, a control 2, a chart without data 1, nothing 0.
    function coverTier(outer, controls, plots, plotRects) {
        const overData = plots.some((plot, i) => panel.intersects(plotRects[i], outer) && panel.plottedUnder(plot, outer));
        return overData ? 3 : controls.some(r => panel.intersects(r, outer)) ? 2 : plotRects.some(r => panel.intersects(r, outer)) ? 1 : 0;
    }

    function choosePlacement(geometry, sides, protectedControls, plots, controls, cardWidth, cardHeight) {
        const rect = geometry.rect;
        const minX = 1;
        const maxX = Overlay.overlay.width - cardWidth - minX;
        const reach = panel.cardReach(protectedControls);
        const minY = reach.top;
        const maxY = reach.bottom - cardHeight;
        const keepClear = protectedControls.map(entry => entry.rect);
        const plotRects = plots.map(plot => ItemLocator.visibleRect(plot));
        const obstacles = keepClear.concat(controls, plotRects);
        if (minX > maxX || minY > maxY)
            return null;
        const clamp = (v, min, max) => Math.max(min, Math.min(max, v));
        const cx = rect.x + rect.width / 2, cy = rect.y + rect.height / 2;
        const candidates = [];
        const add = (side, origin, offset, shift, anchor) => {
            if (origin.x >= minX && origin.x <= maxX && origin.y >= minY && origin.y <= maxY)
                candidates.push({
                    side,
                    x: origin.x,
                    y: origin.y,
                    offset,
                    shift,
                    anchor
                });
        };
        for (const side of sides) {
            const vertical = side === "above" || side === "below";
            const size = vertical ? cardWidth : cardHeight;
            const anchor = panel.edgeMidpoint(rect, side, geometry.aim);
            const middle = vertical ? anchor.x : anchor.y;
            const centre = middle - size / 2;
            const minimum = Math.max(vertical ? minX : minY, middle - size + panel.arrowMargin);
            const maximum = Math.min(vertical ? maxX : maxY, middle - panel.arrowMargin);
            if (minimum > maximum)
                continue;
            const firstOrigin = panel.originAtEdge(side, anchor, minimum, cardWidth, cardHeight);
            const strip = vertical ? Qt.rect(minimum, firstOrigin.y, maximum - minimum + cardWidth, cardHeight) : Qt.rect(firstOrigin.x, minimum, cardWidth, maximum - minimum + cardHeight);
            const positions = new Set([clamp(centre, minimum, maximum), minimum, maximum]);
            const cross = vertical ? firstOrigin.y : firstOrigin.x;
            const depth = vertical ? cardHeight : cardWidth;
            for (const r of obstacles) {
                if (!panel.intersects(r, strip))
                    continue;
                const start = vertical ? r.x : r.y;
                const end = start + (vertical ? r.width : r.height);
                positions.add(clamp(start - size - 1, minimum, maximum));
                positions.add(clamp(end + 1, minimum, maximum));
            }
            for (const pos of positions) {
                const ideal = panel.originAtEdge(side, anchor, pos, cardWidth, cardHeight);
                const outer = Qt.rect(ideal.x, ideal.y, cardWidth, cardHeight);
                add(side, ideal, centre - pos, 0, anchor);
                // A small gap at the tip lets the card clear a neighbouring frame within the inspection tolerance.
                const before = side === "above" || side === "left";
                let shift = before ? Math.max(0, cross - (vertical ? maxY : maxX)) : Math.max(0, (vertical ? minY : minX) - cross);
                for (const r of keepClear) {
                    if (panel.intersects(r, outer)) {
                        const near = vertical ? r.y : r.x;
                        const far = near + (vertical ? r.height : r.width);
                        shift = Math.max(shift, before ? cross + depth - near : far - cross);
                    }
                }
                if (shift > 0 && shift <= panel.arrowTipTolerance) {
                    const delta = before ? -shift : shift;
                    const shiftedAnchor = Qt.point(anchor.x + (vertical ? 0 : delta), anchor.y + (vertical ? delta : 0));
                    add(side, panel.originAtEdge(side, shiftedAnchor, pos, cardWidth, cardHeight), centre - pos, shift, shiftedAnchor);
                }
            }
        }
        let best = null, bestRank = [];
        const scoreCandidate = candidate => {
            const outer = Qt.rect(candidate.x, candidate.y, cardWidth, cardHeight);
            if (panel.intersects(rect, outer))
                return;
            const covered = keepClear.filter(r => panel.intersects(r, outer)).length;
            if (best && covered > best.covered)
                return;
            const overControls = controls.filter(r => panel.intersects(r, outer)).length;
            const tier = panel.coverTier(outer, controls, plots, plotRects);
            const travel = Math.abs(candidate.offset ?? candidate.travel);
            const rank = [covered, tier, travel > 0.5 ? 1 : 0, overControls, sides.indexOf(candidate.side), travel, candidate.shift ?? 0];
            const difference = rank.findIndex((value, i) => value !== bestRank[i]);
            if (!best || (difference >= 0 && rank[difference] < bestRank[difference])) {
                candidate.covered = covered;
                candidate.tier = tier;
                candidate.overControls = overControls;
                best = candidate;
                bestRank = rank;
            }
        };
        for (const candidate of candidates)
            scoreCandidate(candidate);
        if (!best || best.covered > 0) {
            // A fixed arrow may leave no clear position next to the target. Find room away from it and
            // leave the outline in place so the card and the named controls both remain readable.
            const columns = new Set([minX, maxX, clamp(cx - cardWidth / 2, minX, maxX)]);
            const rows = new Set([minY, maxY, clamp(cy - cardHeight / 2, minY, maxY)]);
            for (const r of keepClear.concat(rect)) {
                columns.add(clamp(r.x - cardWidth - 1, minX, maxX));
                columns.add(clamp(r.x + r.width + 1, minX, maxX));
                rows.add(clamp(r.y - cardHeight - 1, minY, maxY));
                rows.add(clamp(r.y + r.height + 1, minY, maxY));
            }
            for (const x of columns) {
                for (const y of rows) {
                    scoreCandidate({
                        side: "",
                        x,
                        y,
                        travel: Math.hypot(x + cardWidth / 2 - cx, y + cardHeight / 2 - cy)
                    });
                }
            }
            if (best?.tier > 0) {
                // Try the edges of occupied rows for an empty position away from the target.
                const occupied = obstacles.concat(rect).filter(r => r.width > 0 && r.height > 0);
                for (const r of occupied) {
                    rows.add(clamp(r.y - cardHeight, minY, maxY));
                    rows.add(clamp(r.y + r.height, minY, maxY));
                }
                for (const y of rows) {
                    const row = occupied.filter(r => y < r.y + r.height && r.y < y + cardHeight).sort((a, b) => a.x - b.x);
                    let left = minX;
                    for (const r of row) {
                        const right = Math.min(maxX, r.x - cardWidth);
                        if (left <= right) {
                            const x = clamp(cx - cardWidth / 2, left, right);
                            scoreCandidate({
                                side: "",
                                x,
                                y,
                                travel: Math.hypot(x + cardWidth / 2 - cx, y + cardHeight / 2 - cy)
                            });
                        }
                        left = Math.max(left, r.x + r.width);
                    }
                    if (left <= maxX) {
                        const x = clamp(cx - cardWidth / 2, left, maxX);
                        scoreCandidate({
                            side: "",
                            x,
                            y,
                            travel: Math.hypot(x + cardWidth / 2 - cx, y + cardHeight / 2 - cy)
                        });
                    }
                }
            }
        }
        return best;
    }

    function fitBesideTarget(rect, width, top, bottom, wantedWidth, heightAt) {
        const areas = [Qt.rect(0, top, width, rect.y - top), Qt.rect(0, rect.y + rect.height, width, bottom - rect.y - rect.height), Qt.rect(0, top, rect.x, bottom - top), Qt.rect(rect.x + rect.width, top, width - rect.x - rect.width, bottom - top)];
        let best = null;
        for (const area of areas) {
            const cardWidth = Math.min(wantedWidth, area.width - 2);
            if (cardWidth < panel.instructionSize * 12 || area.height < panel.instructionSize * 4)
                continue;
            const cardHeight = Math.min(area.height - 2, heightAt(cardWidth));
            const score = cardWidth * cardHeight;
            if (!best || score > best.score)
                best = {
                    x: area.x + (area.width - cardWidth) / 2,
                    y: area.y + (area.height - cardHeight) / 2,
                    width: cardWidth,
                    height: cardHeight,
                    score
                };
        }
        return best;
    }

    property Item placedTarget: null
    property rect placedTargetRect
    property string targetHelp: ""
    // The step's view has the frame, but the window is too small for what the step names (lacksRoom).
    property bool needsRoom: false
    // The step's control is not on screen; the walk of the lessons stops there (DemoDriver).
    property bool targetMissing: false
    property bool targetAbsent: false
    // The furthest step of this run whose control was on screen.
    property int foundUpTo: -1
    // The sidebar group each of those steps had its control in, by step.
    property var groupsFound: ({})
    // The card lies over controls this step does not use, so that it can point at its target.
    property bool yielded: false
    // It also lies over other rows of the target's table or over its dialog.
    property bool yieldedLast: false
    // The step, the control's rectangle and the window the card was last placed for, and what it covered.
    property var standing: null
    property string inspectedControls: ""
    property string inspectedArrowClamp: ""
    property int draggedStep: -1
    property point dragOffset: Qt.point(0, 0)
    // Where the card may stand: over none of `firm`, which are what the step points at and reads, the bars and the tabs. A
    // drag ends between `top`, under the tabs, and `bottom`.
    property var room: null

    // The one check of a place, wherever it comes from: the search, the room beside a large target, a drag or a resize.
    // At a level above 0 the card may lie over what gives way at it (yieldsAt).
    function keepsClear(outer, level) {
        const inside = outer.x >= 0 && outer.x + outer.width <= Overlay.overlay.width && outer.y >= 0 && outer.y + outer.height <= Overlay.overlay.height;
        return inside && !panel.room.firm.some(entry => !panel.yieldsAt(entry, level) && panel.intersects(entry.rect, outer));
    }

    function arrowTip(w, h) {
        const vertical = panel.side === "above" || panel.side === "below";
        const length = vertical ? w : h;
        const along = Math.max(panel.arrowMargin, Math.min(length - panel.arrowMargin, panel.pointerAt));
        const near = panel.side === "above" || panel.side === "left";
        const size = vertical ? h : w;
        const tip = near ? size - 0.5 + panel.arrowReach : 0.5 - panel.arrowReach;
        return vertical ? Qt.point(along, tip) : Qt.point(tip, along);
    }

    // Read the three triangle vertices from the path given to the renderer. The guide item is used
    // for placement measurements and can stay the right size even when the displayed path changes.
    function drawnArrow(path, width, height) {
        const coordinate = "(-?[0-9]+(?:[.][0-9]+)?(?:e[+-]?[0-9]+)?)";
        const line = new RegExp("L " + coordinate + " " + coordinate, "gi");
        const points = [];
        let match;
        while ((match = line.exec(path)) !== null)
            points.push(Qt.point(Number(match[1]), Number(match[2])));
        const outside = point => point.x < 0.49 || point.x > width - 0.49 || point.y < 0.49 || point.y > height - 0.49;
        const tip = points.findIndex(outside);
        if (tip === -1)
            return null;
        if (tip === 0 || tip === points.length - 1 || points.filter(outside).length !== 1)
            return {};
        return {
            tip: points[tip],
            base0: points[tip - 1],
            base1: points[tip + 1]
        };
    }

    function paintedArrow() {
        return cardShape.visible ? panel.drawnArrow(cardSvg.path, cardShape.width, cardShape.height) : null;
    }

    // Inspect the painted outline and the path's tip in the same scene as the resolved control.
    function coverageProblem() {
        panel.inspectedControls = "";
        panel.inspectedArrowClamp = "";
        if (!panel.opened || !panel.current || panel.opacity < 1)
            return "the card was not shown";
        const outer = ItemLocator.sceneRect(pointer.parent);
        const window = Overlay.overlay.Window.window;
        const protectedRects = panel.introducing ? [] : panel.protectedControls(window, panel.placedTarget);
        const covered = protectedRects.filter(entry => !(panel.yielded && entry.yields) && !(panel.yieldedLast && entry.yieldsLast) && panel.intersects(entry.rect, outer)).map(entry => `the card covers ${entry.name}`);
        for (const name of panel.current.reads ?? []) {
            const control = panel.locate(name, false);
            const rect = control && panel.onCurrentTabs(control) && ItemLocator.shown(control) ? ItemLocator.visibleRect(panel.visualTarget(control)) : null;
            if (!rect || rect.width <= 0 || rect.height <= 0)
                covered.push(`cannot see the named control ${name}`);
        }
        panel.inspectedControls = JSON.stringify(protectedRects.map(entry => [entry.name, entry.rect.x, entry.rect.y, entry.rect.width, entry.rect.height]));
        const previous = panel.steps[panel.step - 1];
        const view = AppState.mainView as MainView;
        const page = panel.current.page;
        if (previous && previous.page !== page && ["structure", "experiment", "analysis"].includes(page) && !(previous.target.startsWith("mainArea.tab.") && previous.check.startsWith("open:"))) {
            if (!view || !view.shown || view.pageKey !== page)
                covered.push(`${page} did not open its main view`);
            else if (view.currentKey !== view.defaultKey || view.displayedKey !== view.defaultKey)
                covered.push(`${view.pageKey} opened on ${view.displayedKey || view.currentKey}, expected ${view.defaultKey}`);
        }
        const arrow = panel.paintedArrow();
        if (!panel.stepTarget()) {
            if (arrow || (panel.outlineBox && panel.outlineBox.visible))
                covered.push("an untargeted card has an outline or arrow");
            return [...new Set(covered)].join("; ");
        }
        if (!panel.placedTarget || !panel.outlineBox || !panel.outlineBox.visible) {
            covered.push(`no outline for ${panel.current.target}`);
            return [...new Set(covered)].join("; ");
        }
        const geometry = panel.targetGeometry(panel.placedTarget);
        const r = geometry.rect;
        const e = geometry.element, f = geometry.frame;
        const o = ItemLocator.sceneRect(panel.outlineBox);
        const past = (value, wanted) => Math.abs(value - wanted) > 0.75;
        const problems = covered;
        const box = panel.outlineBox;
        if (!f || past(o.x, r.x) || past(o.y, r.y) || past(o.width, r.width) || past(o.height, r.height) || past(box.topLeftRadius, f.topLeft) || past(box.topRightRadius, f.topRight) || past(box.bottomLeftRadius, f.bottomLeft) || past(box.bottomRightRadius, f.bottomRight))
            problems.push(`the outline does not match ${panel.current.target}`);
        const line = box.border.width;
        if (f && (!f.atLeft && o.x + line > e.x || !f.atTop && o.y + line > e.y || !f.atRight && o.x + o.width - line < e.x + e.width || !f.atBottom && o.y + o.height - line < e.y + e.height))
            problems.push(`the outline lies over ${panel.current.target}`);
        for (const content of panel.placedTarget.tutorialContents ?? [panel.placedTarget.tutorialContent]) {
            if (!content)
                continue;
            const c = ItemLocator.visibleRect(content);
            const border = panel.outlineBox.border.width;
            if (c.x < o.x + border || c.y < o.y + border || c.x + c.width > o.x + o.width - border || c.y + c.height > o.y + o.height - border)
                problems.push(`the outline crosses the content of ${panel.current.target}`);
        }
        if (panel.placedTarget.objectName !== panel.current.target && panel.placedTarget.collapsible !== undefined)
            problems.push(`the card points at the group ${panel.placedTarget.objectName}, not at its control ${panel.current.target}`);
        if (!arrow?.tip) {
            problems.push(`no centred arrow is drawn to ${panel.current.target}`);
        } else {
            const inScene = point => cardShape.mapToItem(Overlay.overlay, point);
            const tip = inScene(arrow.tip);
            const expected = panel.edgeMidpoint(r, panel.side, geometry.aim);
            if (Math.hypot(tip.x - expected.x, tip.y - expected.y) > panel.arrowTipTolerance + 0.001)
                problems.push(`the arrow misses the edge midpoint of ${panel.current.target}`);
            const horizontal = panel.side === "above" || panel.side === "below";
            const a = inScene(arrow.base0), b = inScene(arrow.base1);
            const reach = horizontal ? tip.y - a.y : tip.x - a.x;
            const base = horizontal ? b.x - a.x : b.y - a.y;
            if (past(Math.abs(reach), panel.arrowReach) || past(Math.abs(base), panel.arrowHalfBase * 2) || past(horizontal ? a.y : a.x, horizontal ? b.y : b.x))
                problems.push("the arrow is the wrong size");
            const edge = panel.side === "above" ? outer.y + outer.height - 0.5 : panel.side === "below" ? outer.y + 0.5 : panel.side === "left" ? outer.x + outer.width - 0.5 : outer.x + 0.5;
            if (past(horizontal ? a.y : a.x, edge) || (reach > 0) !== (panel.side === "above" || panel.side === "left"))
                problems.push(`the arrow does not come from the facing edge for ${panel.current.target}`);
            const offset = horizontal ? (a.x + b.x) / 2 - outer.x - outer.width / 2 : (a.y + b.y) / 2 - outer.y - outer.height / 2;
            if (past(offset, panel.arrowOffset))
                problems.push(`the arrow is displaced from its planned position on the card for ${panel.current.target}`);
            if (Math.abs(offset) > 0.5)
                panel.inspectedArrowClamp = `${panel.current.target} ${panel.side} ${offset}`;
        }
        if (panel.intersects(r, outer))
            problems.push(`the card covers ${panel.current.target}`);
        return [...new Set(problems)].join("; ");
    }

    function place() {
        if (!panel.opened || !Overlay.overlay || !panel.current || panel.settling || panel.inspectionCardHidden)
            return;
        // The dialog holding the control is closing, which shrinks it, or its closing has done what the step asks: the
        // card stays where it is until it fades (ADR-0064).
        const holder = panel.placedStep === panel.step ? panel.placedDialog : null;
        if (holder && (holder.closing || !holder.visible && !panel.heldAtStart && panel.holds(panel.current.check)))
            return;
        const window = Overlay.overlay.Window.window;
        const width = Overlay.overlay.width, height = Overlay.overlay.height;
        const target = panel.stepTarget();
        const item = target && window ? panel.anchorItem(window) : null;
        if (target && !item && panel.revealing)
            return;
        panel.placedTarget = item;
        panel.placedDialog = item ? panel.dialogOwner(panel.popupOf(item)) : null;
        panel.placedStep = panel.step;
        if (item) {
            panel.foundUpTo = Math.max(panel.foundUpTo, panel.step);
            if (!(panel.step in panel.groupsFound))
                panel.groupsFound[panel.step] = panel.groupOf(item);
        }
        const page = panel.current.page;
        const label = target && !item ? panel.pageLabel(window, page) : "";
        // Worked out here and after the search, and given to the card once: its height follows them.
        let needsRoom = item !== null ? panel.lacksRoom(item) : panel.leftOutOfAppBar(window, target);
        const larger = qsTr("Make the window larger to see this.");
        const pageHelp = !target || item ? "" : label && EaGlobals.Vars.appBarCurrentIndex !== panel.pages[page] ? qsTr("Open the %1 page to find this control.").arg(label) : "";
        panel.targetMissing = !!target && !item;
        panel.targetAbsent = panel.targetMissing && pageHelp === "" && !needsRoom && !panel.waiting && panel.isAbsent(window, target);
        panel.hideOutline();

        const geometry = item ? panel.targetGeometry(item) : {
            rect: Qt.rect(width / 2, height / 2, 0, 0),
            element: Qt.rect(width / 2, height / 2, 0, 0),
            frame: null
        };
        const r = geometry.rect, e = geometry.element;
        panel.placedTargetRect = r;
        const popup = item ? panel.popupOf(item) : null;
        const dialogRect = popup ? ItemLocator.visibleRect(popup) : null;
        const gap = panel.arrowReach - 0.5;
        const leftRail = dialogRect ? Math.min(dialogRect.x, r.x - gap) : Infinity;
        const rightRail = dialogRect ? width - Math.max(dialogRect.x + dialogRect.width, r.x + r.width + gap) : Infinity;
        const railWidth = Math.max(leftRail, rightRail) - 1;
        // Wrap in the available space beside a dialog when the rail can hold the header and controls.
        const em = panel.instructionSize;
        const preferredWidth = Math.min(26 * em, width - 2, railWidth >= 12 * em ? railWidth : Infinity);
        const activePage = Object.keys(panel.pages).find(key => panel.pages[key] === EaGlobals.Vars.appBarCurrentIndex);
        const sidebar = ItemLocator.find(window, `workflow.${activePage}.sidebarHost`);
        const view = AppState.mainView as MainView;
        // Charts live in a view beside the workflow content item. Use the view that actually draws on screen.
        const main = view?.shown && view.pageKey === activePage ? view : ItemLocator.find(window, `workflow.${activePage}.mainContent`);
        const sidebarRect = sidebar ? ItemLocator.visibleRect(sidebar) : Qt.rect(0, 0, 0, 0);
        const withinSidebar = e.x >= sidebarRect.x - 1 && e.x + e.width <= sidebarRect.x + sidebarRect.width + 1 && e.y >= sidebarRect.y - 1 && e.y + e.height <= sidebarRect.y + sidebarRect.height + 1;
        const inSidebar = item && sidebarRect.width > 0 && (panel.isWithin(item, sidebar) || withinSidebar);
        let sides = [];
        if (item) {
            if (target.startsWith("appBar.") || target === "assistant.toggle")
                sides = ["below", "right", "left", "above"];
            else if (target.startsWith("mainArea.tab."))
                sides = ["below", "right", "left", "above"];
            else if (target.startsWith("statusBar."))
                sides = ["above", "left", "right", "below"];
            else if (inSidebar)
                sides = ["left", "above", "below", "right"];
            else
                sides = ["right", "left", "below", "above"];
        }
        const controls = [], plots = [];
        panel.placementItems(popup ?? main, plots, controls);
        if (!popup)
            panel.placementItems(sidebar, plots, controls);
        panel.plottedSaid.clear();
        panel.plottedPlots = plots;
        const keepClear = panel.protectedControls(window, item);
        if (item)
            keepClear.push({
                name: target,
                rect: r,
                popup
            });
        // A dialog the step opened lies over the card: beside it, unless it holds the control.
        let hidden = false;
        for (const one of panel.asked) {
            if (one.step !== panel.step || !one.dialog?.visible || one.dialog === panel.placedDialog)
                continue;
            const rect = Qt.rect(one.dialog.x, one.dialog.y, one.dialog.width, one.dialog.height);
            keepClear.push({
                name: "dialog",
                rect,
                yieldsToArrow: false
            });
            hidden = hidden || panel.intersects(r, rect);
        }
        const reach = panel.cardReach(keepClear);
        const tabs = Qt.rect(0, reach.top, width, activePage && activePage !== "home" ? EaStyle.Sizes.tabBarHeight : 0);
        const firm = keepClear.filter(entry => [target, "appBar", "statusBar"].includes(entry.name) || entry.yieldsToArrow === false);
        panel.room = {
            top: reach.top + tabs.height,
            bottom: reach.bottom,
            // A card may lie over the tabs to point at a control, not to stand beside a whole view.
            firm: firm.concat({
                name: "tabs",
                rect: tabs,
                yields: item === null || !panel.framesView(item)
            })
        };
        // Last, in a window narrower than the usual card, one as wide as the window: a long text fits below a view only so.
        const otherWidths = [32, 20, 36, 16].map(size => size * em).concat(width < 28 * em ? [width - em, width - em / 2] : []);
        const heightAt = cardWidth => panel.heightAtWidth(cardWidth, needsRoom ? larger : pageHelp, needsRoom);
        let cardWidth = preferredWidth;
        let position = panel.introducing ? null : panel.choosePlacement(geometry, sides, keepClear, plots, controls, cardWidth, heightAt(cardWidth));
        if (!panel.introducing && panel.draggedStep !== panel.step && (!position || position.covered > 0 || (item && (!position.side || position.tier > 0)))) {
            // Try a taller or shorter card before giving up the fixed arrow. Keep the original font and padding.
            for (const candidateWidth of otherWidths) {
                if (Math.abs(candidateWidth - preferredWidth) < 1)
                    continue;
                const candidate = panel.choosePlacement(geometry, sides, keepClear, plots, controls, candidateWidth, heightAt(candidateWidth));
                if (candidate && panel.betterPlacement(candidate, position)) {
                    position = candidate;
                    cardWidth = candidateWidth;
                    if (candidate.covered === 0 && candidate.side && candidate.tier === 0)
                        break;
                }
            }
        }
        let level = 0;
        if (item && !panel.introducing && panel.draggedStep !== panel.step && (!position?.side || position.covered > 0)) {
            // Better over a toolbar, filter or label this step does not use than away from the target without an arrow.
            // Next the card also lies over other rows of the target's table, or its dialog's empty space, and as a last
            // resort over the other controls its dialog holds or the next step uses, never over what the step reads.
            let nearest = null;
            for (const next of [1, 2, 3]) {
                const firm = keepClear.filter(entry => !panel.yieldsAt(entry, next));
                if (next === 3)
                    firm.push(...panel.listRoom(item));
                const yielding = panel.yieldingRects(keepClear, controls, next);
                for (const candidateWidth of [preferredWidth].concat(otherWidths)) {
                    const candidate = panel.choosePlacement(geometry, sides, firm, plots, yielding, candidateWidth, heightAt(candidateWidth));
                    if (candidate?.side && candidate.covered === 0 && (!nearest || candidate.tier < nearest.tier || (candidate.tier === nearest.tier && candidate.overControls < nearest.overControls))) {
                        nearest = candidate;
                        cardWidth = candidateWidth;
                    }
                }
                if (nearest) {
                    position = nearest;
                    level = next;
                    break;
                }
            }
        }
        // A card that points at its control moves only to a better place, never to another as good.
        const stands = item && !panel.introducing && panel.draggedStep !== panel.step ? panel.standingPlacement(r, keepClear, plots, controls, heightAt) : null;
        if (stands && (!position?.side || position.covered > 0 || stands.level < level || (stands.level === level && panel.coversNoMore(stands, position)))) {
            position = stands;
            cardWidth = panel.placedWidth;
            level = stands.level;
        }
        if (item && position && !panel.keepsClear(Qt.rect(position.x, position.y, cardWidth, heightAt(cardWidth)), Math.max(level, 1)))
            position = null;
        panel.yielded = level > 0;
        panel.yieldedLast = level > 1;
        panel.standing = position?.side && position.covered === 0 ? {
            step: panel.step,
            level,
            tier: position.tier,
            overControls: position.overControls,
            rect: r,
            window: Qt.size(width, height)
        } : null;
        // Beside the target and all the step reads, taken together.
        const data = position ? [] : firm.filter(entry => !["appBar", "statusBar"].includes(entry.name)).map(entry => entry.rect).filter(rect => rect.width > 0 && rect.height > 0);
        const left = Math.min(...data.map(rect => rect.x)), top = Math.min(...data.map(rect => rect.y));
        const all = Qt.rect(left, top, Math.max(...data.map(rect => rect.x + rect.width)) - left, Math.max(...data.map(rect => rect.y + rect.height)) - top);
        let compact = item && !position ? panel.fitBesideTarget(all, width, panel.room.top, reach.bottom, preferredWidth, heightAt) : null;
        if (item && !position && (!compact || !panel.keepsClear(compact, 0))) {
            // No place is clear, as beside a view that fills the page: the card says so and stands over a bar, with the data
            // in sight, or where even that leaves no place, with its target.
            needsRoom = true;
            compact = panel.fitBesideTarget(all, width, 0, height, preferredWidth, heightAt) ?? panel.fitBesideTarget(r, width, 0, height, preferredWidth, heightAt);
        }
        if (compact) {
            position = compact;
            cardWidth = compact.width;
        }
        panel.needsRoom = needsRoom;
        panel.targetHelp = needsRoom ? larger : pageHelp;
        // A text longer than the window scrolls in its card.
        const ends = panel.introducing ? Qt.point(em, height - em) : Qt.point(reach.top, reach.bottom);
        panel.placedHeightLimit = compact?.height ?? ends.y - ends.x;
        panel.anchored = !item || Boolean(position);
        panel.placedWidth = cardWidth;
        panel.placedOrigin = position ? Qt.point(position.x, position.y) : Qt.point(Math.max(0, (width - cardWidth) / 2), Math.max(ends.x, (height - heightAt(cardWidth)) / 2));
        panel.side = position?.covered === 0 && item && e.width > 4 && e.height > 4 && !panel.cardMoved ? position.side : "";
        if (panel.side !== "") {
            panel.arrowAnchor = position.anchor;
            panel.arrowOffset = position.offset;
        }
        if (!item || e.width <= 4 || e.height <= 4)
            return;
        const parent = popup ?? Overlay.overlay;
        if (panel.outlineBox === null)
            panel.outlineBox = outlineComponent.createObject(parent);
        else if (panel.outlineBox.parent !== parent)
            panel.outlineBox.parent = parent;
        const start = Overlay.overlay.mapToItem(parent, r.x, r.y);
        const frame = geometry.frame;
        panel.outlineBox.x = start.x;
        panel.outlineBox.y = start.y;
        panel.outlineBox.width = r.width;
        panel.outlineBox.height = r.height;
        panel.outlineBox.topLeftRadius = frame.topLeft;
        panel.outlineBox.topRightRadius = frame.topRight;
        panel.outlineBox.bottomLeftRadius = frame.bottomLeft;
        panel.outlineBox.bottomRightRadius = frame.bottomRight;
        panel.outlineBox.visible = !panel.covered && !hidden;
    }

    function yieldsAt(entry, level) {
        return level > 0 && entry.yields === true || level > 1 && entry.yieldsLast === true || level > 2 && entry.yieldsToArrow === true;
    }

    // The controls a card does better not to lie over, with those that gave way to it.
    function yieldingRects(keepClear, controls, level) {
        return controls.concat(keepClear.filter(entry => level > 0 && entry.yields || level > 2 && entry.yieldsToArrow).map(entry => entry.rect));
    }

    function coversNoMore(a, b) {
        return a.tier < b.tier || a.tier === b.tier && a.overControls <= b.overControls;
    }

    // Where the card stands now, while it still points at the step's unmoved control and covers no more than it did;
    // else null.
    function standingPlacement(rect, keepClear, plots, controls, heightAt) {
        const was = panel.standing;
        const overlay = Overlay.overlay;
        const same = (a, b) => a.width === b.width && a.height === b.height;
        if (!was || was.step !== panel.step || panel.side === "" || !same(was.window, overlay))
            return null;
        // The fit's controls are as wide as their text, which a fit changes, and stand at the bar's right end: while that
        // edge stands still the card stays, as long as its arrow meets the control.
        const relabelled = was.rect.width !== rect.width && was.rect.y === rect.y && was.rect.height === rect.height && Math.abs(was.rect.x + was.rect.width - rect.x - rect.width) < 0.5;
        const met = panel.arrowAnchor.x > rect.x + panel.arrowReach && panel.arrowAnchor.x < rect.x + rect.width - panel.arrowReach;
        const retitled = panel.current.target.startsWith("statusBar.fit.") && ["above", "below"].includes(panel.side) && relabelled && met;
        if (!retitled && (was.rect.x !== rect.x || was.rect.y !== rect.y || !same(was.rect, rect)))
            return null;
        const width = panel.placedWidth, height = heightAt(width);
        const vertical = panel.side === "above" || panel.side === "below";
        const along = vertical ? panel.arrowAnchor.x - width / 2 - panel.arrowOffset : panel.arrowAnchor.y - height / 2 - panel.arrowOffset;
        const origin = panel.originAtEdge(panel.side, panel.arrowAnchor, along, width, height);
        const outer = Qt.rect(origin.x, origin.y, width, height);
        const reach = panel.cardReach(keepClear);
        if (outer.x < 1 || outer.x + width > overlay.width - 1 || outer.y < reach.top || outer.y + height > reach.bottom)
            return null;
        if (keepClear.some(entry => !panel.yieldsAt(entry, was.level) && panel.intersects(entry.rect, outer)))
            return null;
        const over = panel.yieldingRects(keepClear, controls, was.level);
        const stands = {
            side: panel.side,
            x: origin.x,
            y: origin.y,
            offset: panel.arrowOffset,
            anchor: panel.arrowAnchor,
            covered: 0,
            level: was.level,
            tier: panel.coverTier(outer, over, plots, plots.map(plot => ItemLocator.visibleRect(plot))),
            overControls: over.filter(r => panel.intersects(r, outer)).length
        };
        return panel.coversNoMore(stands, was) ? stands : null;
    }

    function betterPlacement(candidate, current) {
        if (!current)
            return true;
        if (candidate.covered !== current.covered)
            return candidate.covered < current.covered;
        if (Boolean(candidate.side) !== Boolean(current.side))
            return candidate.side !== "";
        return candidate.tier < current.tier;
    }

    // The dialog holding the placed control, and the step it was placed for.
    property var placedDialog: null
    property int placedStep: -1
    property point placedOrigin
    property real arrowOffset: 0
    readonly property bool cardMoved: panel.draggedStep === panel.shownStep && (panel.dragOffset.x !== 0 || panel.dragOffset.y !== 0)
    // Width changes can reflow the instructions after placement. Keep the drawn edge fixed during that reflow.
    readonly property point cardOrigin: {
        const placed = panel.placedOrigin;
        const side = panel.settling ? panel.leavingSide : panel.side;
        if (side !== "") {
            const along = side === "above" || side === "below" ? panel.arrowAnchor.x - panel.width / 2 - panel.arrowOffset : panel.arrowAnchor.y - panel.height / 2 - panel.arrowOffset;
            return panel.originAtEdge(side, panel.arrowAnchor, along, panel.width, panel.height);
        }
        if (!panel.cardMoved || !Overlay.overlay || !panel.room)
            return placed;
        const margin = Math.max(0, Math.min(EaStyle.Sizes.fontPixelSize, (Overlay.overlay.width - panel.width) / 2));
        const x = Math.max(margin, Math.min(Overlay.overlay.width - panel.width - margin, placed.x + panel.dragOffset.x));
        const y = Math.max(panel.room.top, Math.min(panel.room.bottom - panel.height, placed.y + panel.dragOffset.y));
        return panel.keepsClear(Qt.rect(x, y, panel.width, panel.height), 0) ? Qt.point(x, y) : placed;
    }

    objectName: "tutorial"
    // A popup keeps the presses inside it from what lies beneath, also undrawn: without its control the card stands
    // outside the window.
    x: panel.targetAbsent ? -panel.width - 1 : panel.cardOrigin.x
    y: panel.cardOrigin.y
    // The card stays above menus and below modal dialogs, and gives way to a dialog that covers its control.
    z: panel.uncovered > 0 ? 1000 : -1
    // A dialog the step did not ask for, opened over its control: the card and the outline go until it is closed, and
    // the status bar keeps the step. A control in that dialog keeps its card. Asked for are those a pressed control, of
    // this step or the next, or Next itself opened within the press, as long as that step lasts.
    property var asked: []
    // The step at which the online database was opened last.
    property int onlineOpenedAt: -1
    // Opened within the event being handled, whose click may still be told (onClicked).
    property var openingDialogs: []
    function ask(step) {
        panel.asked = panel.asked.concat(panel.openingDialogs.map(dialog => ({
                    dialog,
                    step
                })));
    }
    function forgetOpening() {
        panel.openingDialogs = [];
    }
    readonly property bool covered: panel.opened && panel.current !== null && !panel.settling && !panel.introducing && panel.stepTarget() !== "" && AppState.openDialogs.some(dialog => dialog && dialog.visible && !panel.asked.some(one => one.dialog === dialog && one.step === panel.step) && panel.covers(dialog))
    property real uncovered: panel.covered ? 0 : 1
    Behavior on uncovered {
        NumberAnimation {
            duration: 150
        }
    }
    onCoveredChanged: panel.covered ? panel.hideOutline() : Qt.callLater(panel.place)
    function covers(dialog) {
        if (panel.placedTarget === null)
            return panel.targetMissing;
        const holder = panel.popupOf(panel.placedTarget);
        return (holder === null || panel.dialogOwner(holder) !== dialog) && panel.intersects(panel.placedTargetRect, Qt.rect(dialog.x, dialog.y, dialog.width, dialog.height));
    }
    // The step's own action opens a dialog at once: its control clicked, or Next doing it.
    Connections {
        target: panel.revealed
        ignoreUnknownSignals: true
        function onClicked() {
            panel.ask(panel.step);
        }
        function onTriggered() {
            panel.ask(panel.step);
        }
    }
    // The next step's control, used while this step still explains.
    property Item followingControl: null
    Connections {
        target: panel.followingControl
        ignoreUnknownSignals: true
        function onClicked() {
            panel.followingUsed = true;
            panel.ask(panel.step + 1);
        }
        function onActivated() {
            panel.followingUsed = true;
        }
        function onTextEdited() {
            panel.followingUsed = true;
        }
        function onAccepted() {
            panel.followingUsed = true;
        }
    }
    Connections {
        target: AppState
        function onOpenDialogsChanged() {
            const dialog = AppState.openDialogs[AppState.openDialogs.length - 1];
            panel.asked = panel.asked.filter(one => one.dialog && one.dialog !== dialog && one.dialog.visible);
            panel.openingDialogs = panel.openingDialogs.concat([dialog]);
            if (dialog.objectName === "onlineLoad")
                panel.onlineOpenedAt = panel.step;
            Qt.callLater(panel.forgetOpening);
        }
    }
    // Inspect the page after the step's setup and again after the card is placed.
    property bool inspectLayout: false
    property bool inspectionCardHidden: false
    // Fades out with the last step and in with the next one, in its settled place; the page behind changes only once
    // nothing of the card is left (show).
    property real fade: 1
    readonly property bool fadingIn: fadeIn.running
    onInspectionCardHiddenChanged: {
        if (!inspectionCardHidden)
            panel.place();
    }
    // `fade` is read always: Qt gives a closed card its last opacity back, which the next one's first fade (0) undoes.
    opacity: fade * uncovered * (anchored && !targetAbsent && !starting && !inspectionCardHidden && !panel.intersects(panel.placedTargetRect, Qt.rect(x, y, width, height)) ? 1 : 0)
    // Without its control the card takes no input either.
    enabled: !targetAbsent
    // In the window's coordinates, as the control's rectangle is.
    parent: Overlay.overlay
    // The introduction dims the page as a dialog does and keeps it from input until Start or Close; the steps leave
    // the page usable.
    modal: introducing
    dim: introducing
    closePolicy: Popup.NoAutoClose
    // The style's own fades would show the card before it has its place, and leave it half seen for the next tutorial:
    // `fade` alone decides.
    enter: null
    exit: Transition {
        NumberAnimation {
            target: panel
            property: "fade"
            to: 0
            duration: 150
        }
    }
    onAboutToHide: {
        // The user's project is back already, while the card still fades.
        panel.endWaits();
        fadeOut.stop();
        fadeIn.stop();
    }
    width: panel.placedWidth || EaStyle.Sizes.fontPixelSize * 26
    padding: EaStyle.Sizes.fontPixelSize
    // Measure the top padding from the heading's ink.
    topPadding: Math.max(0, padding - headingInk.inkTop)

    // The dialogs' dimmed background (EaElements.Dialog).
    T.Overlay.modal: Rectangle {
        color: EaStyle.Colors.dialogOutsideBackground

        Behavior on opacity {
            NumberAnimation {
                duration: 150
            }
        }
    }

    // Reading the scene rectangle in ItemLocator cannot subscribe to QML geometry. Watch the visible item's
    // ancestors too, so a list scroll, a splitter or popup layout updates the outline before the next timer tick.
    readonly property string targetLayout: {
        if (!panel.placedTarget)
            return "";
        const geometry = [];
        for (let item = panel.visualTarget(panel.placedTarget); item; item = item.parent)
            geometry.push(item.x, item.y, item.width, item.height, item.scale, item.rotation, item.clip);
        return geometry.join(",");
    }

    function followTarget() {
        if (!panel.opened || panel.settling || !panel.placedTarget)
            return;
        const placed = panel.placedTargetRect;
        const live = panel.targetGeometry(panel.placedTarget).rect;
        if (live.x !== placed.x || live.y !== placed.y || live.width !== placed.width || live.height !== placed.height)
            panel.place();
    }

    onTargetLayoutChanged: Qt.callLater(panel.followTarget)

    Connections {
        target: Overlay.overlay ? Overlay.overlay.Window.window : null
        enabled: panel.opened && !panel.settling && panel.placedTarget !== null

        function onAfterAnimating() {
            panel.followTarget();
        }
    }

    onOpened: Qt.callLater(panel.reveal)
    onHeightChanged: Qt.callLater(panel.place)
    onWidthChanged: Qt.callLater(panel.place)
    onStepChanged: {
        // Nothing seen changes here: the card of the step left is still there (arrive).
        ++panel.projectChooserVisit;
        panel.afterStaging = null;
        if (panel.opened && !panel.settling)
            panel.leavingWait = panel.waitText;
        panel.clearWait();
        // A retry belongs to the step that asked for it. Completion can advance while a retry is still queued.
        panel.endWaits();
    }
    // What Next has put off, its action, its fit or its download, goes with the step it was for.
    function endWaits() {
        readyAgain.stop();
        readyAgain.tries = 0;
        panel.endFitAsk();
        panel.download = null;
    }

    // A window closed during a tutorial does not leave one running for the next window.
    Component.onDestruction: {
        if (panel.outlineBox !== null)
            panel.outlineBox.destroy();
        if (panel.tutorial !== null) {
            AppState.tutorialRunning = false;
            AppState.tutorialFields = [];
        }
    }
    onClosed: {
        panel.leavingWait = "";
        panel.leaving = false;
        panel.settling = false;
        panel.closesFreeMenu = false;
        panel.asked = [];
        panel.followingControl = null;
        fadeOut.stop();
        fadeIn.stop();
        panel.fade = 1;
        panel.anchored = false;
        panel.closeRevealedToolbar();
        panel.retireFilesPicker();
        ++panel.run;
        Session.cancelTutorialFiles();
        panel.afterStaging = null;
        panel.stagedFolder = "";
        panel.projectSaveFolder = "";
        panel.savedProjects = ({});
        panel.savedInstruments = ({});
        panel.clearWait();
        panel.savingRequest = 0;
        panel.hideOutline();
        panel.tutorial = null;
        panel.temporary = false;
        panel.introducing = false;
        panel.starting = false;
        AppState.tutorialRunning = false;
    }
    // A replacement or a quit ended the tutorial and brought the user's project back.
    Connections {
        target: AppState
        function onTutorialEnded() {
            panel.close();
        }
        function onOnlineEntryLoaded(kind, id) {
            panel.loadedEntries = panel.loadedEntries.concat([`${kind}:${id}`]);
        }
    }
    // An instrument file the shown experiment wrote, for a step exporting it (or the one before) by its name.
    Connections {
        target: Session.project ? Session.project.currentExperiment : null
        function onInstrumentExported(path) {
            if (!panel.opened || !panel.current)
                return;
            const file = path.slice(path.lastIndexOf("/") + 1);
            const suffix = file.slice(file.lastIndexOf("."));
            const clauses = panel.checkClauses(panel.current.check).concat(panel.checkClauses(panel.steps[panel.step + 1]?.check));
            // The browser names the download after the experiment, so there any export the step asks for in that
            // format counts; elsewhere the user typed the name the step gives.
            const wanted = clauses.filter(clause => clause.startsWith("instrument-exported:")).map(clause => clause.slice(clause.indexOf(":") + 1)).find(name => name === file || (WebFiles.available && name.endsWith(suffix)));
            if (wanted !== undefined)
                panel.savedInstruments = Object.assign({}, panel.savedInstruments, {
                    [wanted]: {
                        path: path
                    }
                });
        }
    }
    // The example a tutorial starts from has opened aside, or not; the files a step needs have arrived, or not.
    Connections {
        target: Session
        function onLocalProjectSaved(path) {
            if (!panel.opened || !panel.current)
                return;
            const name = path.slice(path.lastIndexOf("/") + 1);
            const check = "saved-as:" + name;
            if (panel.checkClauses(panel.current.check).includes(check) || panel.checkClauses(panel.steps[panel.step + 1]?.check).includes(check)) {
                panel.savedProjects = Object.assign({}, panel.savedProjects, {
                    [name]: {
                        path: path,
                        generation: Session.projectGeneration(),
                        instruments: Session.savedInstrumentTerms(path)
                    }
                });
            }
        }
        function onWebProjectSaved(name, fingerprint, generation) {
            if (!panel.opened || !panel.current || !fingerprint || Session.projectGeneration() !== generation)
                return;
            const checks = panel.checkClauses(panel.current.check).concat(panel.checkClauses(panel.steps[panel.step + 1]?.check));
            const candidates = name.endsWith(".zip") ? [name, name.slice(0, -4)] : [name];
            const chosen = candidates.find(candidate => checks.includes("saved-as:" + candidate));
            if (chosen) {
                panel.savedProjects = Object.assign({}, panel.savedProjects, {
                    [chosen]: {
                        name: name,
                        fingerprint: fingerprint,
                        generation: generation,
                        instruments: Session.webSavedInstrumentTerms()
                    }
                });
            }
        }
        // The files chooser belongs to the project it was opened over: it goes before another one shows.
        function onProjectReplacing() {
            panel.retireFilesPicker();
        }
        function onProjectAboutToChange() {
            panel.retireFilesPicker();
        }
        function onProjectChanged() {
            panel.retireFilesPicker();
        }
        function onExampleOpenFinished(exampleId, opened) {
            const chosen = panel.pendingStart;
            if (chosen === null)
                return;
            panel.pendingStart = null;
            if (opened && Session.hasProjectSetAside) {
                panel.begin(chosen, true);
            } else {
                RunLog.note(`tutorial not started: ${chosen.id}, its example did not open`);
                panel.close();
            }
        }
        // Each reply is matched to the request that asked for it (its number): a late reply to an earlier staging, or to
        // a save of the files, neither publishes a folder nor consumes or clears the action waiting now.
        function onTutorialFilesStaged(request, folder) {
            const waiting = panel.afterStaging;
            if (waiting === null || waiting.request !== request) {
                RunLog.note("tutorial files arrived for an earlier request; nothing done with them");
                return;
            }
            panel.afterStaging = null;
            if (!panel.opened || panel.current === null || waiting.run !== panel.run || waiting.step !== panel.step || waiting.project !== Session.project) {
                RunLog.note("tutorial files arrived after the tutorial moved on; nothing done with them");
                return;
            }
            if (waiting.savingProject)
                panel.projectSaveFolder = folder.toString();
            else
                panel.stagedFolder = folder.toString();
            panel.perform(waiting.check);
        }
        function onTutorialFilesSaved(request) {
            if (request === panel.savingRequest) {
                panel.savingRequest = 0;
                panel.filesSaved = true;
            }
        }
        function onTutorialFilesFailed(request, message) {
            const waiting = panel.afterStaging;
            if (waiting !== null && waiting.request === request) {
                panel.afterStaging = null;
                if (panel.asksStill(waiting)) {
                    panel.filesFailure = message;
                    panel.showWait();
                }
            }
            if (request === panel.savingRequest) {
                panel.savingRequest = 0;
                if (panel.asksStill(panel.savingFor)) {
                    panel.saveFailure = message;
                    panel.showWait();
                }
            }
            RunLog.note(`tutorial files not available: ${message}`);
        }
        // The online sources changed while files were on their way: what waited asks for them again.
        function onTutorialFilesOutdated() {
            const waiting = panel.afterStaging;
            panel.afterStaging = null;
            if (panel.opened && panel.savingRequest !== 0) {
                const asked = panel.savingFor;
                panel.saveFiles(panel.savingFolder);
                panel.savingFor = asked;
            }
            if (waiting !== null && panel.opened && waiting.run === panel.run && waiting.step === panel.step && waiting.project === Session.project)
                panel.perform(waiting.check);
        }
    }

    // A fit of the tutorial's project finished: counted once it has stopped and has its outcome, which a project's
    // first fit gets only after it has stopped.
    property bool fitRunning: false
    // A fit counts once it has succeeded: one that failed, was stopped or ran out of iterations is no stage done, and
    // the step asks for the fit again. Every fit of the tutorials ends in success, the unconstrained
    // B_iso one with its large uncertainties included.
    function countFit() {
        const fit = Session.project ? Session.project.fit : null;
        if (panel.fitRunning && fit !== null && !fit.running && fit.outcome !== "") {
            panel.fitRunning = false;
            RunLog.note(`tutorial fit ended: ${fit.outcome}`);
            if (fit.outcome === "success") {
                ++panel.fitsDone;
                // Begun on an earlier step: not what this one waits for.
                if (panel.fitBegunStep !== panel.step && !(panel.current?.check && panel.fitBegunStep === panel.step - 1))
                    ++panel.fitsAtStep;
            } else if (fit.outcome === "stopped")
                ++panel.fitsStopped;
        }
    }
    Connections {
        target: Session.project ? Session.project.fit : null
        enabled: panel.tutorial !== null
        function onRunningChanged() {
            if (Session.project.fit.running) {
                panel.fitRunning = true;
                panel.fitBegunStep = panel.leaving ? panel.shownStep : panel.step;
                panel.endFitAsk();
                panel.fitRefusal = "";
            }
            panel.countFit();
        }
        // A fit waiting for its data starts by itself. Once the wait is over it runs, is refused or was stopped.
        function onWaitingForDataChanged() {
            if (Session.project.fit.waitingForData)
                fitAgain.stop();
            else
                Qt.callLater(panel.endFitAsk);
        }
        // A question before the fit: the answer is the user's, so the fit is not asked for again.
        function onPatternOutputAsked() {
            panel.endFitAsk();
        }
        // What refused the fit is mended.
        function onAvailableChanged() {
            if (Session.project.fit.available)
                panel.fitRefusal = "";
        }
        function onUserFitLockedChanged() {
            if (!Session.project.fit.userFitLocked)
                panel.fitRefusal = "";
        }
        function onOutcomeChanged() {
            panel.countFit();
        }
    }
    Connections {
        target: Session.project
        enabled: panel.tutorial !== null
        function onOneWayAsked() {
            panel.endFitAsk();
        }
    }
    // The background points were estimated: the list replaced or its points moved.
    Connections {
        target: Session.project && Session.project.currentExperiment ? Session.project.currentExperiment.background : null
        enabled: panel.tutorial !== null
        function onModelReset() {
            ++panel.backgroundEstimates;
        }
        function onRowsInserted() {
            ++panel.backgroundEstimates;
        }
    }
    // The window resized: the control may have moved.
    Connections {
        target: Overlay.overlay
        function onWidthChanged() {
            Qt.callLater(panel.place);
        }
        function onHeightChanged() {
            Qt.callLater(panel.place);
        }
    }
    // The reveal again, while the step's page is still being built.
    // A download step's Next, as the user does it: open Load ▾ From web…, search the entry's id, load the first result.
    // Each stage waits for the window or the search; a step or run left behind ends it.
    Timer {
        id: downloading

        property int tries: 0

        interval: 250
        repeat: true
        onTriggered: {
            const job = panel.download;
            if (job === null || job.run !== panel.run || job.step !== panel.step || ++tries > 240) {
                if (job !== null && tries > 240)
                    RunLog.note(`tutorial download ${job.kind} ${job.entry}: gave up at stage ${job.stage}`);
                stop();
                tries = 0;
                return;
            }
            // A step that asks for part of the load stops where its part ends, or where the user has done it meanwhile.
            const done = job.until !== undefined && (panel.replaceQuestion() !== null || panel.holds(panel.current.check));
            if (done || job.stage >= (job.until ?? 4)) {
                stop();
                tries = 0;
                return;
            }
            const dialog = panel.onlineDialog();
            if (job.stage === 0) {
                // The page, then its Load ▾ menu once the page has built it and it can load.
                AppState.open(panel.pages[job.kind === "structure" ? "structure" : "experiment"]);
                const load = panel.menuButton(panel.webEntries[job.kind]);
                panel.unfold(load);
                if (load !== null && load.enabled && ItemLocator.shown(load)) {
                    panel.press(load);
                    RunLog.note(`tutorial download ${job.kind} ${job.entry}: Load menu opened`);
                    job.stage = 1;
                    job.since = tries;
                }
            } else if (job.stage === 1) {
                // Its From web… entry, once the menu has opened; the menu again if it did not.
                const entry = panel.locate(panel.webEntries[job.kind]) as T.AbstractButton;
                if (entry !== null && entry.visible && entry.enabled) {
                    entry.click();
                    RunLog.note(`tutorial download ${job.kind} ${job.entry}: From web chosen`);
                    job.stage = 2;
                } else if (!entry?.visible && tries - job.since > 8) {
                    job.stage = 0;
                }
            } else if (job.stage === 2 && dialog !== null) {
                // EasyDiffraction's collection, as the user picks it in Source, then its ID field once it is offered.
                const search = dialog.search;
                if (search.sourceId !== "easydiffraction" && search.sources.indexOfKey("easydiffraction") >= 0) {
                    search.sourceId = "easydiffraction";
                    dialog.recall();
                    search.prepare();
                    return;
                }
                let offered = false;
                for (let row = 0; row < search.fields.count; ++row)
                    offered = offered || search.fields.keyAt(row) === "id";
                if (search.sourceId === "easydiffraction" && offered && !search.busy) {
                    dialog.values = {
                        id: job.entry
                    };
                    dialog.runSearch();
                    RunLog.note(`tutorial download ${job.kind} ${job.entry}: searching`);
                    job.stage = 3;
                }
            } else if (job.stage === 3 && dialog !== null && !dialog.search.busy && dialog.search.results.count > 0) {
                // The first result, loaded as a click on its row loads it.
                RunLog.note(`tutorial download ${job.kind} ${job.entry}: loading the first of ${dialog.search.results.count} result(s)`);
                dialog.loadRow(0);
                job.stage = 4;
            } else if (job.stage === 4 && dialog === null) {
                stop();
                tries = 0;
            }
        }
    }
    Timer {
        id: revealLater

        interval: 250
        onTriggered: panel.reveal()
    }
    // Next asked again once the project takes edits: up to ten seconds.
    Timer {
        id: readyAgain

        property int tries: 0

        interval: 250
        onTriggered: panel.next()
    }
    // Next's fit, asked again while the project recalculates: up to a minute, while the step still wants it.
    Timer {
        id: fitAgain

        property int tries: 0

        interval: 250
        repeat: true
        onTriggered: {
            const fit = Session.project ? Session.project.fit : null;
            if (fit === null || fit.running || ++tries > 240 || !panel.current || !["fitted", "fit-done"].includes(panel.current.check) || panel.fitsDone > panel.fitsAtStep) {
                panel.endFitAsk();
                return;
            }
            if (Session.project.readyForEdit())
                fit.start();
        }
    }
    // Counts drawn frames, so a slow one (a fit has just ended) shortens nothing: about 150 ms at 60 frames a second.
    FrameAnimation {
        id: fadeOut

        // Frames drawn since the card was gone.
        property int empty: 0
        function leave() {
            fadeIn.stop();
            // Nothing to fade where no card shows, as before the first step.
            if (!panel.opened || panel.opacity === 0 || panel.uncovered < 1)
                panel.fade = 0;
            empty = 0;
            reset();
            restart();
        }
        onTriggered: {
            if (panel.fade > 0) {
                if (currentFrame > 1)
                    panel.fade = Math.max(0, panel.fade - Math.min(frameTime, 0.03) / 0.15);
            } else if (++empty > 1) {
                stop();
                if (panel.leaving)
                    panel.arrive();
                panel.change();
            }
        }
    }
    // The new step's card works from its first frame on: nothing waits for the end of this.
    FrameAnimation {
        id: fadeIn

        onTriggered: {
            if (currentFrame > 1)
                panel.fade = Math.min(1, panel.fade + Math.min(frameTime, 0.03) / 0.15);
            if (panel.fade === 1)
                stop();
        }
    }
    // Watches the step's control until it stays put: five readings in the same place, 0.4 s, with two new frames drawn
    // meanwhile, so a control that moves by jumps or on a slow computer counts as moving. It waits three seconds for a
    // control that is not there and six in all, however often the control goes and comes back.
    FrameAnimation {
        id: drawn

        // A count of its own: currentFrame still holds the last card's count at the first reading and starts again after it.
        property int frames: 0

        running: settled.running
        onTriggered: ++frames
    }
    Timer {
        id: settled

        property real since: 0
        property string last: ""
        // Readings in that place, and the frame of the first.
        property int same: 0
        property int frame: 0

        interval: 100
        repeat: true
        triggeredOnStart: true
        onTriggered: {
            if (!panel.opened || !panel.current) {
                stop();
                return;
            }
            if (panel.stepTarget()) {
                panel.openControl();
                panel.revealControl();
            }
            const now = panel.placeOf(panel.revealed);
            const missing = now === "none" && panel.stepTarget(), elapsed = Date.now() - since;
            if (now !== last) {
                last = now;
                same = 0;
                frame = drawn.frames;
            }
            const rests = ++same > 4 && drawn.frames - frame > 1;
            if ((!rests || missing) && elapsed < (missing ? 3000 : 6000))
                return;
            stop();
            panel.toOpen = false;
            panel.tabToOpen = false;
            if (panel.shownStep !== panel.step && panel.tutorial !== null)
                RunLog.note(`tutorial ${panel.tutorial.id}: step ${panel.step + 1 - panel.firstStep} of ${panel.stepCount}`);
            panel.shownStep = panel.step;
            panel.leavingWait = "";
            panel.rowPlace = last;
            panel.noteRow();
            // What came true while the cards changed, by the step's own setup or a late end, waits for Next.
            if (!panel.doneAhead && !panel.unread)
                panel.heldAtStart = panel.current.check ? panel.holds(panel.current.check) : false;
            panel.settling = false;
            // What the step's own setup made true (its page, a group it unfolded) the user has not done.
            const following = panel.steps[panel.step + 1];
            if (following && (!panel.current.check || /(^|;)\s*(page|open|shown):/.test(following.check ?? ""))) {
                panel.followingHeld = true;
                panel.readFollowing(following);
            }
            panel.place();
            fadeIn.reset();
            fadeIn.restart();
        }
    }
    // The step's control can appear, move or scroll away after the step shows: after a page change has slid it into
    // place, once the user has done what the step asks, or when a list scrolls. The callout follows it.
    Timer {
        interval: 250
        repeat: true
        running: panel.opened
        onTriggered: {
            if (!panel.leaving)
                panel.followingControl = panel.locate(panel.steps[panel.step + 1]?.target ?? "", false);
            panel.advanceWhenDone();
            panel.updateWait();
            // A page opened for the first time can still be building when the step's reveal ends: its folded group is
            // opened once the control exists, until it has been found.
            if ((panel.revealed === null || panel.tableOf(panel.revealed) !== null) && !panel.rowBrought && !panel.revealing && !panel.settling && panel.stepTarget()) {
                // The time is looked at first: once it is up, the table is not scrolled again.
                if (panel.rowSince > 0 && Date.now() - panel.rowSince > 10000) {
                    panel.rowBrought = true;
                } else {
                    panel.revealControl();
                    panel.noteRow();
                }
            }
            panel.place();
        }
    }

    // Where to save the tutorial's files. A chooser is made for each showing and goes with it, and only the showing
    // still current, in the tutorial run and over the project it was opened for, remembers the folder and saves: a
    // platform can deliver an answer after close(), and Session.cancelTutorialFiles ends only requests already made.
    // `filesPicker`: the current showing, `{picker, run, project, generation}`, or null.
    property var filesPicker: null
    function openFilesPicker() {
        panel.retireFilesPicker();
        const picker = filesPickerComponent.createObject(panel.contentItem) as FolderDialog;
        const showing = {
            picker: picker,
            run: panel.run,
            project: Session.project,
            generation: Session.projectGeneration()
        };
        // Each handler names its own showing.
        picker.accepted.connect(() => panel.answerFilesPicker(showing, true));
        picker.rejected.connect(() => panel.answerFilesPicker(showing, false));
        panel.filesPicker = showing;
        picker.open();
    }
    function answerFilesPicker(showing, accepted) {
        if (showing !== panel.filesPicker)
            return;
        panel.filesPicker = null;
        const folder = showing.picker.selectedFolder;
        showing.picker.destroy();
        if (!accepted || !panel.opened || panel.tutorial === null || showing.run !== panel.run || showing.project !== Session.project || showing.generation !== Session.projectGeneration())
            return;
        DialogFolders.remember("tutorialFiles", folder);
        panel.saveFiles(folder);
    }
    // The chooser stops being current before close(), which emits its answer at once.
    function retireFilesPicker() {
        const showing = panel.filesPicker;
        if (showing === null)
            return;
        panel.filesPicker = null;
        showing.picker.close();
        showing.picker.destroy();
    }
    Component {
        id: filesPickerComponent

        FolderDialog {
            objectName: "tutorial.filesPicker"

            title: qsTr("Save the tutorial files to")
            currentFolder: DialogFolders.folder("tutorialFiles", "")
        }
    }

    // The target outline belongs to the window overlay or to the dialog that contains the target.
    property Item outlineBox: null
    Component {
        id: outlineComponent

        Rectangle {
            id: outline

            visible: false
            z: 1000
            color: "transparent"
            border.width: panel.frameLine
            border.color: AppColors.calloutBorder
            // It goes and comes with the card.
            property real beat: 1
            opacity: beat * panel.fade

            function pulse() {
                pulseOpacity.restart();
            }
            function endPulse() {
                pulseOpacity.stop();
                outline.beat = 1;
            }
            SequentialAnimation {
                id: pulseOpacity
                NumberAnimation {
                    target: outline
                    property: "beat"
                    from: 1
                    to: 0.45
                    duration: 110
                }
                NumberAnimation {
                    target: outline
                    property: "beat"
                    to: 1
                    duration: 180
                }
            }
        }
    }
    function hideOutline() {
        if (panel.outlineBox !== null)
            panel.outlineBox.visible = false;
    }

    // The callout and its pointer as one outline, one fill and one border, drawn by the curve renderer: no seam where
    // the pointer meets the box and smooth edges at any scale (the owner, 2026-11-02).
    background: Item {
        Shape {
            id: cardShape

            anchors.fill: parent
            // Drawn only while the callout shows: the curve renderer re-tessellates the outline on every change it
            // sees, which cost a closed tutorial a large share of every slider step.
            visible: panel.opened
            preferredRendererType: Shape.CurveRenderer

            ShapePath {
                fillColor: panel.fill
                strokeColor: panel.edge
                strokeWidth: 1

                PathSvg {
                    id: cardSvg

                    path: panel.opened ? panel.outline(pointer.parent.width, pointer.parent.height) : ""
                }
            }
        }
        Item {
            id: pointer

            objectName: "tutorial.pointer"
            visible: ["right", "left", "below", "above"].includes(panel.side) && panel.outlineBox !== null && panel.outlineBox.visible
            readonly property bool vertical: panel.side === "above" || panel.side === "below"
            readonly property real edgeX: panel.side === "left" ? parent.width - 0.5 : 0.5
            readonly property real edgeY: panel.side === "above" ? parent.height - 0.5 : 0.5
            readonly property point tip: panel.arrowTip(parent.width, parent.height)
            x: vertical ? tip.x - panel.arrowHalfBase : Math.min(edgeX, tip.x)
            y: vertical ? Math.min(edgeY, tip.y) : tip.y - panel.arrowHalfBase
            width: vertical ? 2 * panel.arrowHalfBase : Math.abs(edgeX - tip.x)
            height: vertical ? Math.abs(edgeY - tip.y) : 2 * panel.arrowHalfBase
        }
    }

    Text {
        id: wrapMeasure
        visible: false
        wrapMode: Text.WordWrap
    }

    contentItem: Flickable {
        id: cardScroll
        implicitHeight: Math.min(cardBody.implicitHeight, Math.max(0, panel.placedHeightLimit - panel.topPadding - panel.bottomPadding))
        contentHeight: cardBody.height
        interactive: contentHeight > height
        boundsBehavior: Flickable.StopAtBounds
        clip: interactive
        // In the card's padding, and drawn for as long as the text is longer than the card.
        ScrollBar.vertical: EaElements.ScrollBar {
            objectName: "tutorial.scrollBar"
            parent: cardScroll.parent
            anchors.top: cardScroll.top
            anchors.bottom: cardScroll.bottom
            anchors.left: cardScroll.right
            policy: cardScroll.interactive ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        }
    }

    readonly property Column cardBody: Column {
        parent: cardScroll.contentItem
        width: panel.availableWidth
        spacing: panel.bodySpacing(panel.needsRoom)

        // The step's title, and Step N of M at the right of the same line.
        Item {
            id: headingInk

            // How far below the line's top the letters of either label begin.
            readonly property real inkTop: Math.max(0, Math.min(titleLine.ascent + titleInk.tightBoundingRect.y, progressLine.ascent + progressInk.tightBoundingRect.y))

            width: parent.width
            height: Math.max(title.implicitHeight, progress.implicitHeight)

            EaElements.Label {
                id: title

                objectName: "tutorial.title"
                x: grip.visible ? grip.width + EaStyle.Sizes.fontPixelSize * 0.5 : 0
                width: parent.width - x - progress.implicitWidth - EaStyle.Sizes.fontPixelSize
                // Keep the full title readable when the card needs to fit between protected controls.
                elide: Text.ElideNone
                wrapMode: Text.Wrap
                // A small muted header shared with Step N of M; the instruction below is the card's main text.
                font.pixelSize: panel.headerSize
                color: panel.progressColor
                // The step's own title (the owner, 2026-11-02); the tutorial's name is in its first step and the strip.
                // Plain, as an elided line must be: a title's emphasis markers are dropped, never shown.
                text: panel.plain(panel.shown && panel.shown.title !== "" ? panel.shown.title : panel.tutorial ? panel.tutorial.title : "")
            }
            EaElements.Label {
                id: grip
                objectName: "tutorial.grip"
                anchors.verticalCenter: parent.verticalCenter
                visible: !panel.introShown
                font.family: EaStyle.Fonts.iconsFamily
                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                color: panel.progressColor
                text: "grip-vertical"
                Accessible.name: qsTr("Drag tutorial card")
                EaElements.ToolTip {
                    text: qsTr("Drag to move")
                    requested: gripArea.containsMouse && !gripArea.pressed
                }
                MouseArea {
                    id: gripArea

                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                    property point origin
                    property point offset
                    onPressed: mouse => {
                        origin = mapToItem(Overlay.overlay, mouse.x, mouse.y);
                        offset = panel.dragOffset;
                        panel.draggedStep = panel.shownStep;
                    }
                    onPositionChanged: mouse => {
                        if (!pressed)
                            return;
                        const at = mapToItem(Overlay.overlay, mouse.x, mouse.y);
                        panel.dragOffset = Qt.point(offset.x + at.x - origin.x, offset.y + at.y - origin.y);
                        panel.place();
                    }
                    onReleased: {
                        if (panel.side === "" && panel.outlineBox?.visible && (panel.dragOffset.x !== 0 || panel.dragOffset.y !== 0))
                            panel.outlineBox.pulse();
                    }
                }
            }
            FontMetrics {
                id: titleLine
                font: title.font
            }
            TextMetrics {
                id: titleInk
                font: title.font
                text: title.text
            }
            FontMetrics {
                id: progressLine
                font: progress.font
            }
            TextMetrics {
                id: progressInk
                font: progress.font
                text: progress.text
            }
            EaElements.Label {
                id: progress

                objectName: "tutorial.progress"
                anchors.right: parent.right
                font.pixelSize: panel.headerSize
                color: panel.progressColor
                text: panel.progressText
            }
        }
        // A thin line between the header and the instruction.
        Rectangle {
            objectName: "tutorial.rule"
            width: parent.width
            height: 1
            color: AppColors.calloutBorder
        }
        // Before the instruction, so that it is in sight in a card too low for its text.
        EaElements.Label {
            id: helpLabel
            objectName: "tutorial.targetHelp"
            visible: panel.targetHelp !== ""
            width: parent.width
            wrapMode: Text.WordWrap
            text: panel.targetHelp
        }
        EaElements.Label {
            id: instruction
            objectName: "tutorial.text"
            width: parent.width
            font.pixelSize: panel.instructionSize
            wrapMode: Text.Wrap
            // The steps are written in Markdown: bold controls, italics and code show as such.
            textFormat: Text.MarkdownText
            text: panel.shown ? panel.shown.text : ""
        }
        // Why Next stayed here, until the step changes: an icon and the reason in the card's own text colour.
        Row {
            id: waitRow
            objectName: "tutorial.waiting"
            visible: panel.waiting || panel.leavingWait !== ""
            width: parent.width
            spacing: EaStyle.Sizes.fontPixelSize * 0.5
            EaElements.Label {
                font.family: EaStyle.Fonts.iconsFamily
                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                text: "hand-point-right"
            }
            EaElements.Label {
                id: waitLabel
                width: parent.width - x
                wrapMode: Text.WordWrap
                text: panel.leavingWait !== "" ? panel.leavingWait : panel.waitText
            }
        }
        // The tutorial's own files, for a step that works with them.
        IconLink {
            objectName: "tutorial.saveFiles"
            visible: Boolean(panel.shown?.files)
            fontIcon: "ed:download"
            text: qsTr("Save tutorial files")
            onClicked: WebFiles.available ? panel.saveFiles("") : panel.openFilesPicker()
        }
        // The last step's two ways on, each in one short sentence; the buttons name no project (the owner, 2026-11-10).
        EaElements.Label {
            id: endLabel
            objectName: "tutorial.end"
            visible: panel.shownAtEnd && panel.offersKeep
            width: parent.width
            wrapMode: Text.WordWrap
            text: {
                const back = Session.projectSetAsideName !== "" ? qsTr("Click the cross to close the tutorial and its project and return to yours.") : qsTr("Click the cross to close the tutorial and its project without saving.");
                const keep = qsTr("Click the check mark to keep working in this project, unsaved.");
                const unsaved = Session.projectSetAsideModified ? " " + qsTr("Keeping it closes %1 without saving its changes.").arg(Session.projectSetAsideName) : "";
                return `${back} ${keep}${unsaved}`;
            }
        }
        // The actions at the bottom right: Stop, Back and Next as the status bar's strip has them (TutorialControls), Next
        // off on the last step, where the end choices stand in for Stop. The arrow keys
        // step back and on and Escape stops, while no text field, list or other control that takes those keys has the
        // focus. On the introduction the same row closes (Stop) and starts (Next); Escape closes it whatever has the
        // focus, as the page beneath takes no keys then.
        Item {
            id: controls

            readonly property Item focused: Window.activeFocusItem
            readonly property bool keysFree: focused === null || (focused.cursorPosition === undefined && focused.currentIndex === undefined && focused.value === undefined)
            width: parent.width
            height: calloutControls.height

            Shortcut {
                sequence: "Left"
                enabled: panel.opened && !panel.starting && controls.keysFree && panel.step > panel.firstStep
                onActivated: panel.back()
            }
            Shortcut {
                sequence: "Right"
                enabled: panel.opened && !panel.starting && controls.keysFree && !panel.atEnd
                onActivated: panel.forward()
            }
            Shortcut {
                sequence: "Escape"
                enabled: panel.opened && !panel.starting && (controls.keysFree || panel.introducing)
                onActivated: panel.stop()
                Component.onCompleted: InputPause.letThrough(this)
            }
            TutorialControls {
                id: calloutControls
                anchors.right: parent.right
                // A hidden button still takes clicks during setup.
                enabled: !panel.starting
                tutorial: panel
            }
        }
    }
}
