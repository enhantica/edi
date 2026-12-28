// SPDX-License-Identifier: BSD-3-Clause
import QtQml
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtCore

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents
import EasyApplication.Gui.Logic as EaLogic

import edi.app

// Project (easydiffractionbeta's Get started, Pages/Project/SideBarBasic/GetStarted.qml; renamed by the owner,
// 2026-12-11): create a new project, open one from its project.edi or a .zip or import one from another program, or
// save the open one as a folder or a .zip, or a copy of it (edi ADR-0017 §13, ADR-0052).
SideBarGroup {
    id: group
    // The tab's last shown group draws no bottom border (edi ADR-0017 section 3).
    objectName: "group.getStarted"
    title: qsTr("Project")
    // The application bar's Project icon (the owner, 2026-12-11).
    icon: "ed:project"
    // The one group that starts open: the first thing a new user needs (the owner, 2026-09-29; edi ADR-0017 §3).
    collapsed: false

    // Create, Load ▾ and Save as side by side at equal widths, as on the Structure and Experiment pages (the owner,
    // 2026-11-21). The Load menu opens an EasyDiffraction project or imports one from another program; an import
    // becomes a new, unsaved project.
    Row {
        id: buttons

        readonly property real buttonWidth: (EaStyle.Sizes.sideBarContentWidth - 2 * spacing) / 3
        // Whole labels where the longest fits beside its icon, else the short ones, the same on every button.
        readonly property bool wholeLabels: labelMetrics.advanceWidth + EaStyle.Sizes.fontPixelSize * 4 <= buttonWidth
        TextMetrics {
            id: labelMetrics
            font.family: EaStyle.Fonts.fontFamily
            font.pixelSize: EaStyle.Sizes.fontPixelSize
            text: qsTr("Create a new project")
        }

        spacing: EaStyle.Sizes.fontPixelSize

        EaElements.SideBarButton {
            objectName: "project.create"
            width: buttons.buttonWidth
            fontIcon: "ed:add-an-item"
            text: buttons.wholeLabels ? qsTr("Create a new project") : qsTr("Create")
            ToolTip.text: qsTr("Start a new, empty project")
            onClicked: ApplicationInfo.createProjectClicked()
        }

        EaElements.SideBarButton {
            id: loadButton
            objectName: "project.load"
            width: buttons.buttonWidth
            fontIcon: "ed:upload"
            text: buttons.wholeLabels ? qsTr("Load project") : qsTr("Load")

            // The menu's caret, from the icon font: the text fonts have no such character.
            EaElements.Label {
                anchors.right: parent.right
                anchors.rightMargin: EaStyle.Sizes.fontPixelSize * 0.75
                anchors.verticalCenter: parent.verticalCenter
                readonly property var resolvedIcon: EaStyle.Fonts.icon("fa-solid:caret-down")
                font.family: resolvedIcon.family
                font.styleName: resolvedIcon.style
                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                color: loadButton.enabled ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
                text: resolvedIcon.text
            }
            ToolTip.text: qsTr("Open an EasyDiffraction project or import one from another program")
            onClicked: {
                // A quick reopen can arrive while the previous menu is still closing.
                if (loadMenu.visible && !loadMenu.opened)
                    AppState.retirePopup(loadMenu);
                loadMenu.open();
            }

            EaElements.Menu {
                id: loadMenu
                objectName: "project.load.menu"
                y: loadButton.height
                // Clear of the window's edges when the window is too narrow for it beside its button.
                margins: EaStyle.Sizes.fontPixelSize * 0.5
                // Nothing below the last item (the owner, 2026-11-04).
                bottomPadding: 0
                // As wide as its widest entry, never narrower than its button.
                contentWidth: Math.max(loadButton.width - leftPadding - rightPadding, loadProjectHeader.implicitWidth, importHeader.implicitWidth, loadFolderItem.implicitWidth, loadZipItem.implicitWidth, loadUrlItem.implicitWidth, importItemsWidth)

                // The entry keyboard navigation has reached, as a list's current item.
                readonly property Item currentItem: currentIndex >= 0 ? itemAt(currentIndex) : null
                readonly property real labelWidth: Math.max(loadFolderItem.labelImplicitWidth, loadZipItem.labelImplicitWidth, loadUrlItem.labelImplicitWidth, importLabelsWidth)
                // The widest import entry and label: the entries come from the importer list below.
                property real importItemsWidth: 0
                property real importLabelsWidth: 0

                LoadMenuHeader {
                    id: loadProjectHeader
                    first: true
                    text: qsTr("EasyDiffraction project")
                }
                // The browser's own chooser copies a folder into its storage; Chrome and Edge open it on the disk.
                LoadMenuItem {
                    id: loadFolderItem
                    objectName: "project.load.folder"
                    labelWidth: loadMenu.labelWidth
                    hintRight: true
                    rightPadding: leftPadding
                    fontIcon: "ed:open-folder"
                    text: qsTr("Open project folder…")
                    hint: qsTr("with project.edi")
                    toolTip: qsTr("Open an EasyDiffraction project from its folder")
                    onTriggered: group.openProject(false)
                }
                LoadMenuItem {
                    id: loadZipItem
                    objectName: "project.load.zip"
                    labelWidth: loadMenu.labelWidth
                    hintRight: true
                    rightPadding: leftPadding
                    fontIcon: "ed:manage-an-archive"
                    text: qsTr("Open project zip…")
                    hint: ".zip"
                    toolTip: qsTr("Open an EasyDiffraction project from a .zip of its folder")
                    onTriggered: group.openProject(true)
                }
                // Not implemented yet: shown, disabled (edi ADR-0017 §4).
                LoadMenuItem {
                    id: loadUrlItem
                    objectName: "project.load.url"
                    labelWidth: loadMenu.labelWidth
                    hintRight: true
                    rightPadding: leftPadding
                    enabled: false
                    fontIcon: "ed:link-or-open-a-url"
                    text: qsTr("Open project from URL…")
                    toolTip: qsTr("Open an EasyDiffraction project from a web address")
                }
                LoadMenuHeader {
                    id: importHeader
                    text: qsTr("Import from another program")
                }
                // One entry per importer the core knows (edi ADR-0098), in its order: a program added there appears
                // here with no change to this page.
                Component {
                    id: importItem
                    LoadMenuItem {
                        property var importer: null
                        objectName: importer !== null ? "project.import." + importer.key : ""
                        hintRight: true
                        rightPadding: leftPadding
                        fontIcon: "ed:data-source"
                        text: importer !== null ? qsTr("Import %1…").arg(importer.program) : ""
                        hint: importer !== null ? importer.hint : ""
                    }
                }
                // Created once the menu holds its own entries, in the list's order, right after the import header.
                Component.onCompleted: {
                    const importers = Session.projectImporters();
                    const at = group.menuIndexAfter(loadMenu, importHeader);
                    for (let i = 0; i < importers.length; ++i) {
                        const importer = importers[i];
                        const item = importItem.createObject(loadMenu.contentItem, {
                            importer: importer
                        }) as LoadMenuItem;
                        item.labelWidth = Qt.binding(() => loadMenu.labelWidth);
                        item.toolTip = group.importToolTip(importer);
                        item.triggered.connect(() => group.importProject(importer));
                        loadMenu.insertItem(at + i, item);
                        loadMenu.importItemsWidth = Math.max(loadMenu.importItemsWidth, item.implicitWidth);
                        loadMenu.importLabelsWidth = Math.max(loadMenu.importLabelsWidth, item.labelImplicitWidth);
                    }
                }
                onCurrentIndexChanged: group.skipHeader(loadMenu)
            }
        }

        EaElements.SideBarButton {
            id: saveButton
            objectName: "project.saveAs"
            width: buttons.buttonWidth
            enabled: Session.project !== null
            fontIcon: "ed:save-project-as"
            text: qsTr("Save project as")

            EaElements.Label {
                anchors.right: parent.right
                anchors.rightMargin: EaStyle.Sizes.fontPixelSize * 0.75
                anchors.verticalCenter: parent.verticalCenter
                readonly property var resolvedIcon: EaStyle.Fonts.icon("fa-solid:caret-down")
                font.family: resolvedIcon.family
                font.styleName: resolvedIcon.style
                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                color: saveButton.enabled ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
                text: resolvedIcon.text
            }
            ToolTip.text: qsTr("Save the project as an EasyDiffraction folder or .zip, or export a copy for another program")
            onClicked: saveMenu.open()

            EaElements.Menu {
                id: saveMenu
                objectName: "project.saveAs.menu"
                y: saveButton.height
                margins: EaStyle.Sizes.fontPixelSize * 0.5
                bottomPadding: 0
                // As wide as its widest entry, never narrower than its button.
                contentWidth: Math.max(saveButton.width - leftPadding - rightPadding, saveProjectHeader.implicitWidth, exportHeader.implicitWidth, saveasFolderItem.implicitWidth, saveasZipItem.implicitWidth, exportItemsWidth, saveCopyBox.implicitWidth + saveCopyHint.implicitWidth)

                readonly property Item currentItem: currentIndex >= 0 ? itemAt(currentIndex) : null
                readonly property real labelWidth: Math.max(saveasFolderItem.labelImplicitWidth, saveasZipItem.labelImplicitWidth, saveasNexusItem.labelImplicitWidth, exportLabelsWidth)
                // A browser without the File System Access API writes no folder on the disk: a .zip copy only.
                readonly property bool diskWritable: !WebFiles.available || WebStorage.diskAccess
                property bool copy: false
                property real exportItemsWidth: 0
                property real exportLabelsWidth: 0
                onAboutToShow: copy = !diskWritable
                onCurrentIndexChanged: group.skipHeader(saveMenu)

                LoadMenuHeader {
                    id: saveProjectHeader
                    first: true
                    text: qsTr("EasyDiffraction project")
                }
                LoadMenuItem {
                    id: saveasFolderItem
                    objectName: "project.saveAs.folder"
                    labelWidth: saveMenu.labelWidth
                    hintRight: true
                    rightPadding: leftPadding
                    enabled: saveMenu.diskWritable
                    fontIcon: "ed:open-folder"
                    text: qsTr("As project folder…")
                    hint: qsTr("with project.edi")
                    toolTip: saveMenu.diskWritable ? qsTr("Save the project as a folder holding project.edi") : qsTr("This browser cannot write a folder on your disk; Chrome and Edge can")
                    onTriggered: AppState.saveAsFormatRequested(false, saveMenu.copy)
                }
                LoadMenuItem {
                    id: saveasZipItem
                    objectName: "project.saveAs.zip"
                    labelWidth: saveMenu.labelWidth
                    hintRight: true
                    rightPadding: leftPadding
                    fontIcon: "ed:manage-an-archive"
                    text: qsTr("As project zip…")
                    hint: ".zip"
                    toolTip: qsTr("Save the project as a .zip of its folder")
                    onTriggered: AppState.saveAsFormatRequested(true, saveMenu.copy)
                }
                // One NeXus file (edi ADR-0130).
                LoadMenuItem {
                    id: saveasNexusItem
                    objectName: "project.saveAs.h5"
                    labelWidth: saveMenu.labelWidth
                    hintRight: true
                    rightPadding: leftPadding
                    fontIcon: "ed:manage-an-archive"
                    text: qsTr("As NeXus file…")
                    hint: ".h5"
                    toolTip: qsTr("Save the project as one NeXus (HDF5) file that other programs can plot")
                    onTriggered: AppState.saveAsNexusRequested(saveMenu.copy)
                }
                // Applies to the two EasyDiffraction choices above; the exports below always write a copy.
                EaElements.CheckBox {
                    id: saveCopyBox
                    objectName: "project.saveAs.copy"
                    // The box in the entries' icon column, and the entries' own row spacing above and below it.
                    leftPadding: saveasZipItem.leftPadding + (EaStyle.Sizes.fontPixelSize * 1.25 - indicator.width) / 2
                    topPadding: saveasZipItem.topPadding
                    bottomPadding: saveasZipItem.bottomPadding
                    enabled: saveMenu.diskWritable
                    text: qsTr("Stay in this project")
                    checked: saveMenu.copy
                    onToggled: saveMenu.copy = checked
                    ToolTip.text: qsTr("Write the project there and keep working where it is")
                    Accessible.description: saveCopyHint.text
                    // In the entries' hint column.
                    EaElements.Label {
                        id: saveCopyHint
                        objectName: "project.saveAs.copy.hint"
                        Accessible.ignored: true
                        anchors.right: parent.right
                        anchors.rightMargin: saveasZipItem.rightPadding
                        anchors.verticalCenter: parent.verticalCenter
                        leftPadding: EaStyle.Sizes.fontPixelSize * 0.75
                        font.pixelSize: EaStyle.Sizes.textMinorPixelSize
                        color: EaStyle.Colors.textSecondary
                        text: qsTr("save a copy")
                    }
                }
                LoadMenuHeader {
                    id: exportHeader
                    text: qsTr("Export to another program (always a copy)")
                }
                // One entry per exporter the core knows (edi ADR-0146), in its order, as the import entries are.
                Component {
                    id: exportItem
                    LoadMenuItem {
                        property var exporter: null
                        objectName: exporter !== null ? "project.export." + exporter.key : ""
                        hintRight: true
                        rightPadding: leftPadding
                        enabled: !WebFiles.available
                        fontIcon: "ed:save-project-as"
                        text: exporter !== null ? qsTr("As %1…").arg(exporter.program) : ""
                        hint: exporter !== null ? exporter.hint : ""
                    }
                }
                Component.onCompleted: {
                    const exporters = Session.projectExporters();
                    const at = group.menuIndexAfter(saveMenu, exportHeader);
                    for (let i = 0; i < exporters.length; ++i) {
                        const exporter = exporters[i];
                        const item = exportItem.createObject(saveMenu.contentItem, {
                            exporter: exporter
                        }) as LoadMenuItem;
                        item.labelWidth = Qt.binding(() => saveMenu.labelWidth);
                        item.toolTip = group.exportToolTip(exporter);
                        item.triggered.connect(() => group.exportCopy(exporter.program));
                        saveMenu.insertItem(at + i, item);
                        saveMenu.exportItemsWidth = Math.max(saveMenu.exportItemsWidth, item.implicitWidth);
                        saveMenu.exportLabelsWidth = Math.max(saveMenu.exportLabelsWidth, item.labelImplicitWidth);
                    }
                }
            }
        }
    }

    property var createLife: ({
            alive: true
        })
    property var createIntent: null
    property var createOperation: null
    property var assistantCreate: null
    Component.onDestruction: createLife.alive = false
    // Another project: what names or would write the old one closes, and the create it had under way goes with its form
    // (edi ADR-0052). The Load menu stays open.
    Connections {
        target: Session
        // The replaced project's popups and its create go as the replacement starts, before a new name can show
        // (AppState.retirePopup), so the next project's first Create finds nothing of them.
        // The export chooser goes here too: the native prepared path publishes without projectAboutToChange.
        function onProjectReplacing() {
            group.settleCreate();
            group.retireExportPicker();
            AppState.retirePopup(saveMenu);
        }
        function onProjectAboutToChange() {
            AppState.retirePopup(saveMenu);
            group.retireExportPicker();
            group.settleCreate();
        }
        // At the new project's publication nothing of the replaced one's page stays, also what was opened while it was
        // being opened: the Create dialog among them.
        function onProjectChanged() {
            AppState.retirePopup(saveMenu);
            group.retireExportPicker();
            group.settleCreate();
        }
    }
    // The Create dialog's `visible` follows the flag, so the flag is cleared before its close(): a flag left set would
    // keep the next Create from opening it.
    function hideCreateDialog() {
        AppState.retirePopup(createDialog, () => {
            EaGlobals.Vars.showProjectDescriptionDialog = false;
        });
    }
    // Ends the replaced project's create at once, never on a later turn. The untitled request goes first: the
    // replacement supersedes it (edi ADR-0100), and the dialog's close would otherwise reject it. The close queues its
    // own settlement under the old life, which dropCreate then ends, as Session.projectGeneration does once the next
    // project is published. Its Replace question and folder picker go first, so neither answer can reach the next
    // project's Create.
    function settleCreate() {
        createDialog.untitledId = 0;
        group.retireReplaceAsk();
        createDialog.retirePickers();
        group.hideCreateDialog();
        group.dropCreate();
    }
    function dropCreate() {
        createLife.alive = false;
        createLife = {
            alive: true
        };
        createIntent = null;
        createOperation = null;
        assistantCreate = null;
        untitledOrigin = "manual-create";
        untitledRequest = 0;
        createDialog.startOver();
    }
    function prepareAssistantCreate(id) {
        return ApplicationInfo.assistantBuilt ? ApplicationInfo.prepareAssistantCreate(id) : null;
    }
    function assistantCreateDialog(id) {
        return ApplicationInfo.assistantBuilt ? ApplicationInfo.assistantCreateDialog(id) : null;
    }
    function retireAssistantCreate(id, manual) {
        if (ApplicationInfo.assistantBuilt)
            ApplicationInfo.retireAssistantCreate(id, manual);
    }
    // Native Create reuses this actual form's remembered parent/defaults. It does
    // not accept a dialog or synthesize a chooser selection.
    function nativeProjectNameError(name) {
        return ApplicationInfo.createProjectNameError(name);
    }
    function nativeCreateDefaults(name, description, title) {
        return ApplicationInfo.createProjectDefaults(name, description, title);
    }
    function chooseCreate() {
        ApplicationInfo.chooseCreateProject();
    }

    // Open project (edi ADR-0052 §3, §9) and Import (edi ADR-0098): the window deals with unsaved changes, then shows
    // the chooser (Main.qml).
    function openProject(zip) {
        AppState.openProjectRequested(zip);
    }
    function importProject(importer) {
        AppState.importProjectRequested(importer);
    }

    function importToolTip(importer) {
        switch (importer.key) {
        case "fullProf":
            return WebFiles.available ? qsTr("Import a FullProf project: choose its .pcr file and its data files together") : qsTr("Import a FullProf project from its .pcr file and the data files beside it");
        case "gsas":
            return qsTr("Import a GSAS-II project from its .gpx file or a GSAS-II text bundle");
        case "gsasExp":
            return qsTr("Import a GSAS project from its .EXP file and the data files beside it");
        case "maud":
            return qsTr("Import a MAUD analysis from its .par file, saved with its data");
        case "jana":
            return qsTr("Import a Jana2006 or Jana2020 powder job from its .m50, .m40 and .m41 files and the .m90 beside them");
        case "topas":
            return qsTr("Import a TOPAS refinement from its .inp file and the pattern file beside it");
        default:
            return qsTr("Import a %1 project").arg(importer.program);
        }
    }
    function exportToolTip(exporter) {
        switch (exporter.key) {
        case "cryspy":
            return qsTr("Export a copy of the project as a cryspy .rcif file; the app keeps working on this project");
        case "fullProf":
            return qsTr("Export a copy of the project as a FullProf .pcr with its data files; the app keeps working on this project");
        default:
            return qsTr("Export a copy of the project for %1 into a new folder; the app keeps working on this project").arg(exporter.program);
        }
    }
    // A group title is never a choice: when keyboard navigation (or a menu opened from the keyboard) lands on one, the
    // next enabled entry in the same direction is chosen instead.
    property int lastMenuIndex: -1
    function skipHeader(menu) {
        const index = menu.currentIndex;
        const item = index >= 0 ? menu.itemAt(index) : null;
        if (item === null || item.activeFocusOnTab) {
            group.lastMenuIndex = index;
            return;
        }
        const step = index < group.lastMenuIndex ? -1 : 1;
        for (let i = index + step; i >= 0 && i < menu.count; i += step) {
            const next = menu.itemAt(i);
            if (next !== null && next.activeFocusOnTab && next.enabled) {
                menu.currentIndex = i;
                return;
            }
        }
        menu.currentIndex = group.lastMenuIndex;
    }
    // The menu position just after `header`, where the entries generated for it go.
    function menuIndexAfter(menu, header) {
        for (let i = 0; i < menu.count; ++i) {
            if (menu.itemAt(i) === header)
                return i + 1;
        }
        return menu.count;
    }
    // An export writes a new folder beside the chosen one's other projects and leaves this project open. Its chooser
    // is made for each showing and goes with it: only the current showing, for the project it was opened on, exports.
    // `exportPicker`: the current showing, `{picker, program, project, generation}`, or null.
    property var exportPicker: null
    function exportCopy(program) {
        if (Session.rowAsksFirst())
            return;
        group.retireExportPicker();
        const picker = exportFolderComponent.createObject(group, {
            program: program
        }) as FolderDialog;
        const showing = {
            picker: picker,
            program: program,
            project: Session.project,
            generation: Session.projectGeneration()
        };
        // Each handler names its own showing.
        picker.accepted.connect(() => group.answerExportPicker(showing, true));
        picker.rejected.connect(() => group.answerExportPicker(showing, false));
        group.exportPicker = showing;
        picker.open();
    }
    function answerExportPicker(showing, accepted) {
        if (showing !== group.exportPicker)
            return;
        group.exportPicker = null;
        const folder = showing.picker.selectedFolder;
        showing.picker.destroy();
        if (!accepted || showing.project === null || showing.project !== Session.project || showing.generation !== Session.projectGeneration())
            return;
        DialogFolders.remember("exportProject", folder);
        Session.exportProjectCopy(showing.program, folder);
    }
    // The chooser stops being current before close(), which emits its answer at once.
    function retireExportPicker() {
        const showing = group.exportPicker;
        if (showing === null)
            return;
        group.exportPicker = null;
        showing.picker.close();
        showing.picker.destroy();
    }

    // Save on the untitled project opens Create project here: it names the project and saves it, its work kept.
    // What opens the Create dialog on untitled work: the Project page's Create, or a Save (ADR-0100).
    property string untitledOrigin: "manual-create"
    // The untitled operation the next opening answers (a guard Save's), 0 for one of its own.
    property real untitledRequest: 0
    Connections {
        target: AppState
        function onUntitledSaveRequested(id) {
            group.untitledOrigin = "save";
            group.untitledRequest = id > 0 ? id : 0;
            group.chooseCreate();
        }
    }

    EaComponents.ProjectDescriptionDialog {
        id: createDialog
        objectName: "createProject.dialog"
        readonly property string assistantIntentId: group.createIntent !== null && group.createIntent.assistant !== null ? group.createIntent.assistant.id : ""
        visible: EaGlobals.Vars.showProjectDescriptionDialog
        // A tutorial's project, made by the user in a tutorial that set theirs aside, is not saved until they keep
        // it (edi ADR-0064).
        showsLocation: !AppState.tutorialRunning || !Session.hasProjectSetAside || Session.project !== null
        // The untitled operation this dialog answers (ADR-0100): the request that opened it, while that one still
        // asks (a guard Save's), else a new one for what opened the dialog. Never another request's, and only an
        // answer for this id counts.
        property var untitledId: 0
        property bool untitledAccepted: false
        // On an untitled project the form starts from what the Project page already holds for it.
        onAboutToShow: {
            createDialog.untitledAccepted = false;
            createDialog.untitledId = 0;
            const request = group.untitledRequest;
            group.untitledRequest = 0;
            if (Session.untitled && Session.project !== null && createDialog.assistantIntentId === "")
                createDialog.untitledId = request > 0 && Session.askingUntitledId() === request ? request : Session.beginUntitled(group.untitledOrigin);
            group.untitledOrigin = "manual-create";
            if (Session.untitled && Session.project !== null) {
                createDialog.projectTitle = Session.project.title;
                createDialog.projectAuthors = Session.project.authors;
                createDialog.projectDescription = Session.project.description;
            }
        }
        onOpened: ApplicationInfo.createProjectDialogEvent(0)
        onRejected: ApplicationInfo.createProjectDialogEvent(1)
        onClosed: {
            // Closed without its OK (Cancel, Escape or a press outside): its own request is rejected.
            if (createDialog.untitledId > 0 && !createDialog.untitledAccepted)
                Session.rejectUntitled(createDialog.untitledId);
            ApplicationInfo.createProjectDialogEvent(2);
        }
        // A new project's folder is beside the last project opened, else under the user's documents, unless one was
        // chosen before; it is saved there at once (the owner, 2026-10-08 and 2026-11-02). The browser has no folder to
        // save into: Save As downloads it.
        readonly property string lastOpenFolder: Session.existingParentFolder(RecentProjects.last)
        defaultProjectParentDirectory: lastOpenFolder !== "" ? lastOpenFolder : EaLogic.Utils.urlToLocalFile(String(StandardPaths.writableLocation(StandardPaths.DocumentsLocation)))
        // On the next turn: the new project replaces this page, dialog and all (AppState.afterChanges). The flag is
        // reset here, not only when the dialog has closed: this page goes before its closing ends, and the new page's
        // dialog would open again on a flag still set.
        onAccepted: {
            // Qualified: the handler also runs where only the dialog's id resolves.
            createDialog.untitledAccepted = true;
            ApplicationInfo.createProjectDialogEvent(3);
        }
        onReplaceAsked: (name, folder) => group.askReplace(name, folder)
    }

    // A project already at the chosen location (the owner, 2026-11-04): Replace writes the new one over it through
    // the ordinary save, so a refused write leaves the old project; Cancel returns to the form as typed. A question is
    // made for each asking and goes with it, so an answer reaches only the showing that asked, once, and only while
    // its Create life is the current one. An answered question stays tracked until its exit has ended (closed): a
    // handoff during that exit still retires it, so its focus restore cannot land on the next project.
    // `replaceAsk`: the current question, `{dialog, location, untitledId, life, answered}`, or null.
    property var replaceAsk: null
    function askReplace(name, folder) {
        group.retireReplaceAsk();
        const question = replaceAskComponent.createObject(Overlay.overlay, {
            projectName: name,
            folder: folder
        }) as AppDialog;
        // What it asks about: this location, for this dialog's request and this Create life.
        const ask = {
            dialog: question,
            location: createDialog.chosenLocation(),
            untitledId: createDialog.untitledId,
            life: group.createLife,
            answered: false
        };
        // Each handler names its own question.
        question.accepted.connect(() => group.answerReplace(ask, true));
        question.rejected.connect(() => group.answerReplace(ask, false));
        question.closed.connect(() => group.forgetReplaceAsk(ask));
        group.replaceAsk = ask;
        question.open();
    }
    function answerReplace(ask, accepted) {
        if (ask !== group.replaceAsk || ask.answered)
            return;
        ask.answered = true;
        if (!accepted || ask.life !== group.createLife || !ask.life.alive)
            return;
        // Replace confirms the folder it showed, for the request it asked for: once the form names another location or
        // answers another request, the form stays open as it is.
        if (createDialog.chosenLocation() !== ask.location || createDialog.untitledId !== ask.untitledId)
            return;
        // Untitled work replaces only the folder that is there now, as its operation records it (ADR-0100).
        if (ask.untitledId > 0)
            Session.approveUntitledReplace(ask.untitledId, ask.location);
        createDialog.replaceExisting = true;
        createDialog.accept();
    }
    // Its exit has ended, answered or not: nothing of it is left to retire.
    function forgetReplaceAsk(ask) {
        if (group.replaceAsk === ask)
            group.replaceAsk = null;
    }
    // Ends the question at once, also one answered and still closing (AppState.retirePopup finishes its exit).
    function retireReplaceAsk() {
        const ask = group.replaceAsk;
        if (ask === null)
            return;
        group.replaceAsk = null;
        AppState.retirePopup(ask.dialog);
    }
    Component {
        id: replaceAskComponent
        AppDialog {
            id: replaceProject
            objectName: "createProject.replace"
            property string projectName: ""
            property string folder: ""
            title: qsTr("Replace project?")
            standardButtons: Dialog.Yes | Dialog.Cancel
            contentWidth: AppSizes.fittedWidth([replaceText])
            contentHeight: replaceText.implicitHeight
            onAboutToShow: {
                const yes = replaceProject.standardButton(Dialog.Yes);
                yes.text = qsTr("Replace");
                yes.objectName = "createProject.replace.accept";
            }
            onClosed: replaceProject.destroy()

            EaElements.Label {
                id: replaceText
                width: replaceProject.contentWidth
                wrapMode: Text.Wrap
                text: qsTr("A project named %1 already exists in %2. Replace it?").arg(replaceProject.projectName).arg(replaceProject.folder)
            }
        }
    }

    Component {
        id: exportFolderComponent
        FolderDialog {
            objectName: "project.export.picker"
            property string program: ""
            title: qsTr("Choose where to create the %1 project folder").arg(program)
            currentFolder: DialogFolders.folder("exportProject", "")
        }
    }
}
