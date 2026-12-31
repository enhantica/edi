// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// From online database…: one popup for structures, full experiments and measured data (ADR-0068), laid out as the app's other
// dialogs: the source, the fields of the chosen source in a column, Search, and a results table of this kind only. A
// click selects a row, Load at the bottom (or a double click) loads the selected entry through the project's ordinary
// loaders (the owner, 2026-11-04).
AppDialog {
    id: dialog

    // structure, experiment or data: which sources are offered and where a loaded file goes.
    property string kind: "structure"
    property ProjectViewModel project: null
    // The experiment measured data goes into; null creates one from the entry's radiation and technique.
    property ExperimentViewModel targetExperiment: null
    // Whether the measured data is added to the target as datasets of it (ADR-0134): the menu's intent, held here and
    // handed to the project only with the delivered files, so a closed or failed search leaves none behind.
    property bool joining: false
    readonly property OnlineSearch search: Session.onlineSearch
    property var values: ({})
    // The source last used for each kind; a kind opens at its first source until one is chosen.
    property var lastSource: ({})
    // The selected result, the table's own single selection, -1 for none; Load acts on it. Measured data takes
    // several at once (the owner, 2026-11-04): Ctrl or Shift adds rows, and Load downloads them all.
    readonly property var selectedRows: results.selectedIndexes !== undefined ? results.selectedIndexes.map(i => i.row).sort((a, b) => a - b) : []
    readonly property int selectedRow: selectedRows.length === 1 ? selectedRows[0] : -1
    readonly property bool canLoad: (selectedRow >= 0 || (kind === "data" && selectedRows.length > 1)) && !search.busy && project !== null
    // Several measured data files downloaded for the page to ask how to load (Load N datasets as).
    signal datasetsReady(var files, var experiment, var origins, bool joining)
    // One downloaded file holding a series of `patterns`, for the page to ask whether to load them all, as From file….
    signal seriesReady(url file, var experiment, int patterns, bool joining)
    // Closed, the window's loads in flight end: they neither write nor report (edi ADR-0069 operations).
    onClosed: {
        delivery.forget();
        dialog.search.cancelLoads();
        // Closed without files, it takes the answer about replacing measured data with it.
        if (dialog.kind === "data" && !dialog.delivering)
            dialog.project?.forgetReplacing();
        dialog.delivering = false;
    }
    property bool delivering: false

    objectName: "onlineLoad"
    tutorialAllowsEmptyArea: true
    // During a tutorial a press outside, such as the status bar's Next, keeps the dialog open: the tutorial's next step
    // is inside it. Escape still closes it.
    closePolicy: AppState.tutorialRunning ? Popup.CloseOnEscape : Popup.CloseOnEscape | Popup.CloseOnPressOutside
    title: kind === "structure" ? qsTr("Load structure from online database") : kind === "experiment" ? qsTr("Load experiment from online database") : qsTr("Load measured data from online database")
    // Three field columns, each as wide as its longest placeholder needs (the owner, 2026-11-04), the same for every kind;
    // the results table fills that width. Never wider than the window: the clamp is on the dialog's width, since one on
    // its content width read the parent's width inside the base dialog's implicit width, a binding loop.
    TextMetrics {
        id: widestPlaceholder
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        text: qsTr("Space group, Hermann-Mauguin: P m -3 m")
    }
    readonly property real fieldColumnWidth: Math.ceil(widestPlaceholder.advanceWidth) + 2 * EaStyle.Sizes.fontPixelSize
    // A structure's table needs more: its ID and cell in full and a reference about half as wide again (the owner,
    // 2026-11-04).
    // At least that; then as much of the window as the results need, up to 100 em, so the table shows its columns in
    // full at the default window size (owner record 2026-11-11, item 11). The table's measured width is short of its
    // longest ids, so it cannot size the dialog.
    readonly property real fieldsWidth: (kind === "structure" ? 1.3 : 1) * (3 * fieldColumnWidth + 2 * EaStyle.Sizes.fontPixelSize)
    contentWidth: Math.max(fieldsWidth, Math.min(EaStyle.Sizes.fontPixelSize * 100, (parent ? parent.width * 0.9 : 0) - leftPadding - rightPadding))
    // From the content alone: the base also takes the title's and the buttons' widths, which follow the dialog's own.
    implicitWidth: contentWidth + leftPadding + rightPadding
    width: Math.min(implicitWidth, parent ? Math.floor(parent.width * 0.95) : implicitWidth)
    contentHeight: column.implicitHeight

    // Moves whenever the fields are rebuilt (a source change, the collection's values arriving), so each field reads
    // its options again.
    property int fieldsRevision: 0
    Connections {
        target: dialog.search
        function onFieldsChanged() {
            dialog.fieldsRevision += 1;
        }
    }

    function openFor(kind, experiment, joining = false) {
        if (dialog.project === null || !dialog.project.takesChanges())
            return;
        dialog.kind = kind;
        dialog.targetExperiment = experiment ?? null;
        dialog.joining = joining;
        delivery.message = "";
        results.clearSelection();
        search.kind = kind;
        const remembered = dialog.lastSource[kind];
        // Never left at a web address, which From web address… reads through the same search.
        search.sourceId = search.sources.count === 0 ? "" : search.sources.indexOfKey(remembered) >= 0 ? remembered : search.sources.keyAt(0);
        // A tutorial starts each search clean, without the last one (another tutorial's, or the user's, which stays
        // remembered for later).
        if (AppState.tutorialRunning) {
            results.clearSelection();
            search.reset();
            dialog.values = {};
        } else {
            dialog.recall();
        }
        search.prepare();
        dialog.visible = true;
    }

    // This kind and source's last search, for the session: its fields, results and selected row come back.
    function recall() {
        results.clearSelection();
        search.recall();
        const values = {};
        for (const key of search.fieldKeys())
            values[key] = search.field(key);
        dialog.values = values;
        const row = search.rememberedSelection();
        if (row >= 0)
            Qt.callLater(() => {
                if (dialog.visible && row < search.results.count && dialog.selectedRow < 0)
                    results.selectWithModifiers(row, Qt.NoModifier);
            });
    }

    function runSearch() {
        results.clearSelection();
        delivery.message = "";
        for (let row = 0; row < search.fields.count; ++row) {
            const key = search.fields.keyAt(row);
            search.setField(key, dialog.values[key] ?? "");
        }
        search.search();
    }

    function clearSearch() {
        results.clearSelection();
        delivery.message = "";
        dialog.values = {};
        search.clear();
    }

    // A click on a result row: select it and load its entry, or, with Ctrl or Shift on measured data, add it to the
    // selection for Load N. A built-in tutorial's Next loads its entry the same way (TutorialPanel).
    function loadRow(index, modifiers) {
        results.currentIndex = index;
        results.selectWithModifiers(index, modifiers ?? Qt.NoModifier);
        dialog.search.rememberSelection(index);
        if (!modifiers)
            dialog.loadSelected();
    }

    function loadSelected() {
        if (!dialog.canLoad || !dialog.project.takesChanges())
            return;
        if (dialog.selectedRows.length > 1)
            dialog.search.loadMany(dialog.selectedRows, dialog.project, dialog.targetExperiment);
        else
            dialog.search.load(dialog.selectedRow, dialog.project, dialog.targetExperiment);
    }

    // A field's name: the dictionary's for an item it holds, the popup's own for the rest.
    function fieldLabel(key) {
        switch (key) {
        case "id":
            return qsTr("ID");
        case "name":
            return qsTr("Name");
        case "formula":
            return qsTr("Formula");
        case "elements":
            return qsTr("Elements");
        case "space_group":
            return Session.categoryTitle("space_group");
        case "radiation":
            return qsTr("Radiation");
        case "technique":
            return qsTr("Technique");
        case "instrument":
            return Session.categoryTitle("instrument");
        }
        return key;
    }
    // The title inside the field, with its short hint: "Formula, any order: LaCoO3, La Co O3".
    function placeholder(key) {
        const row = search.fields.indexOfKey(key);
        const hint = row >= 0 ? search.fields.hintAt(row) : "";
        return hint === "" ? fieldLabel(key) : fieldLabel(key) + ", " + hint;
    }
    function fieldOptions(key) {
        const row = search.fields.indexOfKey(key);
        return row >= 0 ? search.fields.optionsAt(row) : [];
    }

    // The cell, compact: lengths with two decimals, angles with one (the owner, 2026-11-04).
    function cellText(row) {
        if (!row.hasCell)
            return "";
        return [row.cellA.toFixed(2), row.cellB.toFixed(2), row.cellC.toFixed(2), row.cellAlpha.toFixed(1), row.cellBeta.toFixed(1), row.cellGamma.toFixed(1)].join(" ");
    }

    // How many entries the search matched, and how many of them the table holds while a long answer loads. Of a long
    // answer some may not fit the other fields, which are compared here.
    function countText() {
        if (search.total < 0)
            return "";
        const total = String(search.total);
        if (search.results.count < search.checked)
            return qsTr("%1 entries, %2 checked, %3 match").arg(total).arg(search.checked).arg(search.results.count);
        if (search.results.count < search.total)
            return qsTr("%1 entries, %2 loaded").arg(total).arg(search.results.count);
        return search.total === 1 ? qsTr("1 entry") : qsTr("%1 entries").arg(total);
    }

    // What was downloaded goes into the project, or to the page to ask how to load it.
    OnlineDelivery {
        id: delivery
        search: dialog.search
        project: dialog.project
        active: dialog.visible
        joining: dialog.joining
        onDelivered: {
            dialog.delivering = true;
            dialog.close();
        }
        onDatasetsReady: (files, experiment, origins) => dialog.datasetsReady(files, experiment, origins, dialog.joining)
        onSeriesReady: (file, experiment, patterns) => dialog.seriesReady(file, experiment, patterns, dialog.joining)
    }
    // One field of the form: a text field with its title and hint inside, or, for a field with values to choose from
    // (radiation, technique), a selector with "Any" first (the owner, 2026-11-04).
    component FieldSlot: Item {
        id: fieldSlot
        property string key: ""
        readonly property var options: dialog.fieldsRevision >= 0 ? dialog.fieldOptions(key) : []
        // What was typed before the values came stays, also when it is none of them.
        readonly property string typed: dialog.values[key] ?? ""
        readonly property var choices: ["", ...options, ...(options.includes(typed) || typed === "" ? [] : [typed])]
        width: column.cellWidth
        height: options.length > 0 ? box.height : textField.height
        EaElements.TextField {
            id: textField
            objectName: "onlineLoad.field." + fieldSlot.key
            visible: fieldSlot.options.length === 0
            width: parent.width
            horizontalAlignment: TextInput.AlignLeft
            placeholderText: dialog.fieldsRevision >= 0 ? dialog.placeholder(fieldSlot.key) : ""
            text: dialog.values[fieldSlot.key] ?? ""
            onTextEdited: {
                const next = Object.assign({}, dialog.values);
                next[fieldSlot.key] = text;
                dialog.values = next;
            }
            onAccepted: dialog.runSearch()
        }
        EaElements.ComboBox {
            id: box
            objectName: "onlineLoad.choice." + fieldSlot.key
            visible: fieldSlot.options.length > 0
            width: parent.width
            model: fieldSlot.choices.map(value => value === "" ? qsTr("Any %1").arg(dialog.fieldLabel(fieldSlot.key).toLowerCase()) : value)
            currentIndex: Math.max(0, fieldSlot.choices.indexOf(dialog.values[fieldSlot.key] ?? ""))
            onActivated: index => {
                const next = Object.assign({}, dialog.values);
                next[fieldSlot.key] = fieldSlot.choices[index];
                dialog.values = next;
            }
        }
    }

    contentItem: Column {
        id: column

        // A built-in tutorial's download step finds the open dialog by this item: the dialog itself is no item.
        readonly property var owner: dialog

        objectName: "onlineLoad.content"
        width: dialog.availableWidth
        spacing: EaStyle.Sizes.fontPixelSize

        // The form in rows of three equal columns (the owner, 2026-11-04): the source, ID and Name; Formula, Elements and
        // the kind's third field; for experiments and data Technique and Instrument; then Search and Clear, each as wide
        // as a column, and the search's message.
        readonly property real cellWidth: (width - 2 * EaStyle.Sizes.fontPixelSize) / 3
        Row {
            spacing: EaStyle.Sizes.fontPixelSize
            EaElements.ComboBox {
                id: sourceBox
                objectName: "onlineLoad.source"
                width: column.cellWidth
                ToolTip.text: qsTr("Where to search: the online sources enabled in Preferences")
                textRole: "name"
                valueRole: "key"
                model: dialog.search.sources
                currentIndex: Math.max(0, dialog.search.sources.indexOfKey(dialog.search.sourceId))
                // The shown name follows the chosen source, also after the kind's source list was rebuilt.
                displayText: dialog.search.sourceName
                onActivated: index => {
                    delivery.message = "";
                    dialog.search.sourceId = dialog.search.sources.keyAt(index);
                    const remembered = Object.assign({}, dialog.lastSource);
                    remembered[dialog.kind] = dialog.search.sourceId;
                    dialog.lastSource = remembered;
                    dialog.recall();
                    dialog.search.prepare();
                }
            }
            FieldSlot {
                key: "id"
            }
            FieldSlot {
                key: "name"
            }
        }
        Row {
            spacing: EaStyle.Sizes.fontPixelSize
            FieldSlot {
                key: "formula"
            }
            FieldSlot {
                key: "elements"
            }
            FieldSlot {
                visible: dialog.kind === "structure"
                key: "space_group"
            }
        }
        // Experiments and measured data: Radiation, Technique and Instrument on one row (the owner, 2026-11-04).
        Row {
            visible: dialog.kind !== "structure"
            spacing: EaStyle.Sizes.fontPixelSize
            FieldSlot {
                key: "radiation"
            }
            FieldSlot {
                key: "technique"
            }
            FieldSlot {
                key: "instrument"
            }
        }
        Flow {
            id: searchRow
            // Search and Clear share the first column (the owner, 2026-11-04); where their texts do not fit half of it
            // each takes a column and the message goes below them (the owner, 2026-12-19).
            readonly property real halfColumn: Math.floor((column.cellWidth - EaStyle.Sizes.fontPixelSize) / 2)
            readonly property bool narrow: halfColumn < searchingText.advanceWidth + EaStyle.Sizes.mediumIconPixelSize + 1.5 * EaStyle.Sizes.fontPixelSize
            readonly property real buttonWidth: narrow ? Math.floor(column.cellWidth) : halfColumn
            width: column.width
            spacing: EaStyle.Sizes.fontPixelSize
            TextMetrics {
                id: searchingText
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize
                text: qsTr("Searching…")
            }
            EaElements.SideBarButton {
                id: searchButton
                objectName: "onlineLoad.search"
                width: searchRow.buttonWidth
                fontIcon: "ed:search"
                text: dialog.search.busy && dialog.selectedRow < 0 ? qsTr("Searching…") : qsTr("Search")
                enabled: !dialog.search.busy && dialog.search.sourceId !== ""
                ToolTip.text: qsTr("Search the selected source with the fields above; empty fields do not filter")
                onClicked: dialog.runSearch()
            }
            EaElements.SideBarButton {
                objectName: "onlineLoad.clear"
                width: searchRow.buttonWidth
                fontIcon: "ed:eraser"
                text: qsTr("Clear")
                enabled: !dialog.search.busy
                ToolTip.text: qsTr("Empty the fields and the results; the next search starts afresh")
                onClicked: dialog.clearSearch()
            }
            // The search's message, or for an unreachable source the next one that holds this kind, over the other two
            // columns.
            Item {
                visible: !searchRow.narrow || alternative.offered || messageLabel.text !== ""
                width: searchRow.narrow ? column.width : Math.floor(column.width - 2 * (searchRow.buttonWidth + searchRow.spacing))
                height: searchRow.narrow && !alternative.offered ? messageLabel.implicitHeight : searchButton.height
                // The empty state ("Nothing found") and the progress in the empty state's colour; a result's message
                // is highlighted.
                EmptyStateLabel {
                    id: messageLabel
                    objectName: "onlineLoad.message"
                    compact: true
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width
                    visible: text !== "" && !alternative.offered
                    horizontalAlignment: Text.AlignLeft
                    wrapMode: Text.NoWrap
                    elide: Text.ElideRight
                    color: dialog.search.progress === "" && (dialog.search.message !== "" || delivery.message !== "") ? EaStyle.Colors.themeForegroundHighlight : EaStyle.Colors.textTitle
                    text: dialog.search.progress !== "" ? dialog.search.progress : dialog.search.message !== "" ? dialog.search.message : delivery.message !== "" ? delivery.message : dialog.search.searched && dialog.search.results.count === 0 && dialog.search.total <= 0 ? qsTr("Nothing found") : ""
                    HoverHandler {
                        id: messageHover
                    }
                    EaElements.ToolTip {
                        text: dialog.search.detail !== "" ? dialog.search.detail : messageLabel.text
                        requested: messageHover.hovered
                    }
                }
                EaElements.SideBarButton {
                    id: alternative
                    objectName: "onlineLoad.alternative"
                    readonly property bool offered: dialog.search.unreachable && dialog.search.alternativeId !== ""
                    visible: offered
                    width: parent.width
                    fontIcon: "ed:updates"
                    text: qsTr("%1 cannot be reached: search %2").arg(dialog.search.sourceName).arg(dialog.search.alternativeName)
                    onClicked: {
                        dialog.search.useAlternative();
                        dialog.runSearch();
                    }
                }
            }
        }

        // The count above the table, for every search (the owner, 2026-11-04).
        EaElements.Label {
            objectName: "onlineLoad.count"
            visible: text !== ""
            color: EaStyle.Colors.themeForegroundMinor
            text: dialog.countText()
        }

        // The result columns share the dialog's width.
        DataTable {
            id: results
            objectName: "onlineLoad.results"
            readonly property bool tutorialKeepClear: count > 0
            width: column.width
            maxRowCountShow: 8
            multiSelection: dialog.kind === "data"
            // The row last clicked carries the marker, as every dialog table's; the rows ticked for loading keep their
            // selection, several of them for measured data (edi ADR-0017 §11).
            currentRow: currentIndex
            sourceModel: dialog.search.results
            defaultInfoText: dialog.search.searched ? qsTr("No entries") : qsTr("Search to list entries")
            readonly property bool structures: dialog.kind === "structure"
            columnTitles: structures ? ["", qsTr("ID"), qsTr("Name"), "", qsTr("Formula"), Session.categoryTitle("space_group"), Session.categoryTitle("cell"), qsTr("Reference")] : ["", qsTr("ID"), qsTr("Name"), qsTr("Description"), qsTr("Formula"), qsTr("Radiation"), qsTr("Technique"), Session.categoryTitle("instrument")]
            readonly property var titledColumns: [1, 2, 3, 4, 5, 6, 7].filter(column => columnTitles[column] !== "")
            // ID and Name stay at every width (ADR-0103 decision 2).
            dropOrder: structures ? [[7], [6], [5], [4]] : [[7], [3], [6], [5], [4]]
            readonly property var droppedColumns: droppedFor(titledColumns, column => columnMinimums[column], dropped => width - rowPadding * 2 - numberColumnWidth - EaStyle.Sizes.tableColumnSpacing * (titledColumns.length - dropped.length))
            readonly property var shownColumns: titledColumns.filter(column => !droppedColumns.includes(column))
            // A column not shown holds its place at almost nothing, its cells hidden.
            columns: [numberColumnWidth].concat([1, 2, 3, 4, 5, 6, 7].map(column => shownColumns.includes(column) ? -1 : 0.001))
            spreadColumns: (structures ? [6, 7] : [1, 3, 6]).filter(column => shownColumns.includes(column))
            // COD's IDs are seven digits (the owner, 2026-12-19).
            columnTypes: ["", structures && dialog.search.sourceId === "cod" ? "short" : "text", "text", "text", "text", "short", "text", structures ? "text" : "short"]
            clip: true
            // A long COD answer loads 100 at a time: the next chunk is asked for one chunk ahead of the end. Rows that all
            // fit are not scrolled, so the line below asks for it.
            onContentYChanged: {
                if (count > maxRowCountShow && dialog.search.moreAvailable && !dialog.search.loadingMore && dialog.search.chunkError === "") {
                    const rowHeight = contentHeight / count;
                    if (contentHeight - (contentY + height) < 100 * rowHeight)
                        dialog.search.loadMore();
                }
            }
            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {}
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: results.columnTitles[1]
                    horizontalAlignment: Text.AlignLeft
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: results.columnTitles[2]
                    horizontalAlignment: Text.AlignLeft
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: results.columnTitles[3]
                    horizontalAlignment: Text.AlignLeft
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: results.columnTitles[4]
                    horizontalAlignment: Text.AlignLeft
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: results.columnTitles[5]
                    horizontalAlignment: Text.AlignLeft
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: results.columnTitles[6]
                    horizontalAlignment: Text.AlignLeft
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: results.columnTitles[7]
                    horizontalAlignment: Text.AlignLeft
                }
            }
            delegate: TableRow {
                id: row
                required property var model
                required property string name
                required property string description
                required property string formula
                required property string spaceGroup
                required property bool hasCell
                required property double cellA
                required property double cellB
                required property double cellC
                required property double cellAlpha
                required property double cellBeta
                required property double cellGamma
                required property string radiation
                required property string technique
                required property string instrument
                required property string source
                required property string reference
                required property string referenceStyled
                required property string referenceUrl
                objectName: `onlineLoad.row.${row.index}`
                // A plain click on the row, for a tutorial step that names the row as its control.
                function click() {
                    dialog.loadRow(row.index);
                }
                // A click loads the row's entry (the owner, 2026-11-04); in the measured-data popup Ctrl or Shift selects
                // several rows instead, for Load N. Above the row's own selection input, which would take the click; a
                // reference's link is opened from here.
                MouseArea {
                    parent: row
                    anchors.fill: parent
                    z: 1
                    cursorShape: Qt.PointingHandCursor
                    onClicked: mouse => {
                        const onReference = referenceCell.mapFromItem(this, mouse.x, mouse.y);
                        if (referenceCell.linked && referenceCell.contains(onReference)) {
                            Qt.openUrlExternally(row.referenceUrl);
                            return;
                        }
                        const adding = dialog.kind === "data" && (mouse.modifiers & (Qt.ControlModifier | Qt.ShiftModifier));
                        dialog.loadRow(row.index, adding ? mouse.modifiers : Qt.NoModifier);
                    }
                }
                // The row number as the app's other tables show it: greyed, highlighted with the selected row.
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    marksCurrentRow: true
                    text: row.index + 1
                }
                EaComponents.ListViewLabel {
                    objectName: `onlineLoad.id.${row.index}`
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideMiddle
                    text: row.model.id
                    ToolTip.text: row.source
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    text: row.name
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    text: results.structures ? "" : row.description
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    text: row.formula
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    text: results.structures ? row.spaceGroup : row.radiation
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    text: results.structures ? dialog.cellText(row) : row.technique
                }
                EaComponents.ListViewLabel {
                    id: referenceCell
                    objectName: `onlineLoad.reference.${row.index}`
                    horizontalAlignment: Text.AlignLeft
                    // In the middle, so the year at the end shows (the owner, 2026-12-19).
                    elide: Text.ElideMiddle
                    // The reference with its authors in italic, in the ordinary colour; a DOI shows as a link only under
                    // the pointer and opens in the browser (the owner, 2026-11-04). The whole reference is its tool tip.
                    readonly property bool linked: results.structures && row.referenceUrl !== ""
                    textFormat: results.structures ? Text.StyledText : Text.PlainText
                    text: results.structures ? row.referenceStyled : row.instrument
                    color: linked && referenceHover.hovered ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground
                    font.underline: linked && referenceHover.hovered
                    fullText: results.structures ? row.reference : row.instrument
                    HoverHandler {
                        id: referenceHover
                        cursorShape: referenceCell.linked ? Qt.PointingHandCursor : Qt.ArrowCursor
                    }
                }
            }
        }
        // A chunk of a long answer that did not arrive: the rows shown stay, this line offers it again. Where the table
        // cannot be scrolled further, it offers the next chunk.
        Row {
            id: chunk
            objectName: "onlineLoad.chunk"
            readonly property bool failed: dialog.search.chunkError !== ""
            readonly property bool offered: dialog.search.searched && dialog.search.moreAvailable && !failed && !dialog.search.loadingMore && (results.count <= results.maxRowCountShow || results.atYEnd)
            visible: failed || offered || dialog.search.loadingMore
            spacing: EaStyle.Sizes.fontPixelSize
            EaElements.Label {
                anchors.verticalCenter: parent.verticalCenter
                width: column.width - (retry.visible ? retry.width + parent.spacing : more.visible ? more.width + parent.spacing : 0)
                elide: Text.ElideRight
                color: chunk.failed ? EaStyle.Colors.themeForegroundHighlight : EaStyle.Colors.themeForegroundMinor
                text: chunk.failed ? qsTr("The next entries could not be loaded: %1").arg(dialog.search.chunkError) : chunk.offered ? qsTr("Not checked yet: %1").arg(dialog.search.total - dialog.search.checked) : qsTr("Loading the next entries…")
            }
            EaElements.Button {
                id: retry
                objectName: "onlineLoad.retry"
                fontIcon: "ed:retry"
                visible: chunk.failed
                text: qsTr("Retry")
                onClicked: dialog.search.loadMore()
            }
            EaElements.Button {
                id: more
                objectName: "onlineLoad.more"
                fontIcon: "ed:search"
                visible: chunk.offered
                enabled: !dialog.search.busy
                text: qsTr("Check the next %1").arg(Math.min(100, dialog.search.total - dialog.search.checked))
                onClicked: dialog.search.loadMore()
            }
        }

        // Close and Load, as the app's dialogs place their actions.
        Row {
            id: actions
            anchors.right: parent.right
            spacing: EaStyle.Sizes.fontPixelSize
            EaElements.Button {
                objectName: "onlineLoad.close"
                fontIcon: "ed:close"
                text: qsTr("Close")
                onClicked: dialog.close()
            }
            EaElements.Button {
                objectName: "onlineLoad.load"
                visible: dialog.selectedRows.length > 1
                fontIcon: "ed:updates"
                enabled: dialog.canLoad
                text: dialog.search.busy ? qsTr("Loading…") : qsTr("Load %1").arg(dialog.selectedRows.length)
                ToolTip.text: dialog.kind === "structure" ? qsTr("Load the selected structure into the project") : dialog.kind === "experiment" ? qsTr("Open the selected experiment in the project, with the structures it links") : dialog.targetExperiment !== null ? qsTr("Load the selected pattern into %1").arg(dialog.targetExperiment.name) : qsTr("Create an experiment from the selected data")
                onClicked: dialog.loadSelected()
            }
        }
    }
}
