// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// The k-vector popup (owner, 2026-11-27): the propagation vectors that index the peaks marked on the pattern chart,
// a short list with the commensurate special points first, and only k whose magnetic cell crysta can build
// (ProjectViewModel.magneticCellLimit parent cells). Choosing one opens the magnetic symmetry popup with that k.
AppDialog {
    id: popup
    objectName: "chart.kVectorPopup"

    property ProjectViewModel project: null
    // Find k's snapshot, taken when Find k was pressed: the search runs on its marks, and Analyse carries it on
    // to the analysis and Add.
    property var snapshot: ({})
    readonly property var markedPeaks: snapshot.marks ?? []

    property var rows: []
    // The chosen row: the first when the search answers, then wherever the user moves it in the table, by a click on
    // any cell or by Up and Down, the app table's own selection (owner, 2026-11-27).
    // Named `current`, not `chosen`: the signal below is `chosen`, and a property of the same name hid it, so the chart
    // could not connect and the dialog never opened (owner, 2026-11-27).
    // The table's own current row, which a click, Up and Down move (the base row sets the list's currentIndex), so
    // nothing here binds it: a bound currentIndex was replaced by the first click and the choice stayed on row 1.
    readonly property int current: list.currentIndex
    // The marks show their roles under the row selected here, and only once the dialog lists its rows.
    onCurrentChanged: if (current >= 0 && current < rows.length)
        project.showKRoles(snapshot.id, rows[current].rank)
    onRowsChanged: {
        list.currentIndex = rows.length > 0 ? 0 : -1;
        Qt.callLater(() => list.forceActiveFocus());  // Up and Down move the choice at once
    }
    // The chosen k; the chart opens the analysis with it.
    // The chosen row: its k, and its rank in the search, by which the analysis names it to the project.
    // A multi row also gives its members, possibly of several stars, which the analysis shows as chips; empty for one k.
    signal chosen(string k, int rank, var members)
    // k search: single ranks single propagation vectors, as before; multi adds the sets of the candidates' arms,
    // across stars, that index more peaks than their parts (edi::magnetic_k_search).
    property bool multi: false
    function search() {
        searching = true;
        searchProgress = qsTr("Searching…");
        refusal = "";
        rows = [];
        project.findPropagationVectors(snapshot.id, multi);
    }
    property bool searching: true
    property string searchProgress: qsTr("Searching…")
    property string refusal: ""

    Timer {
        interval: 200
        running: popup.searching
        repeat: true
        onTriggered: popup.searchProgress = popup.project.propagationSearchProgress(popup.snapshot.id)
    }

    title: qsTr("Possible propagation vectors")
    leftPadding: EaStyle.Sizes.fontPixelSize * 2
    rightPadding: leftPadding

    // As tall as its rows, up to the height that keeps the navigation bar and the status bar clear, centred on the
    // window as the app's other dialogs are.
    readonly property real maximumHeight: parent ? parent.height - 2 * (EaStyle.Sizes.appBarHeight + EaStyle.Sizes.fontPixelSize) : AppSizes.unit * 34
    // At most about 54 characters wide, in the font's units as the app's other dialogs.
    width: Math.round(parent ? Math.min(parent.width * 0.6, AppSizes.unit * 54) : AppSizes.unit * 50)
    height: Math.round(Math.min(maximumHeight, implicitHeight))
    readonly property real listRoom: {
        const header = implicitHeaderHeight > 0 ? implicitHeaderHeight + spacing : 0;
        const footer = implicitFooterHeight > 0 ? implicitFooterHeight + spacing : 0;
        let room = maximumHeight - topPadding - bottomPadding - header - footer;
        for (const child of content.children) {
            if (child !== list && child.visible)
                room -= child.implicitHeight + content.spacing;
        }
        return Math.max(0, room);
    }
    // Centred on whole pixels by AppDialog, as the app's other dialogs are, so its text is sharp (owner, Retina).
    onClosed: {
        if (searching && project)
            project.cancelPropagationSearch(snapshot.id);
        destroy();
    }

    Component.onCompleted: search()

    Connections {
        target: popup.project
        // Each answer names its snapshot; this dialog settles on its own only.
        function onPropagationVectorsFound(found, id) {
            if (id !== popup.snapshot.id)
                return;
            popup.searching = false;
            const buildable = found.filter(r => r.verdict === "buildable");
            if (popup.multi) {
                popup.rows = buildable.slice(0, 10);
            } else {
                const special = buildable.filter(r => r.stage === 1);
                // A non-special single k is offered only when it indexes more peaks than every special point.
                const best = special.reduce((most, r) => Math.max(most, r.explained), 0);
                const other = buildable.filter(r => r.stage !== 1 && r.explained > best);
                popup.rows = special.concat(other).slice(0, 10);
            }
            if (popup.rows.length === 0)
                popup.refusal = qsTr("No k with a magnetic cell of at most %1 parent cells indexes the marked peaks.").arg(popup.project ? popup.project.magneticCellLimit : 0);
        }
        function onPropagationVectorsRefused(message, id) {
            if (id !== popup.snapshot.id)
                return;
            popup.searching = false;
            popup.refusal = message;
        }
    }

    ColumnLayout {
        id: content
        anchors.fill: parent
        spacing: AppSizes.groupContentSpacing

        // The symmetry dialog's toolbar grammar: one `name: value` box.
        BoundedToolbarComboBox {
            objectName: "kSearch.mode"
            enabled: !popup.searching
            allocatedWidth: popup.availableWidth
            baseToolTip: qsTr("Single: one propagation vector per row. Multi: also sets of several propagation vectors, from one star or several, that index more peaks together")
            model: [qsTr("single"), qsTr("multi")]
            closedTexts: [qsTr("k search: single"), qsTr("k search: multi")]
            fitShown: true
            shownIndex: popup.multi ? 1 : 0
            onActivated: index => {
                popup.multi = index === 1;
                popup.search();
            }
        }

        EaElements.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: text !== ""
            color: EaStyle.Colors.red
            text: popup.refusal
        }
        EaElements.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: popup.searching
            color: EaStyle.Colors.themeForegroundMinor
            text: popup.searchProgress
        }
        // The ranked vectors, in the app's table (DataTable, as Excluded regions and the parameter table): the row
        // number marks the chosen k, a click chooses it and a double click analyses it.
        DataTable {
            id: list
            objectName: "chart.kVectors"
            Layout.fillWidth: true
            visible: !popup.searching
            // Measure the room without depending on the table's fitted height.
            roomHeight: popup.listRoom
            Layout.preferredHeight: shownHeight
            clip: true
            marksCurrentRow: true
            // The marker draws the base's currentRow: the row a click or the keys made current.
            currentRow: currentIndex
            sourceModel: popup.rows
            defaultInfoText: qsTr("No propagation vector")
            columnKinds: ["index", "short", "text", "number", "number", "text"]
            spreadColumns: [5]
            header: EaComponents.ListViewHeader {
                EaComponents.ListViewLabel {}
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Special point")
                }
                HeaderLabel {
                    uid: "parent_propagation_vector.kxkykz"
                    horizontalAlignment: Text.AlignLeft
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Indexed")
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Worst misfit")
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    text: qsTr("Magnetic cell")
                }
            }
            delegate: TableRow {
                id: row
                required property var modelData
                objectName: `chart.kVector.${row.index}`
                // A press anywhere on the row makes it current, from an area over all its cells: it takes no
                // press for itself, so the cells and the double click below still get theirs.
                MouseArea {
                    objectName: `chart.kVector.${row.index}.press`
                    parent: row
                    anchors.fill: parent
                    z: 100
                    acceptedButtons: Qt.LeftButton
                    hoverEnabled: false
                    onPressed: mouse => {
                        list.currentIndex = row.index;
                        list.forceActiveFocus();
                        mouse.accepted = false;
                    }
                }
                // A click makes the row current, as a row's own click handler does (TableRow.activated), and gives
                // the table the keys; a double click analyses it.
                TapHandler {
                    onTapped: {
                        list.currentIndex = row.index;
                        list.forceActiveFocus();
                        row.activated();
                    }
                    onDoubleTapped: {
                        list.currentIndex = row.index;
                        popup.analyse();
                    }
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignHCenter
                    marksCurrentRow: true
                    text: row.index + 1
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    text: row.modelData.label === "" ? "—" : row.modelData.label
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    // A multi row: its members, `;` between them (the cell's own tooltip gives them whole when cut).
                    text: (row.modelData.members.length > 0 ? row.modelData.members : [row.modelData.k]).map(m => `(${m})`).join("; ")
                }
                IndexedCount {
                    objectName: `chart.kVector.${row.index}.indexedCell`
                    toolTipName: `chart.kVector.${row.index}.indexed`
                    text: qsTr("%1 of %2").arg(row.modelData.explained).arg(popup.markedPeaks.length)
                    roles: popup.markRoles(row.modelData)
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignHCenter
                    text: row.modelData.misfit.toFixed(2)
                }
                EaComponents.ListViewLabel {
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    text: row.modelData.parentCells === 1 ? qsTr("a, b, c (same as the crystal)") : qsTr("%1 parent cells").arg(row.modelData.parentCells)
                }
            }
        }
    }

    // The count reveals which reflections were indexed, even when the number fits.
    component IndexedCount: EaElements.Label {
        id: indexedCell

        required property string toolTipName
        required property var roles

        height: parent ? parent.height : undefined
        anchors.verticalCenter: parent ? parent.verticalCenter : undefined
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideMiddle

        HoverHandler {
            id: indexedHover
        }
        EaElements.ToolTip {
            id: indexedTip
            objectName: indexedCell.toolTipName
            reading: true
            parent: indexedCell
            requested: indexedHover.hovered
            text: indexedCell.roles.map(r => r.text).join("\n")
            contentItem: Column {
                spacing: Math.round(EaStyle.Sizes.fontPixelSize * 0.25)
                Repeater {
                    model: indexedCell.roles
                    delegate: Row {
                        id: roleRow
                        required property var modelData
                        spacing: Math.round(EaStyle.Sizes.fontPixelSize * 0.4)
                        IconCell {
                            width: Math.round(EaStyle.Sizes.fontPixelSize * 1.2)
                            height: roleText.height
                            icon: roleRow.modelData.indexed ? "ed:fit-converged" : "ed:fit-failed-or-was-refused"
                            iconColor: String(roleRow.modelData.indexed ? EaStyle.Colors.green : EaStyle.Colors.red)
                        }
                        EaElements.Label {
                            id: roleText
                            color: indexedTip.textColor
                            font: indexedTip.font
                            text: roleRow.modelData.text
                        }
                    }
                }
            }
        }
    }

    // Each marked reflection of row `r` in the pattern's order (by 2θ): its 2θ and role, and whether the k indexes it.
    function markRoles(r) {
        const names = {
            satellite: qsTr("satellite"),
            forbidden: qsTr("forbidden reflection"),
            allowed: qsTr("allowed reflection"),
            "": qsTr("not indexed")
        };
        const order = markedPeaks.map((p, i) => i).sort((a, b) => markedPeaks[a].x - markedPeaks[b].x);
        return order.map(i => {
            const role = r.roles[i] ?? "";
            return {
                "indexed": role !== "",
                "text": `${Session.display("data_range.two_theta", markedPeaks[i].x)}° ${names[role] ?? role}`
            };
        });
    }

    // Analyse the chosen k: the data, links and marks the search ran on must still hold.
    function analyse() {
        if (current < 0 || current >= rows.length)
            return;
        if (!project.kSnapshotCurrent(snapshot.id)) {
            refusal = qsTr("The data, the structures or the marked peaks changed; mark the peaks again.");
            return;
        }
        const k = rows[current].k;
        const rank = rows[current].rank;
        const members = rows[current].members.slice();
        close();
        chosen(k, rank, members);
    }

    // The app's dialog button row (DialogButtonBox), as every other dialog's: Cancel and the primary Analyse.
    footer: EaElements.DialogButtonBox {
        // Actions, then Cancel, then the primary button last, as What's New lays out its own.
        buttonLayout: DialogButtonBox.WinLayout
        EaElements.Button {
            objectName: "chart.kVectorPopup.cancel"
            fontIcon: "ed:close"
            text: popup.searching ? qsTr("Cancel search") : qsTr("Cancel")
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        EaElements.Button {
            objectName: "chart.kVectorPopup.analyse"
            fontIcon: "ed:magnetic-form-factors"
            text: qsTr("Analyse")
            enabled: popup.current >= 0 && !popup.searching
            DialogButtonBox.buttonRole: DialogButtonBox.ApplyRole
            onClicked: popup.analyse()
        }
    }
}
