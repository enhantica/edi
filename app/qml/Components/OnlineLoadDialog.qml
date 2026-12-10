// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// From web…: one popup for structures, full experiments and measured data (ADR-0068), laid out as the app's other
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
    // The source row that reads a typed web address instead of a collection.
    readonly property bool webAddress: search.sourceId === "web"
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
    signal seriesReady(url file, var experiment, int patterns)
    // Closed, the window's loads in flight end: they neither write nor report (edi ADR-0069 operations).
    onClosed: {
        dialog.countedFile = null;
        dialog.search.cancelLoads();
    }

    objectName: "onlineLoad"
    tutorialAllowsEmptyArea: true
    // During a tutorial a press outside, such as the status bar's Next, keeps the dialog open: the tutorial's next step
    // is inside it. Escape still closes it.
    closePolicy: AppState.tutorialRunning ? Popup.CloseOnEscape : Popup.CloseOnEscape | Popup.CloseOnPressOutside
    title: kind === "structure" ? qsTr("Load structure from web") : kind === "experiment" ? qsTr("Load experiment from web") : qsTr("Load measured data from web")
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
    // full at the default window size (owner record 2026-11-11, item 11).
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
        dialog.kind = kind;
        dialog.targetExperiment = experiment ?? null;
        dialog.joining = joining;
        dialog.deliveryMessage = "";
        results.clearSelection();
        search.kind = kind;
        const remembered = dialog.lastSource[kind];
        if (search.sources.count > 0)
            search.sourceId = search.sources.indexOfKey(remembered) >= 0 ? remembered : search.sources.keyAt(0);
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
        dialog.deliveryMessage = "";
        for (let row = 0; row < search.fields.count; ++row) {
            const key = search.fields.keyAt(row);
            search.setField(key, dialog.values[key] ?? "");
        }
        search.search();
    }

    function clearSearch() {
        results.clearSelection();
        dialog.deliveryMessage = "";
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
        if (!dialog.canLoad)
            return;
        if (dialog.selectedRows.length > 1)
            dialog.search.loadMany(dialog.selectedRows, dialog.project, dialog.targetExperiment);
        else
            dialog.search.load(dialog.selectedRow, dialog.project, dialog.targetExperiment);
    }

    // A field's name: the dictionary's for an item it holds, the popup's own for the rest.
    function fieldLabel(key) {
        switch (key) {
        case "address":
            return qsTr("Web address");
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

    // How many entries the search matched, and how many of them the table holds while a long answer loads.
    function countText() {
        if (search.total < 0)
            return "";
        const total = Number(search.total).toLocaleString(Qt.locale(), "f", 0);
        if (search.results.count < search.total)
            return qsTr("%1 entries, %2 loaded").arg(total).arg(search.results.count);
        return search.total === 1 ? qsTr("1 entry") : qsTr("%1 entries").arg(total);
    }

    // A new experiment's type from the entry: its technique and radiation when it states them, else the page's
    // pending selectors (ProjectViewModel.newExperiment…); the project refuses an impossible pair before anything
    // is created.
    function typeTokens(entry) {
        const technique = String(entry.technique || "").toLowerCase();
        const radiation = String(entry.radiation || "").toLowerCase();
        return {
            sampleForm: technique === "" ? "" : technique.indexOf("single") >= 0 ? "single crystal" : "powder",
            beamMode: technique === "" ? "" : (technique.indexOf("time") >= 0 || technique.indexOf("tof") >= 0) ? "time-of-flight" : "constant wavelength",
            radiationProbe: radiation === "" ? "" : radiation.indexOf("x") === 0 ? "xray" : "neutron"
        };
    }

    // A late answer is refused when its project is no longer the open one, or its measured-data target has gone.
    property string deliveryMessage: ""
    // A data file is read after the dialog closes (edi ADR-0110): its entry counts as loaded once the load this dialog
    // started, and no other, ends with the data in the project. A newer load replacing it ends it as not loaded.
    property var pendingDataEntry: null
    Connections {
        target: dialog.pendingDataEntry !== null ? dialog.project : null
        function onDataLoadSettled(load: int, loaded: bool) {
            const entry = dialog.pendingDataEntry;
            if (entry === null || load !== entry.load)
                return;
            dialog.pendingDataEntry = null;
            if (loaded)
                AppState.onlineEntryLoaded(entry.kind, entry.id);
        }
    }

    Connections {
        target: dialog.search
        function onFilesReady(files, project, target, origins) {
            if (!dialog.visible || dialog.project === null || project !== dialog.project)
                return;
            dialog.close();
            // The entries count as loaded only when the load the recipient starts with them ends with the data in.
            dialog.datasetsReady(files, target, origins, dialog.joining);
        }
        function onFileReady(kind, file, entry, project, target, newTarget) {
            if (!dialog.visible || dialog.project === null)
                return;
            if (project !== dialog.project) {
                dialog.deliveryMessage = qsTr("The project changed while the download was running; nothing was loaded");
                return;
            }
            // A refused load says why in the window's dialog (the project's refusal), once (the owner, 2026-11-04).
            let done = false;
            if (kind === "structure")
                done = dialog.project.loadStructure(file);
            else if (kind === "experiment")
                done = dialog.project.loadExperimentWithStructures(file, entry.structureFiles, entry.name !== "" ? entry.name : entry.id);
            else if (!newTarget && target === null) {
                dialog.deliveryMessage = qsTr("The experiment the data was for is no longer in the project; nothing was loaded");
                return;
            } else if (!newTarget) {
                const request = target.sampleForm !== ExperimentViewModel.SingleCrystal ? dialog.project.countFilePatterns(file) : 0;
                if (request !== 0) {
                    dialog.countedFile = {
                        request: request,
                        project: project,
                        target: target,
                        file: file,
                        entry: entry
                    };
                    return;
                }
                dialog.loadInto(target, file, entry);
                return;
            } else {
                const type = dialog.typeTokens(entry);
                done = dialog.project.loadDataIntoNewExperiment(file, type.sampleForm, type.beamMode, type.radiationProbe, entry.origin);
            }
            if (done)
                dialog.settleLoaded(kind, entry);
        }
    }
    // A started data load ends later; a structure or an experiment file is loaded now.
    function settleLoaded(kind, entry) {
        const load = kind !== "structure" && kind !== "experiment" ? dialog.project.startedDataLoad() : 0;
        if (load !== 0)
            dialog.pendingDataEntry = {
                kind: kind,
                id: entry.id,
                load: load
            };
        else
            AppState.onlineEntryLoaded(kind, entry.id);
        dialog.close();
    }
    function loadInto(target, file, entry) {
        dialog.project.setDataJoin(dialog.joining ? target : null);
        if (dialog.project.loadDataInto(target, file, entry.origin))
            dialog.settleLoaded("data", entry);
    }
    // A downloaded NeXus or HDF5 file whose patterns a worker counts; closing the window drops it.
    property var countedFile: null
    Connections {
        target: dialog.countedFile !== null ? dialog.countedFile.project : null
        function onFilePatternsCounted(request: int, patterns: int) {
            const counted = dialog.countedFile;
            if (counted === null || request !== counted.request)
                return;
            dialog.countedFile = null;
            if (counted.project !== dialog.project)
                return;
            if (counted.target === null) {
                dialog.deliveryMessage = qsTr("The experiment the data was for is no longer in the project; nothing was loaded");
                return;
            }
            if (patterns < 2) {
                dialog.loadInto(counted.target, counted.file, counted.entry);
                return;
            }
            dialog.project.noteDownloaded(counted.file, counted.entry.origin);
            dialog.project.setDataJoin(dialog.joining ? counted.target : null);
            dialog.close();
            dialog.seriesReady(counted.file, counted.target, patterns);
        }
    }
    // One field of the form: a text field with its title and hint inside, or, for a field with values to choose from
    // (radiation, technique), a selector with "Any" first (the owner, 2026-11-04).
    component FieldSlot: Item {
        id: fieldSlot
        property string key: ""
        readonly property var options: dialog.fieldsRevision >= 0 ? dialog.fieldOptions(key) : []
        readonly property var choices: [""].concat(options)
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
                    dialog.deliveryMessage = "";
                    dialog.search.sourceId = dialog.search.sources.keyAt(index);
                    const remembered = Object.assign({}, dialog.lastSource);
                    remembered[dialog.kind] = dialog.search.sourceId;
                    dialog.lastSource = remembered;
                    dialog.recall();
                    dialog.search.prepare();
                }
            }
            // A web address (ADR-0130) is one field in the ID field's place; the other fields search collections.
            FieldSlot {
                visible: dialog.webAddress
                key: "address"
            }
            FieldSlot {
                visible: !dialog.webAddress
                key: "id"
            }
            FieldSlot {
                visible: !dialog.webAddress
                key: "name"
            }
        }
        Row {
            visible: !dialog.webAddress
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
            visible: dialog.kind !== "structure" && !dialog.webAddress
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
        Row {
            spacing: EaStyle.Sizes.fontPixelSize
            EaElements.SideBarButton {
                objectName: "onlineLoad.search"
                // Search and Clear share the first column (the owner, 2026-11-04).
                width: (column.cellWidth - EaStyle.Sizes.fontPixelSize) / 2
                fontIcon: "ed:search"
                text: dialog.search.busy && dialog.selectedRow < 0 ? qsTr("Searching…") : qsTr("Search")
                enabled: !dialog.search.busy && dialog.search.sourceId !== ""
                ToolTip.text: qsTr("Search the selected source with the fields above; empty fields do not filter")
                onClicked: dialog.runSearch()
            }
            EaElements.SideBarButton {
                objectName: "onlineLoad.clear"
                width: (column.cellWidth - EaStyle.Sizes.fontPixelSize) / 2
                fontIcon: "ed:eraser"
                text: qsTr("Clear")
                enabled: !dialog.search.busy
                ToolTip.text: qsTr("Empty the fields and the results; the next search starts afresh")
                onClicked: dialog.clearSearch()
            }
            // The search's message, or for an unreachable source the next one that holds this kind, over the other two
            // columns.
            Item {
                width: 2 * column.cellWidth + EaStyle.Sizes.fontPixelSize
                height: alternative.visible ? alternative.height : messageLabel.implicitHeight
                anchors.verticalCenter: parent.verticalCenter
                EaElements.Label {
                    id: messageLabel
                    objectName: "onlineLoad.message"
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width
                    visible: text !== "" && !alternative.visible
                    elide: Text.ElideRight
                    color: dialog.search.progress === "" && (dialog.search.message !== "" || dialog.deliveryMessage !== "") ? EaStyle.Colors.themeForegroundHighlight : EaStyle.Colors.themeForegroundMinor
                    text: dialog.search.progress !== "" ? dialog.search.progress : dialog.search.message !== "" ? dialog.search.message : dialog.deliveryMessage !== "" ? dialog.deliveryMessage : dialog.search.searched && dialog.search.results.count === 0 && dialog.search.total <= 0 ? qsTr("Nothing found") : ""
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
                    visible: dialog.search.unreachable && dialog.search.alternativeId !== ""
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

        // The result columns share the dialog's width. A direct URL supplies an ID and a file name.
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
            columns: dialog.webAddress ? [numberColumnWidth, -1, -1, 0.001, 0.001, 0.001, 0.001, 0.001] : [numberColumnWidth, -1, -1, structures ? 0.001 : -1, -1, -1, -1, -1]
            spreadColumns: dialog.webAddress ? [1, 2] : structures ? [1, 6, 7] : [1, 3, 6]
            columnTypes: ["", "text", "text", "text", "text", "short", "text", structures ? "text" : "short"]
            clip: true
            // A long COD answer loads 100 at a time: the next chunk is asked for one chunk ahead of the end.
            onContentYChanged: {
                if (dialog.search.moreAvailable && !dialog.search.loadingMore && dialog.search.chunkError === "" && count > 0) {
                    const rowHeight = contentHeight / count;
                    if (contentHeight - (contentY + height) < 100 * rowHeight)
                        dialog.search.loadMore();
                }
            }
            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {}
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: qsTr("ID")
                    horizontalAlignment: Text.AlignLeft
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: qsTr("Name")
                    horizontalAlignment: Text.AlignLeft
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: results.structures ? "" : qsTr("Description")
                    horizontalAlignment: Text.AlignLeft
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: qsTr("Formula")
                    horizontalAlignment: Text.AlignLeft
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: results.structures ? Session.categoryTitle("space_group") : qsTr("Radiation")
                    horizontalAlignment: Text.AlignLeft
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: results.structures ? Session.categoryTitle("cell") : qsTr("Technique")
                    horizontalAlignment: Text.AlignLeft
                }
                EaComponents.ListViewLabel {
                    elide: Text.ElideRight
                    text: results.structures ? qsTr("Reference") : Session.categoryTitle("instrument")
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
                    elide: Text.ElideRight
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
        // A chunk of a long answer that did not arrive: the rows shown stay, this line offers it again.
        Row {
            objectName: "onlineLoad.chunk"
            visible: dialog.search.chunkError !== "" || dialog.search.loadingMore
            spacing: EaStyle.Sizes.fontPixelSize
            EaElements.Label {
                anchors.verticalCenter: parent.verticalCenter
                width: column.width - (retry.visible ? retry.width + parent.spacing : 0)
                elide: Text.ElideRight
                color: dialog.search.chunkError !== "" ? EaStyle.Colors.themeForegroundHighlight : EaStyle.Colors.themeForegroundMinor
                text: dialog.search.chunkError !== "" ? qsTr("The next entries could not be loaded: %1").arg(dialog.search.chunkError) : qsTr("Loading the next entries…")
            }
            EaElements.Button {
                id: retry
                objectName: "onlineLoad.retry"
                fontIcon: "ed:retry"
                visible: dialog.search.chunkError !== ""
                text: qsTr("Retry")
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
