// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The compact block selector (easydiffractionbeta Pages/*/SideBarText/Models.qml, Experiments.qml): the page's
// blocks in a combo box, the shown one current, as a row at the top of the main area (MainAreaBlockSelector; edi
// ADR-0017 §7), with a previous and a next button on its right that step through the list. A long list has a
// search field (SearchableComboBox). Each block reads as there — its number, its icon in its colour (§8), its label
// (`name · file`), on one centre line (§10) — in the box and in the list. An experiment's line shows how the last
// fit ended on it (FitOutcomes) before its name, as the Experiments table's Fit column does.
Row {
    id: row

    // The blocks (a model with a `textRole`), their kind ("structure" or "experiment"), the shown one, and the
    // user's choice.
    property var blocks: null
    property string blocksTextRole: ""
    property string blockKind: ""
    property int blockIndex: 0
    // Told of each row the list draws and stops drawing (the experiments' scan values are read for those, edi ADR-0102
    // rule 6); null for blocks that need nothing.
    property var rowWatcher: null
    signal blockActivated(int index)
    // The box's state, as a caller of the box itself reads it.
    readonly property alias currentIndex: selector.currentIndex
    readonly property alias count: selector.count
    readonly property alias currentText: selector.currentText
    readonly property alias popup: selector.popup
    property alias backgroundColor: selector.backgroundColor
    // The blocks' fit-outcome role (experiments: `fitOutcome`) and the shown block's outcome; empty: no slot.
    property string outcomeRole: ""
    property string currentOutcome: ""
    // The blocks' role that marks the template dataset (a scan's `isTemplate`) and whether the shown one is it: its
    // line ends with "Start" in the accent colour.
    property string templateRole: ""
    property bool currentTemplate: false
    // A word before the greyed number, greyed with it and followed by a dot ("Run 6 · p005"), the block's icon after it:
    // a series' run and bank selectors (the owner, 2026-11-16, 2026-11-17).
    property string numberPrefix: ""
    // An entry's line drawn by the caller, `lineFor(index, text)`, in place of the block's (a parameter picker:
    // ParameterNames.pickerLine); such a line's full name is cut at its start, where it names the block the line's icons
    // and the group's header show already, so its row and name stay; an entry cut shows the whole on hover. The list
    // widens to its widest line.
    property var lineFor: null
    // The blocks' role that names the group a row belongs to; empty: no groups. A group's title is drawn over its first
    // entry the list shows, in that entry's own item, so the list's rows stay the blocks'. A typed search ranks the
    // entries within each group and keeps the groups in their order.
    property string groupRole: ""
    property ProjectViewModel project: null
    readonly property bool datasetList: blockKind === "dataset" && blocks !== null
    readonly property bool experimentList: blockKind === "experiment" && project !== null && chipFor !== null
    property int rowsRevision: 0
    Connections {
        target: row.project ? row.blocks : null
        // A changed row other than the chosen one matters only to the open list: a scan fit changes a row per fitted
        // file, and re-reading the chosen line for each held back the fit's deliveries.
        function onDataChanged(topLeft, bottomRight) {
            if (row.listOpen || (row.blockIndex >= topLeft.row && row.blockIndex <= bottomRight.row))
                row.rowsRevision++;
            // A dataset's name width follows only a changed name, never a fitted mark.
            if (row.datasetList && row.listOpen) {
                for (const [index, name] of row.measuredNames.texts) {
                    if (index >= topLeft.row && index <= bottomRight.row && row.blocks.text(index, "name") !== name) {
                        row.namesRevision++;
                        break;
                    }
                }
            }
        }
        function onRowsMoved() {
            row.rowsRevision++;
            row.namesRevision++;
        }
        function onModelReset() {
            row.rowsRevision++;
            row.namesRevision++;
        }
    }
    // The dataset names the open list last measured, by row, with the widest, and when to measure them again: a row
    // added, removed or moved, the model reset, or a name changed. A scan fit changes a row per fitted file without
    // changing its name. A long scan is measured by a bounded number of its names (ADR-0103 T5).
    property int namesRevision: 0
    readonly property var measuredNames: {
        if (!datasetList || !listOpen || selector.count < 0 || namesRevision < 0)
            return {
                "texts": new Map(),
                "width": 0
            };
        const texts = new Map();
        const width = ApplicationInfo.widestOfRows(selector.count, index => {
            const name = blocks.text(index, "name");
            texts.set(index, name);
            return lineMetrics.advanceWidth(name);
        });
        return {
            "texts": texts,
            "width": width
        };
    }
    // The widths below read rows, so they are worked out only while the list is open: a closed list over a 4000-file
    // scan read them again for each fitted file and held the window for minutes.
    readonly property bool listOpen: selector.popup.visible

    readonly property real datasetGap: EaStyle.Sizes.fontPixelSize * 0.65
    readonly property real numberWidth: Math.ceil(lineMetrics.advanceWidth("8".repeat(Math.max(3, String(selector.count).length)))) + 2
    readonly property real iconWidth: EaStyle.Sizes.fontPixelSize * 1.25
    readonly property real datasetNameWidth: datasetList && listOpen ? Math.ceil(measuredNames.width) + 2 : 0
    readonly property bool datasetStartShown: datasetList && project && project.scan && !project.series
    readonly property string startText: qsTr("Start")
    readonly property real datasetStartWidth: datasetStartShown ? Math.ceil(lineMetrics.advanceWidth(startText)) + 2 : 0
    readonly property var datasetValueWidths: datasetList ? blocks.columns.map(title => Math.ceil(Math.max(lineMetrics.advanceWidth(title), lineMetrics.advanceWidth("0000.0000 K"))) + 2) : []
    readonly property real datasetPopupWidth: {
        const widths = [numberWidth, iconWidth, iconWidth, datasetNameWidth];
        if (datasetStartShown)
            widths.push(datasetStartWidth);
        return widths.concat(datasetValueWidths).reduce((sum, width) => sum + width + datasetGap, -datasetGap);
    }

    // The width that shows the chosen entry's whole line: its line, the box's padding and arrow, and the two step buttons.
    // A row with room gives the selector this width (Evolution's parameter selector, the owner, 2026-11-17).
    readonly property real contentWidth: Math.ceil(shownLine.fullWidth + EaStyle.Sizes.fontPixelSize * 2.5 + (selector.indicator ? selector.indicator.width : 0)) + 2 * (up.width + spacing)
    property real lineExtraWidth: EaStyle.Sizes.fontPixelSize * 7
    // edi ADR-0134: an entry's chip after its name (an experiment's ×N), `chipFor(index)`, or null for none. The list
    // gives every name the longest name's width, so the chips stand in one column; the box drops the chip first
    // when short of room, then the Fit mark, then the icon; the number and the name stay (the owner, 2026-12-07).
    property var chipFor: null
    FontMetrics {
        id: chipMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize * 0.9
    }
    function chipWidth(chip: var): real {
        return chip ? Math.ceil(chipMetrics.advanceWidth(chip.label ?? "") + (chip.glyph ? EaStyle.Sizes.smallIconPixelSize + AppSizes.fieldSpacing / 2 : 0) + 2 * AppSizes.fieldSpacing) : 0;
    }
    // The widest name the list shows, which the chips follow.
    readonly property real nameColumn: {
        if (!listOpen || chipFor === null || blocks === null || selector.count < 0 || rowsRevision < 0)
            return 0;
        return Math.ceil(ApplicationInfo.widestOfRows(selector.count, index => lineMetrics.advanceWidth(blocks.text(index, blocksTextRole))));
    }
    // The widest entry's whole line as the list draws it: number, icon, Fit, name and its chip or file and the spacing between them.
    // The open list widens to it (the owner, 2026-12-07).
    readonly property real widestLine: {
        if (!listOpen || lineFor || blocks === null || selector.count < 0 || rowsRevision < 0)
            return 0;
        if (datasetList)
            return datasetPopupWidth;
        const gap = EaStyle.Sizes.fontPixelSize * 0.5;
        return Math.ceil(ApplicationInfo.widestOfRows(selector.count, index => {
            const line = selector.segments(index, blocks.text(index, blocksTextRole), "", outcomeRole !== "" ? blocks.text(index, outcomeRole) : "", false, Number.MAX_VALUE, true);
            return line.reduce((sum, piece) => sum + gap + (piece.fixed !== undefined ? piece.fixed : piece.icon !== undefined ? EaStyle.Sizes.mediumIconPixelSize * 1.25 : lineMetrics.advanceWidth(piece.text ?? "")), 0);
        }));
    }

    // A step to the previous or next block, as a pick in the box; no step past either end.
    function step(offset) {
        ApplicationInfo.stepBlock(offset);
    }

    width: EaStyle.Sizes.sideBarContentWidth
    // The gap between buttons in a chart toolbar group, between the box and each button (owner, 2026-10-05).
    spacing: AppSizes.toolbarSpacing

    FontMetrics {
        id: lineMetrics
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }

    SearchableComboBox {
        id: selector

        property alias blocks: row.blocks
        property alias blocksTextRole: row.blocksTextRole
        property alias blockKind: row.blockKind
        property alias blockIndex: row.blockIndex

        // A block's line, in the Experiments table's column order: its number, its icon in its colour, its fit
        // outcome, its name and a scan's template mark, on one centre line (IconLine, §10).
        function segments(index, name, nameColor, outcome, isTemplate, room, inList) {
            if (row.lineFor)
                return row.lineFor(index, name);
            const line = ApplicationInfo.blockSegments(index, name, nameColor, outcome, false);
            if (line.length === 0)
                return line;
            if (row.datasetList) {
                line[1].color = AppColors.dataset(Number(row.blocks.text(index, "block")), row.project);
                line[2] = FitOutcomes.datasetMark(row.blocks.text(index, "fitted") === "true", outcome === "outdated");
                if (row.datasetStartShown && isTemplate)
                    line.push({
                        "text": row.startText,
                        "color": EaStyle.Colors.themeAccent
                    });
            } else if (row.experimentList) {
                const patterns = Math.max(Number(row.blocks.text(index, "datasetCount")), Number(row.blocks.text(index, "bankCount")));
                line[1].color = AppColors.experimentFlask(patterns, Number(row.blocks.text(index, "firstDataset")), row.project);
                line.splice(2, 1, ...FitOutcomes.experimentMark(Number(row.blocks.text(index, "fittedCount")), Number(row.blocks.text(index, "datasetCount"))));
            } else if (row.blockKind === "bank" && row.project && !row.project.scan && row.project.currentDatasetIndex >= 0) {
                line[1].color = AppColors.dataset(row.project.bankBlock(index), row.project);
            }
            const chip = row.chipFor !== null && index >= 0 ? row.chipFor(index) : null;
            const gap = EaStyle.Sizes.fontPixelSize * 0.5;
            const advance = text => lineMetrics.advanceWidth(text);
            // A Fit slot is one icon wide (IconLine); an icon's glyph a little wider.
            const pieceWidth = piece => piece.fixed !== undefined ? piece.fixed : piece.slot === true ? EaStyle.Sizes.mediumIconPixelSize : piece.icon !== undefined ? EaStyle.Sizes.mediumIconPixelSize * 1.25 : advance(piece.text ?? "");
            // The pieces with the line's even spacing between them, no dots: number, icon, Fit ring, name and chip are
            // different enough to stand apart (the owner, 2026-12-08). A run or bank line keeps its dot after the number.
            const lineWidth = pieces => pieces.reduce((sum, piece, n) => sum + pieceWidth(piece) + (n > 0 ? gap : 0), 0);
            // A name of parts ("d20 · file · Rwp 4.69 % · 497.379 K") is split into its parts: the name, then the file, which
            // is cut in the middle while shown, then the values. A value with no room is left out whole, the last one kept
            // longest, before the file is cut to fewer than ten characters, half a dozen at each end and the ellipsis (T10);
            // a cut through a number dropped its digits (the owner's sweep, 2026-11-22).
            const at = line.findIndex(piece => piece.elides === true);
            const parts = at >= 0 && !row.datasetList ? String(line[at].text).split(" · ") : [];
            if (parts.length >= 2) {
                const piece = line[at];
                line.splice(at, 1, ...parts.map((part, n) => Object.assign({}, piece, {
                        "text": part,
                        "part": n,
                        "elides": n === 1,
                        "factors": n > 1
                    })));
            }
            // edi ADR-0134: an experiment's ×N chip after its name; the list pads the names to the longest, so every chip
            // starts in one column.
            if (chip && line.length > 0) {
                if (inList && at >= 0) {
                    const label = line.find(piece => piece.elides === true);
                    if (label)
                        label.fixed = row.nameColumn;
                }
                line.push({
                    "chip": chip,
                    "fixed": row.chipWidth(chip)
                });
            }
            // The shown experiment's last fit: its Rwp and χ², while they are those of the values shown.
            const agreement = row.experimentList && !inList && index >= 0 && row.project.fit.current ? row.blocks.text(index, "agreement") : "";
            if (agreement !== "")
                line.push({
                    "text": agreement,
                    "part": 2,
                    "factors": true
                });
            // A dataset's bank in the closed box: the bank icon first, where the flask stands in the other boxes, then
            // the bank's own label, or "Bank 3" when the file gives it none (the owner, 2026-12-09). The label is
            // cut before the icon goes, and the text keeps the line's own colour.
            if (row.blockKind === "bank" && !inList) {
                const bankIcon = line.find(piece => piece.icon !== undefined && piece.slot !== true);
                const label = line.find(piece => piece.elides === true);
                const authored = label ? String(label.text ?? "").trim() : "";
                const caption = Object.assign({}, label ?? line[0], {
                    "text": authored !== "" ? authored : `${row.numberPrefix} ${line[0].text}`,
                    "elides": true
                });
                delete caption.color;
                return (bankIcon ? [bankIcon] : []).concat([caption]);
            }
            // Short of room (the owner, 2026-12-07): an experiment drops its fit's values, its chip, then its Fit mark; a
            // dataset its values, then its Fit mark, then its file; then both their icon; the number and the name stay. Each
            // goes only while the line is still short, the name counted at most six em, so a long name is cut before the icon
            // goes; beside a file the name counts whole, as only the file is cut there.
            if (!inList) {
                const namePiece = line.find(piece => piece.part === 0) ?? line.find(piece => piece.elides === true);
                // The file counts as cut, half a dozen characters at each end with the ellipsis.
                const cutFile = text => text.length > 12 ? Math.min(advance(text), advance(text.slice(0, 6) + "…" + text.slice(-6))) : advance(text);
                const capped = () => line.map(piece => piece === namePiece && !line.some(other => other.part === 1) ? {
                            "fixed": Math.min(pieceWidth(piece), EaStyle.Sizes.fontPixelSize * 6)
                        } : piece.part === 1 ? {
                            "fixed": cutFile(String(piece.text))
                        } : piece);
                const matches = {
                    "slot": piece => piece.slot === true || piece.fitCount === true,
                    "tail": piece => piece.chip !== undefined || (piece.part ?? 0) > 0,
                    "icon": piece => piece.icon !== undefined && piece.slot !== true
                };
                for (const kind of chip ? ["values", "tail", "slot", "icon"] : ["values", "slot", "tail", "icon"]) {
                    // A dataset's values go one at a time, the last kept longest.
                    for (let values = line.filter(piece => piece.part >= 2); kind === "values" && values.length > 0 && lineWidth(capped()) > room; values = line.filter(piece => piece.part >= 2))
                        line.splice(line.indexOf(values[Math.max(0, values.length - 2)]), 1);
                    if (kind === "values" || lineWidth(capped()) <= room)
                        continue;
                    for (let n = line.length - 1; n >= 0; --n) {
                        if (matches[kind](line[n]))
                            line.splice(n, 1);
                    }
                }
            }
            if (row.numberPrefix === "" || line.length < 2)
                return line;
            // The word before the number, the icon kept after it, coloured as the run's or bank's curve (the owner,
            // 2026-11-17).
            line[0].text = `${row.numberPrefix} ${line[0].text} ·`;
            return line;
        }

        // The rows whose entry carries its group's title: each shown entry that follows one of another group, or none,
        // in the order the list draws them (a typed search reorders the list).
        readonly property var groupOpeners: {
            const openers = new Set();
            if (row.groupRole === "" || row.blocks === null)
                return openers;
            let previous = null;
            for (const shown of selector.shownRows()) {
                const group = row.blocks.text(shown, row.groupRole);
                if (group !== previous)
                    openers.add(shown);
                previous = group;
            }
            return openers;
        }
        // The titles the list shows, which its height is not counted from: only those of the groups the search leaves.
        listExtra: () => selector.groupOpeners.size * EaStyle.Sizes.comboBoxHeight

        groupOf: row.groupRole !== "" ? (index => row.blocks.text(index, row.groupRole)) : null
        objectName: row.objectName ? `${row.objectName}.box` : ""
        width: row.width - 2 * (up.width + row.spacing)
        topInset: 0
        bottomInset: 0
        model: blocks
        textRole: blocksTextRole
        currentIndex: blockIndex
        // A drawn line's list as wide as its widest entry and its icons, within the window.
        popup.width: Math.min(Math.max(selector.width, row.lineFor ? selector.optionWidth + row.lineExtraWidth : row.widestLine + EaStyle.Sizes.fontPixelSize * 2.5), selector.Window.width - popup.leftMargin - popup.rightMargin)
        // The box follows the shared index again whenever its rows come and go: emptied for a moment (the one
        // experiment replaced by Load data, every structure put back by an Undo) it drops to no entry, and the
        // shared index, unchanged, would never set it back.
        onCountChanged: selector.currentIndex = Qt.binding(() => selector.blockIndex)
        // The choice goes to the one shared current index; the box then follows that index again, so every
        // selector over the same blocks shows the same one (edi ADR-0017 §7).
        onActivated: index => ApplicationInfo.activateBlock(index, () => {
                selector.currentIndex = Qt.binding(() => selector.blockIndex);
            })

        // The shown block, as the base's content label places its text.
        contentItem: Item {
            clip: true

            IconLine {
                id: shownLine
                objectName: row.objectName ? `${row.objectName}.line` : ""
                x: EaStyle.Sizes.fontPixelSize * 0.75
                anchors.verticalCenter: parent.verticalCenter
                segments: row.rowsRevision >= 0 ? selector.segments(selector.currentIndex, selector.currentText, selector.foregroundColor, row.datasetList && selector.currentIndex >= 0 ? row.blocks.text(selector.currentIndex, "fitOutcome") : row.currentOutcome, row.currentTemplate, maximumWidth, false) : []
                // Keep the arrow's hit area clear even when the label and its marks are too wide.
                width: Math.max(0, Math.min(parent.width - x, selector.indicator && selector.indicator.visible && !selector.mirrored ? selector.indicator.x - parent.x - x - EaStyle.Sizes.fontPixelSize * 0.5 : parent.width - x))
                maximumWidth: Math.max(1, width)
                // Not clipped to the text's height, which cut an outlined chip's top and bottom (the owner, 2026-12-08):
                // the line elides to its width, and the box clips it.
                // Too little room for both ends of the name leaves only "…": the end, which tells datasets apart, stays
                // (the owner, 2026-12-08).
                elide: row.lineFor || maximumWidth - otherWidth < EaStyle.Sizes.fontPixelSize * 4 ? Text.ElideLeft : Text.ElideMiddle
            }
        }

        // The base's delegate, with the block's line for its content.
        delegate: EaElements.MenuItem {
            id: entry

            // Watched while it passes the search (a filtered entry is folded away) and lies in the list's visible part
            // (a delegate kept outside it is not drawn), under its index now; released through the watcher it was
            // registered with, so a new project's watcher never releases the old one's row.
            readonly property ListView ownList: ListView.view
            readonly property bool inView: ownList !== null && height > 0 && y + height > ownList.contentY && y < ownList.contentY + ownList.height
            readonly property bool watched: row.rowWatcher !== null && matching && inView
            property int watching: -1
            property var watcher: null
            function rewatch(): void {
                if (watching >= 0 && watcher)
                    watcher(watching, false);
                watching = watched ? entry.index : -1;
                watcher = watched ? row.rowWatcher : null;
                if (watching >= 0)
                    watcher(watching, true);
            }
            onWatchedChanged: rewatch()
            onIndexChanged: rewatch()
            Connections {
                target: row
                function onRowWatcherChanged() {
                    entry.rewatch();
                }
            }
            Component.onCompleted: rewatch()
            Component.onDestruction: if (watching >= 0 && watcher)
                watcher(watching, false)

            required property int index
            required property var model

            // Whether the entry passes the search. One that does not is folded to no height and not drawn; its `visible`
            // is left to the list, which hides the entries of a closed one.
            readonly property bool matching: selector.matches(text)
            readonly property string groupTitle: row.groupRole !== "" ? entry.model[row.groupRole] : ""
            readonly property real titleHeight: matching && groupTitle !== "" && selector.groupOpeners.has(entry.index) ? EaStyle.Sizes.comboBoxHeight : 0

            width: entry.parent !== null ? entry.parent.width : 0
            height: matching ? EaStyle.Sizes.comboBoxHeight + titleHeight : 0
            opacity: matching ? 1 : 0
            // The base's padding of 16 on every side leaves a content area of no height in a row this tall; its
            // Label draws past that, but a clipped line would show nothing, so the line gets the row's full height
            // (edi ADR-0017 §10).
            topPadding: titleHeight
            topInset: titleHeight
            bottomPadding: 0
            highlighted: selector.highlightedIndex === entry.index
            hoverEnabled: selector.hoverEnabled
            text: entry.model[selector.blocksTextRole]

            contentItem: Item {
                clip: true

                Row {
                    id: datasetEntry
                    objectName: row.datasetList ? `datasets.popup.row.${entry.index}` : ""
                    visible: row.datasetList
                    height: parent.height
                    spacing: row.datasetGap
                    readonly property real overflow: Math.max(0, row.datasetPopupWidth - parent.width)
                    readonly property real nameFloor: Math.min(row.datasetNameWidth, EaStyle.Sizes.fontPixelSize * 4)
                    readonly property real nameWidth: Math.max(nameFloor, row.datasetNameWidth - overflow)
                    DatasetText {
                        objectName: row.datasetList ? `datasets.popup.number.${entry.index}` : ""
                        width: row.numberWidth
                        text: row.datasetList ? entry.index + 1 : ""
                        color: EaStyle.Colors.themeForegroundMinor
                    }
                    Item {
                        width: row.iconWidth
                        height: datasetEntry.height
                        IconLine {
                            anchors.centerIn: parent
                            objectName: row.datasetList ? `datasets.popup.color.${entry.index}` : ""
                            segments: row.datasetList ? [
                                {
                                    "icon": "ed:experiment",
                                    "color": AppColors.dataset(entry.model.block, row.project)
                                }
                            ] : []
                        }
                    }
                    Item {
                        width: row.iconWidth
                        height: datasetEntry.height
                        IconLine {
                            anchors.centerIn: parent
                            objectName: row.datasetList ? `datasets.popup.fitted.${entry.index}` : ""
                            segments: row.datasetList ? [FitOutcomes.datasetMark(entry.model.fitted, entry.model.fitOutcome === "outdated")] : []
                        }
                    }
                    DatasetText {
                        objectName: row.datasetList ? `datasets.popup.name.${entry.index}` : ""
                        width: datasetEntry.nameWidth
                        text: row.datasetList ? entry.model.name : ""
                    }
                    Repeater {
                        model: row.datasetValueWidths
                        delegate: DatasetText {
                            required property int index
                            required property real modelData
                            objectName: row.datasetList ? `datasets.popup.value.${entry.index}.${index}` : ""
                            width: modelData
                            text: row.datasetList ? entry.model.extracted?.[index] ?? "" : ""
                        }
                    }
                    DatasetText {
                        objectName: row.datasetList ? `datasets.popup.start.${entry.index}` : ""
                        visible: row.datasetStartShown
                        width: row.datasetStartWidth
                        text: visible && entry.model.isTemplate === true ? row.startText : ""
                        color: EaStyle.Colors.themeAccent
                    }
                }
                IconLine {
                    id: entryLine
                    objectName: row.objectName ? `${row.objectName}.entry.${entry.index}` : ""
                    visible: !row.datasetList
                    anchors.verticalCenter: parent.verticalCenter
                    segments: !row.datasetList && row.rowsRevision >= 0 ? selector.segments(entry.index, entry.text, EaStyle.Colors.themeForeground, row.outcomeRole !== "" ? entry.model[row.outcomeRole] : "", row.templateRole !== "" && entry.model[row.templateRole] === true, maximumWidth, true) : []
                    maximumWidth: Math.max(1, parent.width)
                    elide: row.lineFor ? Text.ElideLeft : Text.ElideMiddle
                }
            }
            ToolTip.text: row.lineFor !== null && entryLine.fullWidth > entryLine.maximumWidth + 0.5 ? entry.text : ""
            // The title is no entry: it takes the clicks on it.
            Loader {
                active: entry.titleHeight > 0
                width: entry.width
                height: entry.titleHeight
                sourceComponent: Component {
                    MouseArea {
                        EaElements.Label {
                            objectName: row.objectName ? `${row.objectName}.group.${entry.index}` : ""
                            x: entry.leftPadding
                            width: parent.width - 2 * x
                            height: parent.height
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideMiddle
                            font.family: EaStyle.Fonts.ptSansBold.name
                            font.styleName: "Bold"
                            color: EaStyle.Colors.themeForegroundMinor
                            text: entry.groupTitle
                        }
                    }
                }
            }
        }
    }

    component DatasetText: EaElements.Label {
        height: parent ? parent.height : 0
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideMiddle
    }

    // The previous and next buttons, on the right: the base's sidebar button, square, with the arrow icons Continue
    // uses. Held, they repeat at about the keyboard's rate, as the arrow keys do (Qt's button auto-repeat).
    EaElements.SideBarButton {
        id: up

        objectName: row.objectName ? `${row.objectName}.up` : ""
        width: EaStyle.Sizes.comboBoxHeight
        height: EaStyle.Sizes.comboBoxHeight
        spacing: 0
        enabled: row.blockIndex > 0
        fontIcon: "ed:previous-experiment"
        ToolTip.text: row.blockKind === "experiment" ? qsTr("Previous experiment") : row.blockKind === "parameter" ? qsTr("Previous parameter") : row.blockKind === "run" ? qsTr("Previous run") : row.blockKind === "bank" ? qsTr("Previous bank") : row.blockKind === "dataset" ? qsTr("Previous dataset") : qsTr("Previous structure")
        autoRepeat: true
        autoRepeatDelay: 300
        autoRepeatInterval: 50
        onClicked: row.step(-1)
    }

    EaElements.SideBarButton {
        id: down

        objectName: row.objectName ? `${row.objectName}.down` : ""
        width: EaStyle.Sizes.comboBoxHeight
        height: EaStyle.Sizes.comboBoxHeight
        spacing: 0
        enabled: row.blockIndex >= 0 && row.blockIndex < selector.count - 1
        fontIcon: "ed:next-experiment"
        ToolTip.text: row.blockKind === "experiment" ? qsTr("Next experiment") : row.blockKind === "parameter" ? qsTr("Next parameter") : row.blockKind === "run" ? qsTr("Next run") : row.blockKind === "bank" ? qsTr("Next bank") : row.blockKind === "dataset" ? qsTr("Next dataset") : qsTr("Next structure")
        autoRepeat: true
        autoRepeatDelay: 300
        autoRepeatInterval: 50
        onClicked: row.step(1)
    }
}
