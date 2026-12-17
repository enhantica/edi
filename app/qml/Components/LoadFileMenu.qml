// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQml
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The one menu that loads measured data or an instrument file (ADR-0017 §4): a line for each program or kind of file
// with the extensions it takes, then, for measured data, the series, folder and online lines. It owns the lines; the
// user of the menu opens the chooser with the family it is given. Items declared inside it come after its own.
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
    // The start of every line's objectName: `<namePrefix>.<family key>`, and `<namePrefix>Series` and so on.
    required property string namePrefix
    // Whether the file lines can be used now, and the folder line besides.
    property bool canLoad: true
    property bool canLoadFolder: true

    // A family is {key, name, extensions, nameFilter, available}.
    signal familyChosen(var family)
    signal seriesChosen(var families)
    signal folderChosen
    signal onlineChosen
    signal addressChosen

    readonly property bool measured: loadMenu.kind === LoadFileMenu.MeasuredData
    readonly property var families: loadMenu.measured ? FileFamilies.measured(loadMenu.sampleForm) : FileFamilies.instrument()

    // Every line in its order: the families, then for measured data the ways to load more than a file.
    readonly property var lines: {
        const listed = loadMenu.families.map(family => ({
                    family: family,
                    name: `${loadMenu.namePrefix}.${family.key}`,
                    icon: "ed:data-source",
                    text: qsTr("%1…").arg(family.name),
                    hint: family.extensions.join(" "),
                    toolTip: !family.available ? qsTr("This build cannot read %1 files").arg(family.name) : loadMenu.measured ? qsTr("One file, or several: several ask whether they are separate experiments, a scan or a series") : qsTr("Replace the instrument resolution with one from a %1 file").arg(family.name),
                    choose: () => loadMenu.familyChosen(family)
                }));
        if (!loadMenu.measured)
            return listed;
        return listed.concat([
            // Several files, asked as a series of joint fits first (the owner, 2026-11-16).
            {
                name: `${loadMenu.namePrefix}Series`,
                icon: "ed:duplicate-an-item",
                text: qsTr("Several files as a series…"),
                hint: qsTr("Series of joint fits"),
                toolTip: qsTr("Choose the files of every point: they are grouped by name, one experiment for each name pattern"),
                choose: () => loadMenu.seriesChosen(loadMenu.families.filter(family => family.available))
            },
            {
                name: `${loadMenu.namePrefix}Folder`,
                icon: "ed:open-folder",
                text: qsTr("Folder as a series…"),
                hint: Session.optionLabel("fitting_mode.type", "sequential"),
                toolTip: qsTr("Load every dataset in a folder, then choose Sequential in Analysis"),
                folder: true,
                choose: () => loadMenu.folderChosen()
            },
            {
                name: `${loadMenu.namePrefix}Web`,
                icon: "ed:online-sources",
                text: qsTr("From online database…"),
                hint: "EasyDiffraction",
                toolTip: qsTr("Search EasyDiffraction's collection for measured data"),
                choose: () => loadMenu.onlineChosen()
            },
            {
                name: `${loadMenu.namePrefix}Address`,
                icon: "ed:online-sources",
                text: qsTr("From web address…"),
                hint: qsTr("Link to a file or folder"),
                toolTip: qsTr("Load measured data from the web address of a file, or of a folder with data files"),
                choose: () => loadMenu.addressChosen()
            }
        ]);
    }

    // As wide as its widest item, never the cell it opens from: every label and hint shows whole (LoadMenuItem's
    // implicitWidth; a Menu's own does not follow its items').
    readonly property real labelWidth: {
        let widest = EaStyle.Sizes.fontPixelSize * 7.5;
        for (let i = 0; i < count; ++i) {
            const entry = itemAt(i) as LoadMenuItem;
            if (entry)
                widest = Math.max(widest, entry.labelImplicitWidth);
        }
        return Math.ceil(widest) + EaStyle.Sizes.fontPixelSize * 0.25;
    }
    width: {
        let widest = EaStyle.Sizes.fontPixelSize * 24;
        for (let i = 0; i < count; ++i) {
            const entry = itemAt(i);
            if (entry)
                widest = Math.max(widest, entry.implicitWidth);
        }
        return Math.ceil(widest) + leftPadding + rightPadding;
    }
    bottomPadding: 0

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
            enabled: loadMenu.canLoad && (line.modelData.family?.available ?? true) && (!line.modelData.folder || loadMenu.canLoadFolder)
            labelWidth: loadMenu.labelWidth
            hintRight: true
            rightPadding: leftPadding
            fontIcon: line.modelData.icon
            text: line.modelData.text
            hint: line.modelData.hint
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
