// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// Crystal → Magnetic (ADR-0078): pick a propagation vector and the magnetic sites, then the magnetic groups to add;
// each picked group becomes a new structure linked where the parent is. The layout follows the owner's decision of
// 2026-11-27: at most about 90 % of the window, a fixed footer, Maximal only by default, a header per level, a Graph /
// List switch and a details strip. Cancel changes nothing.
AppDialog {
    id: popup
    objectName: "structures.magneticPopup"

    property ProjectViewModel project: null
    property int structureIndex: -1
    property StructureViewModel structure: null
    // A k to start from (the k-vector popup's choice), else the first preset.
    property string initialK: ""
    // Several arms of one star to start from (a multi row of the k search): the first is k, the others its chips.
    property var initialMembers: []
    // After Add the first new structure becomes the Structure page's current one, from either origin; the page shown
    // stays as it is (owner, 2026-11-27).
    property bool selectAfterAdd: true
    // Opened from Find k: the snapshot the chosen k was found for; Add refuses once it is no longer
    // current. Empty from the Structure page.
    property real kSnapshotId: 0
    // The ranked row of that search the analysis was opened for, and the k it set; a k typed or picked here instead
    // is a choice of the user's own, which leaves the Find k search.
    property int kRow: -1
    property string openedK: ""
    // The graph search this popup made; it settles on that request's answer only, and Add names the graph shown.
    property int graphRequest: 0
    signal added(int count)

    property var presets: []
    property var sites: []
    property var found: null
    property var selected: []
    property int hovered: -1
    property string refusal: ""
    property bool busy: false
    // The toolbar's choices (owner, 2026-11-28, header design B): the magnetic sites by id, the levels, the net moment
    // (0 any, 1 ferromagnetic, 2 zero), the starting moments and the view.
    property var chosenSites: []
    property bool maximalOnly: true
    property int netMoment: 0
    property bool startMoments: true
    // start: chosen order only (ADR-0143): each added class with a primary order parameter is restricted to it, its
    // moments started inside it; a class without one gets full order.
    property bool chosenOrderOnly: false
    // A card's order-parameter alternatives, as its isotropy lists them; each picked card's primary: picks its own.
    function alternativesOf(i) {
        return isotropyOf(nodes[i]).map(t => t.replace(" · inactive", ""));
    }
    readonly property bool anyPrimary: selected.some(i => alternativesOf(i).length > 0)
    // The picked cards with a choice to make, and each card's choice by its node (the first until changed).
    readonly property var primaryCards: selected.filter(i => alternativesOf(i).length > 1)
    property var primaryChoiceOf: ({})
    onFoundChanged: primaryChoiceOf = ({})
    property bool listMode: false
    // The lines (owner, 2026-11-29 decision on the offline irreps): the covering edges of a group's lineage, or one
    // line from the parent grey card to each group that is the isotropy subgroup of a single irrep on the arm ±k.
    // The toolbar's isotropy filter (the owner, 2026-11-30): Only shows the isotropy subgroups of one irrep alone.
    property bool isotropyOnly: false

    readonly property var nodes: found ? found.nodes : []

    title: qsTr("Magnetic symmetry analysis")
    tutorialAllowsEmptyArea: true
    // As tall as its content, up to the height that keeps the navigation bar and the status bar clear, centred as the
    // app's other dialogs are.
    readonly property real maximumHeight: parent ? parent.height - 2 * (EaStyle.Sizes.appBarHeight + EaStyle.Sizes.fontPixelSize) : AppSizes.unit * 57
    // As wide as the card grid with the dialog's padding on both sides, so the space right of the last column equals
    // the space left of the first (owner, 2026-11-28 addendum): as many columns as fit in 90 % of the window, and no
    // more than the widest level holds. The toolbar and the footer take that width.
    readonly property real widest: (parent ? parent.width * 0.9 : AppSizes.unit * 71) - leftPadding - rightPadding
    readonly property int levelWidest: Math.max(1, ...graphView.levels.map(level => level.length))
    // The scroll bar's room beyond what the graph takes from the right padding.
    readonly property real barExtra: Math.max(0, graphView.scrollBarReserve - graphView.scrollRoom)
    readonly property int columns: Math.max(1, Math.min(levelWidest, Math.floor((widest - barExtra + graphView.gap) / (graphView.nodeWidth + graphView.gap))))
    // Never narrower than the toolbar's one row or the footer's two button rows side by side, so neither
    // overlaps nor wraps while the window has room; at most the window less a margin, where the toolbar then wraps.
    // The graph's columns fit in what is left.
    readonly property real footerWidth: selectionActions.implicitWidth + actions.implicitWidth + EaStyle.Sizes.fontPixelSize * 2
    readonly property real gridWidth: columns * graphView.nodeWidth + (columns - 1) * graphView.gap
    width: Math.round(Math.min(Math.max(gridWidth + barExtra, footerWidth, toolbar.rowWidth, viewRow.rowWidth) + leftPadding + rightPadding, parent ? parent.width - 2 * EaStyle.Sizes.fontPixelSize : AppSizes.unit * 71))
    contentHeight: content.implicitHeight
    height: Math.round(Math.min(maximumHeight, implicitHeight))
    // Measure the list's room from fixed content. The list's fitted height helps size the dialog itself.
    readonly property real groupRoom: {
        const header = implicitHeaderHeight > 0 ? implicitHeaderHeight + spacing : 0;
        const footer = implicitFooterHeight > 0 ? implicitFooterHeight + spacing : 0;
        let room = maximumHeight - topPadding - bottomPadding - header - footer;
        for (const child of content.children) {
            if (child !== groupViews && child.visible)
                room -= child.implicitHeight + content.spacing;
        }
        return Math.max(groupViews.Layout.minimumHeight, room);
    }
    // Centred on whole pixels by AppDialog, as the app's other dialogs are, so its text is sharp (owner, Retina).
    onClosed: destroy()

    // The chosen k's place in the list (a preset, or presets.length for Other): the one owner of the choice, which the
    // box shows, the fields follow and every search reads.
    property int kIndex: 0
    // The further arms of k's star searched with it, in the toolbar's order (its chips after the first).
    property var extraArms: []
    // What a search reads: k, then the further arms.
    readonly property var members: [k].concat(extraArms)
    // The arms of k's star, k first, one per ±k: what + k and arms: choose from. One entry when k is alone in its star.
    readonly property var starArms: project !== null && structureIndex >= 0 ? project.magneticArms(structureIndex, k) : []
    readonly property string k: kIndex >= 0 && kIndex < presets.length ? presets[kIndex].k : [0, 1, 2].map(i => kFields.itemAt(i) ? (kFields.itemAt(i) as EaElements.TextField).text : "0").join(",")

    function selectable(i) {
        const n = nodes[i];
        return n !== undefined && n.bns !== "" && n.momentAllowed && (!maximalOnly || Math.max(1, n.row) === 1) && netShown(n) && isotropyShown(n);
    }
    // The irreps a group is the isotropy subgroup of; none for every group when crysta could not compute them.
    function isotropyOf(n) {
        return found !== null && (found.isotropyRefusal ?? "") === "" && n !== undefined && n.isotropy !== undefined ? n.isotropy : [];
    }
    // The isotropy filter: every group, or the isotropy subgroups of one irrep on the arm ±k alone.
    function isotropyShown(n) {
        return !isotropyOnly || isotropyOf(n).length > 0;
    }
    // The filter's tooltip (the owner, 2026-11-30: the rule lives here, not in a note): what each choice keeps and
    // why lower levels need a larger irrep, or why no irrep is shown. An empty level explains the rest.
    readonly property string isotropyToolTip: {
        const refused = found ? (found.isotropyRefusal ?? "") : "";
        if (refused !== "")
            return qsTr("The irreps were not computed: %1").arg(refused);
        return [qsTr("Any: every magnetic group"), qsTr("Only: isotropy subgroups of one irrep on \u00b1k"), qsTr("One-dimensional irreps give maximal groups only; lower levels need a 2D or larger irrep")].join("\n");
    }
    // The net-moment filter: ferromagnetic groups (FM on the cards), or the others.
    function netShown(n) {
        return netMoment === 0 || (netMoment === 1) === (n.netMoment === true);
    }
    function toggle(i) {
        if (!selectable(i))
            return;
        const next = selected.slice();
        const at = next.indexOf(i);
        if (at >= 0)
            next.splice(at, 1);
        else
            next.push(i);
        next.sort((a, b) => a - b);
        selected = next;
    }
    function setMany(indices, on) {
        const next = selected.filter(i => indices.indexOf(i) < 0);
        if (on)
            for (const i of indices)
                if (selectable(i))
                    next.push(i);
        next.sort((a, b) => a - b);
        selected = next;
    }
    function selectAll() {
        const all = [];
        for (let i = 0; i < nodes.length; ++i)
            all.push(i);
        setMany(all, true);
    }
    function setK(text) {
        extraArms = [];
        const preset = presets.findIndex(p => p.k === text);
        if (preset >= 0) {
            kIndex = preset;
            return;
        }
        kIndex = presets.length;
        const parts = text.split(",");
        for (let i = 0; i < 3; ++i)
            (kFields.itemAt(i) as EaElements.TextField).text = parts[i];
    }
    // arms: n searches k with the next n - 1 arms of its star; + k adds the first arm not yet shown; a chip's ✕ drops
    // its arm and its box picks another. Each is a new search.
    function setArmCount(n) {
        extraArms = starArms.slice(1, Math.max(1, n));
        find();
    }
    function addArm() {
        const next = starArms.slice(1).find(arm => extraArms.indexOf(arm) < 0);
        if (next === undefined)
            return;
        extraArms = extraArms.concat([next]);
        find();
    }
    function removeArm(at) {
        const next = extraArms.slice();
        next.splice(at, 1);
        extraArms = next;
        find();
    }
    function setArm(at, arm) {
        if (extraArms[at] === arm || extraArms.indexOf(arm) >= 0 || arm === starArms[0])
            return;
        const next = extraArms.slice();
        next[at] = arm;
        extraArms = next;
        find();
    }
    // The shown graph and selection belong to the k they were found for: switching to Other, or typing a k not yet
    // committed, takes them away at once and ignores any answer still on its way. A k other than the Find k row's
    // leaves that search. One rule for every input: the request in flight is retired and the shown graph and selection
    // are cleared before anything else happens, so no answer can arrive for inputs the controls no longer show; while
    // a search runs, the inputs themselves are disabled.
    function retireRequest() {
        pendingGraph = null;
        found = null;
        selected = [];
        hovered = -1;
        busy = false;
        graphRequest = -1;
    }
    function invalidateGraph() {
        retireRequest();
        refusal = qsTr("Enter k and press Enter to find its magnetic groups.");
        if (kSnapshotId !== 0 && k !== openedK) {
            kSnapshotId = 0;
            kRow = -1;
        }
    }
    // The project's Crystal structures, in the project's order, for the structure box: the analysis runs on one.
    readonly property var crystals: {
        const out = [];
        const count = project ? project.structures.count : 0;
        for (let i = 0; i < count; ++i) {
            const s = project.structureAt(i);
            // The symbol without its spaces, as the group cards spell theirs ("Pnma").
            if (s !== null && !s.magnetic)
                out.push({
                    index: i,
                    name: s.name,
                    group: s.spaceGroup ? s.spaceGroup.nameHM.replace(/ /g, "") : ""
                });
        }
        return out;
    }
    // Another Crystal structure: its own k list and sites, the first k, and a new search.
    function chooseStructure(index) {
        if (index === structureIndex || project === null)
            return;
        retireRequest();
        structureIndex = index;
        structure = project.structureAt(index);
        presets = project.magneticPresets(index);
        sites = project.magneticSites(index);
        chosenSites = sites.filter(s => s.magnetic).map(s => s.id);
        kSnapshotId = 0;
        kRow = -1;
        kIndex = 0;
        extraArms = [];
        openedK = k;
        graphView.pinned = -1;
        // Every opening starts in the Graph view, where a candidate is chosen by its box.
        listMode = false;
        find();
    }
    function tickedSites() {
        return chosenSites.slice();
    }
    // A site's check in the sites list: at least one stays chosen.
    function setSite(id, on) {
        const next = chosenSites.filter(s => s !== id);
        if (on)
            next.push(id);
        if (next.length === 0)
            return;
        chosenSites = sites.map(s => s.id).filter(s => next.indexOf(s) >= 0);
        find();
    }
    function find() {
        retireRequest();
        refusal = "";
        const ticked = tickedSites();
        if (ticked.length === 0) {
            refusal = qsTr("tick at least one magnetic site");
            return;
        }
        busy = true;
        // Find k ranked single vectors: a search with further arms leaves its row.
        if (kSnapshotId !== 0 && (k !== openedK || extraArms.length > 0)) {
            kSnapshotId = 0;
            kRow = -1;
        }
        // A group in which every chosen site must carry no moment is never shown (owner, 2026-11-28).
        graphRequest = project.findMagneticGroups(structureIndex, members, ticked, false, kSnapshotId, kRow);
    }

    property var pendingGraph: null
    onOpened: if (pendingGraph !== null) {
        busy = false;
        found = pendingGraph;
        pendingGraph = null;
    }
    Component.onCompleted: {
        presets = project.magneticPresets(structureIndex);
        sites = project.magneticSites(structureIndex);
        chosenSites = sites.filter(s => s.magnetic).map(s => s.id);
        Qt.callLater(() => {
            if (popup.initialMembers.length > 0) {
                popup.setK(popup.initialMembers[0]);
                popup.extraArms = popup.initialMembers.slice(1);
            } else if (popup.initialK !== "") {
                popup.setK(popup.initialK);
            }
            popup.openedK = popup.k;
            popup.find();
        });
    }

    Connections {
        target: popup.project
        function onMagneticGroupsFound(graph) {
            if (graph.graphId !== popup.graphRequest)
                return;
            // Shown once the dialog has opened: cards built during its opening animation cost it frames
            // (owner, 2026-11-29: the dialog appeared with a lag).
            if (popup.opened) {
                popup.busy = false;
                popup.found = graph;
            } else {
                popup.pendingGraph = graph;
            }
        }
        function onMagneticGroupsRefused(message, request) {
            if (request !== popup.graphRequest)
                return;
            popup.busy = false;
            popup.refusal = message;
        }
    }

    // The dialog's own area: the choices on top, the groups in the middle (the one part that scrolls), the footer at
    // the bottom.
    ColumnLayout {
        id: content
        anchors.fill: parent
        spacing: AppSizes.groupContentSpacing

        // Two toolbar rows of the charts' own boxes and buttons (owner, 2026-11-28, header design B; 2026-12-04, two
        // rows). The input row changes which groups exist: the structure, the propagation vectors as chips with + k
        // and arms:, the sites. The view row only filters and shows them: levels, net moment and isotropy, what Add
        // creates (the starting moments), and Graph or List, in groups the charts' group gap apart. Each row wraps
        // onto a further line where the dialog is narrower than it, so every control stays in its place in the order
        // and on screen, whatever the window, the labels, the number of k or of sites.
        // The toolbar in an item of its height, so its width follows the dialog directly.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: toolbarRows.height
            implicitHeight: toolbarRows.height
            Column {
                id: toolbarRows
                objectName: "magnetic.toolbar"
                width: popup.availableWidth
                spacing: AppSizes.toolbarSpacing
                Flow {
                    id: toolbar
                    objectName: "magnetic.inputRow"
                    // The dialog's content width, bound here rather than given by the layout's next pass, so a narrower
                    // dialog places the controls again at once and none is left where the wider row put it.
                    width: popup.availableWidth
                    spacing: AppSizes.toolbarSpacing
                    // Placed again at once when the dialog's width or a control's width changes (a box capped by the dialog
                    // narrows with it), not at the next frame, so no control is ever left where a wider row put it.
                    readonly property real shownWidths: {
                        let total = 0;
                        for (const child of children)
                            if (child.visible)
                                total += child.width;
                        return total;
                    }
                    onWidthChanged: forceLayout()
                    onShownWidthsChanged: forceLayout()
                    // The charts' gap between groups (ToolbarLines.groupSpacing), less the spacing around the gap item, on
                    // whole pixels.
                    readonly property real groupGap: Math.round(EaStyle.Sizes.fontPixelSize * 0.5 + 2 * AppSizes.toolbarSpacing - 2 * spacing)
                    // Its width on one line: every shown control and gap with the spacing between them.
                    readonly property real rowWidth: {
                        let total = 0;
                        let count = 0;
                        for (const child of children) {
                            if (!child.visible)
                                continue;
                            // A box capped by this toolbar's width counts its natural width, so the cap cannot feed back.
                            total += child.naturalWidth !== undefined ? child.naturalWidth : child.width;
                            ++count;
                        }
                        return Math.ceil(total + Math.max(0, count - 1) * spacing);
                    }

                    readonly property var kEntries: popup.presets.map(p => {
                        const k = p.k.split(",").join(", ");
                        const named = p.label === "" ? `(${k})` : `${p.label} (${k})`;
                        return p.cell === undefined || p.cell === "" ? named : `${named} · ${p.cell.split(",").join(", ")}`;
                    }).concat([qsTr("Other…")])
                    // Other, closed: the k typed and, once found, its magnetic cell, as a preset shows its own.
                    readonly property string otherShown: popup.found !== null && popup.kIndex === popup.presets.length ? `(${popup.k.split(",").join(", ")}) · ${popup.found.cell.replace(";0,0,0", "").split(",").join(", ")}` : qsTr("Other…")

                    // Every box of this toolbar is a BoundedToolbarComboBox given at most the dialog's content width, the
                    // toolbar's own, so none is ever wider than the toolbar; a longer label (a typed k) is cut in the middle and the tooltip gives it
                    // whole; the typed k itself is kept exactly.
                    // The structure analysed: the project's Crystal structures as the structures table shows them, the number,
                    // the icon in the structure's colour and the name, here with the space group (owner, 2026-11-29).
                    BoundedToolbarComboBox {
                        id: structureChoice
                        objectName: "magnetic.structure"
                        enabled: !popup.busy
                        allocatedWidth: popup.availableWidth
                        baseToolTip: qsTr("The Crystal structure analysed")
                        function line(c) {
                            return `${c.name} · ${c.group}`;
                        }
                        model: popup.crystals.map(c => line(c))
                        closedTexts: popup.crystals.map(c => qsTr("structure: %1").arg(line(c)))
                        fitShown: true
                        shownIndex: popup.crystals.findIndex(c => c.index === popup.structureIndex)
                        // Each entry: the number, the icon in the structure's colour, then the name and space group, which
                        // alone is cut in the middle when the list is at its width, and then shows whole on hover.
                        readonly property real entryGap: Math.round(EaStyle.Sizes.fontPixelSize * 0.5)
                        widestEntryRoom: Math.max(0, ...popup.crystals.map(c => structureNumbers.advanceWidth(String(c.index + 1)) + entryGap + structureIcons.advanceWidth(structureIconStyle.glyph) + entryGap + structureNumbers.advanceWidth(line(c))))
                        FontMetrics {
                            id: structureNumbers
                            font: structureChoice.font
                        }
                        // Measure and draw each entry's icon with the same font.
                        QtObject {
                            id: structureIconStyle
                            readonly property var icon: EaStyle.Fonts.icon("ed:structure")
                            readonly property font font: Qt.font({
                                family: structureIconStyle.icon.family,
                                styleName: structureIconStyle.icon.style,
                                pixelSize: EaStyle.Sizes.smallIconPixelSize
                            })
                            readonly property string glyph: structureIconStyle.icon.text
                        }
                        FontMetrics {
                            id: structureIcons
                            font: structureIconStyle.font
                        }
                        delegate: EaElements.MenuItem {
                            id: structureEntry
                            required property int index
                            readonly property var crystal: popup.crystals[index]
                            width: parent !== null ? parent.width : 0
                            height: EaStyle.Sizes.comboBoxHeight
                            font.family: structureChoice.font.family
                            highlighted: structureChoice.highlightedIndex === index
                            hoverEnabled: structureChoice.hoverEnabled
                            contentItem: Item {
                                implicitHeight: structureName.implicitHeight
                                Text {
                                    id: structureNumber
                                    anchors.verticalCenter: parent.verticalCenter
                                    font: structureEntry.font
                                    color: EaStyle.Colors.themeForegroundMinor
                                    text: structureEntry.crystal === undefined ? "" : structureEntry.crystal.index + 1
                                }
                                Text {
                                    id: structureIcon
                                    x: structureNumber.width + structureChoice.entryGap
                                    anchors.verticalCenter: parent.verticalCenter
                                    font: structureIconStyle.font
                                    color: structureEntry.crystal === undefined ? "transparent" : AppColors.structure(structureEntry.crystal.index)
                                    text: structureIconStyle.glyph
                                }
                                EaElements.Label {
                                    id: structureName
                                    x: structureIcon.x + structureIcon.width + structureChoice.entryGap
                                    width: Math.max(0, parent.width - x)
                                    anchors.verticalCenter: parent.verticalCenter
                                    font: structureEntry.font
                                    textFormat: Text.PlainText
                                    elide: Text.ElideMiddle
                                    text: structureEntry.crystal === undefined ? "" : structureChoice.line(structureEntry.crystal)
                                }
                            }
                            ToolTip.text: structureName.text
                            ToolTip.visible: hovered && structureName.truncated
                        }
                        onActivated: index => popup.chooseStructure(popup.crystals[index].index)
                    }
                    // The first chip: k, a preset or Other with its three fields. It has no ✕: a search needs one k.
                    BoundedToolbarComboBox {
                        id: kChoice
                        objectName: "magnetic.k"
                        enabled: !popup.busy
                        allocatedWidth: popup.availableWidth
                        baseToolTip: qsTr("Propagation vector k and its magnetic cell")
                        model: toolbar.kEntries
                        closedTexts: toolbar.kEntries.map((e, i) => qsTr("k: %1").arg(i === popup.presets.length ? toolbar.otherShown : e))
                        fitShown: true
                        shownIndex: popup.kIndex
                        onActivated: index => {
                            popup.kIndex = index;
                            popup.extraArms = [];
                            if (index < popup.presets.length)
                                popup.find();
                            else
                                popup.invalidateGraph();
                        }
                    }
                    // Other k: its three components, kept together as one item of the row.
                    Row {
                        objectName: "magnetic.kFields"
                        visible: popup.kIndex === popup.presets.length
                        spacing: AppSizes.toolbarSpacing
                        Repeater {
                            id: kFields
                            model: 3
                            delegate: EaElements.TextField {
                                required property int index
                                enabled: !popup.busy
                                width: Math.round(EaStyle.Sizes.fontPixelSize * 4)
                                height: AppSizes.toolbarControlSize
                                placeholderText: ["k₁", "k₂", "k₃"][index]
                                text: "0"
                                onTextEdited: {
                                    popup.extraArms = [];
                                    popup.invalidateGraph();
                                }
                                onEditingFinished: popup.find()
                            }
                        }
                    }
                    // The further arms, one chip each: the k box's look, its list the star's arms, and the app's remove button.
                    Repeater {
                        model: popup.extraArms.length
                        delegate: Row {
                            id: chip
                            required property int index
                            readonly property string arm: popup.extraArms[index] ?? ""
                            // The chip's own star: k's for an arm of it, another's for a member of a multi search row.
                            readonly property var arms: {
                                const own = popup.project !== null && popup.structureIndex >= 0 && arm !== "" ? popup.project.magneticArms(popup.structureIndex, arm) : [];
                                return own.indexOf(arm) >= 0 ? own : [arm].concat(own);
                            }
                            objectName: `magnetic.kChip.${index + 1}.row`
                            spacing: 0
                            BoundedToolbarComboBox {
                                objectName: `magnetic.kChip.${chip.index + 1}`
                                enabled: !popup.busy
                                allocatedWidth: popup.availableWidth
                                baseToolTip: qsTr("Another propagation vector searched with k: an arm of its star")
                                model: chip.arms.map(a => `(${a.split(",").join(", ")})`)
                                closedTexts: chip.arms.map(a => qsTr("k: %1").arg(`(${a.split(",").join(", ")})`))
                                fitShown: true
                                shownIndex: chip.arms.indexOf(chip.arm)
                                onActivated: index => popup.setArm(chip.index, chip.arms[index])
                            }
                            ChartToolButton {
                                objectName: `magnetic.kChip.${chip.index + 1}.remove`
                                enabled: !popup.busy
                                fontIcon: "ed:fit-skipped-or-superseded"
                                toolTip: qsTr("Drop this arm")
                                onClicked: popup.removeArm(chip.index)
                            }
                        }
                    }
                    ChartToolButton {
                        objectName: "magnetic.addK"
                        enabled: !popup.busy && popup.members.length < popup.starArms.length
                        fontIcon: "ed:add-an-item"
                        toolTip: qsTr("Add another arm of k's star")
                        onClicked: popup.addArm()
                    }
                    BoundedToolbarComboBox {
                        id: armsChoice
                        objectName: "magnetic.arms"
                        visible: popup.starArms.length > 1
                        enabled: !popup.busy
                        allocatedWidth: popup.availableWidth
                        baseToolTip: qsTr("How many arms of k's star are searched together; all is the whole star")
                        readonly property var counts: popup.starArms.map((a, i) => i + 1 === popup.starArms.length ? qsTr("all") : String(i + 1))
                        model: counts
                        closedTexts: counts.map(c => qsTr("arms: %1").arg(c))
                        fitShown: true
                        shownIndex: popup.members.length - 1
                        onActivated: index => popup.setArmCount(index + 1)
                    }
                    MagneticSitesBox {
                        objectName: "magnetic.sites"
                        allocatedWidth: popup.availableWidth
                        enabled: !popup.busy
                        structure: popup.structure
                        sites: popup.sites
                        chosen: popup.chosenSites
                        onToggled: (id, on) => popup.setSite(id, on)
                    }
                }
                Flow {
                    id: viewRow
                    objectName: "magnetic.viewRow"
                    width: popup.availableWidth
                    spacing: AppSizes.toolbarSpacing
                    readonly property real shownWidths: {
                        let total = 0;
                        for (const child of children)
                            if (child.visible)
                                total += child.width;
                        return total;
                    }
                    onWidthChanged: forceLayout()
                    onShownWidthsChanged: forceLayout()
                    readonly property real rowWidth: {
                        let total = 0;
                        let count = 0;
                        for (const child of children) {
                            if (!child.visible)
                                continue;
                            total += child.naturalWidth !== undefined ? child.naturalWidth : child.width;
                            ++count;
                        }
                        return Math.ceil(total + Math.max(0, count - 1) * spacing);
                    }
                    BoundedToolbarComboBox {
                        // Levels, net moment and start filter or set up what a search shows, so they stay open while it runs:
                        // a click on one ends a k edit, which starts the search, and must still open it.
                        objectName: "magnetic.levels"
                        allocatedWidth: popup.availableWidth
                        baseToolTip: qsTr("Which levels of groups are shown")
                        model: [qsTr("All"), qsTr("Maximal only")]
                        closedTexts: [qsTr("levels: All"), qsTr("levels: Maximal only")]
                        fitShown: true
                        shownIndex: popup.maximalOnly ? 1 : 0
                        onActivated: index => {
                            popup.maximalOnly = index === 1;
                            popup.selected = popup.selected.filter(i => popup.selectable(i));
                        }
                    }
                    BoundedToolbarComboBox {
                        objectName: "magnetic.netMoment"
                        allocatedWidth: popup.availableWidth
                        baseToolTip: qsTr("Groups by their net moment: ferromagnetic (FM on the cards) or zero")
                        model: [qsTr("Any"), qsTr("Ferromagnetic"), qsTr("Zero")]
                        closedTexts: [qsTr("net moment: Any"), qsTr("net moment: Ferromagnetic"), qsTr("net moment: Zero")]
                        fitShown: true
                        shownIndex: popup.netMoment
                        onActivated: index => {
                            popup.netMoment = index;
                            popup.selected = popup.selected.filter(i => popup.selectable(i));
                        }
                    }
                    BoundedToolbarComboBox {
                        objectName: "magnetic.isotropy"
                        allocatedWidth: popup.availableWidth
                        baseToolTip: popup.isotropyToolTip
                        // The shown choice, then the rule in three short lines (the owner, 2026-12-03, edi-feedback #155).
                        toolTip: displayText + "\n" + baseToolTip
                        model: [qsTr("Any"), qsTr("Only")]
                        closedTexts: [qsTr("isotropy: Any"), qsTr("isotropy: Only")]
                        fitShown: true
                        enabled: !popup.found || (popup.found.isotropyRefusal ?? "") === ""
                        shownIndex: popup.isotropyOnly ? 1 : 0
                        onActivated: index => {
                            popup.isotropyOnly = index === 1;
                            popup.selected = popup.selected.filter(i => popup.selectable(i));
                        }
                    }
                    Item {
                        width: toolbar.groupGap
                        height: 1
                    }
                    // What Add creates, a group of its own (owner, 2026-11-28).
                    BoundedToolbarComboBox {
                        objectName: "magnetic.startMoments"
                        allocatedWidth: popup.availableWidth
                        baseToolTip: popup.anyPrimary || popup.selected.length === 0
                                     ? qsTr("The moments each new structure starts with: 2 to 3 μB along the allowed components, or zero; chosen order only keeps only the chosen order parameter's modes, the others held at zero")
                                     : qsTr("The moments each new structure starts with: 2 to 3 μB along the allowed components, or zero. Chosen order only needs a group that is the isotropy subgroup of an order parameter, and the picked one is not")
                        model: [qsTr("Non-zero"), qsTr("Zero"), qsTr("chosen order only")]
                        closedTexts: [qsTr("start: Non-zero"), qsTr("start: Zero"), qsTr("start: chosen order only")]
                        disabledEntries: popup.anyPrimary || popup.selected.length === 0 ? [] : [2]
                        fitShown: true
                        shownIndex: popup.chosenOrderOnly ? 2 : popup.startMoments ? 0 : 1
                        onActivated: index => {
                            popup.chosenOrderOnly = index === 2;
                            popup.startMoments = index !== 1;
                        }
                    }
                    // The order parameter Add records for each picked card whose group has several (ADR-0143 A6): one box per
                    // card, since an alternative of one group names nothing in another.
                    Repeater {
                        model: popup.primaryCards
                        delegate: BoundedToolbarComboBox {
                            id: primaryBox
                            required property int modelData
                            required property int index
                            readonly property var alternatives: popup.alternativesOf(modelData)
                            readonly property var node: popup.nodes[modelData]
                            // Several boxes name their group; the labels only (`mGM7- + mX1-`), the list gives directions.
                            readonly property string prefix: popup.primaryCards.length > 1 && node !== undefined ? qsTr("primary %1: %2").arg(node.name) : qsTr("primary: %1")
                            objectName: index === 0 ? "magnetic.primary" : "magnetic.primary." + index
                            allocatedWidth: popup.availableWidth
                            baseToolTip: qsTr("The order parameter Add records for %1, one of the irreps or sets of irreps it is the isotropy subgroup of").arg(node !== undefined ? node.name : "")
                            model: alternatives
                            closedTexts: alternatives.map(a => primaryBox.prefix.arg(a.indexOf(" (") > 0 ? a.slice(0, a.indexOf(" (")) : a))
                            fitShown: true
                            shownIndex: popup.primaryChoiceOf[modelData] ?? 0
                            onActivated: choice => {
                                const next = Object.assign({}, popup.primaryChoiceOf);
                                next[modelData] = choice;
                                popup.primaryChoiceOf = next;
                            }
                        }
                    }
                    Item {
                        width: toolbar.groupGap
                        height: 1
                    }
                    ChartToolButton {
                        objectName: "magnetic.graphView"
                        fontIcon: "ed:magnetic-graph"
                        toolTip: qsTr("Graph")
                        checked: !popup.listMode
                        onClicked: popup.listMode = false
                    }
                    ChartToolButton {
                        objectName: "magnetic.listView"
                        fontIcon: "ed:magnetic-list"
                        toolTip: qsTr("List")
                        checked: popup.listMode
                        onClicked: popup.listMode = true
                    }
                }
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
            visible: popup.busy
            text: qsTr("Finding the magnetic groups…")
        }

        // The groups, as a graph or a list; the only part that scrolls.
        StackLayout {
            id: groupViews
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: EaStyle.Sizes.fontPixelSize * 8
            // Its content's own height, so the dialog fits what it shows.
            Layout.preferredHeight: popup.listMode ? (listLoader.item ? listLoader.item.shownHeight : EaStyle.Sizes.tableRowHeight) : graphView.contentHeight
            currentIndex: popup.listMode ? 1 : 0

            // The graph's cards and level titles start one gap in, where the edges into the first column run: the
            // graph sits that gap further left, so they line up with the controls above and those edges run in the
            // dialog's padding (owner, 2026-11-27).
            Item {
                MagneticSubgroupGraph {
                    id: graphView
                    objectName: "magnetic.graph"
                    x: -gap
                    // Into the right padding as far as the leftmost edge line is from the dialog's left edge, so the
                    // scroll bar sits that far from the right edge, clear of the cards (owner, 2026-11-29).
                    scrollRoom: popup.rightPadding - Math.max(0, popup.leftPadding - Math.round(gap / 2))
                    width: parent.width + gap + scrollRoom
                    height: parent.height
                    nodes: popup.nodes
                    parentGroup: popup.found ? popup.found.parent : null
                    selected: popup.selected
                    maximalOnly: popup.maximalOnly
                    netMoment: popup.netMoment
                    isotropyOnly: popup.isotropyOnly
                    isotropyRefusal: popup.found ? (popup.found.isotropyRefusal ?? "") : ""
                    irrepPoint: popup.found ? (popup.found.irrepPoint ?? "") : ""
                    irrepDimension: popup.found ? (popup.found.irrepDimension ?? 0) : 0
                    parentCell: popup.found ? popup.found.cell : ""
                    onShownNodeChanged: popup.hovered = shownNode
                    onToggled: index => popup.toggle(index)
                }
            }

            // The list: one row per group in the app's table (DataTable, as Excluded regions and the parameter table),
            // a check box column to select, the group's values, then each site's moments in a column of its own.
            // Made when the list is first shown: built with the dialog it fitted its columns again on every change,
            // most of the dialog's opening time and of each card's details opening (measured 2026-11-29).
            Loader {
                id: listLoader
                active: popup.listMode
                sourceComponent: Component {
                    DataTable {
                        id: listView
                        objectName: "magnetic.list"
                        clickMarksRow: true
                        clip: true
                        // All its rows, or whole rows and half the next where the dialog's height runs out (the app's
                        // tables, DataTable.roomHeight): the tallest the dialog may be less what it holds besides the list.
                        roomHeight: popup.groupRoom
                        // Each site's name, from the first group's moments (`Co1 0,0,0 · Co2 Mx,0,Mz`).
                        readonly property var sites: popup.nodes.length > 0 ? String(popup.nodes[0].moments).split(" · ").map(m => m.split(" ")[0]) : []
                        function siteColumns(n) {
                            // A site split in a subgroup (`Co1_1`, `Co1_2`) goes under its parent site's column, its distinct
                            // forms joined.
                            return sites.map(site => {
                                const forms = [];
                                for (const m of String(n.moments).split(" · ")) {
                                    const id = m.slice(0, m.indexOf(" "));
                                    const form = m.slice(m.indexOf(" ") + 1);
                                    if ((id === site || id.startsWith(site + "_")) && forms.indexOf(form) < 0)
                                        forms.push(form);
                                }
                                return forms.join(" / ");
                            });
                        }
                        sourceModel: {
                            const rows = [];
                            for (let i = 0; i < popup.nodes.length; ++i)
                                if ((!popup.maximalOnly || Math.max(1, popup.nodes[i].row) === 1) && popup.netShown(popup.nodes[i]) && popup.isotropyShown(popup.nodes[i]))
                                    rows.push(i);
                            rows.sort((a, b) => Math.max(1, popup.nodes[a].row) - Math.max(1, popup.nodes[b].row) || a - b);
                            return rows;
                        }
                        defaultInfoText: qsTr("No magnetic group")
                        columnKinds: ["index", "control", "name", "short", "short", "short", "short"].concat(["short"]).concat(sites.map(() => "short"))
                        header: EaComponents.ListViewHeader {
                            EaComponents.ListViewLabel {}
                            EaComponents.ListViewLabel {}
                            EaComponents.ListViewLabel {
                                horizontalAlignment: Text.AlignLeft
                                text: qsTr("Group")
                            }
                            EaComponents.ListViewLabel {
                                horizontalAlignment: Text.AlignLeft
                                text: qsTr("BNS")
                            }
                            EaComponents.ListViewLabel {
                                horizontalAlignment: Text.AlignHCenter
                                text: qsTr("Type")
                            }
                            EaComponents.ListViewLabel {
                                horizontalAlignment: Text.AlignLeft
                                text: qsTr("Level")
                            }
                            EaComponents.ListViewLabel {
                                horizontalAlignment: Text.AlignHCenter
                                text: qsTr("Net moment")
                            }
                            EaComponents.ListViewLabel {
                                horizontalAlignment: Text.AlignLeft
                                text: qsTr("Irrep")
                            }
                            Repeater {
                                model: listView.sites
                                delegate: EaComponents.ListViewLabel {
                                    required property var modelData
                                    horizontalAlignment: Text.AlignLeft
                                    text: modelData
                                }
                            }
                        }
                        delegate: TableRow {
                            id: listRow
                            required property int modelData
                            readonly property var data_: popup.nodes[modelData]
                            objectName: `magnetic.listRow.${listRow.index}`
                            readonly property bool tutorialKeepClear: true
                            HoverHandler {
                                onHoveredChanged: if (hovered)
                                    popup.hovered = listRow.modelData
                            }
                            EaComponents.ListViewLabel {
                                horizontalAlignment: Text.AlignHCenter
                                marksCurrentRow: true
                                text: listRow.index + 1
                            }
                            Item {
                                property int horizontalAlignment: Text.AlignHCenter
                                height: parent.height
                                EaComponents.ListViewCheckBox {
                                    anchors.fill: parent
                                    horizontalAlignment: Text.AlignHCenter
                                    objectName: `magnetic.row.${listRow.modelData}`
                                    enabled: popup.selectable(listRow.modelData)
                                    checked: popup.selected.indexOf(listRow.modelData) >= 0
                                    onToggled: popup.toggle(listRow.modelData)
                                }
                            }
                            EaComponents.ListViewLabel {
                                horizontalAlignment: Text.AlignLeft
                                elide: Text.ElideRight
                                text: listRow.data_.bns === "" ? qsTr("not identified") : listRow.data_.name
                            }
                            EaComponents.ListViewLabel {
                                horizontalAlignment: Text.AlignLeft
                                text: listRow.data_.bns === "" ? "" : `${listRow.data_.bns}${listRow.data_.embedding > 1 ? " #" + listRow.data_.embedding : ""}`
                            }
                            EaComponents.ListViewLabel {
                                horizontalAlignment: Text.AlignHCenter
                                text: ["", "I", "II", "III", "IV"][listRow.data_.type] ?? ""
                            }
                            EaComponents.ListViewLabel {
                                horizontalAlignment: Text.AlignLeft
                                text: Math.max(1, listRow.data_.row) === 1 ? qsTr("maximal") : qsTr("level %1").arg(listRow.data_.row)
                            }
                            EaComponents.ListViewLabel {
                                horizontalAlignment: Text.AlignHCenter
                                text: listRow.data_.netMoment ? qsTr("yes") : qsTr("no")
                            }
                            // The irrep line as the card shows it, greyed when the group is no irrep's isotropy subgroup.
                            EaComponents.ListViewLabel {
                                horizontalAlignment: Text.AlignLeft
                                elide: Text.ElideRight
                                color: graphView.isIsotropy(listRow.data_) ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
                                text: graphView.irrepLineOf(listRow.data_)
                                ToolTip.text: graphView.irrepToolTipOf(listRow.data_)
                                ToolTip.visible: hovered && text !== ""
                                ToolTip.delay: 300
                            }
                            Repeater {
                                model: listView.siteColumns(listRow.data_)
                                delegate: EaComponents.ListViewLabel {
                                    required property var modelData
                                    horizontalAlignment: Text.AlignLeft
                                    elide: Text.ElideRight
                                    text: modelData
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Esc unpins a pinned card before it would close the dialog: while a lineage is pinned the dialog itself does not
    // take Esc, so it reaches the shortcut below.
    // During a tutorial a press outside, such as the status bar's Next, keeps the dialog open: the tutorial's next step
    // is inside it (as OnlineLoadDialog).
    closePolicy: AppState.tutorialRunning ? Popup.CloseOnEscape : graphView.pinned >= 0 ? Popup.CloseOnPressOutside : Popup.CloseOnEscape | Popup.CloseOnPressOutside
    // Application-wide, as a window shortcut does not reach this modal dialog, and taking no focus from its controls.
    Shortcut {
        sequences: [StandardKey.Cancel]
        context: Qt.ApplicationShortcut
        enabled: popup.opened && graphView.pinned >= 0
        onActivated: graphView.pinned = -1
    }

    // The fixed footer, as the app's other dialogs place their actions: the selection's own actions at the left, then
    // Cancel and the primary Add at the right.
    // The selection's actions at the left and Cancel and Add at the right, on one line while they fit side by side;
    // in a dialog too narrow for that (the window's width caps it) Cancel and Add go onto a line of their own below,
    // so no action overlaps another.
    footer: Item {
        id: footerArea
        readonly property bool stacked: selectionActions.implicitWidth + actions.implicitWidth + EaStyle.Sizes.fontPixelSize * 2 > width - popup.leftPadding - popup.rightPadding
        readonly property real gap: EaStyle.Sizes.fontPixelSize
        implicitHeight: (stacked ? selectionActions.implicitHeight + gap + actions.implicitHeight : actions.implicitHeight) + 2 * EaStyle.Sizes.fontPixelSize
        Row {
            id: selectionActions
            anchors.left: parent.left
            anchors.leftMargin: popup.leftPadding
            y: Math.round(EaStyle.Sizes.fontPixelSize + (footerArea.stacked ? 0 : (actions.implicitHeight - implicitHeight) / 2))
            spacing: EaStyle.Sizes.fontPixelSize
            EaElements.Button {
                objectName: "magnetic.selectAll"
                fontIcon: "ed:select-all"
                text: qsTr("Select all")
                enabled: popup.found !== null && !popup.busy
                onClicked: popup.selectAll()
            }
            EaElements.Button {
                objectName: "magnetic.clear"
                fontIcon: "ed:eraser"
                text: qsTr("Clear")
                enabled: popup.selected.length > 0
                onClicked: popup.selected = []
            }
        }
        Row {
            id: actions
            anchors.right: parent.right
            anchors.rightMargin: popup.rightPadding
            y: Math.round(EaStyle.Sizes.fontPixelSize + (footerArea.stacked ? selectionActions.implicitHeight + footerArea.gap : 0))
            spacing: EaStyle.Sizes.fontPixelSize
            EaElements.Button {
                objectName: "magnetic.cancel"
                fontIcon: "ed:close"
                text: qsTr("Cancel")
                onClicked: popup.close()
            }
            EaElements.Button {
                objectName: "magnetic.add"
                fontIcon: "ed:add-an-item"
                text: popup.selected.length > 1 ? qsTr("Add %1 structures").arg(popup.selected.length) : qsTr("Add")
                enabled: popup.selected.length > 0 && !popup.busy
                onClicked: {
                    const count = popup.selected.length;
                    if (popup.found !== null && popup.project.addMagneticCandidates(popup.found.graphId, popup.selected, popup.startMoments, popup.chosenOrderOnly, popup.selected.map(i => popup.primaryChoiceOf[i] ?? 0), popup.selectAfterAdd)) {
                        popup.added(count);
                        popup.close();
                    } else {
                        popup.refusal = popup.project.lastError;
                    }
                }
            }
        }
    }
}
