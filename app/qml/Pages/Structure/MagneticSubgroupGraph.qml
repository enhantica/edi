// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Animations as EaAnimations

import edi.app

// The magnetic groups a propagation vector allows, one block per level: a header with the level's count and a check
// box selecting all of it, then its groups as compact cards wrapped to the width. With Maximal only just the first
// level shows. The covering edges are drawn only for the group under the pointer or selected, so the levels stay
// readable (owner, 2026-11-27).
Flickable {
    id: graph

    // magneticGroupsFound's nodes: {bns, name, type, row, embedding, domains, netMoment, momentAllowed, transform,
    // moments, subgroups}.
    property var nodes: []
    property var selected: []
    property bool maximalOnly: true
    // The net-moment filter (owner, 2026-11-28): 0 any, 1 ferromagnetic (FM on the cards), 2 zero.
    property int netMoment: 0
    property int hovered: -1
    // Hovering a card shows its relatives; its pin (shown on the hovered card) keeps them shown while other cards are
    // hovered, until the pin is clicked again or Esc is pressed (owner, 2026-11-27). Pinning does not select.
    property int pinned: -1
    // The transform from the parent to the groups' magnetic cell, for each card's tooltip.
    property string parentCell: ""
    // The parent's grey group G1' ({bns, name, type}, crysta's parent_grey): one card above the maximal level that
    // every maximal group descends from, shown but never chosen (owner, 2026-11-29).
    property var parentGroup: null
    // The irreps (ADR-0078; the owner, 2026-11-30): every card carries a third line, the irrep and order-parameter
    // direction it is the isotropy subgroup of, or, greyed, what it would need (two irreps, or another arm of k);
    // the lines stay the covering edges of the hovered or pinned card's lineage. `isotropyOnly` hides the cards
    // that are no isotropy subgroup of one irrep (the toolbar's `isotropy: Only`).
    property bool isotropyOnly: false
    // crysta's reason when the irreps were not computed: every card is then greyed.
    property string isotropyRefusal: ""
    // The k point's letter (`GM`) and the largest real dimension of its irreps: what an empty level under
    // `isotropy: Only` says (the owner, 2026-12-01, edi-feedback #155).
    property string irrepPoint: ""
    property int irrepDimension: 0
    // Why a level holds no isotropy subgroup. A one-dimensional irrep has one direction, (a), whose isotropy subgroup
    // is maximal; a group below maximal is one irrep's only along a special direction of a larger irrep.
    readonly property string emptyLevelNote: irrepDimension === 1 ? qsTr("No isotropy subgroups below maximal at %1: every irrep is one-dimensional, so its isotropy subgroup is maximal").arg(displayLabel(irrepPoint)) : qsTr("No isotropy subgroups here: each of these groups needs two irreps or another arm of k")
    function isotropyOf(n) {
        return isotropyRefusal === "" && n !== undefined && n.isotropy !== undefined ? n.isotropy : [];
    }
    // The display spelling of a label (IrrepLabels, the one mapping the app has).
    function displayLabel(s) {
        return IrrepLabels.display(s);
    }
    // The irreps whose directions the group fixes without being any one's isotropy subgroup (crysta's `needs`).
    function needsOf(n) {
        return isotropyRefusal === "" && n !== undefined && n.needs !== undefined ? n.needs : [];
    }
    function isIsotropy(n) {
        return isotropyOf(n).length > 0;
    }
    // The third line: the irrep(s) with the direction, or why the group is none's isotropy subgroup.
    function irrepLineOf(n) {
        if (isotropyRefusal !== "")
            return "";
        if (isIsotropy(n))
            return isotropyOf(n).map(s => displayLabel(s)).join(" · ");
        const needs = needsOf(n).map(s => displayLabel(s));
        if (needs.length > 1)
            return qsTr("needs %1").arg(needs.join(" \u2295 "));
        if (needs.length === 1)
            return qsTr("inside %1").arg(needs[0]);
        return qsTr("needs another arm of k");
    }
    // The third line's tooltip: every label whole, why a greyed group is not one irrep's isotropy subgroup, and
    // what a `~` means.
    function irrepToolTipOf(n) {
        if (isotropyRefusal !== "")
            return qsTr("The irreps were not computed: %1").arg(isotropyRefusal);
        const labels = isotropyOf(n).map(s => displayLabel(s));
        let lines = [];
        if (labels.length > 0) {
            lines = [qsTr("The isotropy subgroup of %1 on the arm \u00b1k, with the order-parameter direction").arg(labels.join(", "))];
        } else {
            const needs = needsOf(n).map(s => displayLabel(s));
            if (needs.length > 1)
                lines = [qsTr("Not the isotropy subgroup of one irrep: its moments need %1 together").arg(needs.join(" \u2295 "))];
            else if (needs.length === 1)
                lines = [qsTr("Not the isotropy subgroup of %1 itself: a larger group fixes the same directions").arg(needs[0])];
            else
                lines = [qsTr("No irrep on the arm \u00b1k fixes a direction for it: it needs another arm of k")];
        }
        if (labels.concat(needsOf(n)).some(s => String(s).indexOf("~") >= 0))
            lines.push(qsTr("~: crysta's own numbering; not yet aligned with ISODISTORT"));
        return lines.join("\n");
    }
    onIsotropyOnlyChanged: pinned = -1
    readonly property bool rootShown: parentGroup !== null && parentGroup !== undefined && parentGroup.bns !== ""
    readonly property var rootNode: rootShown ? Object.assign({
        embedding: 1,
        netMoment: false
    }, parentGroup) : null
    // How far the graph reaches into the dialog's right padding, so its scroll bar sits as far from the dialog's edge as
    // the leftmost edge line from the other (owner, 2026-11-29).
    property real scrollRoom: 0
    // The scroll bar's widest, hovered or pressed (the shared bar's 12 px thumb and its padding), kept free of cards
    // right of the last column, so the bar never covers one.
    readonly property real scrollBarReserve: 12 + graphBar.leftPadding + graphBar.rightPadding
    // A card's details, label then value for each row, for its tooltip (owner, 2026-11-27): the group, its type and net moment, the two
    // transforms, the domains, then each magnetic site's allowed moment components.
    function detailsOf(n) {
        const cells = [qsTr("BNS"), `${n.name} ${n.bns}${n.embedding > 1 ? " #" + n.embedding : ""}`, qsTr("Type"), ["", "I", "II", "III", "IV"][n.type] ?? ""];
        if (n.netMoment)
            cells.push(qsTr("Net moment"), qsTr("yes"));
        cells.push(qsTr("From the parent"), parentCell, qsTr("To the BNS standard"), n.transform, qsTr("Domains"), String(n.domains));
        for (const site of String(n.moments ?? "").split(" · ")) {
            const at = site.indexOf(" ");
            if (at > 0)
                cells.push(site.slice(0, at), site.slice(at + 1));
        }
        for (const s of isotropyOf(n))
            cells.push(qsTr("Isotropy subgroup of"), displayLabel(s) + (s.indexOf("~") >= 0 ? " · " + qsTr("crysta's own numbering; not yet confirmed against ISODISTORT") : ""));
        return cells;
    }
    onNodesChanged: pinned = -1
    // The card whose lineage shows: the pinned one while the filters show it, else the one under the pointer; a pin
    // the filters hide is dropped.
    readonly property int shownNode: pinned >= 0 && pinned < nodes.length && shown(pinned) ? pinned : hovered >= 0 && hovered < nodes.length && shown(hovered) ? hovered : -1
    function dropHiddenPin() {
        if (pinned >= 0 && (pinned >= nodes.length || !shown(pinned)))
            pinned = -1;
    }
    onMaximalOnlyChanged: dropHiddenPin()
    onNetMomentChanged: dropHiddenPin()

    signal toggled(int index)

    // A card's icon glyph, padded from its own ink box so the ink's centre is the item's centre: the pin and the eye
    // then share one centre line, and the pin turns about its ink (owner, 2026-11-29).
    // The glyphs are the same on every card, so they are measured once here.
    // A card's icon, as tall as the card font's capital "P" with its top on the P's top (owner, 2026-11-29): the item
    // is exactly the glyph's ink box, measured once per glyph here at the size that makes it that tall.
    component CardIcon: EaElements.Label {
        property rect ink
        property real lineAscent
        horizontalAlignment: Text.AlignLeft
        verticalAlignment: Text.AlignTop
        width: Math.ceil(ink.width)
        height: Math.ceil(ink.height)
        leftPadding: -ink.x
        topPadding: -(lineAscent + ink.y)
    }
    // The capital P of a card's name: its height, and its top's distance from the card's top.
    readonly property real capHeight: -nameMetrics.tightBoundingRect("P").y
    readonly property int capTop: Math.round(cardMargin + nameMetrics.ascent + nameMetrics.tightBoundingRect("P").y)
    // Each glyph measured at a reference size, then at the whole pixel size whose ink is the P's height.
    // Each glyph is measured in the font of an item drawing it, never in a font built from the family alone, which
    // can resolve another face of it (tools/checks/display_glyphs.py): these hidden labels draw the two glyphs, once at
    // the reference size and once at the card size, and every measure and every card copies their fonts.
    readonly property int iconReference: EaStyle.Sizes.fontPixelSize * 4
    EaElements.Label {
        id: pinReferenceGlyph
        visible: false
        font.family: EaStyle.Fonts.iconsFamily
        font.pixelSize: graph.iconReference
        text: "thumbtack"
    }
    EaElements.Label {
        id: eyeReferenceGlyph
        visible: false
        font.family: EaStyle.Fonts.iconsFamily
        font.pixelSize: graph.iconReference
        text: "eye"
    }
    TextMetrics {
        id: pinReference
        font: pinReferenceGlyph.font
        text: pinReferenceGlyph.text
    }
    TextMetrics {
        id: eyeReference
        font: eyeReferenceGlyph.font
        text: eyeReferenceGlyph.text
    }
    EaElements.Label {
        id: pinGlyph
        visible: false
        font.family: EaStyle.Fonts.iconsFamily
        font.pixelSize: Math.max(1, Math.round(graph.iconReference * graph.capHeight / Math.max(1, pinReference.tightBoundingRect.height)))
        text: "thumbtack"
    }
    EaElements.Label {
        id: eyeGlyph
        visible: false
        font.family: EaStyle.Fonts.iconsFamily
        font.pixelSize: Math.max(1, Math.round(graph.iconReference * graph.capHeight / Math.max(1, eyeReference.tightBoundingRect.height)))
        text: "eye"
    }
    readonly property font pinFont: pinGlyph.font
    readonly property font eyeFont: eyeGlyph.font
    TextMetrics {
        id: pinInk
        font: pinGlyph.font
        text: pinGlyph.text
    }
    TextMetrics {
        id: eyeInk
        font: eyeGlyph.font
        text: eyeGlyph.text
    }
    FontMetrics {
        id: pinLine
        font: pinGlyph.font
    }
    FontMetrics {
        id: eyeLine
        font: eyeGlyph.font
    }

    // A card's details (its BNS, type, transforms, domains and each magnetic site's allowed moment components) in the
    // app's standard dialog, opened from the card's eye (owner, 2026-11-28 addendum: it replaces the hover tooltip).
    property AppDialog detailsDialogItem: null
    Component.onDestruction: if (detailsDialogItem !== null)
        detailsDialogItem.destroy()
    function showDetails(i) {
        if (i < 0 || i >= nodes.length || nodes[i].bns === "")
            return;
        // One dialog for every card, made on the first click and kept: a click then only fills and opens it.
        if (detailsDialogItem === null)
            detailsDialogItem = detailsComponent.createObject(Overlay.overlay) as AppDialog;
        const dialog = detailsDialogItem;
        dialog.title = `${nameOf(nodes[i])} · ${nodes[i].bns}`;
        (dialog as DetailsDialog).rows = detailsOf(nodes[i]);
        dialog.open();
    }
    Component {
        id: detailsComponent
        DetailsDialog {}
    }
    component DetailsDialog: AppDialog {
        id: detailsDialog
        property var rows: []
        objectName: "magnetic.details"
        standardButtons: Dialog.Close
        enterAccepts: true
        // Inside the window, as the app's other dialogs: at most the window less a margin each way,
        // centred by AppDialog; the rows scroll when they do not fit.
        width: Math.round(Math.min(implicitWidth, parent ? parent.width - 2 * EaStyle.Sizes.fontPixelSize : implicitWidth))
        height: Math.round(Math.min(implicitHeight, parent ? parent.height - 2 * (EaStyle.Sizes.appBarHeight + EaStyle.Sizes.fontPixelSize) : implicitHeight))
        contentItem: Flickable {
            implicitWidth: detailsGrid.implicitWidth
            implicitHeight: detailsGrid.implicitHeight
            contentWidth: detailsGrid.implicitWidth
            contentHeight: detailsGrid.implicitHeight
            clip: true
            pixelAligned: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: EaElements.ScrollBar {}
            ScrollBar.horizontal: EaElements.ScrollBar {}
            GridLayout {
                id: detailsGrid
                columns: 2
                columnSpacing: EaStyle.Sizes.fontPixelSize
                rowSpacing: Math.round(EaStyle.Sizes.fontPixelSize * 0.2)
                Repeater {
                    model: detailsDialog.rows
                    delegate: EaElements.Label {
                        required property string modelData
                        text: modelData
                    }
                }
            }
        }
    }

    // A card as wide as its longest name or second line needs, with its inner margins, so more fit on a line; as tall
    // as its two lines with the same margin around and between them (owner, 2026-11-27).
    readonly property real cardMargin: AppSizes.tableCellMargin
    // Whole pixels for every offset text is placed at, so it stays sharp on a high-density screen (owner, Retina).
    readonly property real cardSpacing: Math.round(AppSizes.tableCellMargin * 0.5)
    // The text's own room above its capitals: the visible gap at the top is the margin plus it, so the left side and
    // the bottom (less the second line's descent) take the same visible gap (owner, 2026-11-27).
    readonly property real capRoom: Math.round(Math.max(0, nameMetrics.ascent + nameMetrics.tightBoundingRect("H").y))
    readonly property real cardPadding: cardMargin + capRoom
    // The width of a highlighted card's border and of the lines between cards (owner, 2026-11-27).
    readonly property real lineWidth: 1.5
    // The room the eye and the pin take at the right of the name's line, from the text's right edge (the card's
    // padding is also the icons' gap from the edge): the name stays clear of them (the owner, 2026-11-30).
    readonly property real iconsRoom: Math.ceil(pinInk.tightBoundingRect.width) + Math.ceil(eyeInk.tightBoundingRect.width) + Math.round(cardPadding)
    // One width for every card at every dialog width: a narrower dialog fits fewer cards on a line (perLine), never
    // narrower cards. The widest name with the icons' room, or the widest second line.
    readonly property int nodeWidth: {
        let widest = 0;
        for (const n of nodes) {
            widest = Math.max(widest, nameMetrics.advanceWidth(graph.nameOf(n)) + iconsRoom, lineMetrics.advanceWidth(graph.lineOf(n)));
            // Each label whole; a card with several elides them.
            for (const s of isotropyOf(n))
                widest = Math.max(widest, lineMetrics.advanceWidth(displayLabel(s)));
        }
        return Math.ceil(Math.max(EaStyle.Sizes.fontPixelSize * 6, widest) + 2 * cardPadding + 2);
    }
    // As tall as its two lines with the left padding above the capitals and below the lowest descender, so all four
    // inner paddings read the same (owner, 2026-11-28).
    readonly property int nodeHeight: Math.ceil(cardMargin + nameMetrics.height + cardSpacing + lineMetrics.height + cardSpacing + lineMetrics.height + cardPadding)
    // About twice the earlier spacing between cards, in the font's units as the app's other spacings.
    readonly property int gap: Math.round(EaStyle.Sizes.fontPixelSize * 1.4)
    readonly property int headerHeight: Math.round(EaStyle.Sizes.fontPixelSize * 2)
    readonly property int levelGap: Math.round(EaStyle.Sizes.fontPixelSize * 1.85)
    // The graph sits one gap left of the dialog's content (its width is the content's plus that gap), so a column
    // fits when its card and the gap before it do.
    readonly property int perLine: Math.max(1, Math.floor((width - Math.max(scrollRoom, scrollBarReserve)) / (nodeWidth + gap)))

    function nameOf(n) {
        return n.bns === "" ? qsTr("not identified") : n.name;
    }
    function lineOf(n) {
        return n.bns === "" ? "" : `${n.bns}${n.embedding > 1 ? " #" + n.embedding : ""} · ${qsTr("type")} ${["", "I", "II", "III", "IV"][n.type] ?? ""}${n.netMoment ? " · FM" : ""}`;
    }
    FontMetrics {
        id: nameMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }
    FontMetrics {
        id: lineMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: Math.round(EaStyle.Sizes.fontPixelSize * 0.85)
    }
    // The level and net-moment filters, before the isotropy one.
    function kept(i) {
        return (!maximalOnly || Math.max(1, nodes[i].row) === 1) && (netMoment === 0 || (netMoment === 1) === (nodes[i].netMoment === true));
    }
    function shown(i) {
        return kept(i) && (!isotropyOnly || isIsotropy(nodes[i]));
    }
    function selectable(i) {
        const n = nodes[i];
        return n !== undefined && n.bns !== "" && n.momentAllowed;
    }
    function lit(i) {
        return i === shownNode;
    }
    // The levels shown, each its node indices, and each one's first and last level number. A run of levels whose
    // groups the isotropy filter hides all stays, as one empty level that says why (emptyLevelNote), so `isotropy:
    // Only` never just ends the graph early.
    readonly property var levelPlan: {
        const rows = [];
        for (let i = 0; i < nodes.length; ++i) {
            if (!kept(i))
                continue;
            const r = Math.max(1, nodes[i].row);
            while (rows.length < r)
                rows.push(null);
            rows[r - 1] = rows[r - 1] ?? [];
            if (shown(i))
                rows[r - 1].push(i);
        }
        const levels = [];
        const spans = [];
        for (let r = 0; r < rows.length; ++r) {
            if (rows[r] === null)
                continue;
            if (rows[r].length === 0 && levels.length > 0 && levels[levels.length - 1].length === 0) {
                spans[spans.length - 1][1] = r + 1;
                continue;
            }
            levels.push(rows[r]);
            spans.push([r + 1, r + 1]);
        }
        return {
            levels: levels,
            spans: spans
        };
    }
    readonly property var levels: levelPlan.levels
    function levelTitle(l) {
        const span = levelPlan.spans[l] ?? [l + 1, l + 1];
        if (span[0] === 1)
            return qsTr("Maximal");
        return span[0] === span[1] ? qsTr("Level %1").arg(span[0]) : qsTr("Levels %1\u2013%2").arg(span[0]).arg(span[1]);
    }
    // Each level's top, its header first and its cards in lines of perLine.
    readonly property var levelTops: {
        const out = [];
        let y = gap + (rootShown ? headerHeight + nodeHeight + levelGap : 0);
        for (const level of levels) {
            out.push(y);
            // The same edge-routing band below every level as below the parent's card (owner, 2026-11-29).
            y += headerHeight + (level.length > 0 ? Math.ceil(level.length / perLine) * (nodeHeight + gap) - gap : noteHeight) + levelGap;
        }
        out.push(y);
        return out;
    }
    function positionOf(i) {
        for (let l = 0; l < levels.length; ++l) {
            const at = levels[l].indexOf(i);
            if (at < 0)
                continue;
            return Qt.point(Math.round(gap + (at % perLine) * (nodeWidth + gap)), Math.round(levelTops[l] + headerHeight + Math.floor(at / perLine) * (nodeHeight + gap)));
        }
        return Qt.point(0, 0);
    }
    // An edge's corners from parent i to child j, through the gaps only: down into the band above the child's level,
    // across to the gap left of the child's column, down that gap to the child's middle and onto its left side (owner,
    // 2026-11-27: shorter lines), so no edge crosses a card.
    function route(i, j) {
        return routeFrom(positionOf(i), j);
    }
    readonly property point rootPosition: Qt.point(gap, gap + headerHeight)
    // The maximal groups shown, which the parent's card has an edge to.
    readonly property var maximalShown: levels.length > 0 ? levels[0].filter(i => Math.max(1, nodes[i].row) === 1) : []
    function routeFrom(from, j) {
        const to = positionOf(j);
        let top = to.y;
        for (let l = 0; l < levels.length; ++l)
            if (levels[l].indexOf(j) >= 0)
                top = levelTops[l];
        // Whole pixels, so the lines are as sharp as the cards.
        const band = Math.round(top - levelGap / 2);
        const lane = Math.round(to.x - gap / 2);
        const middle = Math.round(to.y + nodeHeight / 2);
        const down = Math.round(from.x + nodeWidth / 2);
        return [Qt.point(down, from.y + nodeHeight), Qt.point(down, band), Qt.point(lane, band), Qt.point(lane, middle), Qt.point(to.x, middle)];
    }
    // The shown card's whole lineage (owner, 2026-11-27): every ancestor up to the maximal level and every descendant
    // down to the last, each as a set of node indices, the card itself in both.
    readonly property var parentsOf: {
        const up = nodes.map(() => []);
        nodes.forEach((n, i) => n.subgroups.forEach(j => up[j].push(i)));
        return up;
    }
    function reach(start, next) {
        const seen = {};
        if (start < 0)
            return seen;
        const queue = [start];
        seen[start] = true;
        while (queue.length > 0) {
            const at = queue.shift();
            for (const j of next(at))
                if (!seen[j]) {
                    seen[j] = true;
                    queue.push(j);
                }
        }
        return seen;
    }
    readonly property var ancestors: shownNode >= 0 && shownNode < nodes.length ? reach(shownNode, i => parentsOf[i]) : ({})
    readonly property var descendants: shownNode >= 0 && shownNode < nodes.length ? reach(shownNode, i => nodes[i].subgroups) : ({})
    function related(i, j) {
        return ancestors[j] === true || descendants[j] === true;
    }
    // An edge along the lineage: both ends above the shown card, or both below it.
    function onLineage(i, j) {
        return (ancestors[i] === true && ancestors[j] === true) || (descendants[i] === true && descendants[j] === true);
    }

    clip: true
    // Scrolled by whole pixels and never past its ends, so every card and its text stays on the pixel grid (owner,
    // Retina: a fractional scroll offset drew the whole graph soft), as the report preview and the app's lists scroll.
    pixelAligned: true
    boundsBehavior: Flickable.StopAtBounds
    contentWidth: width
    contentHeight: levelTops.length > 0 ? levelTops[levelTops.length - 1] : 0
    ScrollBar.vertical: EaElements.ScrollBar {
        id: graphBar
    }

    // The edges of the shown group's lineage, between every pair of adjacent levels along it, behind every card.
    Repeater {
        model: graph.maximalOnly ? 0 : graph.nodes.length
        delegate: Item {
            id: edges
            required property int index
            z: -1
            readonly property point from: graph.positionOf(index)
            visible: graph.shown(index) && (graph.ancestors[index] === true || graph.descendants[index] === true)
            Repeater {
                model: graph.nodes[edges.index].subgroups
                delegate: Shape {
                    id: edge
                    // Antialiased at the screen's own resolution, as the tutorial's arrow is drawn.
                    preferredRendererType: Shape.CurveRenderer
                    required property int modelData
                    readonly property var corners: graph.route(edges.index, modelData)
                    visible: graph.shown(modelData) && graph.onLineage(edges.index, modelData)
                    ShapePath {
                        strokeColor: EaStyle.Colors.themeAccent
                        strokeWidth: graph.lineWidth
                        fillColor: "transparent"
                        startX: edge.corners[0].x
                        startY: edge.corners[0].y
                        PathPolyline {
                            path: edge.corners
                        }
                    }
                }
            }
        }
    }

    // The parent's card and its header. The parent is in every lineage: the shown card's lineage reaches it through
    // each of its maximal groups, with an edge in the lineage's own style; no edge shows otherwise (owner, 2026-11-29).
    readonly property bool rootLit: rootShown && shownNode >= 0 && maximalShown.some(j => ancestors[j] === true)
    EaElements.Label {
        objectName: "magnetic.parentHeader"
        visible: graph.rootShown
        x: graph.gap
        y: graph.gap + Math.round((graph.headerHeight - implicitHeight) / 2)
        font.bold: true
        // Always the one group, so no count (owner, 2026-11-29).
        text: qsTr("Parent grey group")
    }
    Repeater {
        model: graph.rootShown ? graph.maximalShown : []
        delegate: Shape {
            id: rootEdge
            required property int modelData
            readonly property var corners: graph.routeFrom(graph.rootPosition, modelData)
            visible: graph.shownNode >= 0 && graph.ancestors[modelData] === true
            z: -1
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeColor: EaStyle.Colors.themeAccent
                strokeWidth: graph.lineWidth
                fillColor: "transparent"
                startX: rootEdge.corners[0].x
                startY: rootEdge.corners[0].y
                PathPolyline {
                    path: rootEdge.corners
                }
            }
        }
    }
    Rectangle {
        objectName: "magnetic.parentGroup"
        readonly property bool tutorialKeepClear: true
        visible: graph.rootShown
        x: graph.rootPosition.x
        y: graph.rootPosition.y
        width: graph.nodeWidth
        height: graph.nodeHeight
        radius: 2
        color: EaStyle.Colors.chartBackground
        // In the shown lineage it takes the accent border its relatives take.
        border.width: graph.rootLit ? graph.lineWidth : EaStyle.Sizes.borderThickness
        border.color: graph.rootLit ? EaStyle.Colors.themeAccent : EaStyle.Colors.themeBackgroundDisabled
        Column {
            anchors.fill: parent
            anchors.topMargin: graph.cardMargin
            anchors.leftMargin: graph.cardPadding
            anchors.rightMargin: graph.cardPadding
            spacing: graph.cardSpacing
            Text {
                width: parent.width
                height: Math.ceil(implicitHeight)
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize
                elide: Text.ElideRight
                color: EaStyle.Colors.themeForegroundDisabled
                text: graph.rootNode ? graph.nameOf(graph.rootNode) : ""
            }
            Text {
                width: parent.width
                height: Math.ceil(implicitHeight)
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: Math.round(EaStyle.Sizes.fontPixelSize * 0.85)
                elide: Text.ElideRight
                color: EaStyle.Colors.themeForegroundDisabled
                text: graph.rootNode ? graph.lineOf(graph.rootNode) : ""
            }
        }
    }

    // A level's header: its name and its count.
    Repeater {
        model: graph.levels.length
        // The level's name and count in bold, on the cards' edge (owner, 2026-11-27: no per-level check box; the
        // footer's Select all and Clear choose), centred in its band on a whole pixel.
        delegate: EaElements.Label {
            id: header
            required property int index
            objectName: `magnetic.level.${index}`
            x: graph.gap
            y: (graph.levelTops[index] ?? 0) + Math.round((graph.headerHeight - implicitHeight) / 2)
            font.bold: true
            text: graph.levelHeader(index)
        }
    }
    // The title of the band scrolled past the top stays at the top, over the cards scrolling under it, until the next
    // title pushes it up, so no title is ever cut by the toolbar's edge (owner, 2026-12-03, edi-feedback #155).
    function levelHeader(l) {
        const members = levels[l] ?? [];
        return levelTitle(l) + " · " + (members.length === 1 ? qsTr("1 group") : qsTr("%1 groups").arg(members.length));
    }
    readonly property var headerBands: {
        const out = rootShown ? [
            {
                top: gap,
                text: qsTr("Parent grey group")
            }
        ] : [];
        for (let l = 0; l < levels.length; ++l)
            out.push({
                top: levelTops[l] ?? 0,
                text: levelHeader(l)
            });
        return out;
    }
    readonly property int stickyOffset: Math.round((headerHeight - stickyLabel.implicitHeight) / 2)
    readonly property int stickyBand: {
        let c = -1;
        for (let i = 0; i < headerBands.length; ++i)
            if (headerBands[i].top + stickyOffset < contentY)
                c = i;
        return c;
    }
    Rectangle {
        objectName: "magnetic.stickyHeader"
        readonly property real nextTop: graph.stickyBand + 1 < graph.headerBands.length ? graph.headerBands[graph.stickyBand + 1].top + graph.stickyOffset : Infinity
        visible: graph.stickyBand >= 0
        z: 1
        x: 0
        y: Math.min(graph.contentY, nextTop - height)
        width: graph.width
        height: stickyLabel.implicitHeight + graph.stickyOffset
        color: EaStyle.Colors.dialogBackground
        EaElements.Label {
            id: stickyLabel
            x: graph.gap
            font.bold: true
            text: graph.stickyBand >= 0 ? graph.headerBands[graph.stickyBand].text : ""
        }
    }
    // An empty level's reason, where its cards would be.
    readonly property int noteHeight: Math.ceil(noteMeasure.implicitHeight)
    Text {
        id: noteMeasure
        visible: false
        width: graph.width - 2 * graph.gap - graph.scrollRoom
        wrapMode: Text.WordWrap
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        text: graph.emptyLevelNote
    }
    Repeater {
        model: graph.levels.length
        delegate: EaElements.Label {
            required property int index
            objectName: `magnetic.levelNote.${index}`
            visible: (graph.levels[index] ?? [0]).length === 0
            x: graph.gap
            y: (graph.levelTops[index] ?? 0) + graph.headerHeight
            width: noteMeasure.width
            wrapMode: Text.WordWrap
            color: EaStyle.Colors.themeForegroundDisabled
            text: graph.emptyLevelNote
        }
    }

    Repeater {
        model: graph.nodes.length
        delegate: Rectangle {
            id: node
            required property int index
            readonly property var data_: graph.nodes[index]
            readonly property bool chosen: graph.selected.indexOf(index) >= 0
            readonly property bool near: graph.shownNode >= 0 && graph.shownNode !== index && graph.related(graph.shownNode, index)
            readonly property point at: graph.positionOf(index)
            objectName: `magnetic.node.${index}`
            readonly property bool tutorialKeepClear: true
            visible: graph.shown(index)
            // While a lineage is shown, a card outside it is faded as the app's charts fade the datasets not selected
            // (Preferences.chartFadedOpacity), a selected one still in its selected colours; nothing fades otherwise
            // (owner, 2026-11-29).
            readonly property bool outsideLineage: graph.shownNode >= 0 && !graph.related(graph.shownNode, index)
            opacity: outsideLineage ? Preferences.chartFadedOpacity : 1
            Behavior on opacity {
                EaAnimations.ThemeChange {}
            }
            x: at.x
            y: at.y
            width: graph.nodeWidth
            height: graph.nodeHeight
            // A click on the card selects it: the accent fill with white text; unselected it takes the chart's
            // background inside the chart's axis border, as the toolbar's boxes. The card's own colour is the state's
            // at once; what it shows is its two looks, the selected one faded in over the other with the app's
            // animation (ThemeChange), so fill and text change together and no colour passes through a third
            // (owner, 2026-11-28 addendum). An unselected relative of the shown card keeps its accent border
            // (owner, 2026-11-27), and a pinned card has one while it is pinned.
            radius: 2
            // A group that cannot be chosen takes the app's disabled colours, as a disabled control does.
            readonly property bool selectable: graph.selectable(index)
            readonly property bool hoveredCard: cardArea.containsMouse && selectable
            readonly property bool pinnedCard: graph.pinned === index
            // An unselected card's text turns the accent with its border on hover, as a hovered button's text.
            property color hoverTextColor: hoveredCard ? EaStyle.Colors.themeAccent : EaStyle.Colors.themeForeground
            Behavior on hoverTextColor {
                EaAnimations.ThemeChange {}
            }
            readonly property color textColor: !selectable ? EaStyle.Colors.themeForegroundDisabled : chosen ? "white" : hoverTextColor
            color: chosen ? EaStyle.Colors.themeAccent : EaStyle.Colors.chartBackground
            property real selectedShown: chosen ? 1 : 0
            Behavior on selectedShown {
                EaAnimations.ThemeChange {}
            }
            readonly property bool accentBorder: chosen || near || hoveredCard || pinnedCard
            readonly property real borderWidth: (near || pinnedCard) && !chosen ? graph.lineWidth : EaStyle.Sizes.borderThickness
            property color borderColor: accentBorder ? EaStyle.Colors.themeAccent : selectable ? EaStyle.Colors.chartAxis : EaStyle.Colors.themeBackgroundDisabled
            Behavior on borderColor {
                EaAnimations.ThemeChange {}
            }
            border.width: borderWidth
            border.color: borderColor
            Look {
                data_: node.data_
                color: EaStyle.Colors.chartBackground
                ink: node.selectable ? node.hoverTextColor : EaStyle.Colors.themeForegroundDisabled
            }
            Look {
                data_: node.data_
                color: EaStyle.Colors.themeAccent
                ink: "white"
                opacity: node.selectedShown
                visible: opacity > 0
            }
            // Hovered, a selected card takes the app's hover tint (AppColors.hoverHighlight, as the status bar's
            // items).
            Rectangle {
                anchors.fill: parent
                radius: node.radius
                color: AppColors.hoverHighlight
                opacity: node.hoveredCard && node.chosen ? 1 : 0
                Behavior on opacity {
                    EaAnimations.ThemeChange {}
                }
            }
            // The border over both looks.
            Rectangle {
                anchors.fill: parent
                radius: node.radius
                color: "transparent"
                border.width: node.borderWidth
                border.color: node.borderColor
            }

            MouseArea {
                id: cardArea
                objectName: `magnetic.node.${node.index}.card`
                readonly property Item tutorialFrame: node
                // Whether this group is chosen, and the click itself, for a tutorial step that asks for it.
                readonly property bool checked: node.chosen
                function click() {
                    if (graph.selectable(node.index))
                        graph.toggled(node.index);
                }
                anchors.fill: parent
                hoverEnabled: true
                enabled: true
                onEntered: graph.hovered = node.index
                onExited: if (graph.hovered === node.index)
                    graph.hovered = -1
                onClicked: click()

                // The card's two icons in its top-right corner, about the font's size, the same gap from the top and
                // the right edge, fading in and out with the app's animation: the eye, which opens the card's details,
                // shown while the card is hovered; then the sidebar groups' pin (SideBarGroup), shown while hovered and
                // always while pinned, upright in the accent colour when on. On a selected card both are white.
                // The card's left text padding from the top and right edges (owner, 2026-11-28); the eye half that
                // from the pin.
                readonly property int iconGap: Math.round(graph.cardPadding)
                CardIcon {
                    id: pin
                    font: graph.pinFont
                    ink: pinInk.tightBoundingRect
                    lineAscent: pinLine.ascent
                    objectName: `magnetic.node.${node.index}.pin`
                    readonly property bool on: graph.pinned === node.index
                    opacity: on || graph.hovered === node.index ? 1 : 0
                    Behavior on opacity {
                        EaAnimations.ThemeChange {}
                    }
                    visible: opacity > 0
                    x: parent.width - width - cardArea.iconGap
                    y: graph.capTop
                    rotation: on ? 0 : 45
                    color: node.chosen ? "white" : on ? EaStyle.Colors.themeAccent : pinArea.containsMouse ? EaStyle.Colors.themeForegroundHovered : node.textColor
                    text: "thumbtack"
                    // A mouse area inside the card's own: the pointer stays on the card while it presses the pin, so
                    // the pin stays shown and the click pins.
                    MouseArea {
                        id: pinArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: graph.pinned = pin.on ? -1 : node.index
                    }
                    // Made only while hovered, as the app's buttons make theirs (a tooltip per card slowed the graph).
                    Loader {
                        active: pinArea.containsMouse
                        sourceComponent: EaElements.ToolTip {
                            parent: pin
                            text: pin.on ? qsTr("Unpin: let this group's lineage follow the pointer") : qsTr("Pin: keep this group's lineage shown")
                            requested: true
                        }
                    }
                }
                // The card's irrep line explained on hover: its labels whole, or why the group is greyed (the owner,
                // 2026-11-30), and what a `~` means.
                Loader {
                    active: cardArea.containsMouse && !eyeArea.containsMouse && !pinArea.containsMouse && graph.irrepLineOf(node.data_) !== ""
                    sourceComponent: EaElements.ToolTip {
                        parent: node
                        text: graph.irrepToolTipOf(node.data_)
                        requested: true
                    }
                }
                CardIcon {
                    id: eye
                    font: graph.eyeFont
                    ink: eyeInk.tightBoundingRect
                    lineAscent: eyeLine.ascent
                    objectName: `magnetic.node.${node.index}.eye`
                    opacity: graph.hovered === node.index && node.data_.bns !== "" ? 1 : 0
                    Behavior on opacity {
                        EaAnimations.ThemeChange {}
                    }
                    visible: opacity > 0
                    x: pin.x - width - Math.round(cardArea.iconGap * 0.5)
                    y: graph.capTop
                    color: node.chosen ? "white" : eyeArea.containsMouse ? EaStyle.Colors.themeForegroundHovered : node.textColor
                    text: "eye"
                    MouseArea {
                        id: eyeArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: graph.showDetails(node.index)
                    }
                    Loader {
                        active: eyeArea.containsMouse
                        sourceComponent: EaElements.ToolTip {
                            parent: eye
                            text: qsTr("Show this group's details")
                            requested: true
                        }
                    }
                }
            }
        }
    }

    // One look of the card: its fill and its two lines in one colour.
    component Look: Rectangle {
        id: look
        property color ink
        // The card's group, given by the card: the component is declared outside the card's delegate.
        property var data_
        anchors.fill: parent
        radius: (parent as Rectangle)?.radius ?? 0
        Column {
            anchors.fill: parent
            // The same visible gap on every side, and half the margin between the two lines.
            anchors.topMargin: graph.cardMargin
            anchors.leftMargin: graph.cardPadding
            anchors.rightMargin: graph.cardPadding
            spacing: graph.cardSpacing
            // Plain text in the Label's font: a Label animates its own colour.
            Text {
                width: parent.width - graph.iconsRoom
                height: Math.ceil(implicitHeight)  // whole pixels, so the second line sits on one too
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                color: look.ink
                text: graph.nameOf(look.data_)
            }
            Text {
                width: parent.width
                height: Math.ceil(implicitHeight)
                elide: Text.ElideRight
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: Math.round(EaStyle.Sizes.fontPixelSize * 0.85)
                horizontalAlignment: Text.AlignLeft
                color: look.ink
                text: graph.lineOf(look.data_)
            }
            Text {
                width: parent.width
                height: Math.ceil(implicitHeight)
                elide: Text.ElideRight
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: Math.round(EaStyle.Sizes.fontPixelSize * 0.85)
                horizontalAlignment: Text.AlignLeft
                // Greyed when the group is no irrep's isotropy subgroup (the owner, 2026-11-30).
                color: graph.isIsotropy(look.data_) ? look.ink : EaStyle.Colors.themeForegroundDisabled
                text: graph.irrepLineOf(look.data_)
            }
        }
    }
}
