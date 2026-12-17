// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// Experiments (N) (easydiffractionbeta Pages/Experiment/SideBarBasic/Experiments.qml; edi ADR-0134): the project's
// experiments, one current, each a measurement setup with one or more datasets: how the last fit ended on it (Fit), its
// type's chips, its datasets as ×N (Load ▾ while it has no measured data) and its Instrument file (its name ▾,
// or Load ▾: edi ADR-0129, its state table). The current one's
// datasets are listed in the Datasets group below. Under the table: Create experiment (a new experiment without data, a
// simulation), Load experiment (`.edi` block files, each with its type, data and parameters) and Duplicate experiment.
// The data menus here serve the Datasets group too. Create, Load and Load data are each one undoable step.
SideBarGroup {
    id: group
    property var pickerLife: ({
            alive: true
        })

    property ProjectViewModel project: null
    // Its page and sidebar tab are current (a scan's rows are read where the Datasets group shows them).
    property bool pageShown: false
    onProjectChanged: {
        // An online batch's wait ends unannounced with the project that started its load (pendingOnlineEntries).
        if (group.pendingOnlineEntries !== null && group.pendingOnlineEntries.project !== group.project)
            group.pendingOnlineEntries = null;
    }
    Component.onDestruction: ApplicationInfo.formPickerDestroyed()
    // A scan or a series is one experiment; its datasets are listed in the Datasets group.
    readonly property bool scan: project !== null && project.scan
    readonly property bool series: project !== null && project.series
    // Whether an instrument file can be loaded into it: a powder experiment, or a series' bank.
    function holdsInstrument(experiment: ExperimentViewModel): bool {
        return (!scan || series) && experiment !== null && experiment.holdsInstrument;
    }
    // Wide enough for the title, and for the half circle and "fitted/total" of the experiment with the most datasets.
    readonly property int mostDatasets: {
        const rows = project ? project.experimentGroups : null;
        let most = 0;
        for (let row = 0; rows && row < rows.count && project.datasets.count >= 0; ++row)
            most = Math.max(most, Number(rows.text(row, "datasetCount")));
        return most;
    }
    readonly property real fitColumnWidth: Math.ceil(Math.max(fitTitle.advanceWidth, mostDatasets > 1 ? fitCount.advanceWidth + EaStyle.Sizes.mediumIconPixelSize + EaStyle.Sizes.fontPixelSize * 0.5 : 0)) + AppSizes.tableCellMargin * 2

    objectName: "group.experiments"
    title: project && project.experimentGroups.count > 0 ? qsTr("Experiments (%1)").arg(project.experimentGroups.count) : qsTr("Experiments")
    icon: "ed:experiment"
    // Open at the start, unlike the category groups (owner, 2026-10-05; edi ADR-0017 §3).
    collapsed: false

    TextMetrics {
        id: fitTitle
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        text: qsTr("Fitted")
    }
    TextMetrics {
        id: fitCount
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        text: `${group.mostDatasets}/${group.mostDatasets}`
    }

    Column {
        spacing: AppSizes.groupContentSpacing

        // One row per experiment (edi ADR-0134): No. · colour · Fit · Name · Type · Datasets · Instrument file · remove. The
        // current experiment's datasets are listed in the Datasets group below it.
        DataTable {
            id: table
            objectName: "experiments.list"
            defaultInfoText: qsTr("No experiments yet")
            sourceModel: group.project ? group.project.experimentGroups : null
            marksCurrentRow: true
            currentRow: group.project ? group.project.currentExperimentGroup : -1
            onRowActivated: row => group.project.selectExperimentGroup(row)

            // Advances on every change to the rows, so the widths follow a load that replaces a row or changes it in place.
            property int rowsRevision: 0
            Connections {
                target: group.project ? group.project.experimentGroups : null
                function onDataChanged() {
                    table.rowsRevision++;
                }
                function onRowsInserted() {
                    table.rowsRevision++;
                }
                function onRowsRemoved() {
                    table.rowsRevision++;
                }
            }
            // The chips' widths, as TagChip draws them: icon, gap, label, margins; fieldSpacing / 2 between chips.
            function chipsWidth(tags: var): real {
                let width = 0;
                for (const tag of tags ?? [])
                    width += Math.ceil(chipFont.advanceWidth(tag.label) + (tag.glyph ? EaStyle.Sizes.smallIconPixelSize + AppSizes.fieldSpacing / 2 : 0) + 2 * AppSizes.fieldSpacing) + AppSizes.fieldSpacing / 2;
                return width;
            }
            // The Instrument file cell's text at its narrowest: the file's name cut in its middle, or Load; nothing for an
            // experiment without an instrument resolution (a single crystal), nor in a scan.
            function instrumentText(experiment: ExperimentViewModel): string {
                if (!group.holdsInstrument(experiment))
                    return "";
                const file = experiment.instrumentFile;
                return file === "" ? qsTr("Load") : file.length > 13 ? file.slice(0, 6) + "…" + file.slice(-6) : file;
            }
            // A Load button's or a loaded file's text with its ▾, as LoadCellButton draws them.
            function loadWidth(text: string): real {
                return advance(text) + EaStyle.Sizes.fontPixelSize * 1.6;
            }
            // `cut`: a name at its narrowest, half a dozen characters at each end and the ellipsis, as TextCell cuts it.
            function widestRole(role: string, title: string, extra: real, cut = false): real {
                let widest = advance(title);
                const rows = group.project ? group.project.experimentGroups : null;
                for (let row = 0; rows && rowsRevision >= 0 && modelRevision >= 0 && row < rows.count; ++row) {
                    const text = role === "name" ? rows.text(row, role) : role === "instrument" ? instrumentText(rows.item(row, "experiment") as ExperimentViewModel) : "";
                    widest = Math.max(widest, role === "name" ? (cut && text.length > 12 ? Math.min(advance(text), advance(text.slice(0, 6) + "…" + text.slice(-6))) : advance(text)) : role === "instrument" ? (text !== "" ? loadWidth(text) : 0) : role === "datasetsTag" && table.loadsData(row) ? loadWidth(qsTr("Load")) : chipsWidth(rows.tagsAt(row, role)) + extra);
                }
                return Math.ceil(widest) + 2 * AppSizes.tableCellMargin;
            }
            readonly property real typeWidth: widestRole("typeTags", qsTr("Type"), caretWidth)
            readonly property real datasetsWidth: widestRole("datasetsTag", qsTr("Datasets"), caretWidth)
            // Only a powder experiment has an instrument file: without one there is no column (edi ADR-0135).
            readonly property bool showsInstrument: {
                const rows = group.project ? group.project.experimentGroups : null;
                for (let row = 0; rows && rowsRevision >= 0 && row < rows.count; ++row) {
                    if (group.holdsInstrument(rows.item(row, "experiment") as ExperimentViewModel))
                        return true;
                }
                return false;
            }
            readonly property real instrumentWidth: showsInstrument ? widestRole("instrument", qsTr("Instrument file"), 0) : 0
            // The Type column's width: its chips', or, when even the cut name leaves too little room, what is left; its
            // rows then show the chips that fit and "+N" (the owner, 2026-12-09).
            readonly property real typeColumnWidth: {
                const others = [numberColumnWidth, AppSizes.tableControlWidth, group.fitColumnWidth, widestRole("name", qsTr("Name"), 0, true), datasetsWidth, instrumentWidth, controlColumnWidth];
                const room = width - 2 * rowPadding - others.reduce((sum, column) => sum + column, 0) - others.length * EaStyle.Sizes.tableColumnSpacing;
                const least = chipsWidth([
                    {
                        "label": "+0"
                    }
                ]) + caretWidth + 2 * AppSizes.tableCellMargin;
                return Math.min(typeWidth, Math.max(least, Math.floor(room)));
            }
            // How many of a row's chips fit the Type column with a "+N" chip after them; -1 when all fit.
            function typeChipsShown(tags: var, column: real): int {
                const all = tags ?? [];
                const fits = shown => chipsWidth(shown) + caretWidth + 2 * AppSizes.tableCellMargin <= column + 0.5;
                if (fits(all))
                    return -1;
                for (let n = all.length - 1; n > 0; --n) {
                    if (fits(all.slice(0, n).concat([
                        {
                            "label": `+${all.length - n}`
                        }
                    ])))
                        return n;
                }
                return 0;
            }
            // The columns fit the sidebar at any width (the owner, 2026-12-09): the name gives way first, down to its cut
            // form, then the Type chips; every other column keeps its content's width, so the Datasets chip is
            // never cut; an instrument file's name is cut in its middle.
            readonly property real nameWidth: {
                const others = [numberColumnWidth, AppSizes.tableControlWidth, group.fitColumnWidth, typeColumnWidth, datasetsWidth, instrumentWidth, controlColumnWidth];
                const room = width - 2 * rowPadding - others.reduce((sum, column) => sum + column, 0) - others.length * EaStyle.Sizes.tableColumnSpacing;
                return Math.max(widestRole("name", qsTr("Name"), 0, true), Math.min(widestRole("name", qsTr("Name"), 0), Math.floor(room)));
            }
            // An experiment without measured data loads them from its Datasets cell.
            function loadsData(row: int): bool {
                const experiment = group.project ? group.project.experimentGroups.item(row, "experiment") as ExperimentViewModel : null;
                return !group.scan && experiment !== null && experiment.calculationOnly;
            }
            readonly property real caretWidth: EaStyle.Sizes.fontPixelSize * 1.2
            insetButtons: true
            autoColumnPadding: 0
            columns: [numberColumnWidth, AppSizes.tableControlWidth, group.fitColumnWidth, nameWidth, typeColumnWidth, showsInstrument ? datasetsWidth : -1, showsInstrument ? -1 : 0.001, controlColumnWidth]
            columnTypes: ["", "", "", "", "", "", "", ""]

            FontMetrics {
                id: chipFont
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize * 0.9
            }

            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    objectName: "experiments.header.fitted"
                    readonly property bool keepsAlignment: true
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Fitted")
                }
                EaComponents.ListViewLabel {
                    objectName: "experiments.header.name"
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Name")
                }
                EaComponents.ListViewLabel {
                    objectName: "experiments.header.type"
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Type")
                }
                EaComponents.ListViewLabel {
                    objectName: "experiments.header.datasets"
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Datasets")
                }
                EaComponents.ListViewLabel {
                    objectName: "experiments.header.instrument"
                    visible: table.showsInstrument
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Instrument file")
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignHCenter
                }
            }

            delegate: TableRow {
                id: row

                required property string name
                required property ExperimentViewModel experiment
                required property string fitOutcome
                required property int datasetCount
                required property int bankCount
                required property bool banked
                required property var typeTags
                required property var datasetsTag
                required property int firstDataset
                required property int fittedCount
                readonly property bool loadsData: !group.scan && row.experiment !== null && row.experiment.calculationOnly
                // Without the scan's folder its saved fit cannot be read: the Fitted cell says what the data's status says.
                readonly property string missingFolder: row.fitOutcome === "" && group.project !== null ? group.project.missingDataFolder : ""

                objectName: `experiments.row.${index}`
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    marksCurrentRow: true
                    text: row.index + 1
                }
                IconCell {
                    horizontalAlignment: Text.AlignHCenter
                    objectName: `experiments.color.${row.index}`
                    icon: "ed:experiment"
                    iconColor: String(AppColors.experimentFlask(Math.max(row.datasetCount, row.bankCount), row.firstDataset, group.project))
                    toolTip: qsTr("Experiment")
                }
                // Fitted: a status, never a control. One dataset, or all or none of several fitted: the round mark its
                // datasets show. Some of several: a half circle and "fitted/total" (the owner, 2026-12-08).
                IconCell {
                    objectName: `experiments.fit.${row.index}`
                    segments: {
                        const marks = FitOutcomes.experimentMark(row.fittedCount, row.datasetCount);
                        return partial && countMetrics.advanceWidth + EaStyle.Sizes.mediumIconPixelSize + EaStyle.Sizes.fontPixelSize * 0.5 > width - 2 * AppSizes.tableCellMargin ? marks.slice(0, 1) : marks;
                    }
                    TextMetrics {
                        id: countMetrics
                        font.family: EaStyle.Fonts.fontFamily
                        font.pixelSize: EaStyle.Sizes.fontPixelSize
                        text: `${row.fittedCount}/${row.datasetCount}`
                    }
                    readonly property bool partial: row.fittedCount > 0 && row.fittedCount < row.datasetCount
                    copyText: partial ? `${row.fittedCount}/${row.datasetCount}` : row.missingFolder ? qsTr("Data not found: %1").arg(row.missingFolder) : FitOutcomes.word(row.fitOutcome)
                    toolTip: row.loadsData ? qsTr("Load data to include this experiment in the fit") : partial ? qsTr("%1 of %2 datasets fitted").arg(row.fittedCount).arg(row.datasetCount) : row.missingFolder ? qsTr("Data not found: %1").arg(row.missingFolder) : FitOutcomes.word(row.fitOutcome)
                }
                // The experiment's name; one dataset's is its block's, and renaming it renames the block. A banked
                // dataset's name is its file group's, which no bank rename changes, so it is locked as in Datasets.
                TextCell {
                    editMember: row
                    editModel: group.project ? group.project.experimentGroups : null
                    editIndex: row.index
                    objectName: `experiments.name.${row.index}`
                    horizontalAlignment: Text.AlignLeft
                    value: row.name
                    // Not renamed here, but in the normal ink, as a structure's name (the owner, 2026-12-08).
                    locked: group.scan || row.datasetCount > 1 || row.banked
                    onActiveFocusChanged: ApplicationInfo.finishUiEvent(12, undefined)
                    onCommitted: text => row.experiment.name = text
                }
                // The experiment type's chips; a click opens Type of <experiment> (the owner, 2026-12-07).
                TypeTagsCell {
                    objectName: `experiments.type.${row.index}`
                    tags: row.typeTags
                    shownCount: table.typeChipsShown(row.typeTags, table.typeColumnWidth)
                    toolTip: qsTr("Change type")
                    onClicked: group.openType(row.index, row.experiment)
                }
                // ×N in the fitting mode's chip, or Load ▾ while the experiment has no measured data.
                Item {
                    property int horizontalAlignment: Text.AlignLeft
                    height: parent ? parent.height : 0
                    // The chip and its ▾ load more data, or replace the data of an experiment with one dataset, which has
                    // no Datasets group (the owner, 2026-12-08).
                    TypeTagsCell {
                        id: datasetsCell
                        objectName: `experiments.datasets.${row.index}`
                        anchors.fill: parent
                        visible: !row.loadsData
                        tags: [row.datasetsTag]
                        editable: row.experiment !== null && row.experiment.canLoadData
                        toolTip: row.datasetCount === 1 && !group.scan ? qsTr("Replace the measured data") : qsTr("Load more measured data")
                        onClicked: {
                            let experiment = row.experiment;
                            if (row.bankCount > 1) {
                                group.project.selectExperimentGroup(row.index);
                                experiment = group.project.currentExperiment;
                            }
                            group.openDataMenu(experiment, datasetsCell, row.datasetCount === 1 && !group.scan, row.datasetCount > 1 && !group.scan);
                        }
                    }
                    LoadCellButton {
                        id: loadDataButton
                        objectName: `experiments.loadData.${row.index}`
                        anchors.fill: parent
                        visible: row.loadsData
                        enabled: row.experiment !== null && row.experiment.canLoadData
                        toolTip: qsTr("Without data, edi calculates a pattern")
                        onClicked: anchor => group.openDataMenu(row.experiment, anchor, false)
                    }
                }
                // The instrument file (edi ADR-0129): its name as a selector once there is one, otherwise Load, each opening
                // the instrument menu; nothing for an experiment without an instrument resolution (a single crystal). A
                // row of several datasets or banks shows and changes the one it has selected, as its type does.
                InstrumentFileCell {
                    id: instrumentCell
                    visible: table.showsInstrument
                    prefix: "experiments"
                    rowIndex: row.index
                    experiment: group.project && group.project.currentExperimentGroup === row.index && group.project.currentExperiment ? group.project.currentExperiment : row.experiment
                    holds: group.holdsInstrument(experiment)
                    onMenuRequested: anchor => {
                        group.project.selectExperimentGroup(row.index);
                        group.openInstrumentMenu(instrumentCell.experiment, anchor, group.project.instrumentBlocks(row.index));
                    }
                }
                RowButtonCell {
                    horizontalAlignment: Text.AlignHCenter
                    objectName: `experiments.remove.${row.index}`
                    visible: !group.scan
                    fontIcon: "ed:fit-skipped-or-superseded"
                    toolTip: row.datasetCount > 1 ? qsTr("Remove this experiment and its datasets") : qsTr("Remove this experiment")
                    onClicked: group.project.removeExperimentGroup(row.index)
                }
            }
        }

        DataStatusRows {
            width: EaStyle.Sizes.sideBarContentWidth
            project: group.project
        }

        // Create, Load ▾ and Duplicate side by side at equal widths, Create first (the owner, 2026-10-11, 2026-11-03,
        // 2026-11-14). Load brings a full experiment from a file or from the web; measured data goes in through each
        // row's Data file cell.
        Row {
            id: buttons

            readonly property real buttonWidth: (EaStyle.Sizes.sideBarContentWidth - 2 * spacing) / 3
            // Whole labels where the longest fits beside its icon, else the short ones, the same on every button
            // (the owner, 2026-11-23: no label runs out of its button).
            readonly property bool wholeLabels: labelMetrics.advanceWidth + EaStyle.Sizes.fontPixelSize * 4 <= buttonWidth
            TextMetrics {
                id: labelMetrics
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize
                text: qsTr("Duplicate experiment")
            }

            spacing: EaStyle.Sizes.fontPixelSize

            EaElements.SideBarButton {
                id: createButton
                objectName: "experiments.create"
                width: buttons.buttonWidth
                enabled: group.project !== null && group.project.canCreateExperiment
                fontIcon: "ed:add-an-item"
                text: buttons.wholeLabels ? qsTr("Create experiment") : qsTr("Create")
                ToolTip.text: enabled ? qsTr("Add an experiment without data, to calculate its pattern or load data into") : qsTr("A scan project fits its one template experiment")
                onClicked: typeDialog.openCreate()
            }
            EaElements.SideBarButton {
                id: loadButton
                objectName: "experiments.load"
                width: buttons.buttonWidth
                enabled: group.project !== null
                fontIcon: "ed:upload"
                text: buttons.wholeLabels ? qsTr("Load experiment") : qsTr("Load")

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
                ToolTip.text: qsTr("Load a full experiment, with its type, data and parameters, from a file or from the web")
                onClicked: loadMenu.open()

                EaElements.Menu {
                    id: loadMenu
                    objectName: "experiments.load.menu"
                    y: loadButton.height
                    // Nothing below the last item (the owner, 2026-11-04).
                    bottomPadding: 0
                    width: Math.ceil(Math.max(loadButton.width, EaStyle.Sizes.fontPixelSize * 24, experimentAddressEntry.implicitWidth + leftPadding + rightPadding))
                    readonly property real labelWidth: Math.ceil(Math.max(experimentWebEntry.labelImplicitWidth, experimentAddressEntry.labelImplicitWidth))

                    LoadMenuHeader {
                        first: true
                        text: qsTr("Full experiment")
                    }
                    LoadMenuItem {
                        objectName: "experiments.load.experimentFile"
                        labelWidth: loadMenu.labelWidth
                        fontIcon: "ed:settings-file"
                        text: qsTr("From file…")
                        hint: ".edi .cif"
                        toolTip: qsTr("Load experiments from .edi or CIF files, each with its type, data and parameters")
                        // In the browser the files come through the page (edi ADR-0023).
                        onTriggered: ApplicationInfo.loadFormFiles(true)
                    }
                    LoadMenuItem {
                        id: experimentWebEntry
                        objectName: "experiments.load.experimentWeb"
                        labelWidth: loadMenu.labelWidth
                        fontIcon: "ed:online-sources"
                        text: qsTr("From online database…")
                        hint: "EasyDiffraction"
                        toolTip: qsTr("Search EasyDiffraction's collection for a full experiment and open it")
                        onTriggered: onlineLoad.openFor("experiment", null)
                    }
                    LoadMenuItem {
                        id: experimentAddressEntry
                        objectName: "experiments.load.experimentAddress"
                        labelWidth: loadMenu.labelWidth
                        fontIcon: "ed:online-sources"
                        text: qsTr("From web address…")
                        hint: qsTr("Link to a file or folder")
                        toolTip: qsTr("Load a full experiment from the web address of its file")
                        onTriggered: webAddress.openFor("experiment", null)
                    }
                }
            }
            // A copy of the selected experiment with its data, named <name>_copy.
            EaElements.SideBarButton {
                objectName: "experiments.duplicate"
                width: buttons.buttonWidth
                enabled: group.project !== null && group.project.canCreateExperiment && group.project.currentExperiment !== null
                fontIcon: "ed:duplicate-an-item"
                text: buttons.wholeLabels ? qsTr("Duplicate experiment") : qsTr("Duplicate")
                ToolTip.text: group.scan ? qsTr("A scan project fits its one template experiment") : qsTr("Add a copy of the selected experiment, with its data")
                onClicked: group.project.duplicateExperiment()
            }
        }
    }

    // One instrument menu for every row (edi ADR-0129): load the resolution from a file, replacing the row's, or save
    // it for another program.
    // `blocks`: the experiment blocks a loaded file fills, all of an experiment's banks or one (edi ADR-0135).
    function openInstrumentMenu(experiment, anchor, blocks) {
        instrumentMenu.target = experiment;
        instrumentMenu.blocks = blocks;
        instrumentMenu.popup(anchor, 0, anchor.height);
    }
    EaElements.Menu {
        id: instrumentMenu
        objectName: "experiments.instrumentMenu"
        property ExperimentViewModel target: null
        property var blocks: []
        readonly property bool canLoad: target !== null && target.canLoadInstrument
        bottomPadding: 0
        width: dataMenu.width
        // The same two items for every row (edi ADR-0129 state table).
        LoadMenuHeader {
            first: true
            text: Session.categoryTitle("instrument_file")
        }
        LoadMenuItem {
            objectName: "experiments.instrument.fromFile"
            enabled: instrumentMenu.canLoad
            labelWidth: dataMenu.labelWidth
            fontIcon: "ed:settings-file"
            text: qsTr("Load instrument file…")
            hint: ".irf .prm .instprm .par .cif"
            toolTip: qsTr("Replace the instrument resolution with one from FullProf, GSAS, GSAS-II, MAUD or a CIF with an instrument block")
            onTriggered: {
                instrumentDialog.experiment = instrumentMenu.target;
                instrumentDialog.blocks = instrumentMenu.blocks;
                // In a browser the page's own file chooser copies the file into memory (WebFiles).
                if (WebFiles.available) {
                    group.instrumentRequest = WebFiles.openFiles(".irf,.prm,.iparm,.instprm,.par,.mdb,.cif", false);
                    group.instrumentRequestProject = group.project;
                } else {
                    instrumentDialog.open();
                }
            }
        }
        // Any instrument saves, a fitted one as well as a loaded one: a standard's calibration is saved this way.
        LoadMenuItem {
            objectName: "experiments.instrument.export"
            enabled: instrumentMenu.target !== null && instrumentMenu.target.holdsInstrument
            labelWidth: dataMenu.labelWidth
            fontIcon: "ed:save"
            text: qsTr("Save instrument file as…")
            hint: ".irf .instprm"
            toolTip: qsTr("Write the instrument resolution as a FullProf or GSAS-II file")
            onTriggered: {
                exportInstrumentDialog.experiment = instrumentMenu.target;
                // In a browser there is no save dialog: the format is chosen from a menu and the file downloads as
                // <experiment>.<suffix>.
                if (WebFiles.available) {
                    exportFormatMenu.target = instrumentMenu.target;
                    exportFormatMenu.popup();
                } else {
                    exportInstrumentDialog.open();
                }
            }
        }
    }
    // The browser's save: each format the instrument can be written as, the file named after the experiment.
    EaElements.Menu {
        id: exportFormatMenu
        objectName: "experiments.instrumentExportMenu"
        property ExperimentViewModel target: null
        LoadMenuHeader {
            first: true
            text: qsTr("Save instrument file as")
        }
        Repeater {
            model: exportFormatMenu.target ? exportFormatMenu.target.instrumentExportFilters : []
            delegate: LoadMenuItem {
                required property string modelData
                required property int index
                // "FullProf (*.irf)": the program, and the suffix the file takes.
                readonly property string suffix: (modelData.match(/\*(\.[A-Za-z0-9]+)/) || ["", ""])[1]
                objectName: `experiments.instrumentExport.${index}`
                labelWidth: dataMenu.labelWidth
                fontIcon: "ed:save"
                text: modelData.replace(/\s*\(.*\)$/, "")
                hint: suffix
                onTriggered: {
                    const target = exportFormatMenu.target;
                    if (!target.exportInstrument(target.name + suffix))
                        Session.reportRefusal(target.lastError);
                }
            }
        }
    }
    // A chosen instrument file. With several banks in the file or the experiment, which bank goes where is shown first
    // (edi ADR-0135).
    function openInstrumentFile(experiment: ExperimentViewModel, blocks: var, path: string): void {
        if (experiment === null || project === null)
            return;
        const plan = project.planInstrumentLoad(path, blocks);
        if (plan.error !== "")
            Session.reportRefusal(plan.error);
        else if (!plan.direct)
            banksDialog.openFor(path, plan);
        else if (!project.loadInstrumentBanks(path, blocks, [plan.sources[0].bank]))
            Session.reportRefusal(project.lastError);
    }
    InstrumentBanksDialog {
        id: banksDialog
        parent: Overlay.overlay
        project: group.project
    }
    FileDialog {
        id: instrumentDialog
        property ExperimentViewModel experiment: null
        property var blocks: []
        title: qsTr("Load an instrument file")
        nameFilters: (experiment ? experiment.instrumentFileFilters : []).concat([qsTr("All files (*)")])
        fileMode: FileDialog.OpenFile
        currentFolder: DialogFolders.folder("loadInstrument", "")
        onAccepted: {
            DialogFolders.remember("loadInstrument", selectedFile);
            group.openInstrumentFile(experiment, blocks, ApplicationInfo.localPath(selectedFile));
        }
    }
    FileDialog {
        id: exportInstrumentDialog
        property ExperimentViewModel experiment: null
        title: qsTr("Save the instrument resolution")
        nameFilters: experiment ? experiment.instrumentExportFilters : []
        fileMode: FileDialog.SaveFile
        acceptLabel: qsTr("Save")
        currentFolder: DialogFolders.folder("loadInstrument", "")
        onAccepted: {
            DialogFolders.remember("loadInstrument", selectedFile);
            if (experiment !== null && !experiment.exportInstrument(ApplicationInfo.localPath(selectedFile)))
                Session.reportRefusal(experiment.lastError);
        }
    }

    // One Load data menu for every row (the owner, 2026-11-16): the same choices as before, into the row's experiment.
    // A Type cell's click: the experiment made current, then Type of <experiment>. The dialog shows, locks and writes
    // the one dataset the row selects, never the row's first.
    function openType(row: int, experiment: ExperimentViewModel): void {
        project.selectExperimentGroup(row);
        typeDialog.openType(project.currentExperiment ?? experiment, project.currentExperimentIndex);
    }
    ExperimentTypeDialog {
        id: typeDialog
        parent: Overlay.overlay
        project: group.project
        // The menu opens under Create experiment, the dialog having closed.
        onLoadDataRequested: group.openDataMenu(group.project.currentExperiment, createButton, false)
        onLoadInstrumentRequested: group.openInstrumentMenu(group.project.currentExperiment, createButton, group.project.instrumentBlocks(group.project.currentExperimentGroup))
    }
    // Added datasets join the experiment; any other route replaces the dataset's data. The intent is the menu's, and
    // goes to the project only when an item starts a load of files or a download: a menu, picker or dialog closed
    // without a choice leaves none behind, and a folder or series is always its own route.
    function openDataMenu(experiment: ExperimentViewModel, anchor: Item, replacing: bool, adding = false): void {
        if (group.project)
            group.project.setDataJoin(null);
        group.seriesWanted = false;
        dataMenu.target = experiment;
        dataMenu.replacing = replacing;
        dataMenu.adding = adding;
        dataMenu.popup(anchor, 0, anchor.height);
    }
    EaElements.Menu {
        id: dataMenu
        objectName: "experiments.load.dataMenu"
        property ExperimentViewModel target: null
        property bool replacing: false
        property bool adding: false
        // The menu's intent for the load an item starts.
        function join(target: ExperimentViewModel): void {
            if (group.project)
                group.project.setDataJoin(adding ? target : null);
        }
        bottomPadding: 0
        // As wide as its widest item, never the row's cell: every label and hint shows whole (LoadMenuItem's
        // implicitWidth; a Menu's own does not follow its items').
        width: {
            let widest = EaStyle.Sizes.fontPixelSize * 24;
            for (let i = 0; i < count; ++i) {
                const entry = itemAt(i);
                if (entry)
                    widest = Math.max(widest, entry.implicitWidth);
            }
            return Math.ceil(widest) + leftPadding + rightPadding;
        }
        readonly property real labelWidth: Math.max(EaStyle.Sizes.fontPixelSize * 7.5, Math.ceil(dataLabels.advanceWidth) + EaStyle.Sizes.fontPixelSize * 0.25)
        TextMetrics {
            id: dataLabels
            font.family: EaStyle.Fonts.fontFamily
            font.pixelSize: EaStyle.Sizes.fontPixelSize
            text: qsTr("Several files as a series…")
        }

        LoadMenuHeader {
            first: true
            text: dataMenu.replacing ? qsTr("Replace measured data") : Session.categoryTitle("data")
        }
        LoadMenuItem {
            objectName: "experiments.load.dataFile"
            labelWidth: dataMenu.labelWidth
            fontIcon: "ed:settings-file"
            text: qsTr("From file…")
            hint: group.dataTypes(dataMenu.target).join(" ")
            toolTip: qsTr("One file, or several: several ask whether they are separate experiments, a scan or a series")
            onTriggered: {
                const target = dataMenu.target;
                group.confirmScanReplacement(() => {
                    dataMenu.join(target);
                    group.chooseData(target);
                });
            }
        }
        // Several files, asked as a series of joint fits first (the owner, 2026-11-16).
        LoadMenuItem {
            objectName: "experiments.load.dataSeries"
            labelWidth: dataMenu.labelWidth
            fontIcon: "ed:duplicate-an-item"
            text: qsTr("Several files as a series…")
            hint: qsTr("Series of joint fits")
            toolTip: qsTr("Choose the files of every point: they are grouped by name, one experiment for each name pattern")
            onTriggered: {
                const target = dataMenu.target;
                // Asked as a series only once the scan replacement is confirmed: a declined one leaves no intent.
                group.confirmScanReplacement(() => {
                    group.seriesWanted = true;
                    group.chooseData(target);
                });
            }
        }
        LoadMenuItem {
            objectName: "experiments.load.dataFolder"
            labelWidth: dataMenu.labelWidth
            enabled: group.project !== null && !group.project.listingDatasetFolder
            fontIcon: "ed:open-folder"
            text: qsTr("Folder as a series…")
            hint: Session.optionLabel("fitting_mode.type", "sequential")
            toolTip: qsTr("Load every dataset in a folder, then choose Sequential in Analysis")
            onTriggered: {
                const target = dataMenu.target;
                group.confirmScanReplacement(() => ApplicationInfo.chooseDatasetFolder(dataFolderDialog, group.project, target));
            }
        }
        LoadMenuItem {
            objectName: "experiments.load.dataWeb"
            labelWidth: dataMenu.labelWidth
            fontIcon: "ed:online-sources"
            text: qsTr("From online database…")
            hint: "EasyDiffraction"
            toolTip: qsTr("Search EasyDiffraction's collection for measured data")
            onTriggered: {
                const target = dataMenu.target;
                const adding = dataMenu.adding;
                group.confirmScanReplacement(() => onlineLoad.openFor("data", target, adding));
            }
        }
        LoadMenuItem {
            objectName: "experiments.load.dataAddress"
            labelWidth: dataMenu.labelWidth
            fontIcon: "ed:online-sources"
            text: qsTr("From web address…")
            hint: qsTr("Link to a file or folder")
            toolTip: qsTr("Load measured data from the web address of a file, or of a folder with data files")
            onTriggered: {
                const target = dataMenu.target;
                const adding = dataMenu.adding;
                group.confirmScanReplacement(() => webAddress.openFor("data", target, adding));
            }
        }
    }

    // Entries chosen From the web count as loaded once the load they were handed to, and no other, ends with the data in
    // the project; a decline, a refusal or a newer load replacing it ends it as not loaded.
    // The wait listens to the project that started the load: load numbers start again in a new project, so replacing the
    // project ends the wait without an announcement.
    property var pendingOnlineEntries: null
    Connections {
        target: group.pendingOnlineEntries !== null ? group.pendingOnlineEntries.project : null
        function onDataLoadSettled(load: int, loaded: bool) {
            const pending = group.pendingOnlineEntries;
            if (pending === null || load !== pending.load || pending.project !== group.project)
                return;
            group.pendingOnlineEntries = null;
            if (loaded)
                group.announceOnlineEntries(pending.origins);
        }
    }
    function announceOnlineEntries(origins) {
        for (const origin of origins)
            AppState.onlineEntryLoaded("data", origin.id);
    }
    // After a load route returned: `started` is whether it took the files; the entries wait for its load number.
    function settleOnlineEntries(started, origins) {
        group.pendingOnlineEntries = null;
        if (!started || origins.length === 0 || group.project === null)
            return;
        const load = group.project.startedDataLoad();
        if (load === 0)
            group.announceOnlineEntries(origins);
        else
            group.pendingOnlineEntries = {
                project: group.project,
                load: load,
                origins: origins
            };
    }

    OnlineLoadDialog {
        id: onlineLoad
        project: group.project
        onDatasetsReady: (files, experiment, origins, joining) => {
            if (experiment === null || group.project === null)
                return;
            group.seriesWanted = false;
            group.project.setDataJoin(joining ? experiment : null);
            group.askDatasets(experiment, files, origins);
        }
        onSeriesReady: (file, experiment, patterns) => group.askFileSeries(experiment, file, patterns)
    }
    WebAddressDialog {
        id: webAddress
        project: group.project
        // The check of an earlier address's files would answer under this one. A choice of local files stays.
        onSubmitted: if (group.checkedFiles !== null && group.checkedFiles.copy !== null)
            group.dropWaitingChoice()
        onDatasetsReady: (files, experiment, origins, joining, copy) => {
            if (experiment === null || group.project === null)
                return;
            group.seriesWanted = false;
            group.project.setDataJoin(joining ? experiment : null);
            group.askDatasets(experiment, files, origins, copy);
        }
        onSeriesReady: (file, experiment, patterns, copy) => group.askFileSeries(experiment, file, patterns, copy)
    }

    // Measured data goes into the selected experiment (the owner, 2026-11-04); the menu offers it only then.
    // Measured data loaded into a scan project replaces its scan (the owner, 2026-11-04): asked first, then `proceed`.
    function confirmScanReplacement(proceed) {
        if (!group.scan) {
            proceed();
            return;
        }
        const dialog = scanReplaceComponent.createObject(Overlay.overlay, {
            proceed: proceed
        }) as AppDialog;
        dialog.open();
    }

    // Measured data for the selected experiment from a folder of datasets or from the web.
    function chooseFolderForSelected() {
        if (project !== null && project.currentExperiment !== null)
            ApplicationInfo.chooseDatasetFolder(dataFolderDialog, project, project.currentExperiment);
    }
    function chooseWebDataForSelected() {
        if (project !== null && project.currentExperiment !== null) {
            const target = project.currentExperiment;
            confirmScanReplacement(() => onlineLoad.openFor("data", target));
        }
    }

    function chooseDataForSelected() {
        if (project !== null && project.currentExperiment !== null)
            chooseData(project.currentExperiment);
    }

    // Load data… for `experiment`: the file dialog, or in the browser the page's file chooser. The answer goes to
    // that experiment wherever its row is by then, and is refused if it has gone.
    // The file types From file… takes, for its hint and its choosers; From web… takes the same lists. The browser's chooser is one for
    // every experiment and lists the text formats only; the desktop's adds NeXus and HDF5 for a powder pattern.
    readonly property string dataFilter: ApplicationInfo.textDataTypes.join(",")
    readonly property var webTypes: group.dataFilter.split(",")
    readonly property var reflectionTypes: [".int", ".hkl", ".dat", ".txt"]
    readonly property var patternTypes: group.webTypes.filter(type => type !== ".int" && type !== ".hkl").concat(ApplicationInfo.hdf5DataTypes)
    function dataTypes(experiment): var {
        if (WebFiles.available)
            return group.webTypes;
        return experiment && experiment.sampleForm === ExperimentViewModel.SingleCrystal ? group.reflectionTypes : group.patternTypes;
    }
    function chooseData(experiment) {
        ApplicationInfo.chooseExperimentData(experiment);
    }

    // This page's browser file request and the project it was made for: only its own answer is used, and only
    // while that project is still open. `webDataExperiment`: the experiment a Load data… request is for, or null
    // for Load experiment.
    property int webRequest: 0
    property var webRequestProject: null
    property var webDataExperiment: null
    // The browser's request for an instrument file and the project it was made for.
    property int instrumentRequest: 0
    property var instrumentRequestProject: null
    Connections {
        target: WebFiles
        function onFolderOpened(request, folder) {
            ApplicationInfo.formDatasetFolderOpened(request, folder);
        }
        function onFilesOpened(request, files) {
            if (request !== 0 && request === group.instrumentRequest) {
                group.instrumentRequest = 0;
                if (group.instrumentRequestProject === group.project && files.length > 0)
                    group.openInstrumentFile(instrumentDialog.experiment, instrumentDialog.blocks, ApplicationInfo.localPath(files[0]));
                return;
            }
            ApplicationInfo.formFilesOpened(request, files, true);
        }
        function onFailed(request) {
            if (request === group.instrumentRequest)
                group.instrumentRequest = 0;
            ApplicationInfo.formFilesCancelled(request, true);
            group.project?.setDataJoin(null);
            group.seriesWanted = false;
        }
        function onCancelled(request) {
            if (request === group.instrumentRequest)
                group.instrumentRequest = 0;
            ApplicationInfo.formFilesCancelled(request, true);
            group.project?.setDataJoin(null);
            group.seriesWanted = false;
        }
    }

    FileDialog {
        id: loadDialog
        title: qsTr("Load experiments from CIF or .edi files")
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("Experiment files (*.cif *.edi)"), qsTr("CIF files (*.cif)"), qsTr("edi block files (*.edi)")]
        currentFolder: DialogFolders.folder("loadExperiment", "")
        onAccepted: {
            DialogFolders.remember("loadExperiment", selectedFiles[0]);
            group.project.loadExperiments(selectedFiles);
        }
    }

    // The dialog's answer goes to the experiment and the project it was opened for, and only while that project
    // is still the open one.
    FileDialog {
        id: dataDialog
        readonly property string patterns: group.dataTypes(dataDialog.experiment).map(type => "*" + type).join(" ")
        property var intent: null
        property var experiment: null
        property var project: null
        title: dataDialog.experiment && dataDialog.experiment.sampleForm === ExperimentViewModel.SingleCrystal ? qsTr("Load measured reflections from FullProf's .int or a plain h k l F² su file (.hkl, .dat or any other)") : qsTr("Load measured data from a plain two- or three-column file")
        nameFilters: dataDialog.experiment && dataDialog.experiment.sampleForm === ExperimentViewModel.SingleCrystal ? [qsTr("Reflection files (%1)").arg(dataDialog.patterns), qsTr("All files (*)")] : [qsTr("Data files (%1)").arg(dataDialog.patterns), qsTr("All files (*)")]
        // Several files at once (the owner, 2026-11-04): more than one asks how to load them.
        fileMode: FileDialog.OpenFiles
        currentFolder: DialogFolders.folder("loadData", "")
        onAccepted: {
            DialogFolders.remember("loadData", selectedFiles[0]);
            if (selectedFiles.length > 1 && dataDialog.experiment !== null && dataDialog.project === group.project) {
                const experiment = dataDialog.experiment;
                const files = selectedFiles;
                dataDialog.intent = null;
                group.askDatasets(experiment, files);
                return;
            }
            group.seriesWanted = false;  // one file is no series
            ApplicationInfo.acceptExperimentDataFile();
        }
        onRejected: {
            ApplicationInfo.rejectExperimentDataFile();
            group.project?.setDataJoin(null);
            group.seriesWanted = false;
        }
    }

    // One chosen file into `experiment`: a file holding a series asks first whether to load all its patterns. The
    // count comes from a worker; a newer choice replaces the one waiting for it.
    property var countedFile: null
    // The experiment the waiting choice is for, null once it is removed: the choice is then dropped.
    property ExperimentViewModel waitingExperiment: null
    function dropWaitingChoice() {
        group.countedFile = null;
        group.checkedFiles = null;
        group.waitingExperiment = null;
    }
    function loadDataFile(experiment, file) {
        group.dropWaitingChoice();
        const request = experiment && experiment.sampleForm !== ExperimentViewModel.SingleCrystal ? group.project.countFilePatterns(file) : 0;
        if (request === 0) {
            group.project.loadDataInto(experiment, file);
            return;
        }
        group.waitingExperiment = experiment;
        group.countedFile = {
            request: request,
            project: group.project,
            file: file
        };
    }
    // Whether copy or link is settled before the dialog, which then leaves its box out: `answer` was given in From web
    // address…, or the files were picked in the browser and can only be copied.
    function storageSettled(files, answer) {
        return answer !== null || group.project.filesMustCopy(files);
    }
    function askFileSeries(experiment, file, patterns, copy = null) {
        const dialog = fileSeriesComponent.createObject(Overlay.overlay, {
            project: group.project,
            experiment: experiment,
            file: file,
            patterns: patterns,
            fromAddress: copy !== null,
            copyAsked: group.storageSettled([file], copy),
            copy: copy ?? group.project.copiesByDefault([file])
        }) as AppDialog;
        dialog.open();
    }
    Connections {
        target: group.countedFile !== null ? group.countedFile.project : null
        function onFilePatternsCounted(request: int, patterns: int) {
            const counted = group.countedFile;
            if (counted === null || request !== counted.request)
                return;
            group.countedFile = null;
            const experiment = group.waitingExperiment;
            if (counted.project !== group.project || experiment === null)
                return;
            if (patterns < 2) {
                group.project.loadDataInto(experiment, counted.file);
                return;
            }
            group.askFileSeries(experiment, counted.file, patterns);
        }
    }

    FolderDialog {
        id: dataFolderDialog
        title: qsTr("Choose a folder of sequential-fit datasets")
        acceptLabel: qsTr("Use folder")
        currentFolder: DialogFolders.folder("loadData", "")
        onAccepted: {
            DialogFolders.remember("loadData", selectedFolder);
            ApplicationInfo.acceptDatasetFolder(dataFolderDialog, group.project, selectedFolder);
        }
    }

    // Load N datasets as (the owner, 2026-11-04): separate experiments, each a copy of the selected experiment's setup
    // named after its file, or one experiment with a scan, the selected experiment its template and the files its
    // datasets. Up to five files default to separate experiments, more to a scan.
    // Set by Several files as a series…: the next choice of several files is asked with that answer first.
    property bool seriesWanted: false
    // The datasets dialog for `files` (URLs) as a series, as Several files as a series… then a choice of files opens it.
    function askSeries(files) {
        if (group.project === null || group.project.currentExperiment === null)
            return;
        group.seriesWanted = true;
        group.askDatasets(group.project.currentExperiment, files);
    }
    // Every choice of several files comes here, from the desktop's or the browser's chooser or the web. They are checked on
    // a worker first: a NeXus file holding a series is refused, as these choices take one pattern per file, and GSAS files
    // are always copied.
    property var checkedFiles: null
    function askDatasets(experiment, files, origins = [], copy = null) {
        const series = group.seriesWanted;
        group.seriesWanted = false;
        group.dropWaitingChoice();
        const request = group.project.checkFilesTogether(files, copy !== null);
        if (request === 0) {
            group.openDatasets(experiment, files, origins, series, copy, false);
            return;
        }
        group.waitingExperiment = experiment;
        group.checkedFiles = {
            request: request,
            project: group.project,
            files: files,
            origins: origins,
            series: series,
            copy: copy,
            gsas: false
        };
    }
    Connections {
        target: group.checkedFiles !== null ? group.checkedFiles.project : null
        function onFilesRefused(request: int, reason: string) {
            if (group.checkedFiles !== null && request === group.checkedFiles.request && group.checkedFiles.project === group.project)
                webAddress.showRefusal(reason);
        }
        function onFilesHoldGsas(request: int) {
            if (group.checkedFiles !== null && request === group.checkedFiles.request)
                group.checkedFiles.gsas = true;
        }
        function onFilesChecked(request: int, accepted: bool) {
            const checked = group.checkedFiles;
            if (checked === null || request !== checked.request)
                return;
            group.checkedFiles = null;
            if (accepted && checked.project === group.project && group.waitingExperiment !== null)
                group.openDatasets(group.waitingExperiment, checked.files, checked.origins, checked.series, checked.copy, checked.gsas);
        }
    }
    function openDatasets(experiment, files, origins, series, copy, gsas) {
        // Copied by default for a small set, linked above 20 files or 50 MB (the owner, 2026-11-04). Files from a data
        // collection carry their entry and digest (`origins`): linked, they are downloaded again when a fit needs them.
        // Several experiments take many files as a series: a scan has one.
        const banks = group.project.experiments.count > 1 && files.length > 5;
        const joins = group.project.joinsData(experiment);
        const dialog = datasetsComponent.createObject(Overlay.overlay, {
            experiment: experiment,
            files: files,
            origins: origins,
            joining: !series && joins,
            asScan: !series && !joins && !banks && files.length > 5,
            asSeries: series || (banks && !joins),
            fromAddress: copy !== null,
            copyAsked: group.storageSettled(files, copy),
            gsas: gsas,
            copy: copy ?? group.project.copiesByDefault(files)
        }) as AppDialog;
        dialog.open();
    }

    // Made only while it is asked and destroyed once closed. A Component is no item of the group: the group sizes to
    // its one content column, and a second item (a Loader) left it an empty strip.
    Component {
        id: scanReplaceComponent
        AppDialog {
            id: scanReplace
            objectName: "datasets.replaceScan"
            property var proceed: null
            title: qsTr("Replace the scan")
            standardButtons: Dialog.Ok | Dialog.Cancel
            contentWidth: AppSizes.messagesDialogContentWidth
            onClosed: destroy()
            onAccepted: if (scanReplace.proceed)
                scanReplace.proceed()

            EaElements.Label {
                width: scanReplace.contentWidth
                wrapMode: Text.Wrap
                text: qsTr("This project is a scan. Loading measured data replaces its scan; Undo brings it back.")
            }
        }
    }
    // One file holding a series of patterns: all of them as a scan, by the route several files take, or the first.
    Component {
        id: fileSeriesComponent
        AppDialog {
            id: fileSeries
            objectName: "datasets.fileSeries"
            property ProjectViewModel project: null
            property ExperimentViewModel experiment: null
            property url file
            property int patterns: 0
            property bool copy: true
            property bool copyAsked: false
            property bool fromAddress: false
            // A scan fits one experiment, so a project of several takes the first pattern only.
            readonly property bool scanPossible: group.scan ? !group.series : group.project !== null && group.project.experiments.count === 1
            property bool firstOnly: false
            readonly property bool asScan: fileSeries.scanPossible && !fileSeries.firstOnly
            title: qsTr("Load %1 patterns as").arg(fileSeries.patterns)
            standardButtons: Dialog.Ok | Dialog.Cancel
            contentWidth: AppSizes.messagesDialogContentWidth
            contentHeight: fileSeriesColumn.implicitHeight
            onClosed: destroy()
            onAccepted: {
                if (fileSeries.project === null || fileSeries.project !== group.project)
                    return;
                const start = () => fileSeries.asScan ? group.project.loadDatasets(fileSeries.experiment, [fileSeries.file], true, fileSeries.copy) : group.project.loadFirstPattern(fileSeries.experiment, fileSeries.file, fileSeries.copy);
                if (fileSeries.fromAddress)
                    webAddress.loadAsked(start, fileSeries.copy);
                else
                    start();
            }

            Column {
                id: fileSeriesColumn
                width: fileSeries.contentWidth
                spacing: EaStyle.Sizes.fontPixelSize * 0.5

                ChoiceRadioButton {
                    id: allPatterns
                    objectName: "datasets.fileSeries.all"
                    width: fileSeriesColumn.width
                    enabled: fileSeries.scanPossible
                    text: qsTr("Sequential fit: one experiment for all patterns")
                    checked: fileSeries.asScan
                    onClicked: fileSeries.firstOnly = false
                }
                ChoiceNote {
                    objectName: "datasets.fileSeries.all.note"
                    box: allPatterns
                    text: fileSeries.scanPossible ? qsTr("First fit the first pattern in Single mode. When it is ready, choose Sequential in Analysis to fit them all. Evolution is available as soon as the scan is loaded.") : qsTr("A sequential fit takes one experiment. To load all patterns, keep only the template experiment in the project.")
                }
                ChoiceRadioButton {
                    id: firstPattern
                    objectName: "datasets.fileSeries.first"
                    width: fileSeriesColumn.width
                    text: qsTr("First pattern only")
                    checked: !fileSeries.asScan
                    onClicked: fileSeries.firstOnly = true
                }
                ChoiceNote {
                    objectName: "datasets.fileSeries.first.note"
                    box: firstPattern
                    text: qsTr("The experiment gets the first pattern in the file. The others are not loaded.")
                }
                Item {
                    visible: !fileSeries.copyAsked
                    width: 1
                    height: EaStyle.Sizes.fontPixelSize * 0.5
                }
                // For either choice: Load measured data does not ask it again.
                EaElements.CheckBox {
                    objectName: "datasets.fileSeries.copy"
                    visible: !fileSeries.copyAsked
                    ToolTip.text: fileSeries.asScan ? (fileSeries.copy ? qsTr("The file is copied into the project's folder.") : qsTr("The scan reads the file where it is; the project keeps the file's location.")) : (fileSeries.copy ? qsTr("The experiment holds its data in the project.") : qsTr("The experiment reads its file where it is; the project keeps the file's location."))
                    height: allPatterns.height
                    text: qsTr("Copy data into the project")
                    checked: fileSeries.copy
                    onToggled: fileSeries.copy = checked
                }
            }
        }
    }
    Component {
        id: datasetsComponent
        AppDialog {
            id: datasetsChoice
            objectName: "datasets.choice"
            property var files: []
            property ExperimentViewModel experiment: null
            // Added to an experiment as its datasets: the files are datasets of it, never experiments or a scan.
            property bool joining: false
            property bool asScan: false
            // A series of joint fits (edi ADR-0088 point 1): the files grouped by name into one experiment each, fitted
            // point by point; its folder is linked.
            property bool asSeries: false
            // The series' groups as a worker found them (previewSeriesGroups), shown before loading; OK waits for them.
            property int previewRequest: 0
            property string previewText: ""
            property bool previewValid: false
            function previewGroups() {
                datasetsChoice.previewText = "";
                datasetsChoice.previewValid = false;
                if (!datasetsChoice.joining && group.project !== null)
                    datasetsChoice.previewRequest = group.project.previewSeriesGroups(datasetsChoice.files);
            }
            // Grouped at once, whichever choice is taken: the dialog has room for the result and keeps its height. OK
            // waits for it only for a series.
            Component.onCompleted: {
                previewGroups();
                const ok = datasetsChoice.standardButton(Dialog.Ok);
                if (ok)
                    ok.enabled = datasetsChoice.acceptable;
            }
            Connections {
                target: group.project
                function onSeriesGroupsPreviewed(request, text, valid) {
                    if (request !== datasetsChoice.previewRequest)
                        return;
                    datasetsChoice.previewText = text;
                    datasetsChoice.previewValid = valid;
                }
            }
            readonly property bool acceptable: !datasetsChoice.asSeries || datasetsChoice.previewValid
            onAcceptableChanged: {
                const ok = datasetsChoice.standardButton(Dialog.Ok);
                if (ok)
                    ok.enabled = datasetsChoice.acceptable;
            }
            property bool copy: true
            // From web address… asked for these files: it shows why they were refused.
            property bool fromAddress: false
            property bool copyAsked: false
            property var origins: []
            // A scan's files are read from its folder, so a collection's files are copied for one (edi ADR-0069).
            // Separate experiments may keep their files linked, a powder pattern and a single crystal's reflections
            // alike; a file of several datasets is refused for linking when it is loaded.
            // Files from a web address link their address, digest and size like a collection's files (ADR-0130).
            // A collection entry of several files (a folder's row) links whole as one scan (ADR-0130), as a web folder's
            // row does by the folder's address (P4, P5). As separate experiments each file is linked by its own name.
            readonly property bool oneEntry: datasetsChoice.origins.length > 1 && (datasetsChoice.origins.every(origin => origin.id !== "" && origin.id === datasetsChoice.origins[0].id && origin.url === "") || datasetsChoice.origins.every(origin => (origin.folder ?? "") !== "" && origin.folder === datasetsChoice.origins[0].folder))
            // GSAS files are converted when they are loaded, so they are always copied (ADR-0136).
            property bool gsas: false
            readonly property bool mustCopy: datasetsChoice.gsas || (datasetsChoice.asSeries && group.project !== null && group.project.experiments.count > 1) || datasetsChoice.origins.length > 0 && (datasetsChoice.asSeries || (datasetsChoice.asScan && !datasetsChoice.oneEntry))
            title: qsTr("Load %1 datasets as").arg(files.length)
            standardButtons: Dialog.Ok | Dialog.Cancel
            contentWidth: AppSizes.messagesDialogContentWidth
            contentHeight: datasetsColumn.implicitHeight
            onClosed: destroy()
            onRejected: group.project?.setDataJoin(null)
            onAccepted: {
                if (group.project === null || datasetsChoice.experiment === null)
                    return;
                const origins = datasetsChoice.origins;
                const start = () => datasetsChoice.asSeries ? group.project.loadSeriesOfJointFits(datasetsChoice.experiment, datasetsChoice.files, datasetsChoice.copy || datasetsChoice.mustCopy) : group.project.loadDatasets(datasetsChoice.experiment, datasetsChoice.files, datasetsChoice.asScan, datasetsChoice.copy || datasetsChoice.mustCopy, origins);
                const started = datasetsChoice.fromAddress ? webAddress.loadAsked(start, datasetsChoice.copy || datasetsChoice.gsas) : start();
                group.settleOnlineEntries(started, origins);
            }

            Column {
                id: datasetsColumn
                width: datasetsChoice.contentWidth
                spacing: EaStyle.Sizes.fontPixelSize * 0.5

                ChoiceRadioButton {
                    id: jointChoice
                    objectName: "datasets.separate"
                    width: datasetsColumn.width
                    // Named by the fit each choice is for (the owner, 2026-11-04).
                    text: datasetsChoice.joining ? qsTr("Datasets of this experiment: one per file, fitted together") : qsTr("Joint fit: one experiment per file, fitted together")
                    checked: !datasetsChoice.asScan && !datasetsChoice.asSeries
                    onClicked: {
                        datasetsChoice.asScan = false;
                        datasetsChoice.asSeries = false;
                    }
                }
                ChoiceNote {
                    objectName: "datasets.separate.note"
                    box: jointChoice
                    text: datasetsChoice.joining ? qsTr("Each file is added to this experiment as a dataset of its own.") : qsTr("Each file becomes an experiment of its own, and Analysis is set to Joint.")
                }
                ChoiceRadioButton {
                    id: scanChoice
                    objectName: "datasets.scan"
                    visible: !datasetsChoice.joining
                    width: datasetsColumn.width
                    text: qsTr("Sequential fit: one experiment for all datasets")
                    checked: datasetsChoice.asScan && !datasetsChoice.asSeries
                    onClicked: {
                        datasetsChoice.asScan = true;
                        datasetsChoice.asSeries = false;
                    }
                }
                ChoiceNote {
                    objectName: "datasets.scan.note"
                    visible: !datasetsChoice.joining
                    box: scanChoice
                    text: qsTr("First fit the template dataset in Single mode. When it is ready, choose Sequential in Analysis to fit the folder. Evolution is available as soon as the scan is loaded.")
                }
                ChoiceRadioButton {
                    id: seriesChoice
                    objectName: "datasets.series"
                    visible: !datasetsChoice.joining
                    width: datasetsColumn.width
                    text: qsTr("Series of joint fits: one experiment per file name pattern, each point fitted jointly")
                    checked: datasetsChoice.asSeries
                    onClicked: {
                        datasetsChoice.asSeries = true;
                        datasetsChoice.asScan = false;
                    }
                }
                ChoiceNote {
                    objectName: "datasets.series.note"
                    visible: !datasetsChoice.joining
                    box: seriesChoice
                    text: qsTr("Each experiment shows its first point. Choose Sequential in Analysis to fit the points one after another.")
                }
                // The groups found, or why the files make none; its room stays while another choice is taken.
                ChoiceNote {
                    objectName: "datasets.series.groups"
                    visible: !datasetsChoice.joining
                    opacity: datasetsChoice.asSeries ? 1 : 0
                    box: seriesChoice
                    color: datasetsChoice.previewValid || datasetsChoice.previewText === "" ? EaStyle.Colors.themeForeground : EaStyle.Colors.red
                    text: datasetsChoice.previewText === "" ? qsTr("Grouping the files by name") : datasetsChoice.previewText
                }
                Item {
                    visible: copyBox.visible
                    width: 1
                    height: EaStyle.Sizes.fontPixelSize * 0.5
                }
                EaElements.CheckBox {
                    id: copyBox
                    objectName: "datasets.copy"
                    // Chosen already, it shows only where these files are copied although Link was chosen.
                    visible: !datasetsChoice.copyAsked || (datasetsChoice.mustCopy && !datasetsChoice.copy)
                    // What the choice means is its tool tip (the owner, 2026-11-04).
                    ToolTip.text: datasetsChoice.asSeries ? (copyBox.checked ? qsTr("The files are copied into the project's folder, a folder of the series' own.") : qsTr("The series reads the files where they are; the project keeps their folder's location.")) : datasetsChoice.asScan ? (copyBox.checked ? qsTr("The files are copied into the project's folder; the project must be saved and hold this one experiment.") : datasetsChoice.oneEntry ? qsTr("The scan keeps its collection entry and the checksum of its file list; the files stay in the data cache and are downloaded again when a fit needs them.") : qsTr("The scan reads the files where they are; the project keeps their folder's location.")) : (copyBox.checked ? qsTr("Each experiment holds its data in the project.") : datasetsChoice.origins.length > 0 ? qsTr("Each experiment keeps its collection entry and downloads the file again when a fit needs it.") : qsTr("Each experiment reads its file where it is; the project keeps the file's location."))
                    // The same spacing as between the two choices.
                    height: jointChoice.height
                    text: qsTr("Copy data into the project")
                    enabled: !datasetsChoice.mustCopy
                    checked: datasetsChoice.copy || datasetsChoice.mustCopy
                    onToggled: datasetsChoice.copy = checked
                }
                ChoiceNote {
                    objectName: "datasets.copy.note"
                    // Why the box cannot be changed, shown only then.
                    visible: datasetsChoice.mustCopy && copyBox.visible
                    box: copyBox
                    width: datasetsColumn.width - indent
                    text: datasetsChoice.gsas ? qsTr("GSAS data files are converted when they are loaded, so they are always copied.") : datasetsChoice.asScan ? qsTr("Files from several entries or addresses are always copied for a sequential fit.") : datasetsChoice.origins.length > 0 ? qsTr("Online files are always copied for a series of joint fits.") : qsTr("A series is always copied when the project has several experiments.")
                }
            }
        }
    }
}
