// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQml
import QtQuick
import QtQuick.Templates as T

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The one menu that loads measured data or an instrument file (ADR-0017 §4): a line for each place the files come from.
// Which kinds of file edi reads is the file chooser's list, from the families the menu hands over. It owns the lines;
// the user of the menu opens the chooser. Items declared inside it come after its own.
EaElements.Menu {
    // Not `menu`: in a line that name is the MenuItem's own property.
    id: loadMenu

    enum Kind {
        MeasuredData,
        InstrumentFile
    }
    property int kind: LoadFileMenu.MeasuredData
    // "powder" or "single crystal", as an experiment's sampleFormToken: which data families apply. The menu needs no
    // experiment, so it can be shown before one exists.
    property string sampleForm: "powder"
    title: Session.categoryTitle(loadMenu.measured ? "data" : "instrument_file")
    // The start of every line's objectName: `<namePrefix>Files`, `<namePrefix>Folder` and so on.
    required property string namePrefix
    // Whether the lines can be used now, and the folder line besides.
    property bool canLoad: true
    property bool canLoadFolder: true

    // The families this build reads, each {key, name, extensions, nameFilter, available}.
    signal filesChosen(var families)
    signal folderChosen
    signal onlineChosen
    signal addressChosen

    readonly property bool measured: loadMenu.kind === LoadFileMenu.MeasuredData
    readonly property var families: (loadMenu.measured ? FileFamilies.measured(loadMenu.sampleForm) : FileFamilies.instrument()).filter(family => family.available)

    // Every line in its order.
    readonly property var lines: !loadMenu.measured ? [
        {
            name: `${loadMenu.namePrefix}File`,
            icon: "ed:data-source",
            text: qsTr("From a file on this computer…"),
            toolTip: qsTr("Replace the instrument resolution with one from a file"),
            choose: () => loadMenu.filesChosen(loadMenu.families)
        }
    ] : [
        {
            name: `${loadMenu.namePrefix}Files`,
            icon: "ed:data-source",
            text: qsTr("From files on this computer…"),
            toolTip: qsTr("One file or several"),
            choose: () => loadMenu.filesChosen(loadMenu.families)
        },
        {
            name: `${loadMenu.namePrefix}Folder`,
            icon: "ed:open-folder",
            text: qsTr("From a folder on this computer…"),
            toolTip: qsTr("Every data file in a folder"),
            folder: true,
            choose: () => loadMenu.folderChosen()
        },
        {
            name: `${loadMenu.namePrefix}Web`,
            icon: "ed:online-sources",
            text: qsTr("From EasyDiffraction database…"),
            toolTip: qsTr("Search EasyDiffraction's collection for measured data"),
            choose: () => loadMenu.onlineChosen()
        },
        {
            name: `${loadMenu.namePrefix}Address`,
            icon: "ed:online-sources",
            text: qsTr("From web address…"),
            toolTip: qsTr("Load measured data from the web address of a file, or of a folder with data files"),
            choose: () => loadMenu.addressChosen()
        }
    ]

    // As wide as its widest item, never the cell it opens from and no wider: every label shows whole (LoadMenuItem's
    // implicitWidth; a Menu's own does not follow its items').
    readonly property real labelWidth: {
        let widest = 0;
        for (let i = 0; i < count; ++i) {
            const entry = itemAt(i) as LoadMenuItem;
            if (entry)
                widest = Math.max(widest, entry.labelImplicitWidth);
        }
        return Math.ceil(widest) + EaStyle.Sizes.fontPixelSize * 0.25;
    }
    width: {
        let widest = 0;
        for (let i = 0; i < count; ++i) {
            const entry = itemAt(i);
            if (entry)
                widest = Math.max(widest, entry.implicitWidth);
        }
        return Math.ceil(widest) + leftPadding + rightPadding;
    }
    bottomPadding: 0
    // Above the dialog it opens from: Create experiment's buttons open the tables' own menus.
    onAboutToShow: z = AppState.popupLevel(parent, T.Overlay.overlay)

    LoadMenuHeader {
        first: true
        text: loadMenu.title
    }
    component Line: LoadMenuItem {
        required property int index
        required property var modelData
    }
    Instantiator {
        model: loadMenu.lines
        delegate: Line {
            id: line

            objectName: line.modelData.name
            enabled: loadMenu.canLoad && (!line.modelData.folder || loadMenu.canLoadFolder)
            labelWidth: loadMenu.labelWidth
            rightPadding: leftPadding
            fontIcon: line.modelData.icon
            text: line.modelData.text
            toolTip: line.modelData.toolTip
            onTriggered: loadMenu.lines[line.index].choose()
        }
        // After the header and the lines before it: on a page loaded in the background the lines come in any order.
        onObjectAdded: (index, object) => {
            let at = 1;
            while (at < loadMenu.count && (loadMenu.itemAt(at) as Line)?.index < index)
                ++at;
            loadMenu.insertItem(at, object as LoadMenuItem);
        }
        onObjectRemoved: (index, object) => loadMenu.removeItem(object as LoadMenuItem)
    }
}
