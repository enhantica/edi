// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// Beside Save image (edi ADR-0145): Save data as CSV on a pattern tab, a scan's with a menu of this dataset or all of
// them, and Save structure as CIF on the Structure tab. The desktop asks where, the browser downloads.
Row {
    id: save

    property ProjectViewModel project: null
    readonly property PatternExport patterns: project ? project.patternExport : null
    // What the shown tab holds: a pattern, a structure, or neither.
    property bool pattern: false
    property bool structure: false
    readonly property bool scan: project !== null && project.scan
    // The export every dataset's answers are about: the project's exporter and its plan when Save was chosen. Each
    // dialog acts on this one, and only while its project is still the open one.
    property PatternExport planned: null
    property int plan: 0
    // Where every dataset's files go is asked in this one.
    property FolderDialog folderDialog: null
    readonly property bool planOpen: planned !== null && planned === patterns
    // Saving every dataset reads the results as saved: unavailable while anything may write them.
    readonly property string allUnavailable: !project ? "" : project.fit && (project.fit.running || project.fit.waitingForData) ? qsTr("Unavailable while a fit runs: save every dataset when it ends") : project.saving ? qsTr("Unavailable while the project is saved or opened") : Session.opening ? qsTr("Unavailable while a project is opened") : ""

    spacing: AppSizes.toolbarSpacing

    // The data is taken when asked, so a dataset shown later does not end up under this name.
    function saveShown(): void {
        const name = save.patterns.captureShown();
        if (name === "")
            return;
        if (WebFiles.available)
            save.patterns.saveShown("");
        else
            fileDialog.ask(false, name);
    }
    function saveAll(): void {
        // One plan for the size and folder answers and the files written.
        save.planned = save.patterns;
        save.plan = save.planned.planAll();
        if (save.plan === 0)
            return;
        if (save.planned.allLarge())
            sizeDialog.open();
        else
            save.chooseFolder();
    }
    function chooseFolder(): void {
        if (!save.planOpen)
            return;
        if (WebFiles.available)
            save.planned.saveAll("", save.plan);
        else {
            // A new one each time: a folder dialog keeps the folder it was first opened in.
            if (save.folderDialog !== null)
                save.folderDialog.destroy();
            save.folderDialog = folderDialogComponent.createObject(save, {
                currentFolder: DialogFolders.outputFolder(String(DialogFolders.store.value("saveData", "")))
            }) as FolderDialog;
            save.folderDialog.open();
        }
    }

    ChartToolButton {
        id: csvButton

        objectName: "mainArea.saveData"
        visible: save.pattern
        enabled: save.patterns !== null && !save.patterns.saving
        fontIcon: "fa-solid:file-csv"
        toolTip: qsTr("Save this pattern's data as CSV")
        checked: csvMenu.opened
        onClicked: !save.scan ? save.saveShown() : csvMenu.opened ? csvMenu.close() : csvMenu.open()

        // As the sidebar width's menu, above its button: the corner has no room below.
        EaElements.Menu {
            id: csvMenu

            objectName: "mainArea.saveData.menu"
            y: -height - AppSizes.toolbarSpacing
            bottomPadding: 0
            width: Math.ceil(Math.max(thisItem.implicitWidth, allItem.implicitWidth)) + leftPadding + rightPadding
            readonly property real labelWidth: Math.ceil(Math.max(thisItem.labelImplicitWidth, allItem.labelImplicitWidth)) + EaStyle.Sizes.fontPixelSize * 0.25
            onAboutToShow: {
                thisItem.hint = save.patterns.shownName();
                allItem.hint = save.allUnavailable !== "" ? "" : qsTr("%1 files").arg(save.patterns.allFiles());
            }

            LoadMenuHeader {
                first: true
                text: qsTr("Save data as CSV")
            }
            LoadMenuItem {
                id: thisItem
                objectName: "mainArea.saveData.this"
                labelWidth: csvMenu.labelWidth
                fontIcon: "ed:pattern"
                text: qsTr("This dataset…")
                onTriggered: save.saveShown()
            }
            LoadMenuItem {
                id: allItem
                objectName: "mainArea.saveData.all"
                labelWidth: csvMenu.labelWidth
                fontIcon: "ed:stacked"
                text: qsTr("All datasets…")
                allowed: save.allUnavailable === ""
                toolTip: save.allUnavailable
                onTriggered: save.saveAll()
            }
        }
    }
    ChartToolButton {
        objectName: "mainArea.saveStructure"
        visible: save.structure
        enabled: save.patterns !== null
        fontIcon: "fa-solid:file-code"
        toolTip: qsTr("Save this structure as a CIF file")
        onClicked: {
            if (WebFiles.available)
                save.patterns.saveStructure("");
            else
                fileDialog.ask(true, save.patterns.structureName());
        }
    }

    FileDialog {
        id: fileDialog

        property bool cif: false
        // The project it was opened for: an answer after another one opened saves nothing.
        property PatternExport patterns: null

        function ask(cif: bool, name: string): void {
            fileDialog.cif = cif;
            fileDialog.patterns = save.patterns;
            currentFolder = DialogFolders.outputFolder(String(DialogFolders.store.value("saveData", "")));
            currentFile = currentFolder + "/" + encodeURIComponent(name);
            open();
        }

        title: cif ? qsTr("Save structure as CIF") : qsTr("Save data as CSV")
        fileMode: FileDialog.SaveFile
        defaultSuffix: cif ? "cif" : "csv"
        nameFilters: cif ? [qsTr("CIF files (*.cif)")] : [qsTr("CSV files (*.csv)")]
        onAccepted: {
            DialogFolders.remember("saveData", selectedFile);
            if (patterns === null || patterns !== save.patterns)
                return;
            if (cif)
                patterns.saveStructure(selectedFile);
            else
                patterns.saveShown(selectedFile);
        }
        onRejected: {
            if (!cif && patterns !== null)
                patterns.forgetShown();
        }
    }
    Component {
        id: folderDialogComponent

        // The files go into a new folder made in the chosen one, so no file there is replaced.
        FolderDialog {
            title: qsTr("Choose where to save the pattern files")
            onAccepted: {
                DialogFolders.store.setValue("saveData", selectedFolder.toString());
                if (save.planOpen)
                    save.planned.saveAll(selectedFolder, save.plan);
            }
        }
    }
    AppDialog {
        id: sizeDialog

        objectName: "mainArea.saveData.sizeDialog"
        parent: Overlay.overlay
        modal: true
        title: save.planned ? qsTr("Save %1 pattern files?").arg(save.planned.allFiles()) : ""
        standardButtons: Dialog.Yes | Dialog.Cancel
        contentWidth: AppSizes.fittedWidth([sizeText])
        contentHeight: sizeText.implicitHeight
        onAboutToShow: standardButton(Dialog.Yes).text = qsTr("Continue")
        onAccepted: save.chooseFolder()
        EaElements.Label {
            id: sizeText
            objectName: "mainArea.saveData.sizeDialog.text"
            width: sizeDialog.contentWidth
            wrapMode: Text.Wrap
            text: save.planned ? qsTr("This will write %1 CSV files, %2.").arg(save.planned.allFiles()).arg(save.planned.allSize()) : ""
        }
    }
    // While every dataset is calculated and written.
    AppDialog {
        id: progressDialog

        objectName: "mainArea.saveData.progress"
        parent: Overlay.overlay
        modal: true
        // Opened and closed with the save. Its Cancel has no reject role, so only the save's end closes it: a Cancel
        // refused because the files are already being put in place leaves it open and says why.
        property string refusal: ""

        closePolicy: Popup.NoAutoClose
        title: qsTr("Saving patterns")
        contentWidth: AppSizes.messagesDialogContentWidth
        contentHeight: progressText.implicitHeight
        footer: EaElements.DialogButtonBox {
            EaElements.Button {
                objectName: "mainArea.saveData.progress.cancel"
                fontIcon: "ed:close"
                text: qsTr("Cancel")
                // Once the files are being put in place the save can no longer be stopped.
                enabled: save.patterns !== null && !save.patterns.finishing && progressDialog.refusal === ""
                DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
                onClicked: {
                    if (save.patterns && !save.patterns.cancel())
                        progressDialog.refusal = qsTr("The files are already being put in place, so the save can no longer be cancelled");
                }
            }
        }
        EaElements.Label {
            id: progressText
            objectName: "mainArea.saveData.progress.text"
            width: progressDialog.contentWidth
            // The progress is a status line; a refusal reads as the message it is.
            color: progressDialog.refusal === "" ? EaStyle.Colors.themeForegroundMinor : EaStyle.Colors.themeForeground
            text: !save.patterns ? "" : progressDialog.refusal !== "" ? progressDialog.refusal : save.patterns.finishing ? qsTr("Saving…") : qsTr("%1 of %2 datasets").arg(save.patterns.done).arg(save.patterns.total)
        }
        Connections {
            target: save.patterns

            function onSavingChanged(): void {
                if (save.patterns.saving) {
                    progressDialog.refusal = "";
                    progressDialog.open();
                } else {
                    progressDialog.close();
                }
            }
        }
    }
}
