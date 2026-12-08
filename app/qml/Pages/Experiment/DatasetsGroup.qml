// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// Datasets (N), under Experiments (edi ADR-0129): the current experiment's datasets, its banks or a scan's files, each
// with how the last fit ended on it, its name and the file its data is in; a scan's also with the dataset it starts
// from and the values its extract rules read. One Load data ▾ adds data to the experiment. Shown only for an experiment
// with several datasets (the owner, 2026-12-07).
SideBarGroup {
    id: group

    property ProjectViewModel project: null
    // The Experiments group, whose menus load data.
    property Item menus: null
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
    readonly property real fitColumnWidth: Math.ceil(Math.max(fitTitle.advanceWidth, EaStyle.Sizes.fontPixelSize * 1.7)) + AppSizes.tableCellMargin * 2
    // The dataset shown: a scan's by its place, else the row holding the current experiment block.
    readonly property int currentRow: {
        if (!project)
            return -1;
        const index = project.currentExperimentIndex;
        if (scan)
            return index;
        const rows = project.datasets;
        for (let row = 0; row < rows.count; ++row)
            if (Number(rows.text(row, "block")) === index)
                return row;
        return -1;
    }
    function blockOf(row: int): int {
        return scan ? row : Number(project.datasets.text(row, "block"));
    }

    objectName: "group.datasets"
    visible: project !== null && project.datasets.count > 1
    title: qsTr("Datasets (%1)").arg(project ? project.datasets.count : 0)
    icon: "ed:measured-data"
    last: SideBarGroups.isLast(group)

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
    function openDataMenu(experiment, anchor, replacing) {
        if (menus)
            menus.openDataMenu(experiment, anchor, replacing);
    }

    Column {
        spacing: AppSizes.groupContentSpacing

        DataTable {
            id: table
            objectName: "datasets.list"
            defaultInfoText: qsTr("No datasets yet")
            sourceModel: group.project ? group.project.datasets : null
            marksCurrentRow: true
            currentRow: group.currentRow
            onRowActivated: row => ApplicationInfo.activateFormBlock(group.blockOf(row), false)

            // A rename or loaded data measures the names again; a scan's other changes, hundreds of them, do not.
            property var rowTexts: []
            function readRow(row: int): string {
                const rows = group.project.datasets;
                return rows.text(row, "name") + "\n" + rows.text(row, "file") + (table.empty(row) ? "\n" : "");
            }
            onCountChanged: rowTexts = group.project ? Array.from({
                length: count
            }, (_, row) => readRow(row)) : []
            Connections {
                target: group.project ? group.project.datasets : null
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
                const own = [numberColumnWidth, group.scan && !group.series ? group.startColumnWidth : 0, AppSizes.tableControlWidth, group.fitColumnWidth, group.scan ? 0 : controlColumnWidth].filter(column => column > 0);
                const columns = own.length + 2 + (group.scanColumns.length > 0 ? 1 : 0);
                return width - 2 * rowPadding - own.reduce((sum, column) => sum + column, 0) - (columns - 1) * EaStyle.Sizes.tableColumnSpacing;
            }
            // Whether a row shows the Load data button rather than its file.
            function empty(row: int): bool {
                const experiment = group.project && !group.scan ? group.project.datasets.item(row, "experiment") as ExperimentViewModel : null;
                return experiment !== null && experiment.calculationOnly;
            }
            // The widest of the first rows' names or files, each cut in its middle to ten characters (T10), half a dozen at
            // each end and the ellipsis, or whole.
            function widestText(role: string, title: string, cut: bool): real {
                let widest = modelRevision >= 0 ? advance(title) : 0;
                for (let row = 0; row < Math.min(count, measuredAtOnce); ++row) {
                    const text = group.project ? group.project.datasets.text(row, role) : "";
                    const whole = advance(text);
                    const shown = cut && text.length > 12 ? Math.min(whole, advance(text.slice(0, 6) + "…" + text.slice(-6))) : whole;
                    // A file's More button after it, less the gap round its box, or the button that loads one.
                    const tail = role === "name" || group.scan ? 0 : EaStyle.Sizes.fontPixelSize * 0.5 + EaStyle.Sizes.tableRowHeight - 2;
                    widest = Math.max(widest, role === "file" && table.empty(row) ? advance(qsTr("Load data…")) + EaStyle.Sizes.fontPixelSize * 1.2 : shown + tail);
                }
                return Math.ceil(widest) + 2 * AppSizes.tableCellMargin;
            }
            readonly property real nameLeast: widestText("name", qsTr("Name"), true)
            // The data file column at its narrowest, and with every file's name whole (T5), a scan's Start word after it too.
            // A scan's Start column follows the data file: Fit, Name and the file lead, as in every Datasets table.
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
                const names = naturalTextColumnWidth("name", qsTr("Name"));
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
            columns: [numberColumnWidth, AppSizes.tableControlWidth, group.fitColumnWidth, nameColumnWidth, group.scanColumns.length ? fileColumnWidth : -1, group.scan && !group.series ? group.startColumnWidth : 0.001, group.scanColumns.length ? -1 : 0.001, group.scan ? 0.001 : controlColumnWidth]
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
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Fit")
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
                    // A scan's or a series' rows too, each in its colour as the selectors show it (the owner, 2026-11-17).
                    // By the dataset's place, as the selector colours it: the experiments' colours stopped at the
                    // first of a scan's datasets and drew the rest grey (the owner, 2026-12-08).
                    icon: "ed:experiment"
                    iconColor: AppColors.block("dataset", row.index)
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
                        objectName: `datasets.fit.${row.index}`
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
                    editModel: group.project ? group.project.datasets : null
                    editIndex: row.index
                    objectName: `datasets.name.${row.index}`
                    horizontalAlignment: Text.AlignLeft
                    value: row.name
                    readOnly: group.series
                    onActiveFocusChanged: ApplicationInfo.finishUiEvent(12, undefined)
                    onCommitted: text => row.experiment.name = text
                }
                // The data's file: the experiment's own `.edi`, which holds its data, or a scan dataset's file with
                // "template" after the template's; Load data… ▾ without data, the file and ▾ to replace it with data
                // (the owner, 2026-11-16). A series' row: its summary.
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
                            objectName: `datasets.file.${row.index}`
                            width: Math.min(implicitWidth, fileCell.width - 2 * AppSizes.tableCellMargin - (templateTag.visible ? templateTag.width + parent.spacing : 0) - (moreButton.visible ? moreButton.width + parent.spacing : 0))
                            height: parent.height
                            horizontalAlignment: Text.AlignLeft
                            // A long file name keeps its distinguishing end, its number and extension (the owner, 2026-11-17).
                            elide: Text.ElideMiddle
                            // A scan row named after its file shows only the extension, not the name again (the owner,
                            // 2026-12-08); the tooltip keeps the whole name.
                            text: {
                                const base = row.file.split(/[\\/]/).pop();
                                const dot = base.lastIndexOf(".");
                                return group.scan && dot > 0 && base.slice(0, dot) === row.name ? base.slice(dot) : row.file;
                            }
                            ToolTip.text: row.file
                        }
                        EaComponents.ListViewLabel {
                            id: templateTag
                            objectName: `datasets.template.${row.index}`
                            visible: group.scan && !group.series && row.isTemplate
                            width: implicitWidth
                            height: parent.height
                            elide: Text.ElideRight
                            // In the accent, as the run selectors show it (the owner, 2026-11-17).
                            color: EaStyle.Colors.themeAccent
                            text: qsTr("Start")
                        }
                        // ▾: replace the data with another file, folder or collection entry (the owner, 2026-12-07). A scan's
                        // row opens the scan's own Load menu and never touches the files it has (the owner, 2026-12-08).
                        EaComponents.ListViewButton {
                            id: moreButton
                            objectName: `datasets.dataMore.${row.index}`
                            visible: row.experiment !== null && (group.scan || row.experiment.canLoadData)
                            enabled: !group.scan || loadData.enabled
                            background: Item {}
                            // The combo box's caret: its glyph, size and colours (the owner, 2026-12-08).
                            EaElements.Label {
                                anchors.centerIn: parent
                                font.family: EaStyle.Fonts.iconsFamily
                                font.pixelSize: EaStyle.Sizes.smallIconPixelSize
                                color: !moreButton.enabled ? EaStyle.Colors.themeForegroundDisabled : moreButton.hovered ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground
                                text: "\uf0d7"
                            }
                            ToolTip.text: group.scan ? qsTr("Load more datasets") : qsTr("Replace the measured data")
                            onClicked: group.scan ? group.openDataMenu(group.project.currentExperiment, moreButton, false) : group.openDataMenu(row.experiment, moreButton, true)
                        }
                    }
                    // Load data… ▾ in an empty experiment's cell (the owner, 2026-11-16).
                    EaElements.Button {
                        // No box in a table row, only the icon or text (the owner, 2026-12-08).
                        background: Item {}
                        id: loadDataButton
                        objectName: `datasets.loadData.${row.index}`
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
                    objectName: `datasets.remove.${row.index}`
                    visible: !group.scan
                    fontIcon: "ed:fit-skipped-or-superseded"
                    background: Item {}
                    ToolTip.text: qsTr("Remove this dataset")
                    onClicked: group.project.removeExperiment(row.block)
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
            onClicked: group.openDataMenu(group.project.currentExperiment, loadData, false)
        }
    }
}
