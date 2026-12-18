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
    readonly property bool planOpen: planned !== null && planned === patterns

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
        // One plan for the size, folder and replace answers and the files written.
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
        else
            folderDialog.open();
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
                allItem.hint = qsTr("%1 files").arg(save.patterns.allFiles());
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
                text: qsTr("This dataset")
                onTriggered: save.saveShown()
            }
            LoadMenuItem {
                id: allItem
                objectName: "mainArea.saveData.all"
                labelWidth: csvMenu.labelWidth
                fontIcon: "ed:stacked"
                text: qsTr("All datasets…")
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
            currentFolder = ApplicationInfo.imageFolder(String(DialogFolders.store.value("saveData", "")), Session.project ? Session.project.path : "", Session.project !== null && !Session.needsSaveAs);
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
    FolderDialog {
        id: folderDialog

        title: qsTr("Choose the folder for the pattern files")
        currentFolder: DialogFolders.folder("saveData", "")
        onAccepted: {
            DialogFolders.store.setValue("saveData", selectedFolder.toString());
            if (!save.planOpen)
                return;
            // Files of the same names already there are replaced only when the user says so; a refused plan
            // (-1) is refused again, with its reason, by saveAll.
            const existing = save.planned.allExisting(selectedFolder, save.plan);
            if (existing > 0) {
                replaceDialog.folder = selectedFolder;
                replaceDialog.existing = existing;
                replaceDialog.open();
            } else {
                save.planned.saveAll(selectedFolder, save.plan);
            }
        }
    }
    AppDialog {
        id: replaceDialog

        property url folder
        property int existing: 0

        objectName: "mainArea.saveData.replaceDialog"
        parent: Overlay.overlay
        modal: true
        title: qsTr("Replace %1 files?").arg(existing)
        standardButtons: Dialog.Yes | Dialog.Cancel
        contentWidth: AppSizes.messagesDialogContentWidth
        contentHeight: replaceText.implicitHeight
        onAboutToShow: standardButton(Dialog.Yes).text = qsTr("Replace")
        onAccepted: {
            if (save.planOpen)
                save.planned.saveAll(replaceDialog.folder, save.plan);
        }
        EaElements.Label {
            id: replaceText
            objectName: "mainArea.saveData.replaceDialog.text"
            width: replaceDialog.contentWidth
            wrapMode: Text.Wrap
            text: qsTr("%1 of the pattern files are already in this folder. Saving replaces them.").arg(replaceDialog.existing)
        }
    }
    AppDialog {
        id: sizeDialog

        objectName: "mainArea.saveData.sizeDialog"
        parent: Overlay.overlay
        modal: true
        title: save.planned ? qsTr("Save %1 pattern files?").arg(save.planned.allFiles()) : ""
        standardButtons: Dialog.Yes | Dialog.Cancel
        contentWidth: AppSizes.messagesDialogContentWidth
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
        visible: save.patterns !== null && save.patterns.saving
        closePolicy: Popup.NoAutoClose
        title: qsTr("Saving patterns")
        standardButtons: Dialog.Cancel
        contentWidth: AppSizes.messagesDialogContentWidth
        contentHeight: progressText.implicitHeight
        onRejected: save.patterns.cancel()
        EaElements.Label {
            id: progressText
            objectName: "mainArea.saveData.progress.text"
            width: progressDialog.contentWidth
            text: save.patterns ? qsTr("%1 of %2 datasets").arg(save.patterns.done).arg(save.patterns.total) : ""
        }
    }
}
