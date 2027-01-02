// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton

import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals

import edi.app

// Which workflow pages are open and which one is shown — the original's page-unlocking flow
// (easydiffractionbeta Globals/Vars.qml): Home opens Project; each page's Continue opens the next.
QtObject {
    id: appState

    enum Page {
        Home,
        Project,
        Structure,
        Experiment,
        Analysis,
        Report
    }

    // The Experiment page's pattern chart while it is shown: its k search's marks, which the sidebar's Propagation vector
    // (k) search group lists and edits (owner, 2026-11-27).
    property Item kChart: null
    // The Analysis table's rows as it shows them, every filter applied, while the table exists: the correlation chart
    // numbers its ticks from them, so a tick's number is the one the table prints beside that parameter.
    property ParameterFilterModel analysisRows: null

    // The Continue area at the bottom of every page's sidebar, hidden for now (the owner, 2026-10-06), so the
    // sidebar's content runs down to its bottom. The one switch: true brings Continue back as it was.
    readonly property bool continueAreaShown: false

    // The platform's appearance, which the base's "System" theme follows: Qt's own colour scheme, live
    // (macOS switches it with System Settings → Appearance). Writable, as the test and demo seam: a
    // headless Linux runner reports Unknown, so they set Light or Dark here instead.
    property int platformColorScheme: Application.styleHints.colorScheme
    property Binding systemColorScheme: Binding {
        target: EaStyle.Colors
        property: "systemColorScheme"
        value: AppState.platformColorScheme
    }

    // The pattern charts' one view (edi ADR-0017 §15): the Structure, Experiment and Analysis pages each show a chart,
    // and every one follows these ranges (PatternChartController.viewRanges) and the toolbar's choices, which are app
    // settings (Preferences.patternLegendShown, patternHoverShown, patternPointerMode, structureCurves).
    // [x min, x max, y min, y max], NaN for the data's own range, and the x axis they are on.
    property list<real> patternViewRanges: [NaN, NaN, NaN, NaN]
    property string patternViewAxis: ""
    // The Stacked and Map views' zoom, one per view and shared by the pages that show them (edi ADR-0041):
    // {stacked: {x, y}, map: {x, y}}, each [min, max] or empty for the whole range.
    property var scanZoom: ({})
    // The Meas vs calc view's axes scale (0 linear, 1 square root, 2 log) and zoom, and each single-crystal view's zoom
    // ({comparison, stacked, axis}), one per view and shared by the pages that show it: a change on one page's copy
    // shows on every other's.
    property int measCalcScale: 0
    property list<real> measCalcZoom: []
    property var singleCrystalZoom: ({})
    // A project opened, reset or closed starts with its full view (no range set, as a chart writes it, the comparison
    // and single-crystal zooms included); the toolbar's choices stay.
    property Connections patternViewReset: Connections {
        target: Session
        function onProjectChanged() {
            ApplicationInfo.resetPatternProjectView();
            AppState.evolutionWanted = false;
            AppState.measCalcZoom = [];
            AppState.singleCrystalZoom = {};
        }
    }

    // The furthest page the user has opened with Start or Continue; an open project opens every page
    // (easydiffractionbeta: loading a project enables the workflow pages together).
    property int reached: AppState.Page.Home
    // While opening the Structure page starts an untitled project.
    property bool startingUntitled: false

    // Start opens the way to Project and Structure: work can begin without a project (edi ADR-0017 §13).
    readonly property bool projectPageEnabled: reached >= AppState.Page.Project || Session.hasProject
    readonly property bool structurePageEnabled: projectPageEnabled
    // A page is made once it is reached; its tab is enabled while the project allows it: Experiment, Analysis and
    // Summary (Report) need a structure, Analysis and Summary an experiment too, and removing the last one disables
    // them again (the owner, 2026-10-08). A page stays made while its tab is disabled, so it keeps its state.
    readonly property bool experimentPageReached: reached >= AppState.Page.Experiment || Session.hasProject
    readonly property bool analysisPageReached: reached >= AppState.Page.Analysis || Session.hasProject
    readonly property bool reportPageReached: reached >= AppState.Page.Report || Session.hasProject
    readonly property bool hasStructure: Session.project !== null && Session.project.structures.count > 0
    readonly property bool hasExperiment: Session.project !== null && Session.project.experiments.count > 0
    readonly property bool experimentPageEnabled: experimentPageReached && hasStructure
    readonly property bool analysisPageEnabled: analysisPageReached && hasStructure && hasExperiment
    readonly property bool reportPageEnabled: reportPageReached && hasStructure && hasExperiment

    // Save as, asked for from a page (the Project group); the window's folder dialog answers (Main.qml; edi
    // ADR-0017 §13).
    signal saveAsRequested
    // Save as with the format already chosen from the Project group's Save menu: the EasyDiffraction folder or a .zip, and
    // whether to write a copy and keep working where the project is.
    signal saveAsFormatRequested(bool zip, bool copy)
    // Save as a NeXus file (.h5, edi ADR-0130), from the Project group's Save menu.
    signal saveAsNexusRequested(bool copy)
    // Open project (a folder, or a .zip with `zip`) and Import, asked for from the Project group's Load menu. The window
    // answers them: dealing with unsaved changes can close the project and rebuild that page, so the page cannot.
    signal openProjectRequested(bool zip)
    signal importProjectRequested(var importer)
    // That Save as ended: saved at the place chosen, or cancelled or refused.
    signal saveAsFinished(bool saved)
    // Run `action` (opening, creating or closing a project, quitting) once the open project's unsaved changes are
    // dealt with: at once when there are none, else after the window asks to save or discard them.
    signal changesQuestion(var action, var abandoned)
    // Before the unsaved changes are looked for: the window finishes the text being typed, which is a change too.
    signal beforeChanges
    // The assistant's `action` closes the open project, saved or not: the user answers first. `closing` says why: "create"
    // (its new project) or "conversation" (a chosen conversation's own project).
    signal closeQuestion(var action, var abandoned, string closing)
    // The same question about the user's own project while a tutorial holds it aside (edi ADR-0064).
    signal setAsideChangesQuestion(var action)
    // An action that replaces the project runs on the next turn of the event loop, never inside the handler that asked
    // for it: replacing the project rebuilds the pages, and the page holding that handler with them.
    // `creating`: the action is Create a new project, which in a tutorial without a project of its own yet makes the
    // tutorial's project; it never touches the user's project held aside, so it asks nothing about it.
    // Opening, closing and quitting still do.
    // `closing`: the assistant's action, which asks even when nothing is unsaved (closeQuestion).
    function afterChanges(action, abandoned, creating, closing) {
        beforeChanges();
        ApplicationInfo.afterProjectChanges(action, abandoned, creating === true, closing ?? "");
    }
    // The project whose refused description still waits in its field, or null: an unsaved change (DescriptionTab).
    property ProjectViewModel waitingDescription: null
    // That text is written now if the project takes it.
    signal finishDescription
    // The Text tab holding an edit not yet applied, or null. What would replace what it shows (another project,
    // closing the window, another Show choice) settles the edit first, as leaving the tab does (TextTab.settleEdit).
    property var textEdit: null
    // Every Text tab shows `choice` ("editable" or "everything") once an unapplied edit is settled.
    function setTextShow(choice) {
        ApplicationInfo.setTextShow(choice);
    }
    // A created project that could not be saved at its location stays open, unsaved: the window says why.
    signal createFailed
    // The Analysis page's Evolution tab, asked for from the results window after a scan (edi ADR-0017 §19).
    signal evolutionRequested
    // Until the Analysis page's main view, which may still be made, has shown it.
    property bool evolutionWanted: false
    onEvolutionRequested: {
        evolutionWanted = true;
        reveal("main");
    }
    // The window's one main view of the Structure, Experiment and Analysis pages (MainView), set by the window.
    property var mainView: null
    // Help and feedback, asked for from Home, About or the crash popup: the window's form opens on `kind` ("feedback",
    // "question", "problem" or "idea"), with `log` attached instead of this run's when it is not empty (Main.qml).
    signal feedbackRequested(string kind, string log)
    // An error popup's Send to developers (edi ADR-0062): the form opens as a problem with `message`, this run's log and
    // `file`, the file edi could not read, attached when not empty.
    signal problemReported(string message, string file)
    // The post-crash popup's Send to developers: the form opens as a problem with the crashed run's `log` and `text`
    // (what went wrong, RunLog.crashedDiagnostic) filled in.
    signal crashReported(string log, string text)
    // Home's "Enjoying EasyDiffraction?": the likes bar now, whatever its timing rule (owner, 2026-11-17).
    signal likesRequested
    // What's new, asked for from Home (Main.qml).
    signal whatsNewRequested
    // A built-in tutorial to run (its manifest entry), asked for from Home's Tutorials; the window's panel runs it.
    signal tutorialRequested(var tutorial)
    // A tutorial is running (TutorialPanel); while it is, no other starts.
    // A fit's results window: open now, and how often it has opened (a tutorial waits for it to open and close).
    property bool fitResultsOpen: false
    property int fitResultsShown: 0
    // The results window closed as its OK closes it, asked for by a tutorial step's Next.
    signal fitResultsCloseRequested
    // An entry of an online collection loaded into the project: its kind and its id (the tutorial checks which).
    signal onlineEntryLoaded(string kind, string id)
    property bool tutorialRunning: false
    // The controls the running tutorial's card and the next ones on its page point at.
    property list<string> tutorialFields: []
    // What the workflow pages show: the main view and the sidebar, or one of them in a small window (the owner,
    // 2026-12-30; ADR-0103 W7). Who asks for a side says so from its own state now, so an ask ends with its owner: the
    // assistant while it works with the controls, the step a tutorial shows, the text the Text tab has refused, the open
    // chat, which lies over the sidebar. Without any of them the user's choice counts.
    property bool assistantActs: false
    property bool assistantOpen: false
    // The step shown, as TutorialPanel presents it: its `side` ("main", "side" or "" for neither) and its `number`.
    property var stepAsk: null
    // The Text tab that asked to come back to its edit; it asks for as long as that edit is unapplied (`textEdit`), and
    // never for the next one: the edit now began at `editNumber`.
    property var refusedEdit: null
    property int refusedNumber: 0
    property int editNumber: 0
    onTextEditChanged: editNumber = ++asked
    // Asks are numbered as they come. The user's switch and a link answer those before them; the chat brought back over
    // a step or a text (`chatOver`) lies over those before it until it is closed.
    property int asked: 0
    property int answered: 0
    property int chatNumber: 0
    property int chatOver: 0
    onAssistantOpenChanged: if (assistantOpen)
        chatNumber = ++asked
    readonly property bool sideChosen: AppSizes.oneSide ? Preferences.sideBarInstead : Preferences.sideBarBeside
    // A step about the main view asks for nothing where that is in sight anyway.
    readonly property bool stepAsks: tutorialRunning && stepAsk !== null && stepAsk.number > answered && (stepAsk.side === "side" || stepAsk.side === "main" && AppSizes.oneSide)
    readonly property bool textAsks: refusedEdit !== null && refusedEdit === textEdit && refusedNumber > editNumber && refusedNumber > answered
    readonly property bool stepFirst: stepAsks && !(textAsks && refusedNumber > stepAsk.number)
    readonly property string askedSide: stepFirst ? stepAsk.side : textAsks ? "side" : ""
    readonly property int askedNumber: stepFirst ? stepAsk.number : textAsks ? refusedNumber : 0
    // The open chat is in sight unless a step or a text goes before it, or a link led to a small window's other view.
    readonly property bool assistantInFront: assistantOpen && (askedSide !== "" ? chatOver === chatNumber && chatOver > askedNumber : !AppSizes.oneSide || chatNumber > answered)
    readonly property bool assistantAway: assistantOpen && !assistantInFront && !assistantActs
    readonly property bool sideShown: assistantActs || assistantInFront || (askedSide !== "" ? askedSide === "side" : sideChosen)
    readonly property bool mainShown: !AppSizes.oneSide || !sideShown

    // The sidebar slides to where `sideShown` says, as the assistant's sheet does (the owner, 2026-12-30; ADR-0103 W7).
    // It is moved as it is, over the main view, which gets its new width once: when the sidebar stands, or before it
    // leaves. Where the assistant comes or goes with it, only the assistant's sheet moves.
    readonly property bool sideDrawn: sideStands || slid > 0 && !behindAssistant
    // A text typed in the main view keeps its focus under an assistant that opened by itself.
    readonly property bool mainDrawn: !AppSizes.oneSide || !sideStands || assistantInFront && typedIn !== null && sideOf(typedIn) === "main"
    // How much of the sidebar is in, by the same curve both ways, so that a slide can turn round from where it is.
    readonly property real sideIn: Math.sqrt(1 - (1 - slid) * (1 - slid))
    property bool sideStands: false
    property real slid: 0
    property bool behindAssistant: false
    property bool slidesIn: false
    property bool assistantWasInFront: false
    // What was typed in a side comes back once that side stands (giveBackTyping).
    readonly property bool sideMoving: slide.running || slidesIn !== sideShown
    onSideMovingChanged: {
        pause(sideMoving);
        Qt.callLater(giveBackTyping);
    }
    // While the sidebar or the assistant's sheet slides or a tutorial's card changes, no press, wheel or key is taken,
    // for `movingLimit` ms at most: only the button that started the move and a tutorial's Stop answer (ADR-0103 W7).
    readonly property bool moving: InputPause.active
    property int movingLimit: 400
    property bool sheetMoving: false
    property bool cardMoving: false
    property Item mover: null
    onSheetMovingChanged: pause(sheetMoving)
    onCardMovingChanged: pause(cardMoving)
    function pause(begins: bool): void {
        if (begins)
            InputPause.start(movingLimit, mover, mover !== null || typedIn === null);
        else if (!sideMoving && !sheetMoving && !cardMoving)
            InputPause.stop();
    }
    function moveBy(button: Item, act: var): void {
        mover = button;
        act();
        mover = null;
    }
    // Another page, another project, a resize over the breakpoint or a tutorial's end shows its own state at once, in
    // that change itself: all that moves jumps to its end, and what the change does to the side is placed as well. A
    // tutorial's card goes on where its own step opens the page.
    signal contextChanged
    property bool stepOpensPage: false
    property bool contextChanges: false
    readonly property int pageNow: EaGlobals.Vars.appBarCurrentIndex
    readonly property var projectNow: Session.project
    readonly property bool oneSideNow: AppSizes.oneSide
    onOneSideNowChanged: changeContext()
    onPageNowChanged: changeContext()
    onProjectNowChanged: changeContext()
    onTutorialRunningChanged: if (!tutorialRunning)
        changeContext()
    onSideShownChanged: contextChanges ? settleSide() : Qt.callLater(moveSide)
    onAssistantInFrontChanged: contextChanges ? settleSide() : Qt.callLater(moveSide)
    Component.onCompleted: settleSide()
    function changeContext(): void {
        settleSide();
        contextChanged();
        if (!stepOpensPage)
            InputPause.stop();
    }
    function settleSide(): void {
        contextChanges = true;
        slidesIn = sideShown;
        assistantWasInFront = assistantInFront;
        placeSide();
        Qt.callLater(endContextChange);
    }
    function endContextChange(): void {
        contextChanges = false;
    }
    function moveSide(): void {
        const still = EaStyle.Times.translationChange <= 0;
        const withAssistant = assistantInFront !== assistantWasInFront;
        assistantWasInFront = assistantInFront;
        const turned = sideShown !== slidesIn;
        if (still || withAssistant && (!turned || !sideShown)) {
            slidesIn = sideShown;
            // Under a sheet that comes or goes the sidebar is there already, or gone already.
            if (still || turned || sideShown)
                placeSide();
        } else if (turned) {
            behindAssistant = withAssistant;
            if (!sideShown)
                sideStands = false;
            // Before `slidesIn`, or for a moment nothing moves and the pause that knows its button ends.
            slide.restart();
            slidesIn = sideShown;
        }
    }
    function placeSide(): void {
        behindAssistant = false;
        slid = slidesIn ? 1 : 0;
        sideStands = slidesIn;
        slide.stop();
    }
    property FrameAnimation slide: FrameAnimation {
        onTriggered: {
            // The main view has its new width in the first frame; a slow frame does not skip a part of the way.
            if (currentFrame < 2)
                return;
            const part = Math.min(frameTime, 0.05) * 1000 / Math.max(1, EaStyle.Times.translationChange);
            appState.slid = Math.max(0, Math.min(1, appState.slid + (appState.slidesIn ? part : -part)));
            if (appState.slid === (appState.slidesIn ? 1 : 0))
                appState.placeSide();
        }
    }
    // The user's own choice, which also answers what a step or a text asked for.
    function showSideBar(shown: bool): void {
        answered = ++asked;
        if (AppSizes.oneSide)
            Preferences.sideBarInstead = shown;
        else
            Preferences.sideBarBeside = shown;
    }
    // A link to something on one side: a small window that does not show it changes to it, as the user's switch would.
    function reveal(side: string): void {
        if (AppSizes.oneSide && !(side === "side" ? sideUsable : mainShown))
            showSideBar(side === "side");
    }
    function returnToText(edit: var): void {
        refusedEdit = edit;
        refusedNumber = ++asked;
    }
    // The robot clicked while the chat waits, or opened over a step or a text in the sidebar.
    function bringAssistant(): void {
        chatNumber = ++asked;
        chatOver = chatNumber;
    }

    // Text being typed on a side that goes out of sight stays as it is, neither taken nor given up, and has the focus
    // again when its side is back. One editor for each side; `popupOwner` is the cell whose menu an editor is in.
    // `typedIn` is the text field in use: while there is one, no other gets its text back. Each held text keeps the value
    // its field had (`heldValues`).
    property Item typedIn: null
    onTypedInChanged: {
        if (typedIn !== null)
            messageCut = false;
        if (typedIn !== cameBack)
            cameBack = null;
        Qt.callLater(endHold);
        Qt.callLater(giveBackTyping);
    }
    property Item heldInSide: null
    property Item heldInMain: null
    property var heldValues: ({})
    // A menu that opened by itself with its text. Whoever goes back to its field may press there just after that, which
    // would close the menu and drop half a number: the next press on the field leaves the menu (`keptOpen`) open, and so
    // does the second one of a double click, up to the time `keptUntil` (0 before the first press has ended).
    property Item cameBack: null
    property real keptUntil: 0
    property var keptOpen: null
    // A mouse button or a finger is down: no text comes back before the release has done what it was for.
    property bool pressed: false
    // The assistant closed by itself while the user wrote to it: what the user types next is meant for it, so a held text
    // waits for a click.
    property bool messageCut: false
    readonly property bool dialogOpen: openDialogs.some(dialog => dialog?.visible ?? false)
    onDialogOpenChanged: Qt.callLater(giveBackTyping)
    // The assistant is on its way out: Qt moves the focus once more when it is gone, so typing comes back after that.
    property bool assistantLeaves: false
    onAssistantLeavesChanged: Qt.callLater(giveBackTyping)
    readonly property bool sideUsable: sideShown && !assistantInFront && !assistantActs
    onSideUsableChanged: Qt.callLater(giveBackTyping)
    onMainShownChanged: Qt.callLater(giveBackTyping)
    // Still as it was typed: the editor keeps its text and commits nothing. So does one under the assistant that loses the
    // focus: nobody would see what it enters.
    function holds(editor: Item): bool {
        if (!takingTyped && !keeps(editor) && !editor.activeFocus && underAssistant(editor))
            holdTyping(editor);
        const held = keeps(editor) && !takingTyped;
        // What the field enters itself is its value from then on.
        if (!held && editor === covered)
            Qt.callLater(cover, editor);
        return held;
    }
    function underAssistant(editor: Item): bool {
        const side = assistantInFront && !assistantActs ? sideOf(editor) : "";
        return side === "side" || side === "main" && AppSizes.oneSide;
    }
    // The value a field stands for, to tell whether a fit, an Undo or the assistant changed it under the text.
    function valueOf(editor: var): var {
        return editor.item?.value ?? editor.value ?? editor.popupOwner?.editText;
    }
    property Item covered: null
    property var coveredValue: undefined
    function cover(editor: Item): void {
        covered = editor;
        coveredValue = editor === null ? undefined : valueOf(editor);
    }
    // The same until its text is taken: an editor that shows a shorter number at rest goes on showing what was typed.
    property bool takingTyped: false
    function keeps(editor: Item): bool {
        return editor !== null && (editor === heldInSide || editor === heldInMain);
    }
    function sideOf(editor: var): string {
        for (let up = editor.popupOwner?.menuAnchor ?? editor; up; up = up.parent) {
            if (up.objectName.endsWith(".sidebarHost"))
                return "side";
            if (up.objectName.endsWith(".mainContent"))
                return "main";
        }
        return "";
    }
    function holdTyping(editor: var): void {
        const side = editor !== null && editor.cursorPosition !== undefined ? sideOf(editor) : "";
        const place = side === "side" ? "heldInSide" : "heldInMain";
        if (side === "" || appState[place] === editor)
            return;
        heldValues[place] = editor === covered ? coveredValue : valueOf(editor);
        appState[place] = editor;
        const menu = editor.popupOwner?.contextMenu ?? null;
        menu?.close();
        // Nor does the field used before this one get the focus back from the menu.
        PopupRetirement.leaveFocus(menu);
    }
    function inSight(place: string): bool {
        const editor = appState[place];
        const at = editor?.popupOwner?.menuAnchor ?? editor;
        return at !== null && at.visible && (place === "heldInSide" ? sideUsable && !assistantLeaves : mainShown);
    }
    // A press begins, on the items that `over` says.
    function keepCameBack(over: var): void {
        const owner = cameBack !== null && cameBack === typedIn ? cameBack.popupOwner : null;
        if (owner === null || !over(owner.menuAnchor) || keptUntil > 0 && Date.now() > keptUntil) {
            cameBack = null;
            return;
        }
        keptOpen = owner.contextMenu;
        keptOpen.closePolicy = 0;  // Popup.NoAutoClose
    }
    // After the release, which closes a menu as well.
    function letClose(): void {
        if (pressed || !keptOpen)
            return;
        keptOpen.closePolicy = undefined;
        keptOpen = null;
        if (keptUntil === 0)
            keptUntil = Date.now() + Qt.styleHints.mouseDoubleClickInterval;
    }
    // The user went back to a held text, which goes on as any other.
    function endHold(): void {
        if (typedIn !== null && typedIn === heldInSide && sideUsable)
            heldInSide = null;
        else if (typedIn !== null && typedIn === heldInMain && mainShown)
            heldInMain = null;
    }
    function giveBackTyping(): void {
        if (sideMoving || pressed || messageCut || dialogOpen || typedIn !== null && !keeps(typedIn))
            return;
        for (const place of ["heldInSide", "heldInMain"]) {
            const editor = appState[place];
            const at = editor?.popupOwner?.menuAnchor ?? editor;
            if (!inSight(place) || !at.enabled)
                continue;
            if (editor.popupOwner) {
                editor.popupOwner.openContextMenu(editor.popupOwner, at);
                cameBack = editor;
                keptUntil = 0;
            } else
                editor.forceActiveFocus();
            appState[place] = null;
            // The other one comes back once this is done.
            return;
        }
    }
    // Saving or closing takes what is typed on a side out of sight, as in a field with the focus. Not where the user sees
    // the field's value instead, nor over a value that changed since: that text waits for the user.
    function takeHeldTyping(): void {
        for (const place of ["heldInSide", "heldInMain"]) {
            const editor = appState[place];
            if (editor === null || inSight(place) || !Object.is(heldValues[place], valueOf(editor)))
                continue;
            takingTyped = true;
            editor.editingFinished();
            takingTyped = false;
            appState[place] = null;
        }
    }
    // A replacement or a quit brought the user's set-aside project back, which ends the running tutorial.
    signal tutorialEnded

    function open(page) {
        ApplicationInfo.openWorkflowPage(page);
    }

    // The dialogs open now, and the level `dialog`, about to open, takes: that of the highest of them. At one level Qt
    // shows the one opened last on top.
    property var openDialogs: []
    function dialogOpening(dialog): real {
        const below = openDialogs.filter(other => other && other !== dialog && other.visible);
        openDialogs = [...below, dialog];
        return below.reduce((level, other) => Math.max(level, other.z), 0);
    }

    // The untitled project's first Save (the owner, 2026-11-19): the Project page opens and its Create project dialog
    // names the project and saves it. `id`: the untitled operation that asked (a guard Save), which the dialog answers;
    // without one the dialog opens its own.
    signal untitledSaveRequested(real id)
    function requestUntitledSave(id = 0) {
        open(AppState.Page.Project);
        untitledSaveRequested(id > 0 ? id : 0);
    }

    // Clear returns to Home without a project; opening Structure starts untitled work (edi ADR-0017 §13).
    function reset() {
        ApplicationInfo.resetWorkflow();
    }

    // Closes a popup of the project being replaced before the next project shows (edi ADR-0052). `close` is what
    // closes it, when more than its close() is needed. Both run with no exit transition, so Qt hides the popup within
    // this call; every other close still animates.
    function retirePopup(popup, close = null) {
        const exit = popup.exit;
        popup.exit = null;
        if (close !== null)
            close();
        popup.close();
        popup.exit = exit;
        // An exit that started earlier (an Escape just before) is still running, and Qt starts no second one: it is
        // ended here too, and the overlay forgets the focus target the popup left (PopupRetirement).
        PopupRetirement.retire(popup);
    }

    // The level of the popup `item` is in (a dialog's, above the page), 0 on the page itself. Qt gives it to a tooltip
    // declared on its control, not to a menu, to a tooltip made by a Loader nor to a drop-down opened while its tooltip
    // shows, which then open behind the dialog. `overlay` is the window's.
    function popupLevel(item: Item, overlay: Item): real {
        for (let at = item; at; at = at.parent) {
            if (at.parent === overlay)
                return at.z;
        }
        return 0;
    }
}
