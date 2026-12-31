// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// Datasets (N), under Experiments (edi ADR-0134): the current experiment's datasets, including scan points, each
// with how the last fit ended on it, its name and the file its data is in; a scan's also with the dataset it starts
// from and the values its extract rules read. One Load data ▾ adds data to the experiment. Shown only for an experiment
// with several datasets (the owner, 2026-12-07).
SideBarGroup {
    id: group

    property ProjectViewModel project: null
    signal dataMenuRequested(ExperimentViewModel experiment, Item anchor, bool replacing, bool adding)
    property bool pageShown: false
    readonly property bool listShown: pageShown && !collapsed && visible
    function reportListShown(): void {
        if (project)
            project.setExperimentListShown(group, listShown);
    }
    onListShownChanged: reportListShown()
    onProjectChanged: reportListShown()
    Component.onDestruction: if (project)
        project.setExperimentListShown(group, false)

    readonly property bool scan: project !== null && project.scan
    readonly property bool series: project !== null && project.series
    // One column per extract rule, with its unit (ExperimentsGroup's former table).
    readonly property var scanColumns: project ? project.datasets.columns : []
    readonly property real startColumnWidth: Math.ceil(startTitle.advanceWidth) + AppSizes.tableCellMargin * 2
    readonly property real fitColumnWidth: Math.ceil(fitTitle.advanceWidth) + AppSizes.tableCellMargin * 2
    readonly property int currentRow: project ? project.currentDatasetIndex : -1
    function blockOf(row: int): int {
        return scan ? row : Number(project.datasets.text(row, "block"));
    }

    objectName: "group.datasets"
    visible: project !== null && project.datasets.count > 1
    title: project && project.datasets.count > 0 ? qsTr("Datasets (%1)").arg(project.datasets.count) : qsTr("Datasets")
    icon: "ed:measured-data"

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
        text: qsTr("Fitted")
    }

    Column {
        spacing: AppSizes.groupContentSpacing

        DataTable {
            id: table
            objectName: "datasets.list"
            defaultInfoText: qsTr("No datasets yet")
            sourceModel: group.project ? group.project.datasets : null
            marksCurrentRow: true
            // A scan's numbers are never narrowed: past the panel's width the table scrolls (ADR-0103).
            scrollsInSidebar: true
            currentRow: group.currentRow
            onRowActivated: row => ApplicationInfo.activateFormBlock(group.blockOf(row), false)

            // A rename or loaded data measures the names again; a scan's other changes, hundreds of them, do not.
            property var rowTexts: []
            // How many rows the widths are read from: every row up to 1000, as DataTable reads a text column, and of a
            // longer scan its first and last, since numbered files grow longer towards the end.
            readonly property int rowsRead: datasetCount > 1000 ? measuredAtOnce : datasetCount
            // The list's own count: reading the view's lays the view out, which asks for the widths again.
            readonly property int datasetCount: group.project?.datasets?.count ?? 0
            function readPlace(place: int): int {
                return place < rowsRead / 2 ? place : datasetCount - rowsRead + place;
            }
            function readRow(row: int): string {
                const rows = group.project?.datasets;
                if (!rows)
                    return "";
                return rows.text(row, "name") + "\n" + rows.text(row, "file") + (table.empty(row) ? "\n" : "");
            }
            onDatasetCountChanged: {
                rowTexts = Array.from({
                    length: rowsRead
                }, (_, place) => readRow(readPlace(place)));
                Qt.callLater(measureTexts);
            }
            onModelRevisionChanged: Qt.callLater(measureTexts)
            Component.onCompleted: measureTexts()
            Connections {
                target: group.project ? group.project.datasets : null
                function onDataChanged(topLeft, bottomRight) {
                    let changed = false;
                    for (let place = 0; place < table.rowTexts.length; ++place) {
                        const row = table.readPlace(place);
                        if (row < topLeft.row || row > bottomRight.row)
                            continue;
                        const text = table.readRow(row);
                        changed = changed || table.rowTexts[place] !== text;
                        table.rowTexts[place] = text;
                        table.noteValues(group.project.datasets.texts(row, "extracted"));
                    }
                    if (changed)
                        Qt.callLater(table.measureTexts);
                }
            }
            // The row's room beside the columns of one width: what the name, the data file and the scan values share.
            readonly property real sharedRoom: {
                const own = [numberColumnWidth, group.scan && !group.series ? group.startColumnWidth : 0, AppSizes.tableControlWidth, group.fitColumnWidth, group.scan ? 0 : controlColumnWidth].filter(column => column > 0);
                const columns = own.length + 2 + (group.scanColumns.length > 0 ? 1 : 0);
                return width - 2 * rowPadding - own.reduce((sum, column) => sum + column, 0) - (columns - 1) * EaStyle.Sizes.tableColumnSpacing;
            }
            // Whether a row shows the Load data button rather than its file.
            function empty(row: int): bool {
                const experiment = group.project && group.project.datasets && !group.scan ? group.project.datasets.item(row, "experiment") as ExperimentViewModel : null;
                return experiment !== null && experiment.calculationOnly;
            }
            // The widest of the read rows' names or files, each cut in its middle to ten characters (T10), half a dozen at
            // each end and the ellipsis, or whole.
            function widestText(role: string, title: string, cut: bool): real {
                let widest = modelRevision >= 0 ? advance(title) : 0;
                const places = role === "file" && group.scan ? rowsRead : Math.min(rowsRead, measuredAtOnce);
                for (let place = 0; place < places; ++place) {
                    const row = readPlace(place);
                    // A project that closes loses its datasets before its table.
                    const text = group.project && group.project.datasets ? group.project.datasets.text(row, role === "file" ? "fileLabel" : role) : "";
                    const whole = advance(text);
                    const shown = cut && text.length > 12 && !(role === "file" && text.startsWith(".")) ? Math.min(whole, advance(text.slice(0, 6) + "…" + text.slice(-6))) : whole;
                    // A file's ▾ after it as LoadCellButton places it (the caret and its 1.25 em), or the button that
                    // loads one.
                    const tail = role === "name" ? 0 : caretMetrics.advanceWidth(caretShape.text) + EaStyle.Sizes.fontPixelSize * 1.25;
                    widest = Math.max(widest, role === "file" && table.empty(row) ? advance(qsTr("Load")) + tail : shown + tail);
                }
                return Math.ceil(widest) + 2 * AppSizes.tableCellMargin;
            }
            // The caret as LoadCellButton draws it, measured in the font it is drawn in.
            EaElements.Label {
                id: caretShape
                visible: false
                readonly property var resolvedIcon: EaStyle.Fonts.icon("fa-solid:caret-down")
                font.family: resolvedIcon.family
                font.styleName: resolvedIcon.style
                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                text: resolvedIcon.text
            }
            FontMetrics {
                id: caretMetrics
                font: caretShape.font
            }
            // The widest scan value of the read rows and of those shown since, whole with its unit. For one project and its
            // rules it only grows, so values read one by one never measure the others. Digits are equally wide, so numbers
            // of one form are measured once.
            property real valueWidest: 0
            property var valueForms: new Set()
            property string valueRules: ""
            property ProjectViewModel valueProject: null
            // The width the columns have for it: at once until the table is first shown, then only at rest, a second after
            // the last change with no scroll, no field of the table in use, no calculation and no fit (waitForRest).
            property real valueNeed: 0
            property bool valuesShown: false
            Connections {
                target: table.valuesShown || !table.visible || table.valueNeed === 0 ? null : table.Window.window
                function onFrameSwapped() {
                    table.valuesShown = true;
                }
            }
            function noteValues(texts: var): void {
                const widest = valueWidest;
                for (const text of texts ?? []) {
                    const form = text.replace(/[0-9]/g, "0");
                    if (valueForms.has(form))
                        continue;
                    valueForms.add(form);
                    valueWidest = Math.max(valueWidest, Math.ceil(advance(form)));
                }
                if (valueWidest === widest)
                    return;
                if (!valuesShown)
                    valueNeed = valueWidest;
                else
                    waitForRest(() => valueNeed = valueWidest);
            }
            Connections {
                target: group
                function onScanColumnsChanged() {
                    Qt.callLater(table.measureTexts);
                }
            }
            // Measured once after the rows or the font changed, never by a binding: a list is filled in several steps, and its
            // rows have no text before the last.
            function measureTexts(): void {
                forgetWidths();
                nameLeast = widestText("name", qsTr("Name"), true);
                nameNatural = naturalTextColumnWidth("name", qsTr("Name"));
                fileLeast = widestText("file", qsTr("Data file"), true);
                fileNatural = widestText("file", qsTr("Data file"), false);
                const rules = JSON.stringify([group.scanColumns, caretMetrics.font.pixelSize, EaStyle.Fonts.fontFamily]);
                if (valueProject !== group.project || valueRules !== rules) {
                    valueProject = group.project;
                    valueRules = rules;
                    valueForms = new Set();
                    valueWidest = 0;
                    valueNeed = 0;
                    valuesShown = false;
                }
                for (let place = 0; group.scanColumns.length > 0 && place < rowsRead; ++place)
                    noteValues(group.project?.datasets?.texts(readPlace(place), "extracted"));
                // The rows shown may be others than those read of a long scan.
                for (const row of contentItem.children)
                    noteValues(row.extracted);
            }
            property real nameLeast: 0
            property real nameNatural: 0
            // The data file column at its narrowest, and with every file's name whole (T5), each as its cell shows it (only
            // ".dat" for a scan file named after its dataset) with its ▾: no room beyond (the owner, 2026-12-08). A scan's
            // Start column follows the data file: Fit, Name and the file lead, as in every Datasets table.
            property real fileLeast: 0
            property real fileNatural: 0
            // The row's room as the names, the data files and the scan values take it, the values one em apart (T1). Where it
            // does not hold them all, the values' titles give way first, then the files and then the names, down to ten
            // characters (T10) as the titles, then the gaps between the values. Every value keeps its whole text, and a row
            // still too narrow scrolls sideways; only one wider than the table's own room is fitted to that. Without scan
            // values the files and the names shorten further instead.
            readonly property var shares: {
                const values = group.scanColumns.length;
                let gap = contentGap;
                const room = () => sharedRoom - (values > 0 ? 2 * AppSizes.tableCellMargin + (values - 1) * gap : 0);
                const seen = width - 2 * rowPadding - numberColumnWidth - EaStyle.Sizes.tableColumnSpacing - 2 * AppSizes.tableCellMargin;
                const cutTitle = text => text.length > 12 ? Math.min(advance(text), advance(text.slice(0, 6) + "…" + text.slice(-6))) : advance(text);
                const number = Math.min(seen, Math.max(valueNeed, ...group.scanColumns.map(text => Math.ceil(cutTitle(text)))));
                const most = Math.min(seen, Math.max(number, ...group.scanColumns.map(text => Math.ceil(advance(text)))));
                const names = nameNatural;
                const value = values > 0 ? Math.min(most, Math.max(number, Math.floor((room() - names - fileNatural) / values))) : 0;
                let file = Math.max(fileLeast, Math.min(fileNatural, room() - values * value - names));
                let name = Math.max(nameLeast, Math.min(names, room() - values * value - file));
                const over = () => Math.max(0, name + file + values * value - room());
                if (values > 1)
                    gap = Math.max(EaStyle.Sizes.tableColumnSpacing, gap - Math.ceil(over() / (values - 1)));
                if (values === 0) {
                    const shortest = EaStyle.Sizes.fontPixelSize * 3;
                    file = Math.max(group.scan ? fileLeast : Math.min(file, shortest), file - over());
                    name = Math.max(Math.min(name, shortest), name - over());
                    file = Math.max(group.scan ? fileLeast : 0, file - over());
                }
                return {
                    "name": name,
                    "file": file,
                    "value": value,
                    "gap": gap,
                    "scrolls": values > 0 && over() > 0,
                    "values": values > 0 ? values * value + (values - 1) * gap + 2 * AppSizes.tableCellMargin : 0
                };
            }
            onSharesChanged: Qt.callLater(combineWidths)
            columnParts: ({
                    6: group.scanColumns.map((_, index) => AppSizes.tableCellMargin + index * (valueWidth + shares.gap)).map(left => [left, left + valueWidth])
                })
            readonly property real nameColumnWidth: shares.name
            readonly property real fileColumnWidth: shares.file
            readonly property real valueWidth: shares.value
            readonly property real valuesWidth: shares.values
            insetButtons: true
            // The columns above are whole, their margins included.
            autoColumnPadding: 0
            // Datablock as wide as its widest name (ADR-0103 T5): a narrow row cuts the data file, never the datablock, and
            // the room goes to the data file and the scan values.
            columns: [numberColumnWidth, AppSizes.tableControlWidth, group.fitColumnWidth, nameColumnWidth, group.scan ? fileColumnWidth : -1, group.scan && !group.series ? group.startColumnWidth : 0.001, group.scanColumns.length ? (shares.scrolls ? valuesWidth : -1) : 0.001, group.scan ? 0.001 : controlColumnWidth]
            // No column is measured from its rows, so a scan's rows changing one by one never measure rows again (ADR-0103
            // rule 4); the data file's long paths elide.
            columnTypes: ["", "", "", "", "", "", "", ""]

            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
                EaComponents.ListViewLabel {
                    objectName: "datasets.header.fitted"
                    readonly property bool keepsAlignment: true
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Fitted")
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Name")
                }
                EaComponents.ListViewLabel {
                    readonly property real reservedWidth: table.fileColumnWidth
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Data file")
                }
                // Shown with its cells and hidden with them where there is no Start, so neither row places a spacing
                // for a column of no width (the owner, 2026-11-17).
                EaComponents.ListViewLabel {
                    visible: group.scan && !group.series
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Start")
                }
                // Keep the scan's repeated cells in one width-controlled column (ADR-0029).
                Item {
                    id: titles
                    readonly property bool showsParts: true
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
                                required property int index
                                property int horizontalAlignment: Text.AlignHCenter
                                width: table.valueWidth
                                height: EaStyle.Sizes.tableRowHeight
                                // The rule's name, given by the user: cut in its middle where its column is narrower, whole
                                // on hover (ADR-0103 T10).
                                EaComponents.ListViewLabel {
                                    objectName: `datasets.header.value.${column.index}`
                                    // Not shown, it has no tooltip and takes no press either.
                                    visible: table.partInView(titles, AppSizes.tableCellMargin + column.x, AppSizes.tableCellMargin + column.x + column.width)
                                    width: parent.width
                                    horizontalAlignment: column.horizontalAlignment
                                    text: column.modelData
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
                Component.onCompleted: {
                    rewatch();
                    table.noteValues(extracted);
                }
                Component.onDestruction: if (watchedProject && watching >= 0)
                    watchedProject.watchExperimentRow(group, watching, false)

                required property string name
                required property ExperimentViewModel experiment
                required property string fitOutcome
                required property bool fitted
                required property bool banked
                required property string file
                required property string fileLabel
                required property var extracted
                onExtractedChanged: table.noteValues(extracted)
                required property bool isTemplate
                required property int block

                objectName: `datasets.row.${index}`
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    marksCurrentRow: true
                    text: row.index + 1
                }
                // The block's icon in its colour (easydiffractionbeta's colour column; ADR-0017 §8).
                IconCell {
                    horizontalAlignment: Text.AlignHCenter
                    objectName: `datasets.color.${row.index}`
                    icon: "ed:experiment"
                    iconColor: String(AppColors.dataset(row.block, group.project))
                    toolTip: qsTr("Measured pattern color")
                }
                // Fitted: how the project's last fit ended on this dataset, the round mark the selector draws before its
                // name (FitOutcomes: a check circle in the outcome's colour, a hollow ring when it took no part). A status,
                // never a control: the square check box read like the Analysis page's "include in fit" (the owner,
                // 2026-12-08). A dataset without measured data cannot be fitted, and its tooltip says why.
                IconCell {
                    objectName: `datasets.fit.${row.index}`
                    horizontalAlignment: Text.AlignHCenter
                    readonly property var mark: FitOutcomes.datasetMark(row.fitted)
                    icon: mark.icon
                    iconColor: mark.color
                    ring: mark.ring
                    segments: [mark]
                    toolTip: fileCell.empty ? qsTr("Load data to include this experiment in the fit") : FitOutcomes.word(row.fitOutcome)
                }
                // The datablock name, editable outside a scan: a refused rename returns the cell to the stored name and shows why.
                // Editing a name also makes its row current, as a click on the row does.
                TextCell {
                    editMember: row
                    editModel: group.project ? group.project.datasets : null
                    editIndex: row.index
                    objectName: `datasets.name.${row.index}`
                    horizontalAlignment: Text.AlignLeft
                    value: row.name
                    readOnly: group.series || locked
                    // A scan's names come from its files and are not renamed (the owner, 2026-12-08).
                    locked: group.scan || row.banked
                    onActiveFocusChanged: ApplicationInfo.finishUiEvent(12, undefined)
                    onCommitted: text => row.experiment.name = text
                }
                // The data's file: the experiment's own `.edi`, which holds its data, or a scan dataset's file;
                // Load ▾ without data, the file and ▾ to replace it with data
                // (the owner, 2026-11-16). A series' row: its summary.
                Item {
                    id: fileCell

                    property int horizontalAlignment: Text.AlignLeft
                    readonly property bool empty: !group.scan && row.experiment !== null && row.experiment.calculationOnly
                    height: parent ? parent.height : 0

                    LoadCellButton {
                        objectName: fileCell.empty ? `datasets.loadData.${row.index}` : `datasets.dataMore.${row.index}`
                        anchors.fill: parent
                        elide: Text.ElideMiddle
                        text: fileCell.empty ? qsTr("Load") : row.fileLabel
                        caretVisible: row.experiment !== null && (group.scan || row.experiment.canLoadData)
                        enabled: caretVisible && (!group.scan || loadData.enabled)
                        labelObjectName: fileCell.empty ? "" : `datasets.file.${row.index}`
                        toolTip: fileCell.empty ? qsTr("Without data, edi calculates a pattern") : row.file
                        onClicked: anchor => group.dataMenuRequested(group.scan ? group.project.currentExperiment : row.experiment, anchor, !group.scan && !fileCell.empty, false)
                    }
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
                        objectName: `datasets.start.${row.index}`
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
                // What the scan's extract rules take from the dataset, with their units.
                Item {
                    id: values
                    readonly property bool showsParts: true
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
                                // A scan value fitted to its column, in full on hover (NumberLabel).
                                NumberLabel {
                                    anchors.fill: parent
                                    named: true
                                    visible: table.partInView(values, AppSizes.tableCellMargin + value.x, AppSizes.tableCellMargin + value.x + value.width)
                                    horizontalAlignment: value.horizontalAlignment
                                    number: row.extracted && row.extracted.length > value.index ? row.extracted[value.index] : ""
                                }
                            }
                        }
                    }
                }
                EaComponents.ListViewButton {
                    horizontalAlignment: Text.AlignHCenter
                    objectName: `datasets.remove.${row.index}`
                    visible: !group.scan
                    fontIcon: "ed:fit-skipped-or-superseded"
                    background: Item {}
                    ToolTip.text: qsTr("Remove this dataset")
                    onClicked: group.project.removeDataset(row.index)
                }
            }
        }

        // One Load data ▾ for the experiment: more datasets from files, a folder or the web.
        EaElements.SideBarButton {
            id: loadData
            objectName: "datasets.load"
            width: EaStyle.Sizes.sideBarContentWidth
            enabled: group.project !== null && group.project.currentExperiment !== null && group.project.currentExperiment.canLoadData
            fontIcon: "ed:upload"
            text: qsTr("Load data")
            EaElements.Label {
                anchors.right: parent.right
                anchors.rightMargin: EaStyle.Sizes.fontPixelSize * 0.75
                anchors.verticalCenter: parent.verticalCenter
                readonly property var resolvedIcon: EaStyle.Fonts.icon("fa-solid:caret-down")
                font.family: resolvedIcon.family
                font.styleName: resolvedIcon.style
                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                color: loadData.enabled ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
                text: resolvedIcon.text
            }
            ToolTip.text: qsTr("Load measured data into this experiment from a file, a folder of a series or the web")
            // More datasets for the experiment (ADR-0134): a scan's files join its scan as before.
            onClicked: group.dataMenuRequested(group.project.currentExperiment, loadData, false, !group.scan)
        }
    }
}
