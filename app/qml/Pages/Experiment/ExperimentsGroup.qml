// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// Experiments (N) (easydiffractionbeta Pages/Experiment/SideBarBasic/Experiments.qml): the project's
// experiments, one current, each with how the last fit ended on it (Fit) and the file its data is in; under
// the table the selected experiment's type (ExperimentTypeGroup), then Create experiment (a new experiment without
// data, a simulation) and Load experiment (`.edi` block files, several at once, each with its type, data and
// parameters). Each row's Data file cell shows Load data… until it has measurements, then the filename. The Instrument file
// cell takes the instrument resolution from another program's file (edi ADR-0129, its state table): Load instrument… ▾
// while one can be loaded, the file's name ▾ once one is, and Export instrument… ▾ for an instrument fitted or edited
// in the project; every row's menu has the same two sections, an item that cannot act disabled. A series of joint fits lists a row per run, "5 banks" in its
// Data file cell; its banks are chosen with the Bank selector in the main view. Start marks the experiment a scan starts from. Create, Load and Load data are each one undoable step.
SideBarGroup {
    id: group
    property var pickerLife: ({
            alive: true
        })

    property ProjectViewModel project: null
    // Its page and sidebar tab are current; open, its table is on screen and a scan's rows get their values read
    // (ProjectViewModel.setExperimentListShown, edi ADR-0102 rule 6).
    property bool pageShown: false
    readonly property bool listShown: pageShown && !collapsed
    function reportListShown(): void {
        if (project)
            project.setExperimentListShown(group, listShown);
    }
    onListShownChanged: reportListShown()
    onProjectChanged: {
        reportListShown();
        // An online batch's wait ends unannounced with the project that started its load (pendingOnlineEntries).
        if (group.pendingOnlineEntries !== null && group.pendingOnlineEntries.project !== group.project)
            group.pendingOnlineEntries = null;
    }
    Component.onDestruction: {
        ApplicationInfo.formPickerDestroyed();
        if (project)
            project.setExperimentListShown(group, false);
    }
    // A scan project lists its datasets: No. · Fit · Datablock · File · one column per extract rule, with no
    // colour column and no remove button (one template experiment shows them all).
    readonly property bool scan: project !== null && project.scan
    // A series of joint fits (edi ADR-0088): a row per run, as a scan's files; its banks are chosen in the main view.
    readonly property bool series: project !== null && project.series
    // One column per extract rule, with its unit, from the table's own model. The table lays a row's cells out
    // by their place among the header's, so the header and each row repeat over the same list.
    readonly property var scanColumns: project ? project.experiments.columns : []
    // The Start and Fit columns are as wide as their titles or their boxes, with a cell's margin on both sides (T1).
    readonly property real startColumnWidth: Math.ceil(startTitle.advanceWidth) + AppSizes.tableCellMargin * 2
    // Its header or its check box, whichever is wider (the check box replaced the outcome icon, the owner, 2026-11-17).
    readonly property real fitColumnWidth: Math.ceil(Math.max(fitTitle.advanceWidth, EaStyle.Sizes.fontPixelSize * 1.7)) + AppSizes.tableCellMargin * 2

    objectName: "group.experiments"
    title: qsTr("Experiments (%1)").arg(project ? project.experiments.count : 0)
    icon: "ed:experiment"
    last: SideBarGroups.isLast(group)
    // Open at the start, unlike the category groups (owner, 2026-10-05; edi ADR-0017 §3).
    collapsed: false

    TextMetrics {
        id: startTitle
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        text: qsTr("Start")
    }
    TextMetrics {
        id: fitTitle
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        text: qsTr("Fit")
    }

    Column {
        spacing: AppSizes.groupContentSpacing

        DataTable {
            id: table
            objectName: "experiments.list"
            defaultInfoText: qsTr("No experiments yet")
            sourceModel: group.project ? group.project.experiments : null
            marksCurrentRow: true
            currentRow: group.project ? group.project.currentExperimentIndex : -1
            onRowActivated: row => ApplicationInfo.activateFormBlock(row, false)

            // A rename or loaded data measures the names again; a scan's other changes, hundreds of them, do not.
            property var rowTexts: []
            function readRow(row: int): string {
                const rows = group.project.experiments;
                return rows.text(row, "name") + "\n" + rows.text(row, "file") + (table.empty(row) ? "\n" : "");
            }
            onCountChanged: rowTexts = group.project ? Array.from({
                length: count
            }, (_, row) => readRow(row)) : []
            Connections {
                target: group.project ? group.project.experiments : null
                function onDataChanged(topLeft, bottomRight) {
                    let changed = false;
                    for (let row = topLeft.row; row <= bottomRight.row; ++row) {
                        const text = table.readRow(row);
                        changed = changed || table.rowTexts[row] !== text;
                        table.rowTexts[row] = text;
                    }
                    if (changed)
                        table.remeasure();
                }
            }
            // The row's room beside the columns of one width: what the name, the data file and the scan values share.
            readonly property real sharedRoom: {
                const own = [numberColumnWidth, group.scan && !group.series ? group.startColumnWidth : 0, AppSizes.tableControlWidth, group.fitColumnWidth, instrumentColumnWidth, group.scan ? 0 : controlColumnWidth].filter(column => column > 0);
                const columns = own.length + 2 + (group.scanColumns.length > 0 ? 1 : 0);
                return width - 2 * rowPadding - own.reduce((sum, column) => sum + column, 0) - (columns - 1) * EaStyle.Sizes.tableColumnSpacing;
            }
            // Whether a row shows the Load data button rather than its file.
            function empty(row: int): bool {
                const experiment = group.project && !group.scan ? group.project.experiments.item(row, "experiment") as ExperimentViewModel : null;
                return experiment !== null && experiment.calculationOnly;
            }
            // The widest of the first rows' names or files, each cut in its middle to ten characters (T10), half a dozen at
            // each end and the ellipsis, or whole.
            function widestText(role: string, title: string, cut: bool): real {
                let widest = modelRevision >= 0 ? advance(title) : 0;
                for (let row = 0; row < Math.min(count, measuredAtOnce); ++row) {
                    const text = group.project ? group.project.experiments.text(row, role) : "";
                    const whole = advance(text);
                    const shown = cut && text.length > 12 ? Math.min(whole, advance(text.slice(0, 6) + "…" + text.slice(-6))) : whole;
                    // A file's More button after it, less the gap round its box, or the button that loads one.
                    const tail = role === "name" || group.scan ? 0 : EaStyle.Sizes.fontPixelSize * 0.5 + EaStyle.Sizes.tableRowHeight - 2;
                    widest = Math.max(widest, role === "file" && table.empty(row) ? advance(qsTr("Load data…")) + EaStyle.Sizes.fontPixelSize * 1.2 : shown + tail);
                }
                return Math.ceil(widest) + 2 * AppSizes.tableCellMargin;
            }
            readonly property real nameLeast: widestText("name", qsTr("Datablock"), true)
            // The Instrument file column (none in a scan): its title, Load instrument… with its caret, or a file's name cut
            // as the data files' are, with its caret.
            readonly property real instrumentColumnWidth: {
                if (group.scan)
                    return 0;
                let widest = modelRevision >= 0 ? advance(qsTr("Instrument file")) : 0;
                for (let row = 0; row < Math.min(count, measuredAtOnce); ++row) {
                    const experiment = group.project ? group.project.experiments.item(row, "experiment") as ExperimentViewModel : null;
                    if (experiment === null || !experiment.holdsInstrument)
                        continue;
                    const text = experiment.instrumentFile;
                    const shown = text === "" ? advance(group.instrumentAction(experiment)) + EaStyle.Sizes.fontPixelSize * 1.2 : Math.min(advance(text), advance(text.slice(0, 6) + "…" + text.slice(-6))) + EaStyle.Sizes.fontPixelSize * 0.5 + EaStyle.Sizes.smallIconPixelSize;
                    widest = Math.max(widest, shown);
                }
                return Math.ceil(widest) + 2 * AppSizes.tableCellMargin;
            }
            // The data file column at its narrowest, and with every file's name whole (T5), a scan's Start word after it too.
            readonly property real fileLeast: widestText("file", qsTr("Data file"), true)
            readonly property real fileNatural: widestText("file", qsTr("Data file"), false) + (group.scan ? Math.ceil(EaStyle.Sizes.fontPixelSize * 0.5 + advance(qsTr("Start"))) : 0)
            // The row's room as the names, the data files and the scan values take it, the values one em apart (T1). Where it
            // does not hold them all, the values narrow first, their numbers with fewer digits, then the files and then the
            // names give way down to ten characters (T10). A row narrower than that closes the gaps between the values,
            // then shortens the files and the names further, since a number is never cut (T8); nothing passes the edge.
            readonly property var shares: {
                const values = group.scanColumns.length;
                let gap = contentGap;
                const room = () => sharedRoom - (values > 0 ? 2 * AppSizes.tableCellMargin + (values - 1) * gap : 0);
                const most = Math.ceil(Math.max(...group.scanColumns.concat("0000.000 K").map(text => advance(text))));
                const names = naturalTextColumnWidth("name", qsTr("Datablock"));
                let value = values > 0 ? Math.min(most, Math.max(Math.ceil(advance("000 K")), Math.floor((room() - names - fileNatural) / values))) : 0;
                let file = Math.max(fileLeast, Math.min(fileNatural, room() - values * value - names));
                let name = Math.max(nameLeast, Math.min(names, room() - values * value - file));
                const over = () => Math.max(0, name + file + values * value - room());
                if (values > 1)
                    gap = Math.max(EaStyle.Sizes.tableColumnSpacing, gap - Math.ceil(over() / (values - 1)));
                const shortest = EaStyle.Sizes.fontPixelSize * 3;
                file = Math.max(Math.min(file, shortest), file - over());
                name = Math.max(Math.min(name, shortest), name - over());
                if (values > 0)
                    value = Math.max(0, value - Math.ceil(over() / values));
                file = Math.max(0, file - over());
                return {
                    "name": name,
                    "file": file,
                    "value": value,
                    "gap": gap,
                    "values": values > 0 ? values * value + (values - 1) * gap + 2 * AppSizes.tableCellMargin : 0
                };
            }
            onSharesChanged: Qt.callLater(combineWidths)
            readonly property real nameColumnWidth: shares.name
            readonly property real fileColumnWidth: shares.file
            readonly property real valueWidth: shares.value
            readonly property real valuesWidth: shares.values
            insetButtons: true
            // The columns above are whole, their margins included.
            autoColumnPadding: 0
            // Datablock as wide as its widest name (ADR-0103 T5): a narrow row cuts the data file, never the datablock, and
            // the room goes to the data file and the scan values.
            columns: [numberColumnWidth, group.scan && !group.series ? group.startColumnWidth : 0.001, AppSizes.tableControlWidth, group.fitColumnWidth, nameColumnWidth, group.scan ? 0.001 : instrumentColumnWidth, group.scanColumns.length ? fileColumnWidth : -1, group.scanColumns.length ? -1 : 0.001, group.scan ? 0.001 : controlColumnWidth]
            // No column is measured from its rows, so a scan's rows changing one by one never measure rows again (ADR-0103
            // rule 4); the data file's long paths elide.
            columnTypes: ["", "", "", "", "", "", "", "", ""]

            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
                // Shown with its cells and hidden with them where there is no Start, so neither row places a spacing
                // for a column of no width (the owner, 2026-11-17).
                EaComponents.ListViewLabel {
                    visible: group.scan && !group.series
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Start")
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Fit")
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Datablock")
                }
                EaComponents.ListViewLabel {
                    readonly property real reservedWidth: table.instrumentColumnWidth
                    visible: !group.scan
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Instrument file")
                }
                EaComponents.ListViewLabel {
                    readonly property real reservedWidth: table.fileColumnWidth
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Data file")
                }
                // Keep the scan's repeated cells in one width-controlled column (ADR-0029).
                Item {
                    readonly property real reservedWidth: table.valuesWidth
                    property int horizontalAlignment: Text.AlignHCenter
                    visible: group.scanColumns.length > 0
                    height: parent.height
                    Row {
                        x: AppSizes.tableCellMargin
                        height: parent.height
                        spacing: table.shares.gap
                        Repeater {
                            property int horizontalAlignment: Text.AlignHCenter
                            model: group.scanColumns
                            delegate: Item {
                                id: column
                                required property string modelData
                                property int horizontalAlignment: Text.AlignHCenter
                                width: table.valueWidth
                                height: EaStyle.Sizes.tableRowHeight
                                // A scan value fitted to its column, in full on hover (NumberLabel).
                                NumberLabel {
                                    anchors.fill: parent
                                    horizontalAlignment: column.horizontalAlignment
                                    number: column.modelData
                                }
                            }
                        }
                    }
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    visible: !group.scan
                }
            }

            delegate: TableRow {
                id: row

                // A row in the table's visible part has its scan values read while the group shows
                // (watchExperimentRow, rule 6), under its index now, released with the project it was registered with.
                readonly property ListView ownList: ListView.view
                readonly property bool inView: ownList !== null && y + height > ownList.contentY && y < ownList.contentY + ownList.height
                property int watching: -1
                property var watchedProject: null
                function rewatch(): void {
                    if (watchedProject && watching >= 0)
                        watchedProject.watchExperimentRow(group, watching, false);
                    watchedProject = inView ? group.project : null;
                    watching = watchedProject ? row.index : -1;
                    if (watchedProject)
                        watchedProject.watchExperimentRow(group, watching, true);
                }
                onIndexChanged: rewatch()
                onInViewChanged: rewatch()
                Connections {
                    target: group
                    function onProjectChanged() {
                        row.rewatch();
                    }
                }
                Component.onCompleted: rewatch()
                Component.onDestruction: if (watchedProject && watching >= 0)
                    watchedProject.watchExperimentRow(group, watching, false)

                required property string name
                required property ExperimentViewModel experiment
                required property string fitOutcome
                required property string file
                required property var extracted
                required property bool isTemplate

                objectName: `experiments.row.${index}`
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    marksCurrentRow: true
                    text: row.index + 1
                }
                // The experiment a scan starts from (replaces Use as template; the owner, 2026-11-16): a scan's
                // template dataset; a series starts from its experiments' own values, its one row always marked.
                // Left-aligned under its header (the owner, 2026-11-17).
                Item {
                    property int horizontalAlignment: Text.AlignLeft
                    visible: group.scan && !group.series
                    height: parent ? parent.height : 0
                    EaElements.RadioButton {
                        id: startButton
                        objectName: `experiments.start.${row.index}`
                        anchors.left: parent.left
                        anchors.leftMargin: AppSizes.tableCellMargin
                        anchors.verticalCenter: parent.verticalCenter
                        visible: group.scan && !group.series
                        checked: row.isTemplate
                        EaElements.ToolTip {
                            text: qsTr("The sequential fit starts from this dataset's fitted values")
                            requested: startButton.hovered
                        }
                        onClicked: {
                            if (!row.isTemplate)
                                group.project.useAsTemplate(row.index);
                            checked = Qt.binding(() => row.isTemplate);
                        }
                    }
                }
                // The block's icon in its colour (easydiffractionbeta's colour column; ADR-0017 §8).
                IconCell {
                    horizontalAlignment: Text.AlignHCenter
                    objectName: `experiments.color.${row.index}`
                    // A scan's or a series' rows too, each in its colour as the selectors show it (the owner, 2026-11-17).
                    icon: "ed:experiment"
                    iconColor: AppColors.experiment(row.index)
                    toolTip: qsTr("Measured pattern color")
                }
                // How the project's last fit ended on this experiment: the app's check box, ticked in the outcome's colour
                // (green converged, orange a warning, red failed) and empty when it took no part (the owner, 2026-11-17).
                // Nobody sets it: it takes no focus, no hover highlight, and its clicks go nowhere, but it keeps its
                // colour, which a disabled check box would draw grey. An experiment without measured data cannot be
                // fitted, so its box is drawn disabled and says why (the owner, 2026-11-17).
                Item {
                    property int horizontalAlignment: Text.AlignLeft
                    height: parent ? parent.height : 0

                    EaElements.CheckBox {
                        id: fitBox
                        objectName: `experiments.fit.${row.index}`
                        anchors.left: parent.left
                        anchors.leftMargin: AppSizes.tableCellMargin
                        anchors.verticalCenter: parent.verticalCenter
                        padding: 0
                        focusPolicy: Qt.NoFocus
                        hoverEnabled: false
                        enabled: !fileCell.empty
                        checked: row.fitOutcome !== "" && !FitOutcomes.ring(row.fitOutcome)
                        color: FitOutcomes.color(row.fitOutcome)
                        ToolTip.text: enabled ? FitOutcomes.word(row.fitOutcome) : qsTr("Load data to include this experiment in the fit")
                    }
                    // The outcome is read-only even when there are measured data.
                    MouseArea {
                        anchors.fill: fitBox
                        acceptedButtons: Qt.AllButtons
                    }
                }
                // The datablock name, editable: a refused rename returns the cell to the stored name and shows why.
                // Editing a name also makes its row current, as a click on the row does.
                TextCell {
                    editMember: row
                    editModel: group.project ? group.project.experiments : null
                    editIndex: row.index
                    objectName: `experiments.name.${row.index}`
                    horizontalAlignment: Text.AlignLeft
                    value: row.name
                    readOnly: group.series
                    onActiveFocusChanged: ApplicationInfo.finishUiEvent(12, undefined)
                    onCommitted: text => row.experiment.name = text
                }
                // The instrument resolution's file (edi ADR-0129): its name as a selector once there is one, otherwise the
                // action the row's instrument allows, each opening the instrument menu; nothing for an experiment without
                // an instrument resolution (a single crystal).
                Item {
                    id: instrumentCell

                    property int horizontalAlignment: Text.AlignLeft
                    readonly property bool holds: !group.scan && row.experiment !== null && row.experiment.holdsInstrument
                    visible: !group.scan
                    height: parent ? parent.height : 0

                    TableFileSelector {
                        id: instrumentSelector
                        objectName: `experiments.instrument.${row.index}`
                        visible: instrumentCell.holds && row.experiment.instrumentFile !== ""
                        x: AppSizes.tableCellMargin
                        height: parent.height
                        maxWidth: instrumentCell.width - 2 * AppSizes.tableCellMargin
                        file: row.experiment ? row.experiment.instrumentFile : ""
                        onClicked: group.openInstrumentMenu(row.experiment, instrumentSelector)
                    }
                    // Load instrument… ▾, as Load data… ▾ is drawn.
                    EaElements.Button {
                        id: loadInstrumentButton
                        objectName: `experiments.loadInstrument.${row.index}`
                        visible: instrumentCell.holds && row.experiment.instrumentFile === ""
                        x: AppSizes.tableCellMargin
                        anchors.verticalCenter: parent.verticalCenter
                        height: parent.height * 0.85
                        text: group.instrumentAction(row.experiment)
                        rightPadding: loadInstrumentCaret.width + EaStyle.Sizes.fontPixelSize * 1.25
                        EaElements.Label {
                            id: loadInstrumentCaret
                            anchors.right: parent.right
                            anchors.rightMargin: EaStyle.Sizes.fontPixelSize * 0.75
                            anchors.verticalCenter: parent.verticalCenter
                            readonly property var resolvedIcon: EaStyle.Fonts.icon("fa-solid:caret-down")
                            font.family: resolvedIcon.family
                            font.styleName: resolvedIcon.style
                            font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                            color: loadInstrumentButton.enabled ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
                            text: resolvedIcon.text
                        }
                        ToolTip.text: qsTr("Instrument file options for %1").arg(row.name)
                        onClicked: group.openInstrumentMenu(row.experiment, loadInstrumentButton)
                    }
                }
                // Load data for a new experiment or replace the data in a measured row.
                Item {
                    id: fileCell

                    property int horizontalAlignment: Text.AlignLeft
                    readonly property bool empty: !group.scan && row.experiment !== null && row.experiment.calculationOnly
                    height: parent ? parent.height : 0

                    Row {
                        x: AppSizes.tableCellMargin
                        height: parent.height
                        spacing: EaStyle.Sizes.fontPixelSize * 0.5
                        visible: !fileCell.empty

                        EaComponents.ListViewLabel {
                            objectName: `experiments.file.${row.index}`
                            width: Math.min(implicitWidth, fileCell.width - 2 * AppSizes.tableCellMargin - (templateTag.visible ? templateTag.width + parent.spacing : 0) - (moreButton.visible ? moreButton.width + parent.spacing : 0))
                            height: parent.height
                            horizontalAlignment: Text.AlignLeft
                            // A long file name keeps its distinguishing end, its number and extension (the owner, 2026-11-17).
                            elide: Text.ElideMiddle
                            text: row.file
                            ToolTip.text: row.file
                        }
                        EaComponents.ListViewLabel {
                            id: templateTag
                            objectName: `experiments.template.${row.index}`
                            visible: group.scan && !group.series && row.isTemplate
                            width: implicitWidth
                            height: parent.height
                            elide: Text.ElideRight
                            // In the accent, as the run selectors show it (the owner, 2026-11-17).
                            color: EaStyle.Colors.themeAccent
                            text: qsTr("Start")
                        }
                        // ⋯: replace the data with another file, folder or collection entry.
                        EaComponents.ListViewButton {
                            id: moreButton
                            objectName: `experiments.dataMore.${row.index}`
                            visible: !group.scan && row.experiment !== null && row.experiment.canLoadData
                            fontIcon: "ed:more-actions"
                            ToolTip.text: qsTr("Replace the measured data")
                            onClicked: group.openDataMenu(row.experiment, moreButton, true)
                        }
                    }
                    // Load data… ▾ in an empty experiment's cell (the owner, 2026-11-16).
                    EaElements.Button {
                        id: loadDataButton
                        objectName: `experiments.loadData.${row.index}`
                        visible: fileCell.empty
                        x: AppSizes.tableCellMargin
                        anchors.verticalCenter: parent.verticalCenter
                        height: parent.height * 0.85
                        enabled: row.experiment !== null && row.experiment.canLoadData
                        text: qsTr("Load data…")
                        rightPadding: loadDataCaret.width + EaStyle.Sizes.fontPixelSize * 1.25
                        // The app's caret, as the Load button below draws it (the owner, 2026-11-16).
                        EaElements.Label {
                            id: loadDataCaret
                            anchors.right: parent.right
                            anchors.rightMargin: EaStyle.Sizes.fontPixelSize * 0.75
                            anchors.verticalCenter: parent.verticalCenter
                            readonly property var resolvedIcon: EaStyle.Fonts.icon("fa-solid:caret-down")
                            font.family: resolvedIcon.family
                            font.styleName: resolvedIcon.style
                            font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                            color: loadDataButton.enabled ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
                            text: resolvedIcon.text
                        }
                        ToolTip.text: qsTr("Load measured data into %1 from a file, a folder of a series or the web").arg(row.name)
                        onClicked: group.openDataMenu(row.experiment, loadDataButton, false)
                    }
                }
                // What the scan's extract rules take from the dataset, with their units.
                Item {
                    property int horizontalAlignment: Text.AlignHCenter
                    visible: group.scanColumns.length > 0
                    height: parent.height
                    Row {
                        x: AppSizes.tableCellMargin
                        height: parent.height
                        spacing: table.shares.gap
                        Repeater {
                            property int horizontalAlignment: Text.AlignHCenter
                            model: group.scanColumns.length
                            delegate: Item {
                                id: value
                                required property int index
                                property int horizontalAlignment: Text.AlignHCenter
                                width: table.valueWidth
                                height: EaStyle.Sizes.tableRowHeight
                                NumberLabel {
                                    anchors.fill: parent
                                    horizontalAlignment: value.horizontalAlignment
                                    number: row.extracted && row.extracted.length > value.index ? row.extracted[value.index] : ""
                                }
                            }
                        }
                    }
                }
                EaComponents.ListViewButton {
                    horizontalAlignment: Text.AlignHCenter
                    objectName: `experiments.remove.${row.index}`
                    visible: !group.scan
                    fontIcon: "ed:fit-skipped-or-superseded"
                    ToolTip.text: qsTr("Remove this experiment")
                    onClicked: group.project.removeExperiment(row.index)
                }
            }
        }

        DataStatusRows {
            width: EaStyle.Sizes.sideBarContentWidth
            project: group.project
        }

        ExperimentTypeGroup {
            visible: group.project !== null && group.project.currentExperiment !== null
            project: group.project
            experiment: group.project ? group.project.currentExperiment : null
            experimentIndex: group.project ? group.project.currentExperimentIndex : -1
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
                objectName: "experiments.create"
                width: buttons.buttonWidth
                enabled: group.project !== null && group.project.canCreateExperiment
                fontIcon: "ed:add-an-item"
                text: buttons.wholeLabels ? qsTr("Create experiment") : qsTr("Create")
                ToolTip.text: enabled ? qsTr("Add an experiment without data, to calculate its pattern or load data into") : qsTr("A scan project fits its one template experiment")
                onClicked: group.project.createExperiment()
            }
            EaElements.SideBarButton {
                id: loadButton
                objectName: "experiments.load"
                width: buttons.buttonWidth
                enabled: group.project !== null
                fontIcon: "ed:upload"
                text: qsTr("Load")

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
                    width: Math.max(loadButton.width, EaStyle.Sizes.fontPixelSize * 24)

                    LoadMenuHeader {
                        first: true
                        text: qsTr("Full experiment")
                    }
                    LoadMenuItem {
                        objectName: "experiments.load.experimentFile"
                        fontIcon: "ed:settings-file"
                        text: qsTr("From file…")
                        hint: ".edi .cif"
                        toolTip: qsTr("Load experiments from .edi or CIF files, each with its type, data and parameters")
                        // In the browser the files come through the page (edi ADR-0023).
                        onTriggered: ApplicationInfo.loadFormFiles(true)
                    }
                    LoadMenuItem {
                        objectName: "experiments.load.experimentWeb"
                        fontIcon: "ed:online-sources"
                        text: qsTr("From web…")
                        hint: "EasyDiffraction"
                        toolTip: qsTr("Search EasyDiffraction's collection for a full experiment and open it")
                        onTriggered: onlineLoad.openFor("experiment", null)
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

    // One instrument menu for every row (edi ADR-0129): load the resolution from a file, then export it for another program.
    function openInstrumentMenu(experiment, anchor) {
        instrumentMenu.target = experiment;
        instrumentMenu.popup(anchor, 0, anchor.height);
    }
    function canLoadInstrument(experiment) {
        return experiment !== null && experiment.canLoadInstrument;
    }
    // The cell's words for a row without an instrument file: what its menu can do first.
    function instrumentAction(experiment) {
        return group.canLoadInstrument(experiment) ? qsTr("Load instrument…") : qsTr("Export instrument…");
    }
    EaElements.Menu {
        id: instrumentMenu
        objectName: "experiments.instrumentMenu"
        property ExperimentViewModel target: null
        readonly property bool canLoad: group.canLoadInstrument(target)
        bottomPadding: 0
        width: dataMenu.width
        // The same sections in the same order for every row; an item that cannot act is disabled, never hidden, so
        // the menu keeps its shape (edi ADR-0129 state table).
        LoadMenuHeader {
            first: true
            text: Session.categoryTitle("instrument_file")
        }
        LoadMenuItem {
            objectName: "experiments.instrument.fromFile"
            enabled: instrumentMenu.canLoad
            labelWidth: dataMenu.labelWidth
            fontIcon: "ed:settings-file"
            text: qsTr("From file…")
            hint: ".irf .prm .instprm .par .cif"
            toolTip: instrumentMenu.canLoad ? qsTr("The instrument resolution from FullProf, GSAS, GSAS-II, MAUD or a CIF with an instrument block, locked") : qsTr("An instrument file loads into a new experiment, before its data")
            onTriggered: {
                instrumentDialog.experiment = instrumentMenu.target;
                // In a browser the page's own file chooser copies the file into memory (WebFiles).
                if (WebFiles.available) {
                    group.instrumentRequest = WebFiles.openFiles(".irf,.prm,.iparm,.instprm,.par,.mdb,.cif", false);
                    group.instrumentRequestProject = group.project;
                } else {
                    instrumentDialog.open();
                }
            }
        }
        // Any instrument exports, a fitted one as well as a loaded one: a standard's calibration is saved this way.
        LoadMenuHeader {
            text: qsTr("Export instrument")
        }
        LoadMenuItem {
            objectName: "experiments.instrument.export"
            enabled: instrumentMenu.target !== null && instrumentMenu.target.holdsInstrument
            labelWidth: dataMenu.labelWidth
            fontIcon: "ed:save"
            text: qsTr("Export instrument as…")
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
    // The browser's export: each format the instrument can be written as, the file named after the experiment.
    EaElements.Menu {
        id: exportFormatMenu
        objectName: "experiments.instrumentExportMenu"
        property ExperimentViewModel target: null
        LoadMenuHeader {
            first: true
            text: qsTr("Export instrument as")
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
    // A file of several banks asks which (a multi-bank FullProf or GSAS-II file): one bank goes to one experiment.
    EaElements.Menu {
        id: bankMenu
        objectName: "experiments.instrumentBankMenu"
        property ExperimentViewModel target: null
        property string path: ""
        property var banks: []
        LoadMenuHeader {
            first: true
            text: qsTr("Bank")
        }
        Repeater {
            model: bankMenu.banks
            delegate: LoadMenuItem {
                required property string modelData
                required property int index
                objectName: `experiments.instrumentBank.${index}`
                labelWidth: dataMenu.labelWidth
                fontIcon: "ed:settings-file"
                text: modelData
                onTriggered: if (!bankMenu.target.loadInstrumentFile(bankMenu.path, modelData))
                    Session.reportRefusal(bankMenu.target.lastError)
            }
        }
    }
    FileDialog {
        id: instrumentDialog
        property ExperimentViewModel experiment: null
        title: qsTr("Load an instrument resolution file")
        nameFilters: (experiment ? experiment.instrumentFileFilters : []).concat([qsTr("All files (*)")])
        fileMode: FileDialog.OpenFile
        currentFolder: DialogFolders.folder("loadInstrument", "")
        onAccepted: {
            DialogFolders.remember("loadInstrument", selectedFile);
            instrumentDialog.load(ApplicationInfo.localPath(selectedFile));
        }
        // A chosen file, from the dialog or the browser's chooser: a file of several banks asks which first.
        function load(path) {
            const target = experiment;
            if (target === null)
                return;
            const banks = target.instrumentFileBanks(path);
            if (banks.length > 1) {
                bankMenu.target = target;
                bankMenu.path = path;
                bankMenu.banks = banks;
                bankMenu.popup();
            } else if (banks.length === 0 || !target.loadInstrumentFile(path, "")) {
                Session.reportRefusal(target.lastError);
            }
        }
    }
    FileDialog {
        id: exportInstrumentDialog
        property ExperimentViewModel experiment: null
        title: qsTr("Export the instrument resolution")
        nameFilters: experiment ? experiment.instrumentExportFilters : []
        fileMode: FileDialog.SaveFile
        acceptLabel: qsTr("Export")
        currentFolder: DialogFolders.folder("loadInstrument", "")
        onAccepted: {
            DialogFolders.remember("loadInstrument", selectedFile);
            if (experiment !== null && !experiment.exportInstrument(ApplicationInfo.localPath(selectedFile)))
                Session.reportRefusal(experiment.lastError);
        }
    }

    // One Load data menu for every row (the owner, 2026-11-16): the same choices as before, into the row's experiment.
    function openDataMenu(experiment, anchor, replacing) {
        dataMenu.target = experiment;
        dataMenu.replacing = replacing;
        dataMenu.popup(anchor, 0, anchor.height);
    }
    EaElements.Menu {
        id: dataMenu
        objectName: "experiments.load.dataMenu"
        property ExperimentViewModel target: null
        property bool replacing: false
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
                group.confirmScanReplacement(() => group.chooseData(target));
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
                group.seriesWanted = true;
                group.confirmScanReplacement(() => group.chooseData(target));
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
            text: qsTr("From web…")
            hint: "EasyDiffraction"
            toolTip: qsTr("Search EasyDiffraction's collection for measured data")
            onTriggered: {
                const target = dataMenu.target;
                group.confirmScanReplacement(() => onlineLoad.openFor("data", target));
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
        onDatasetsReady: (files, experiment, origins) => {
            if (experiment !== null && group.project !== null)
                group.askDatasets(experiment, files, origins);
        }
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
    // The file types From file… takes, the one list its hint and its choosers read. The browser's chooser is one for
    // every experiment and lists the text formats only; the desktop's adds NeXus and HDF5 for a powder pattern.
    readonly property string dataFilter: ".xye,.xy,.dat,.txt,.csv,.int,.hkl"
    readonly property var webTypes: group.dataFilter.split(",")
    readonly property var reflectionTypes: [".int", ".hkl", ".dat", ".txt"]
    readonly property var patternTypes: group.webTypes.filter(type => type !== ".int" && type !== ".hkl").concat([".nxs", ".nx5", ".h5", ".hdf5"])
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
                    instrumentDialog.load(ApplicationInfo.localPath(files[0]));
                return;
            }
            ApplicationInfo.formFilesOpened(request, files, true);
        }
        function onFailed(request) {
            if (request === group.instrumentRequest)
                group.instrumentRequest = 0;
            ApplicationInfo.formFilesCancelled(request, true);
        }
        function onCancelled(request) {
            if (request === group.instrumentRequest)
                group.instrumentRequest = 0;
            ApplicationInfo.formFilesCancelled(request, true);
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
        onRejected: ApplicationInfo.rejectExperimentDataFile()
    }

    // One chosen file into `experiment`: a file holding a series asks first whether to load all its patterns. The
    // count comes from a worker; a newer choice replaces the one waiting for it.
    property var countedFile: null
    function loadDataFile(experiment, file) {
        group.countedFile = null;
        const request = experiment && experiment.sampleForm !== ExperimentViewModel.SingleCrystal ? group.project.countFilePatterns(file) : 0;
        if (request === 0) {
            group.project.loadDataInto(experiment, file);
            return;
        }
        group.countedFile = {
            request: request,
            project: group.project,
            experiment: experiment,
            file: file
        };
    }
    function askFileSeries(experiment, file, patterns) {
        const dialog = fileSeriesComponent.createObject(Overlay.overlay, {
            project: group.project,
            experiment: experiment,
            file: file,
            patterns: patterns,
            copy: group.project.filesBytes([file]) <= 50 * 1024 * 1024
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
            if (counted.project !== group.project)
                return;
            if (patterns < 2) {
                group.project.loadDataInto(counted.experiment, counted.file);
                return;
            }
            group.askFileSeries(counted.experiment, counted.file, patterns);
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
    // Every choice of several files comes here, from the desktop's or the browser's chooser or the web. NeXus files among
    // them are checked on a worker first: one holding a series is refused, as these choices take one pattern per file.
    property var checkedFiles: null
    function askDatasets(experiment, files, origins = []) {
        const series = group.seriesWanted;
        group.seriesWanted = false;
        group.checkedFiles = null;
        const request = group.project.checkFilesTogether(files);
        if (request === 0) {
            group.openDatasets(experiment, files, origins, series);
            return;
        }
        group.checkedFiles = {
            request: request,
            project: group.project,
            experiment: experiment,
            files: files,
            origins: origins,
            series: series
        };
    }
    Connections {
        target: group.checkedFiles !== null ? group.checkedFiles.project : null
        function onFilesChecked(request: int, accepted: bool) {
            const checked = group.checkedFiles;
            if (checked === null || request !== checked.request)
                return;
            group.checkedFiles = null;
            if (accepted && checked.project === group.project)
                group.openDatasets(checked.experiment, checked.files, checked.origins, checked.series);
        }
    }
    function openDatasets(experiment, files, origins, series) {
        // Copied by default for a small set, linked above 20 files or 50 MB (the owner, 2026-11-04). Files from a data
        // collection carry their entry and digest (`origins`): linked, they are downloaded again when a fit needs them.
        const dialog = datasetsComponent.createObject(Overlay.overlay, {
            experiment: experiment,
            files: files,
            origins: origins,
            asScan: !series && files.length > 5,
            asSeries: series,
            copy: files.length <= 20 && group.project.filesBytes(files) <= 50 * 1024 * 1024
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
                if (fileSeries.asScan)
                    group.project.loadDatasets(fileSeries.experiment, [fileSeries.file], true, fileSeries.copy);
                else
                    group.project.loadFirstPattern(fileSeries.experiment, fileSeries.file);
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
                    text: qsTr("Sequential fit: one experiment for all %1 patterns").arg(fileSeries.patterns)
                    checked: fileSeries.asScan
                    onClicked: fileSeries.firstOnly = false
                }
                ChoiceRadioButton {
                    objectName: "datasets.fileSeries.first"
                    width: fileSeriesColumn.width
                    text: qsTr("First pattern only")
                    checked: !fileSeries.asScan
                    onClicked: fileSeries.firstOnly = true
                }
                EaElements.Label {
                    width: fileSeriesColumn.width
                    wrapMode: Text.Wrap
                    visible: fileSeries.asScan || !fileSeries.scanPossible
                    text: fileSeries.scanPossible ? qsTr("First fit the first pattern in Single mode. When it is ready, choose Sequential in Analysis to fit them all. Evolution is available as soon as the scan is loaded.") : qsTr("A sequential fit takes one experiment. To load all patterns, keep only the template experiment in the project.")
                }
                // The first pattern's own load asks this with its other options.
                EaElements.CheckBox {
                    objectName: "datasets.fileSeries.copy"
                    visible: fileSeries.asScan
                    ToolTip.text: fileSeries.copy ? qsTr("The file is copied into the project's folder.") : qsTr("The scan reads the file where it is; the project keeps the file's location.")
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
                if (datasetsChoice.asSeries && group.project !== null)
                    datasetsChoice.previewRequest = group.project.previewSeriesGroups(datasetsChoice.files);
            }
            onAsSeriesChanged: previewGroups()
            // Made already a series (Several files as a series…): grouped at once, and OK waits for it.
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
            property var origins: []
            // A scan's files are read from its folder, so a collection's files are copied for one (edi ADR-0069).
            // Separate experiments may keep their files linked, a powder pattern and a single crystal's reflections
            // alike; a file of several datasets is refused for linking when it is loaded.
            // Files from a web address link their address, digest and size like a collection's files (ADR-0130).
            // A collection entry of several files (a folder's row) links only whole, as one scan (ADR-0130); so does a
            // web folder's row, by the folder's address (P4, P5).
            readonly property bool oneEntry: datasetsChoice.origins.length > 1 && (datasetsChoice.origins.every(origin => origin.id !== "" && origin.id === datasetsChoice.origins[0].id && origin.url === "") || datasetsChoice.origins.every(origin => (origin.folder ?? "") !== "" && origin.folder === datasetsChoice.origins[0].folder))
            readonly property bool mustCopy: datasetsChoice.origins.length > 0 && (datasetsChoice.asSeries || (datasetsChoice.asScan && !datasetsChoice.oneEntry))
            title: qsTr("Load %1 datasets as").arg(files.length)
            standardButtons: Dialog.Ok | Dialog.Cancel
            contentWidth: AppSizes.messagesDialogContentWidth
            contentHeight: datasetsColumn.implicitHeight
            onClosed: destroy()
            onAccepted: {
                if (group.project === null || datasetsChoice.experiment === null)
                    return;
                const origins = datasetsChoice.origins;
                const started = datasetsChoice.asSeries ? group.project.loadSeriesOfJointFits(datasetsChoice.experiment, datasetsChoice.files, datasetsChoice.copy || datasetsChoice.mustCopy) : group.project.loadDatasets(datasetsChoice.experiment, datasetsChoice.files, datasetsChoice.asScan, datasetsChoice.copy || datasetsChoice.mustCopy, origins);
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
                    text: qsTr("Joint fit: one experiment per file, fitted together")
                    checked: !datasetsChoice.asScan && !datasetsChoice.asSeries
                    onClicked: {
                        datasetsChoice.asScan = false;
                        datasetsChoice.asSeries = false;
                    }
                }
                ChoiceRadioButton {
                    objectName: "datasets.scan"
                    width: datasetsColumn.width
                    text: qsTr("Sequential fit: one experiment for all datasets")
                    checked: datasetsChoice.asScan && !datasetsChoice.asSeries
                    onClicked: {
                        datasetsChoice.asScan = true;
                        datasetsChoice.asSeries = false;
                    }
                }
                ChoiceRadioButton {
                    objectName: "datasets.series"
                    width: datasetsColumn.width
                    text: qsTr("Series of joint fits: one experiment per file name pattern, each point fitted jointly")
                    checked: datasetsChoice.asSeries
                    onClicked: {
                        datasetsChoice.asSeries = true;
                        datasetsChoice.asScan = false;
                    }
                }
                EaElements.Label {
                    width: datasetsColumn.width
                    wrapMode: Text.Wrap
                    visible: datasetsChoice.asScan
                    text: qsTr("First fit the template dataset in Single mode. When it is ready, choose Sequential in Analysis to fit the folder. Evolution is available as soon as the scan is loaded.")
                }
                EaElements.Label {
                    objectName: "datasets.series.groups"
                    width: datasetsColumn.width
                    wrapMode: Text.Wrap
                    visible: datasetsChoice.asSeries
                    color: datasetsChoice.previewValid || datasetsChoice.previewText === "" ? EaStyle.Colors.themeForeground : EaStyle.Colors.red
                    text: datasetsChoice.previewText === "" ? qsTr("Grouping the files by name") : datasetsChoice.previewText
                }
                EaElements.Label {
                    width: datasetsColumn.width
                    wrapMode: Text.Wrap
                    visible: datasetsChoice.asSeries
                    text: qsTr("Each experiment shows its first point. Choose Sequential in Analysis to fit the points one after another.")
                }
                EaElements.CheckBox {
                    id: copyBox
                    objectName: "datasets.copy"
                    // What the choice means is its tool tip (the owner, 2026-11-04).
                    ToolTip.text: datasetsChoice.asSeries ? (datasetsChoice.copy ? qsTr("The files are copied into the project's folder, a folder of the series' own.") : qsTr("The series reads the files where they are; the project keeps their folder's location.")) : datasetsChoice.asScan ? (datasetsChoice.copy ? qsTr("The files are copied into the project's folder; the project must be saved and hold this one experiment.") : datasetsChoice.oneEntry ? qsTr("The scan keeps its collection entry and the checksum of its file list; the files stay in the data cache and are downloaded again when a fit needs them.") : qsTr("The scan reads the files where they are; the project keeps their folder's location.")) : (datasetsChoice.copy ? qsTr("Each experiment holds its data in the project.") : datasetsChoice.origins.length > 0 ? qsTr("Each experiment keeps its collection entry and downloads the file again when a fit needs it.") : qsTr("Each experiment reads its file where it is; the project keeps the file's location."))
                    // The same spacing as between the two choices.
                    height: jointChoice.height
                    text: qsTr("Copy data into the project")
                    enabled: !datasetsChoice.mustCopy
                    checked: datasetsChoice.copy || datasetsChoice.mustCopy
                    onToggled: datasetsChoice.copy = checked
                }
            }
        }
    }
}
