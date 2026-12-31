// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtTest
import EasyApplication.Gui.Style as EaStyle
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render
import "TableBoundary.js" as Boundary

Item {
    id: surface
    width: 1200
    height: 1100
    ListModel {
        id: rows
        dynamicRoles: true
    }
    TextMetrics {
        id: ink
    }
    FontMetrics {
        id: nameMetrics
    }
    Component {
        id: fractionalViewport
        Text {
            text: "Independent natural viewport"
            font.family: EaStyle.Fonts.fontFamily
            font.pixelSize: EaStyle.Sizes.fontPixelSize
            width: implicitWidth
        }
    }
    Component {
        id: atoms
        AtomSitesGroup {}
    }
    Component {
        id: experiments
        ExperimentsGroup {
            collapsed: false
        }
    }
    Component {
        id: datasets
        DatasetsGroup {
            collapsed: false
        }
    }
    Component {
        id: banks
        BanksGroup { collapsed: false }
    }
    Component {
        id: background
        BackgroundGroup {}
    }
    Component {
        id: exclusions
        ExcludedRegionsGroup {}
    }
    Component {
        id: orientation
        PreferredOrientationGroup {}
    }
    Component {
        id: reflections
        ReflectionsGroup {}
    }
    Component {
        id: canvas
        Rectangle {
            width: 190
            height: 100
            color: "#18334a"
        }
    }
    Component {
        id: cell
        ParameterCell {
            x: 20
            y: 25
            height: 40
        }
    }
    Component {
        id: field
        ParameterField {
            x: 20
            y: 25
            height: 40
            label: ""
        }
    }
    TestCase {
        id: test
        name: "RenderedTableGeometry"
        when: windowShown
        function init() {
            failOnWarning(/.*/);
            Session.closeProject();
            rows.clear();
            verify(Session.openProject(Qt.resolvedUrl("../../fixtures/table_display")), "The independently supplied geometry input opens");
        }
        function cleanup() {
            Session.closeProject();
        }
        function parameter() {
            const supplied = Probe.rows(Session.project.parameters);
            const found = supplied.find(row => row.parameter && row.parameter.name === "intensity");
            verify(found !== undefined, "The independent fixture has its intensity parameter");
            return found.parameter;
        }
        function fixedInkViewportFits(width, advance) {
            return width + 0.6 >= advance;
        }
        function test_fixed_ink_qreal_domain_rejects_an_actual_undersized_viewport() {
            const item = createTemporaryObject(fractionalViewport, surface);
            verify(item !== null, "The ink negative uses a genuine natural-width Qt text item");
            ink.font = item.font;
            ink.text = item.text;
            const actual = ink.advanceWidth;
            verify(actual > 2 * 0.6, "The independent literal arms a positive undersizing contrast");
            compare(item.width, item.implicitWidth, "The positive preserves its natural qreal viewport");
            verify(fixedInkViewportFits(item.width, actual),
                "Natural unrounded text and its qreal logical advance share the same measurement domain");
            item.width = actual / 2;
            verify(item.width > 0 && !fixedInkViewportFits(item.width, actual),
                "The same ink predicate rejects a genuinely positive but undersized real viewport");
        }
        function rememberShownIdentifiers(data, table, seen) {
            for (let index = 0; index < data.rows; ++index) {
                const row = table.itemAtIndex(index);
                if (!row || !row.visible || row.height <= 0)
                    continue;
                const top = row.mapToItem(table, 0, 0).y;
                if (top < table.height && top + row.height > 0) {
                    const authored = "r" + index;
                    if (!seen.includes(authored))
                        seen.push(authored);
                }
            }
            verify(seen.length > 0, "Generic ID needs come only from actual shown authored rows");
        }
        function identifierInputs(data, seen) {
            // Atom ID columns explicitly use the all-model text-width helper.
            // Generic auto-fitted columns retain only shown/visited identities.
            return data.expectedPolicy === "equal" ? ["r" + (data.rows - 1)] : seen;
        }
        function suppliedIdentifierNeed(inputs, font) {
            let widest = 0;
            for (const text of inputs)
                widest = Math.max(widest, advance(text, font));
            return widest;
        }
        function assertCellInkFits(cell) {
            const drawn = Render.texts(cell);
            const rings = Render.descendants(cell).filter(item => item.visible && item.radius > 0 && item.border && item.border.width > 0);
            verify(drawn.length + rings.length > 0, "Every fixed column retains actual text, glyph or ring ink");
            for (const item of drawn) {
                ink.font = item.font;
                ink.text = item.text;
                const needed = ink.advanceWidth;
                verify(fixedInkViewportFits(item.width, needed), "The actual fixed-column text or glyph viewport fits its independently measured ink");
                const left = item.mapToItem(cell, 0, 0).x;
                verify(left >= -0.6 && left + needed <= cell.width + 0.6, "Fixed-column ink remains within its actual cell boundary");
            }
            for (const ring of rings) {
                verify(ring.width >= EaStyle.Sizes.fontPixelSize * 0.85, "A status ring retains the independently declared icon ink size");
                const left = ring.mapToItem(cell, 0, 0).x;
                verify(left >= -0.6 && left + ring.width <= cell.width + 0.6, "A fixed status column fits the whole independently drawn ring");
            }
        }
        // The text of an identifier: the cell itself, or the list the cell holds.
        function identityText(data, cell) {
            return data.kinds[data.idColumn] !== "selector" ? cell
                : Render.descendants(cell).find(item => typeof item.displayText === "string");
        }
        function assertSuppliedTextFits(cell, supplied, title) {
            ink.font = Qt.font({
                family: EaStyle.Fonts.fontFamily,
                pixelSize: EaStyle.Sizes.fontPixelSize
            });
            ink.text = supplied;
            const bodyNeed = Math.ceil(ink.advanceWidth);
            ink.text = title;
            const headingNeed = Math.ceil(ink.advanceWidth);
            verify(cell.width >= Math.max(bodyNeed, headingNeed), "A compact fixed column fits both its independently supplied content and heading");
            assertCellInkFits(cell);
        }
        function geometrySettled(table, expandedOwner = null) {
            const tableReady = table.columnFitLife !== null && table.columnFitLife.alive
                && !table.columnFitLife.queued && !table.refitting
                && !isPolishScheduled(surface.Window.window);
            if (!tableReady || expandedOwner === null)
                return tableReady;
            const finalHeight = expandedOwner.titleArea.height + expandedOwner.spacing
                + expandedOwner.contentHeight + expandedOwner.bottomPadding;
            return expandedOwner.visible && !expandedOwner.collapsed
                && expandedOwner.height === finalHeight
                && expandedOwner.implicitHeight === finalHeight;
        }
        function settleGeometry(table, expandedOwner = null, change = "layout") {
            tryVerify(() => geometrySettled(table, expandedOwner), 2000,
                `${table.objectName} at ${table.width} px: ${change} finishes measuring and expanding within two seconds`);
            verify(geometrySettled(table, expandedOwner), "Geometry capture cannot admit queued fit, unpolished layout or incomplete declared owner expansion");
        }
        function paintedGeometry(table, data, width, change, apply, ready, sample, finishFixture) {
            const window = surface.Window.window;
            let started, elapsed = -1, seen = false;
            function frame() {
                const row = table.itemAtIndex(0);
                const visible = table.width === width && table.sourceModel === rows
                    && table.visible && table.opacity > 0 && table.height > 0;
                if (sample && (seen || visible)) {
                    seen = true;
                    sample(row, visible);
                }
                if (visible && table.count === data.rows && table.drawn && table.headerItem
                        && row && row.visible && row.width > 0 && row.height > 0
                        && (sample || !isPolishScheduled(table)) && ready() && elapsed < 0)
                    elapsed = Date.now() - started;
            }
            window.frameSwapped.connect(frame);
            try {
                started = Date.now();
                apply();
                tryVerify(() => {
                    window.update();
                    return elapsed >= 0;
                }, Math.max(0, 2000 - (Date.now() - started)),
                `${table.objectName} at ${width} px: ${change} must reach a drawn frame within two seconds`);
                verify(elapsed <= 2000,
                    `${table.objectName} at ${width} px: ${change} first drew after ${elapsed} ms`);
                if (finishFixture) {
                    tryVerify(() => {
                        window.update();
                        return finishFixture();
                    }, 10000, "The synthetic model completes its initial offscreen measurement");
                    verify(waitForRendering(table), "The settled synthetic fixture reaches a frame");
                }
            } finally {
                window.frameSwapped.disconnect(frame);
            }
        }
        function advance(text, font) {
            ink.font = font;
            ink.text = String(text);
            return Math.ceil(ink.advanceWidth);
        }
        function naturalInk(cell) {
            let needed = 0;
            if (cell.font && typeof cell.number === "string")
                needed = advance(cell.number, cell.font);
            for (const item of Render.texts(cell))
                needed = Math.max(needed, advance(Probe.plainText(item.text), item.font));
            return needed;
        }
        function paddingObservation(cell) {
            if (!("leftPadding" in cell) || !("rightPadding" in cell))
                return null;
            return {left: cell.leftPadding, right: cell.rightPadding};
        }
        function declaredChrome(data, column, owner) {
            const kind = data.kinds[column];
            if (kind === "experiment-name")
                return 2 * AppSizes.tableCellMargin;
            if (owner === "body" && kind === "held-text")
                return 0; // Experiments' file Item and its nested Labels have no base padding.
            return kind === "text" || kind === "held-text" || kind === "number"
                ? 2 * cellMargin() - (kind === "number" ? 1 : 0) : 0;
        }
        function naturalCellNeed(data, column, body, head) {
            return Math.max(naturalInk(body) + declaredChrome(data, column, "body"),
                naturalInk(head) + declaredChrome(data, column, "head"));
        }
        function identityTitle(data) {
            if (data.tag.startsWith("experiments"))
                return "Name";
            const uid = data.tag.startsWith("atoms") ? "atom_site.id"
                : data.tag.startsWith("orientation") ? "preferred_orientation.structure_id"
                : data.tag.startsWith("background") ? "background.id" : "excluded_region.id";
            return Session.label(uid);
        }
        function sourceAlignment(kind) {
            return kind === "number" ? Text.AlignRight
                : kind === "text" || kind === "held-text" || kind === "experiment-name"
                    ? Text.AlignLeft : Text.AlignHCenter;
        }
        function cellMargin() {
            // T1 reserves two thirds of an em across the two cell margins and row spacing.
            return (EaStyle.Sizes.fontPixelSize * 2 / 3 - EaStyle.Sizes.tableColumnSpacing) / 2;
        }
        function chromeErrors(data, record) {
            const errors = [];
            const margin = cellMargin();
            for (let column = 1; column < data.count; ++column) {
                const kind = data.kinds[column];
                if (kind !== "text" && kind !== "held-text" && kind !== "number" && kind !== "experiment-name")
                    continue; // Fixed icons/actions, selector Items and the hidden slot are separate declarations.
                for (const owner of ["body", "head"]) {
                    const cell = record[owner][column];
                    if (cell.alignment !== sourceAlignment(kind))
                        errors.push("source-kind alignment");
                    if (kind === "held-text" && owner === "body") {
                        if (cell.padding !== null || cell.nestedPadding.length === 0
                                || cell.nestedPadding.some(pad => !Number.isFinite(pad.left)
                                    || !Number.isFinite(pad.right) || Math.abs(pad.left) >= 0.6
                                    || Math.abs(pad.right) >= 0.6))
                            errors.push("source-owned cell chrome");
                        continue;
                    }
                    const left = kind === "number" ? margin - 1 : margin;
                    const spare = kind === "number" && column === data.elasticColumn;
                    const badRight = cell.padding === null || !Number.isFinite(cell.padding.right)
                        || (spare ? cell.padding.right < margin - 0.6 : Math.abs(cell.padding.right - margin) >= 0.6);
                    if (badRight || !Number.isFinite(cell.padding.left)
                            || Math.abs(cell.padding.left - left) >= 0.6)
                        errors.push("source-owned cell chrome");
                }
            }
            return errors;
        }
        function loopStartErrors(records) {
            const errors = [];
            const first = records[0];
            for (const record of records) {
                for (const column of [0, 1])
                    if (Math.abs(record.starts[column] - first.starts[column]) >= 0.6)
                        errors.push("common numbering/ID start");
                if (record.width + 0.6 < record.need
                        || Math.abs(record.starts[2] - record.starts[1] - record.width
                            - EaStyle.Sizes.tableColumnSpacing) >= 0.6)
                    errors.push("per-heading ID boundary");
            }
            return errors;
        }
        function selectorBounds(group, body, head) {
            const type = Ui.find(group, "atomSite.typeSymbol.0");
            const wyckoff = Ui.find(group, "atomSite.wyckoffLetter.0");
            verify(type !== null && wyckoff !== null, "Both real atom selectors are present in the measured row");
            const names = group.sites.wyckoffNames;
            verify(names.length > 0, "The genuine current space group supplies its closed-selector position names");
            const positionFont = Qt.font({family: EaStyle.Fonts.fontFamily,
                pixelSize: EaStyle.Sizes.fontPixelSize});
            let widestPosition = 0;
            for (const name of names)
                widestPosition = Math.max(widestPosition, advance(name, positionFont));
            const iconLine = Ui.find(type.parent, "atomSite.icon.0");
            const arrowLabel = Ui.find(type.parent, "atomSite.typeArrow.0");
            verify(iconLine !== null && arrowLabel !== null && arrowLabel.visible,
                   "The atom type button keeps its element line and selector arrow");
            const typeInk = Render.texts(iconLine);
            const label = typeInk.find(item => item.text === "Si");
            const glyph = typeInk.find(item => item !== label);
            verify(glyph && label, "The Type button displays an atom glyph and its current symbol");
            const labelStart = label.mapToItem(type.parent, 0, 0).x;
            const glyphEnd = glyph.mapToItem(type.parent, advance(glyph.text, glyph.font), 0).x;
            verify(labelStart >= glyphEnd - 0.6, "The current type is spaced clear of its atom glyph");
            const arrowStart = arrowLabel.mapToItem(type.parent, 0, 0).x;
            verify(arrowStart >= labelStart + advance(label.text, label.font) - 0.6,
                   "The atom type symbol stays clear of the selector arrow");
            const typeWidth = Math.max(naturalInk(head[2]), arrowStart + advance(arrowLabel.text, arrowLabel.font));
            const typeCeiling = Math.max(typeWidth, EaStyle.Sizes.fontPixelSize * 4.5) + EaStyle.Sizes.tableColumnSpacing * 6;

            verify(wyckoff.indicator !== null && wyckoff.indicator.visible, "The Wyckoff selector retains its declared arrow");
            compare(wyckoff.indicator.text, "\uf0d7", "The Wyckoff selector keeps the pinned caret");
            compare(wyckoff.indicator.font.family, EaStyle.Fonts.iconsFamily, "The Wyckoff caret uses its declared icon face");
            const arrow = advance("\uf0d7", wyckoff.indicator.font);
            for (const cells of [body, head]) {
                const before = cells[5], code = cells[6];
                compare(code.horizontalAlignment, Text.AlignRight, "The Wyckoff column and title align right (T9)");
                const afterNumber = before.mapToItem(code, before.width - before.rightPadding, 0).x;
                fuzzyCompare(code.leftPadding - afterNumber, positionFont.pixelSize * 1.5, 1,
                    "The Wyckoff column reserves the owner's one-and-a-half-em gap (T1, T9)");
            }
            verify(Math.abs(wyckoff.indicator.width - arrow) < 1, "The caret width fits its glyph");
            compare(wyckoff.padding, 0, "The Wyckoff selector keeps the pinned padding");
            compare(wyckoff.spacing, 0, "The Wyckoff selector keeps the pinned spacing");
            compare(wyckoff.leftPadding, 0, "The Wyckoff selector keeps its left padding");
            verify(Math.abs(wyckoff.rightPadding - arrow) < 1, "The Wyckoff selector reserves its caret width");
            return [
                {column: 2, minimum: typeWidth, maximum: typeCeiling},
                {column: 6, minimum: Math.max(naturalInk(head[6]), widestPosition + arrow),
                    maximum: Math.max(widestPosition, advance("WP", positionFont)) + EaStyle.Sizes.fontPixelSize * 2.5}
            ];
        }
        function fixedColumns(data, head) {
            const fixed = [];
            const experiment = data.tag.startsWith("experiments");
            for (const column of data.actions)
                fixed.push({column, width: EaStyle.Sizes.tableRowHeight
                    - EaStyle.Sizes.tableColumnSpacing + cellMargin()});
            if (experiment) {
                fixed.push({column: 1, width: AppSizes.tableControlWidth});
                const fit = advance("Fitted", Qt.font({
                    family: EaStyle.Fonts.fontFamily, pixelSize: EaStyle.Sizes.fontPixelSize
                })) + 2 * AppSizes.tableCellMargin;
                fixed.push({column: 2, width: fit});
            }
            return fixed;
        }
        function inkBounds(cell, table) {
            let left = Infinity, right = -Infinity;
            for (const item of Render.texts(cell)) {
                const needed = advance(Probe.plainText(item.text), item.font);
                const room = item.width - item.leftPadding - item.rightPadding;
                const spare = Math.max(0, room - needed);
                const inset = item.horizontalAlignment === Text.AlignRight ? spare
                    : item.horizontalAlignment === Text.AlignHCenter ? spare / 2 : 0;
                const start = item.mapToItem(table, 0, 0).x + item.leftPadding + inset;
                left = Math.min(left, start);
                right = Math.max(right, start + needed);
            }
            return left < Infinity ? {left, right} : null;
        }
        function policyRecord(table, body, head, fixed, selectors) {
            const capture = cell => ({width: cell.width, x: cell.mapToItem(table, 0, 0).x,
                alignment: cell.horizontalAlignment, ink: inkBounds(cell, table),
                shown: cell.visible && cell.opacity > 0,
                padding: paddingObservation(cell),
                nestedPadding: Render.texts(cell).map(paddingObservation).filter(pad => pad !== null)});
            return {width: table.width, sideways: table.scrollsSideways,
                body: body.map(capture), head: head.map(capture), fixed, selectors,
                declaredKinds: table.columnKinds.slice()};
        }
        function numberRoom(cell) {
            return cell.width - cell.padding.left - cell.padding.right;
        }
        function numberReserve(data, record, side, column) {
            // T5 includes the mark in the reserve. T4's empty filler is after
            // the reserve and disappears when the table scrolls.
            const spare = column === data.elasticColumn && !record.sideways
                ? Math.max(0, record.head[column].padding.right - cellMargin()) : 0;
            return record[side][column].width - spare;
        }
        function numericErrors(data, record) {
            const errors = [];
            for (const [kind, columns] of Object.entries(data.numericGroups)) {
                if (columns.some(column => record.declaredKinds[column] !== kind))
                    errors.push(`The consumer must declare ${kind} for authored columns ${columns}`);
                if (columns.length < 2)
                    continue;
                for (const owner of ["body", "head"]) {
                    const widths = columns.map(column => numberReserve(data, record, owner, column));
                    if (Math.max(...widths) - Math.min(...widths) > 1)
                        errors.push(`Same-kind numbers have unequal reserved widths (${owner} ${kind}: ${widths})`);
                }
            }
            return errors;
        }
        function policyErrors(data, record) {
            const errors = [];
            if (record.body.length !== data.count || record.head.length !== data.count)
                return ["column population"];
            for (const cell of record.body.concat(record.head))
                if (!Number.isFinite(cell.width) || !Number.isFinite(cell.x) || cell.width < 0)
                    return ["invalid measured geometry"];
            errors.push(...chromeErrors(data, record));
            for (let column = 0; column < data.count; ++column) {
                if (Math.abs(record.body[column].width - record.head[column].width) >= 0.6
                        || Math.abs(record.body[column].x - record.head[column].x) >= 0.6)
                    errors.push("header/body boundary");
            }
            for (const fixed of record.fixed)
                if (Math.abs(record.body[fixed.column].width - fixed.width) >= 0.6)
                    errors.push("declared fixed size");
            for (const selector of record.selectors)
                if (!Number.isFinite(selector.minimum) || !Number.isFinite(selector.maximum)
                        || selector.minimum < 0 || selector.maximum < selector.minimum
                        || record.body[selector.column].width + 0.6 < selector.minimum
                        || record.body[selector.column].width > selector.maximum + 0.6)
                    errors.push("measured selector compactness");
            for (const column of data.flex)
                if (record.body[column].alignment !== record.head[column].alignment)
                    errors.push("scientific header/body alignment");
            errors.push(...numericErrors(data, record));
            for (const action of data.actions) {
                const cell = record.body[action];
                if (data.pinned && cell.x + cell.width > record.width + 0.6)
                    continue; // An allowed overflow is checked after scrolling the actual view.
                if (cell.x + cell.width > record.width + 0.6
                        || record.width - cell.x - cell.width > EaStyle.Sizes.tableColumnSpacing + 0.6)
                    errors.push("trailing action leaves the right edge");
            }
            return errors;
        }
        function transitionErrors(data, first, second) {
            const errors = policyErrors(data, first).concat(policyErrors(data, second));
            if (errors.includes("column population") || errors.includes("invalid measured geometry"))
                return errors;
            if (first.roomy && second.roomy) {
                let rounding = 0;
                for (let column = 0; column < data.count; ++column) {
                    if (column === data.elasticColumn)
                        continue;
                    const change = second.body[column].width - first.body[column].width;
                    const limit = data.pinned && data.flex.includes(column) ? 1 : 0.6;
                    if (Math.abs(change) > limit)
                        errors.push("known column absorbs spare width");
                    rounding += change;
                }
                if (data.elasticColumn >= 0) {
                    const gain = second.body[data.elasticColumn].width - first.body[data.elasticColumn].width;
                    if (Math.abs(gain - (second.width - first.width - rounding)) >= 0.6)
                        errors.push("declared elastic column does not receive spare width");
                    if (data.kinds[data.elasticColumn] === "number") {
                        for (const owner of ["body", "head"]) {
                            const narrow = first[owner][data.elasticColumn];
                            const wide = second[owner][data.elasticColumn];
                            if (Math.abs(wide.padding.right - narrow.padding.right - gain) >= (data.pinned ? 1.01 : 0.6))
                                errors.push("spare width changes the numeric content viewport");
                        }
                    }
                }
            }
            return errors;
        }
        function armPolicyEscapes(data, first, second) {
            const copy = () => JSON.parse(JSON.stringify(second));
            let broken = copy();
            broken.body[0].width = NaN;
            verify(policyErrors(data, broken).includes("invalid measured geometry"), "Non-finite observation data cannot silently satisfy numeric geometry comparisons");
            broken = copy();
            broken.head[0].x += 1;
            verify(policyErrors(data, broken).includes("header/body boundary"), "A real observation with a shifted header cannot satisfy the geometry observer");
            broken = copy();
            const removed = data.tag.startsWith("experiments") ? 5 : data.count - 1;
            broken.body.splice(removed, 1);
            broken.head.splice(removed, 1);
            verify(policyErrors(data, broken).includes("column population"), "Removing a declared column cannot satisfy the complete column observer");
            const double = Object.values(data.numericGroups).find(columns => columns.length > 1);
            if (double) {
                broken = copy();
                broken.declaredKinds[double[0]] = "text";
                verify(numericErrors(data, broken).some(error => error.startsWith("The consumer must declare")),
                    "Reclassifying a number cannot remove it from an authored equality group");
                broken = copy();
                broken.body[double[0]].width += 2;
                broken.head[double[0]].width += 2;
                verify(numericErrors(data, broken).some(error => error.startsWith("Same-kind numbers")),
                    "Matching header and body cannot hide unequal widths within a numeric kind");
            }
            for (const fixed of second.fixed) {
                broken = copy();
                broken.body[fixed.column].width *= 2;
                broken.head[fixed.column].width *= 2;
                verify(policyErrors(data, broken).includes("declared fixed size"), "An enlarged action, display icon or Fit slot cannot pass the independent declared-size check");
            }
            for (const selector of second.selectors) {
                broken = copy();
                broken.body[selector.column].width = selector.minimum - 2;
                broken.head[selector.column].width = selector.minimum - 2;
                verify(policyErrors(data, broken).includes("measured selector compactness"), "A selector that loses its independently measured option, icon or arrow room is refused");
                broken = copy();
                broken.body[selector.column].width = selector.maximum + 2;
                broken.head[selector.column].width = selector.maximum + 2;
                verify(policyErrors(data, broken).includes("measured selector compactness"), "A selector wider than its independently measured vocabulary and chrome is refused");
            }
            broken = copy();
            for (let column = 1; column < data.count; ++column) {
                const kind = data.kinds[column];
                if (kind !== "text" && kind !== "number")
                    continue;
                broken = copy();
                for (const owner of ["body", "head"])
                    broken[owner][column].alignment = sourceAlignment(kind) === Text.AlignLeft ? Text.AlignRight : Text.AlignLeft;
                verify(policyErrors(data, broken).includes("source-kind alignment"),
                    "Matching wrong header/body alignment cannot defeat the independent declared kind");
                broken = copy();
                for (const owner of ["body", "head"]) {
                    const side = kind === "text" || column === data.elasticColumn ? "left" : "right";
                    broken[owner][column].padding[side] += EaStyle.Sizes.tableColumnSpacing;
                    broken[owner][column].width += EaStyle.Sizes.tableColumnSpacing;
                }
                verify(policyErrors(data, broken).includes("source-owned cell chrome"),
                    "A cell cannot grow both padding and width to manufacture its expected budget");
            }
            if (first.roomy && second.roomy) {
                const fixedData = data.flex.find(column => column !== data.elasticColumn) ?? data.idColumn;
                verify(fixedData >= 0, "The spare-width control addresses a known-width data column");
                broken = copy();
                broken.body[fixedData].width += 2;
                broken.head[fixedData].width += 2;
                verify(transitionErrors(data, first, broken).includes("known column absorbs spare width"),
                       "Matching headers cannot conceal spare width added to fixed scientific data");
            }
            for (const action of data.actions) {
                broken = copy();
                broken.body[action].x -= 3 * EaStyle.Sizes.tableColumnSpacing + 2;
                broken.head[action].x = broken.body[action].x;
                verify(policyErrors(data, broken).includes("trailing action leaves the right edge"),
                       "A synchronized action and header cannot hide a real trailing gap");
            }
        }
        function test_actual_pending_fit_is_not_settled_geometry() {
            const p = parameter();
            rows.append({id: "queued", position: 12, intensity: p});
            const group = createTemporaryObject(background, surface, {
                width: 800, experiment: Session.project.currentExperiment});
            verify(group !== null, "The queue exercise uses the actual loaded background component");
            const table = Ui.find(group, "background.list");
            verify(table !== null, "The queue exercise reaches its genuine table owner");
            table.width = 800;
            table.sourceModel = rows;
            table.forceLayout();
            settleGeometry(table);
            verify(!table.columnFitLife.queued, "The genuine table is quiet before the explicit public scheduling request");
            table.scheduleFitColumns();
            console.log("TABLE_POLICY_PENDING " + JSON.stringify({alive: table.columnFitLife.alive,
                queued: table.columnFitLife.queued, refitting: table.refitting}));
            verify(table.columnFitLife.queued, "The actual public scheduling door really arms a pending callback");
            verify(!geometrySettled(table), "The geometry readiness observer refuses that genuine pending callback");
            settleGeometry(table);
            verify(!table.columnFitLife.queued && !table.refitting, "The ordinary callback returns to truthful settled geometry under the same bound");
        }
        function geometryCells(root, kind) {
            const cells = Render.cells(root);
            if (cells.length === 0)
                return cells;
            if (kind === "atoms" || kind === "background")
                return Array.from(cells[0].parent.children);
            if (kind === "reflections")
                return cells.filter(cell => cell.visible);
            return cells;
        }
        function cellEdge(cell, table, offset = 0) {
            return cell.mapToItem(table, offset, 0).x;
        }
        function scrollFrame(table, distance) {
            table.contentX = table.originX + distance;
            verify(waitForRendering(table), "The production table draws at the requested scroll position");
        }
        function checkVisibleScrollCell(cell, table, description) {
            const left = cellEdge(cell, table), right = cellEdge(cell, table, cell.width);
            const top = cell.mapToItem(table, 0, 0).y, bottom = cell.mapToItem(table, 0, cell.height).y;
            verify(cell.visible && cell.opacity === 1 && cell.width > 0 && cell.height > 0
                    && left >= -0.05 && right <= table.width + 0.05
                    && top >= -0.05 && bottom <= table.height + 0.05,
                `${description} is visible, opaque and inside the scroll viewport`);
            const text = inkBounds(cell, table);
            verify(!text || (text.left >= left - 0.6 && text.right <= right + 0.6),
                `${description} keeps the whole visible text inside its own borders`);
        }
        function checkWholeScrollNumber(cell, title, uid, expected, units) {
            const text = Probe.plainText(cell.text);
            compare(Ui.numericText(text), expected, `The visible ${uid} number is the authored value`);
            const room = item => item.width - item.leftPadding - item.rightPadding;
            const fits = (label, font, available) => {
                ink.text = label;
                ink.font = font;
                return fixedInkViewportFits(available, ink.advanceWidth);
            };
            verify(!text.includes("…") && fits(text, cell.font, room(cell)),
                `The complete ${uid} number fits its actual viewport`);
            compare(title.uid, uid, "The number sits under its independently identified header");
            const forms = Session.labelForms(uid);
            const unit = units ? Session.units(uid) : "";
            const suffix = unit ? ` (${unit})` : "";
            const labels = [Session.parameterTitle(uid), forms.longText, forms.shortText]
                .filter(Boolean).map(label => Probe.plainText(label + suffix));
            if (title.form === "icon") {
                verify(forms.icon && Render.texts(title).some(item => item.text === forms.icon
                    && fits(item.text, item.font, room(title))),
                    `The whole registered ${uid} header icon fits its viewport`);
            } else {
                const label = Probe.plainText(title.text);
                verify(labels.includes(label) && !label.includes("…")
                    && fits(label, title.font, room(title)),
                    `The ${uid} header shows a whole registered form (${label} in ${room(title)} px)`);
            }
        }
        function checkScrollableEnd(data, table, body, head, authored = false) {
            verify(table.scrollsInSidebar && table.scrollsSideways && table.contentWidth > table.width,
                "A permitted overflow has a real horizontal scroll range");
            const start = table.contentX - table.originX;
            const end = table.contentWidth - table.width;
            const lastNumber = data.flex[data.flex.length - 1];
            compare(body.length, data.count, "The scroll row has all declared cells");
            compare(head.length, data.count, "The scroll header has all declared cells");
            const leading = [body, head].map(cells => cells.slice(0, data.pinned)
                .map(cell => cellEdge(cell, table)));
            const widths = [body, head].map(cells => cells.map(cell => cell.width));
            for (const distance of [0, end / 2, end]) {
                scrollFrame(table, distance);
                for (const [owner, cells] of [body, head].entries()) {
                    for (let column = 0; column < cells.length; ++column)
                        fuzzyCompare(cells[column].width, widths[owner][column], 0.6,
                            `Scroll position ${distance} preserves the width of column ${column}`);
                    for (let column = 0; column < data.pinned; ++column) {
                        fuzzyCompare(cellEdge(cells[column], table), leading[owner][column], 0.6,
                            "The pinned number and identity keep their places in both header and body");
                        checkVisibleScrollCell(cells[column], table, `Pinned column ${column}`);
                    }
                }
                if (authored) {
                    compare(Probe.plainText(body[0].text), "1", "The pinned row number stays whole");
                    compare(Probe.plainText(body[1].text), data.tag.startsWith("atoms") ? "r0" : "1 0 0",
                        "The pinned identity stays whole");
                }
                let shown = 0;
                for (let column = data.pinned; column < body.length; ++column) {
                    const cell = body[column], title = head[column];
                    const pin = body[data.pinned - 1];
                    const left = cellEdge(cell, table), right = cellEdge(cell, table, cell.width);
                    const whole = left >= cellEdge(pin, table, pin.width) - 0.05 && right <= table.width + 0.05;
                    fuzzyCompare(cellEdge(title, table), left, 0.6, "A cell and its header scroll together");
                    if (whole) {
                        checkVisibleScrollCell(cell, table, `Body column ${column} at scroll position ${distance}`);
                        checkVisibleScrollCell(title, table, `Header column ${column} at scroll position ${distance}`);
                        if (data.scrollNumbers[column]) {
                            ++shown;
                            if (authored)
                                checkWholeScrollNumber(cell, title, ...data.scrollNumbers[column]);
                        }
                    } else {
                        verify(!cell.visible || cell.opacity === 0, `Covered cell ${column} draws nothing`);
                        verify(!title.visible || title.opacity === 0, `Covered header ${column} draws nothing`);
                    }
                }
                verify(shown > 0, "The scroll position shows at least one authored number beneath its header");
            }
            verify(table.atXEnd, "The production viewport reaches its right edge");
            compare(body[lastNumber].opacity, 1, "The last whole number is reachable");
            for (const column of data.actions) {
                const action = body[column];
                verify(action.opacity === 1 && cellEdge(action, table, action.width) <= table.width + 0.6,
                    "The actual trailing button is wholly visible at the scroll end");
            }
            scrollFrame(table, start);
        }
        function pressBehindScrollCover(table, row, cell, edge, button = false) {
            table.selectWithModifiers(1, Qt.NoModifier);
            table.currentIndex = 1;
            verify(table.isSelected(1) && !table.isSelected(row.index), "The other row is selected before the covered press");
            const end = table.contentWidth - table.width;
            const distance = cellEdge(cell, table, cell.width / 2) - table.originX + table.contentX - edge;
            verify(distance > 0 && distance < end, "The scroll range can deliberately cover half the target cell");
            scrollFrame(table, distance);
            compare(cell.opacity, 0, "The pressed cell is hidden behind the viewport edge");
            const offset = edge === table.width ? cell.width / 8 : 3 * cell.width / 4;
            const local = Qt.point(offset, cell.height / 2);
            const point = cell.mapToItem(table, local.x, local.y);
            const originalCount = Session.project.currentStructure.atomSites.count;
            let activated = false;
            const noteActivation = () => activated = true;
            const activation = button ? cell.pressedChanged : cell.popupOpenChanged;
            activation.connect(noteActivation);
            try {
                const receiver = Ui.pointerCover(surface.Window.window, cell, local);
                verify(receiver.startsWith("table.cellCover"), `The press is aimed at the masked row (${receiver})`);
                mousePress(table, point.x, point.y);
                try {
                    tryVerify(() => Render.descendants(row).some(item =>
                        item.objectName === "table.cellCover" && item.row === row && item.pressed), 2000,
                        `The row cover receives the physical press over ${cell.objectName}`);
                } finally {
                    mouseRelease(table, point.x, point.y);
                }
                verify(!activated && !cell.activeFocus,
                    "A hidden cell cannot receive a button press or enter an editor");
                compare(Session.project.currentStructure.atomSites.count, originalCount,
                    "The masked press leaves all real atom sites present");
                tryVerify(() => table.isSelected(row.index) && !table.isSelected(1), 2000,
                    `The covered click selects row ${row.index} through ${cell.objectName}`);
            } finally {
                activation.disconnect(noteActivation);
                scrollFrame(table, 0);
            }
        }
        function test_whole_number_at_horizontal_end_data() {
            return test_actual_column_geometry_data().filter(data => data.pinned && data.rows === 12);
        }
        function test_whole_number_at_horizontal_end(data) {
            const width = 210;
            const kind = data.tag.split("-")[0];
            const {table} = createGeometryFixture(data, width, kind === "atoms");
            paintedGeometry(table, data, width, "model publication", () => publishGeometryRows(table),
                () => geometrySettled(table));
            const row = table.itemAtIndex(0);
            const body = geometryCells(row, kind);
            const head = geometryCells(table.headerItem, kind);
            const kindErrors = numericErrors(data, policyRecord(table, body, head, [], []));
            checkScrollableEnd(data, table, body, head, true);
            if (kind === "atoms") {
                const pin = body[data.pinned - 1];
                pressBehindScrollCover(table, row, body[4], cellEdge(pin, table, pin.width));
                pressBehindScrollCover(table, row, body[7], table.width);
                pressBehindScrollCover(table, row, body[8], table.width, true);
            }
            compare(kindErrors.join(", "), "", "The narrow table preserves the fixture's declared equal number groups");
        }
        function test_actual_column_geometry_data() {
            const kinds = [
                {
                    tag: "atoms",
                    numericGroups: {value: [3, 4, 5, 7]},
                    // Li1 in the authored table_display structure.
                    scrollNumbers: {
                        3: ["atom_site.fract_x", 0, false], 4: ["atom_site.fract_y", 0, false],
                        5: ["atom_site.fract_z", 0, false], 7: ["atom_site.occupancy", 1, false]
                    },
                    kinds: ["numbering", "text", "selector", "number", "number", "number", "selector", "number", "icon"],
                    expectedPolicy: "equal",
                    pinned: 2,
                    actions: [8],
                    component: atoms,
                    table: "atomSites.list",
                    count: 9,
                    flex: [3, 4, 5, 7],
                    idColumn: 1,
                    elasticColumn: 7,
                    icons: [8]
                },
                {
                    tag: "experiments",
                    numericGroups: {},
                    expandedGroupBoxOwner: true,
                    kinds: ["numbering", "icon", "icon", "experiment-name", "selector", "selector", "selector", "icon"],
                    expectedPolicy: "content",
                    actions: [7],
                    component: experiments,
                    table: "experiments.list",
                    count: 8,
                    flex: [4, 5],
                    idColumn: 3,
                    icons: [1, 2, 7]
                },
                {
                    tag: "background",
                    numericGroups: {number: [2], value: [3]},
                    kinds: ["numbering", "text", "number", "number", "spacer", "icon"],
                    expectedPolicy: "content",
                    actions: [5],
                    component: background,
                    table: "background.list",
                    count: 6,
                    flex: [2, 3],
                    idColumn: 1,
                    elasticColumn: 4,
                    idUsesSpare: true,
                    icons: [5]
                },
                {
                    tag: "exclusions",
                    numericGroups: {number: [2, 3]},
                    kinds: ["numbering", "text", "number", "number", "spacer", "icon"],
                    expectedPolicy: "content",
                    actions: [5],
                    component: exclusions,
                    table: "excludedRegions.list",
                    count: 6,
                    flex: [2, 3],
                    idColumn: 1,
                    elasticColumn: 4,
                    idUsesSpare: true,
                    icons: [5]
                },
                {
                    tag: "orientation",
                    numericGroups: {short: [3, 4, 5], value: [6, 7]},
                    kinds: ["numbering", "icon", "selector", "text", "text", "text", "number", "number", "icon"],
                    expectedPolicy: "content",
                    actions: [8],
                    component: orientation,
                    table: "preferredOrientation.list",
                    count: 9,
                    flex: [3, 4, 5, 6, 7],
                    idColumn: 2,
                    elasticColumn: 7,
                    icons: [1, 8]
                },
                {
                    tag: "reflections",
                    numericGroups: {number: [2, 3, 4]},
                    // The authored reflection's d, 2θ and F² from createGeometryFixture.
                    scrollNumbers: {
                        2: ["refln.d_spacing", 3.4, true], 3: ["refln.two_theta", 12, true],
                        4: ["refln.f_squared_calc", 123.4, false]
                    },
                    pinned: 2,
                    kinds: ["numbering", "text", "number", "number", "number"],
                    expectedPolicy: "content",
                    actions: [],
                    component: reflections,
                    table: "reflections.list",
                    count: 5,
                    flex: [1, 2, 3, 4],
                    idColumn: -1,
                    icons: []
                }
            ];
            const result = [];
            for (const kind of kinds)
                for (const count of [12, 112])
                    result.push(Object.assign({}, kind, {
                        tag: kind.tag + "-" + count,
                        elasticColumn: kind.tag === "experiments" ? 6 : (kind.elasticColumn ?? kind.idColumn),
                        rows: count
                    }));
            return result;
        }
        function createGeometryFixture(data, width, atomScroll = false) {
            const p = parameter();
            // The scroll row uses a real atom's coordinates and occupancy, not the
            // general geometry fixture's deliberately oversized intensity value.
            const atomSites = atomScroll ? Session.project.currentStructure.atomSites : null;
            const atomValue = role => atomSites ? atomSites.item(0, role) : p;
            const experiment = data.tag.startsWith("experiments") ? {
                datasetCount: 1, bankCount: 1, banked: false, firstDataset: 0,
                fittedCount: 0, pendingData: "", typeTags: null,
                datasetsTag: Object.assign({}, Session.tag("fittingMode", "single"), {label: "×1"})
            } : {};
            const seed = {
                id: "row",
                label: "row",
                typeSymbol: "Si",
                wyckoffLetter: "a",
                fractX: atomValue("fractX"),
                fractY: atomValue("fractY"),
                fractZ: atomValue("fractZ"),
                occupancy: atomValue("occupancy"),
                name: "bank",
                experiment: Session.project.currentExperiment,
                fitOutcome: "",
                file: "pattern.dat",
                extracted: [],
                isTemplate: false,
                position: 12,
                intensity: p,
                start: 10,
                end: 20,
                waiting: false,
                refused: false,
                structureId: "phase",
                colorIndex: 0,
                axis: "",
                indexH: 1,
                indexK: 0,
                indexL: 0,
                marchR: p,
                marchRandomFract: p,
                hkl: "1 0 0",
                dSpacing: 3.4,
                fSquaredCalc: 123.4
            };
            for (let i = 0; i < data.rows; ++i)
                rows.append(Object.assign({}, experiment, seed, {
                    id: "r" + i,
                    label: "r" + i,
                    name: "r" + i,
                    structureId: "r" + i
                }));
            const group = createTemporaryObject(data.component, surface, {
                width: width
            });
            verify(group !== null, "Every owner-named table is the production component");
            if (data.tag.startsWith("atoms"))
                group.structure = Session.project.currentStructure;
            else if (data.tag.startsWith("experiments"))
                group.project = Session.project;
            else
                group.experiment = Session.project.currentExperiment;
            const table = group.objectName === data.table ? group : Ui.find(group, data.table);
            verify(table !== null, "The production table consumer is discoverable");
            table.width = width;
            return {group, table};
        }
        function publishGeometryRows(table) {
            table.sourceModel = rows;
            // These stand-alone fixtures need a viewport that crosses a real row.
            table.roomHeight = table.heightFor(4.5);
        }
        function initialGeometry(table, row, kind, visible) {
            if (!visible)
                return {visible: false};
            const body = row && row.visible && row.width > 0 && row.height > 0 ? geometryCells(row, kind) : [];
            const head = geometryCells(table.headerItem, kind);
            const next = table.itemAtIndex(4);
            return {
                visible: true,
                record: policyRecord(table, body, head, [], []),
                height: table.height,
                halfRow: next ? (table.height - next.mapToItem(table, 0, 0).y) / next.height : -1
            };
        }
        function checkFirstGeometry(data, frames) {
            verify(frames.length > 0, "The large fixture has an observed first drawn frame");
            const first = frames[0];
            verify(first.record.body.length > 0, "The first visible frame has a body. An empty table is a drawn frame");
            compare(first.record.body.length, data.count, "The first visible frame draws all authored body columns");
            compare(first.record.head.length, data.count, "The first frame draws all authored header columns");
            const numericColumns = Object.values(data.numericGroups).reduce((all, cols) => all.concat(cols), []);
            let nameWidth = first.record.body[data.idColumn].width;
            let widened = false;
            for (const [index, frame] of frames.entries()) {
                verify(frame.visible, `Frame ${index + 1} keeps the published table visible with its height`);
                const record = frame.record;
                compare(numericErrors(data, record).join(", "), "",
                    `Frame ${index + 1} has the independently declared same-kind number widths`);
                fuzzyCompare(frame.height, first.height, 0.6, "T7 keeps the height of the first drawn frame");
                verify(Math.abs(frame.halfRow - 0.5) < 0.06, "T7 draws the authored half of the fifth row from the first frame");
                compare(record.body.length, data.count, "The drawn frame retains all body columns");
                compare(record.head.length, data.count, "The drawn frame retains all header columns");
                for (const col of numericColumns) {
                    const body = record.body[col], head = record.head[col];
                    fuzzyCompare(head.x, body.x, 0.6, `Frame ${index + 1} aligns scientific header ${col} with its column`);
                    fuzzyCompare(head.width, body.width, 0.6, `Frame ${index + 1} matches the width of scientific column ${col}`);
                }
                const nextNameWidth = record.body[data.idColumn].width;
                const nameGrowth = nextNameWidth - first.record.body[data.idColumn].width;
                for (const side of ["body", "head"]) {
                    const cells = record[side], baseline = first.record[side];
                    const filler = data.elasticColumn;
                    const spareChange = filler > data.idColumn ? cells[filler].width - baseline[filler].width : 0;
                    verify(spareChange <= 0.6 && spareChange >= -nameGrowth - 0.6,
                        `Frame ${index + 1} only takes spare width for the wider name`);
                    for (let col = 0; col < data.count; ++col) {
                        const cell = cells[col];
                        const shift = (col > data.idColumn ? nameGrowth : 0) + (col > filler ? spareChange : 0);
                        fuzzyCompare(cell.x, baseline[col].x + shift, 0.6,
                            `Column ${col} in frame ${index + 1} only moves for a wider name`);
                        if (col === data.idColumn) {
                            fuzzyCompare(cell.width, nextNameWidth, 0.6, "The name width matches its header");
                            continue;
                        }
                        if (!numericColumns.includes(col)) {
                            fuzzyCompare(cell.width, first.record[side][col].width, 0.6,
                                `T6 keeps non-name column ${col} at its first drawn width`);
                            continue;
                        }
                        verify(cell.shown && numberRoom(cell) > 0 && cell.ink && cell.ink.right <= cell.x + cell.width + 0.6,
                            `Frame ${index + 1} shows the whole number or header in column ${col}`);
                        fuzzyCompare(numberReserve(data, record, side, col),
                            numberReserve(data, first.record, side, col), 0.6,
                            `T6 leaves scientific column ${col} at its first drawn width`);
                    }
                }
                if (Math.abs(nextNameWidth - nameWidth) > 0.6) {
                    verify(!widened && nextNameWidth > nameWidth, "T6 allows one late widening of the name column");
                    widened = true;
                    nameWidth = nextNameWidth;
                }
            }
        }
        function test_actual_column_geometry(data) {
            const kind = data.tag.split("-")[0];
            const {group, table} = createGeometryFixture(data, 610);
            const expandedOwner = data.expandedGroupBoxOwner ? group : null;
            const offscreenFixture = data.rows === 112 && (kind === "atoms" || kind === "orientation");
            const initialFrames = [];
            paintedGeometry(table, data, 610, "model publication", () => publishGeometryRows(table),
                () => offscreenFixture || geometrySettled(table, expandedOwner),
                offscreenFixture ? (row, visible) => initialFrames.push(initialGeometry(table, row, kind, visible)) : null,
                offscreenFixture ? () => table.measuredCount === data.rows
                    && table.measuredRevision === table.modelRevision && !table.measureRunning
                    && geometrySettled(table, expandedOwner) : null);
            if (offscreenFixture)
                checkFirstGeometry(data, initialFrames);
            const widths = [], records = [], seenIdentifiers = [];
            for (const width of [610, 930]) {
                if (width !== table.width)
                    paintedGeometry(table, data, width, "width change", () => {
                        group.width = width;
                        table.width = width;
                        table.forceLayout();
                    }, () => geometrySettled(table, expandedOwner));
                const delegate = table.itemAtIndex(0);
                verify(delegate !== null, "The actual first delegate exists");
                const body = geometryCells(delegate, kind), head = geometryCells(table.headerItem, kind);
                if (data.idColumn >= 0 && data.expectedPolicy !== "equal")
                    rememberShownIdentifiers(data, table, seenIdentifiers);
                compare(body.length, data.count, "The rendered row has every declared column");
                compare(head.length, data.count, "The rendered header has every declared column");
                for (let i = 0; i < body.length; ++i) {
                    verify(Math.abs(body[i].width - head[i].width) < 0.6, "Header and delegate receive the same actual width");
                    verify(Math.abs(body[i].mapToItem(table, 0, 0).x - head[i].mapToItem(table, 0, 0).x) < 0.6, "Actual header and row column boundaries align");
                }
                ink.font = Qt.font({
                    family: EaStyle.Fonts.fontFamily,
                    pixelSize: EaStyle.Sizes.fontPixelSize
                });
                ink.text = String(data.rows);
                const needed = Math.ceil(ink.advanceWidth);
                verify(body[0].width >= needed && body[0].width <= needed + body[0].font.pixelSize + 1, "Numbering fits the independently measured longest supplied number with at most one em padding");
                const fixed = fixedColumns(data, head);
                const selectors = data.expectedPolicy === "equal" ? selectorBounds(group, body, head) : [];
                const margin = 3 * EaStyle.Sizes.tableColumnSpacing;
                let naturalTotal = 0;
                const needs = [], naturalInkNeeds = [];
                const rowSpacing = body[0].parent.spacing;
                verify(typeof rowSpacing === "number" && rowSpacing >= 0, "The actual row supplies its declared nonnegative layout spacing");
                for (let column = 0; column < body.length; ++column) {
                    const fixedColumn = fixed.find(item => item.column === column);
                    const selector = selectors.find(item => item.column === column);
                    if (fixedColumn) {
                        needs[column] = fixedColumn.width;
                        naturalTotal += needs[column];
                    } else if (selector) {
                        needs[column] = selector.minimum + margin;
                        naturalTotal += needs[column];
                    } else if (column === 0) {
                        needs[column] = needed + 2 * AppSizes.fieldSpacing;
                        naturalTotal += needs[column];
                    } else {
                        let natural = naturalCellNeed(data, column, body[column], head[column]);
                        if (column === data.idColumn)
                            natural = Math.max(natural, suppliedIdentifierNeed(identifierInputs(data, seenIdentifiers), identityText(data, body[column]).font)
                                + declaredChrome(data, column, "body"));
                        needs[column] = natural + margin;
                        naturalInkNeeds[column] = natural;
                        naturalTotal += needs[column];
                    }
                }
                const roomy = naturalTotal + rowSpacing * (data.count - 1) <= width;
                console.log("TABLE_POLICY_NATURAL " + JSON.stringify({tag: data.tag, width, naturalTotal, rowSpacing, roomy, needs, fixed, selectors}));
                verify(width !== 930 || roomy, "The authored wide viewport genuinely has room for independent natural content, declared chrome and margins");
                for (let column = 0; column < body.length; ++column) {
                    if (roomy && naturalInkNeeds[column] !== undefined) {
                        verify(body[column].width + 0.6 >= naturalInkNeeds[column], "Roomy columns retain independent complete header/content ink and source-owned chrome");
                    }
                }
                const record = policyRecord(table, body, head, fixed, selectors);
                record.roomy = roomy;
                record.needs = needs;
                console.log("TABLE_POLICY " + JSON.stringify({tag: data.tag, consumer: data.table, record}));
                compare(policyErrors(data, record).join(", "), "", "The actual geometry follows the independently declared per-kind policy");
                records.push(record);
                for (const column of data.icons) {
                    assertCellInkFits(body[column]);
                }
                if (data.tag.startsWith("atoms")) {
                    ink.font = Qt.font({
                        family: EaStyle.Fonts.fontFamily,
                        pixelSize: EaStyle.Sizes.fontPixelSize
                    });
                    ink.text = "Si";
                    verify(body[2].width >= Math.ceil(ink.advanceWidth) + ink.font.pixelSize * 1.5, "The type column fits the independently supplied silicon symbol, an atom icon and their spacing");
                    assertCellInkFits(head[2]);
                    assertCellInkFits(body[2]);
                    assertSuppliedTextFits(body[6], "a", "WP");
                    assertCellInkFits(head[6]);
                }
                if (data.idColumn >= 0) {
                    assertCellInkFits(head[data.idColumn]);
                    for (const authored of identifierInputs(data, seenIdentifiers))
                        assertSuppliedTextFits(body[data.idColumn], authored, identityTitle(data));
                    compare(identityText(data, body[data.idColumn]).horizontalAlignment, Text.AlignLeft, "Identifiers align left across the loop tables");
                }
                if (data.tag.startsWith("background") || data.tag.startsWith("exclusions") || data.tag.startsWith("orientation")) {
                    const uid = data.tag.startsWith("background") ? "background.id"
                        : data.tag.startsWith("exclusions") ? "excluded_region.id" : "preferred_orientation.structure_id";
                    compare(head[data.idColumn].uid, uid, "Each stored identity keeps its actual source-declared semantic header");
                    compare(head[data.idColumn].text, Session.label(uid), "The declared ID or Structure heading remains visible");
                }
                for (const column of data.flex) {
                    const alignment = data.tag.startsWith("experiments") ? Text.AlignLeft
                        : sourceAlignment(data.kinds[column]);
                    compare(body[column].horizontalAlignment, alignment, "Scientific columns retain their declared numeric or text alignment");
                    compare(head[column].horizontalAlignment, alignment, "Scientific headers retain the corresponding independently declared alignment");
                }
                widths.push(body.map(item => item.width));
                const last = body[body.length - 1].mapToItem(table, body[body.length - 1].width, 0).x;
                if (data.pinned && last > table.width + 0.6)
                    checkScrollableEnd(data, table, body, head);
                else
                    verify(last <= table.width + 0.6, "Rendered columns stay inside the table without clipping its right edge");
                const next = table.itemAtIndex(4);
                verify(next !== null, "Each page consumer instantiates its next scrolling row");
                Boundary.check(test, table, next, surface);
            }
            if (data.idColumn >= 0) {
                const longName = "long.identifier.".repeat(100);
                paintedGeometry(table, data, 930, "long-name edit", () => {
                    for (let i = 0; i < rows.count; ++i)
                        for (const role of ["id", "label", "name", "structureId"])
                            rows.setProperty(i, role, longName);
                    table.forceLayout();
                }, () => geometrySettled(table, expandedOwner));
                const longCells = geometryCells(table.itemAtIndex(0), kind);
                const longWidth = longCells[data.idColumn].width;
                const longHead = geometryCells(table.headerItem, kind);
                compare(policyErrors(data, policyRecord(table, longCells, longHead, fixedColumns(data, longHead), data.expectedPolicy === "equal" ? selectorBounds(group, longCells, longHead) : [])).length, 0, "Long identifiers preserve all fixed, selector and header/body boundaries");
                if (data.idUsesSpare) {
                    const shortWidth = widths[1][data.idColumn];
                    const shortSpare = widths[1][data.elasticColumn];
                    const available = shortSpare - 1; // The empty spacer retains its one-pixel slot.
                    const longNeed = advance(longName, identityText(data, longCells[data.idColumn]).font)
                        + declaredChrome(data, data.idColumn, "body");
                    verify(available >= 100 && longNeed > shortWidth + available,
                        "The authored name outgrows the whole usable spacer by the actual font measure");
                    const taken = longWidth - shortWidth;
                    fuzzyCompare(taken, available, 1,
                        `The name takes all ${available} px of usable spare before it elides`);
                    fuzzyCompare(longCells[data.elasticColumn].width + taken, shortSpare, 0.6,
                        "All width gained by the name comes out of the spare block before the control");
                    console.log(`TABLE_POLICY_NAME_ROOM ${data.tag}: ${taken} of ${available} px`);
                } else {
                    compare(longWidth, widths[1][data.idColumn], "A long user identifier cannot move its allocated column");
                }
                for (let column = 0; column < longCells.length; ++column)
                    if (!data.idUsesSpare || (column !== data.idColumn && column !== data.elasticColumn))
                        compare(longCells[column].width, widths[1][column], "Changing user text leaves scientific and control column widths fixed");
                for (const column of data.flex)
                    verify(longCells[column].width > 0, "Long IDs leave every real scientific cell usable");
                for (const column of data.icons)
                    assertCellInkFits(longCells[column]);
                paintedGeometry(table, data, 930, "short-name edit", () => {
                    for (let i = 0; i < rows.count; ++i)
                        for (const role of ["id", "label", "name", "structureId"])
                            rows.setProperty(i, role, "r" + i);
                    table.forceLayout();
                }, () => geometrySettled(table, expandedOwner));
                const shortCells = geometryCells(table.itemAtIndex(0), kind);
                const shortHead = geometryCells(table.headerItem, kind);
                compare(policyErrors(data, policyRecord(table, shortCells, shortHead, fixedColumns(data, shortHead), data.expectedPolicy === "equal" ? selectorBounds(group, shortCells, shortHead) : [])).length, 0, "Returning short identifiers preserve every original fixed and header/body boundary");
                compare(shortCells[data.idColumn].width, widths[1][data.idColumn], "The ID column returns to its original independently supplied short-content width");
                for (const authored of identifierInputs(data, seenIdentifiers))
                    assertSuppliedTextFits(shortCells[data.idColumn], authored, identityTitle(data));
            }
            compare(transitionErrors(data, records[0], records[1]).length, 0, "A wider roomy viewport gives its spare room to the declared elastic column alone");
            armPolicyEscapes(data, records[0], records[1]);
            verify(Math.abs(widths[1][0] - widths[0][0]) < 0.6, "Numbering remains content-sized as the sidebar grows");
        }
        function test_ordinary_datablock_names_at_minimum_width() { checkDatablockNamesFit({scan: false}); }
        function test_scan_datablock_names_with_extracts_at_minimum_width() { checkDatablockNamesFit({scan: true}); }
        function test_ordinary_instrument_header_fits_at_minimum_width() {
            checkDatablockNamesFit({scan: false, instrumentHeaderOnly: true});
        }

        function openDatablockScan(names) {
            const location = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/correlations/scan-sequential"));
            const file = "analysis/analysis.edi";
            const analysis = SettingsProof.text(location, file);
            const rules = [
                ["temperature", "diffrn.ambient_temperature", "^# TEMP ([0-9.]+)", true],
                ["pressure", "diffrn.ambient_pressure", "^# PRESS ([0-9.]+)", false],
                ["field", "diffrn.ambient_field", "^# FIELD ([0-9.]+)", false]
            ];
            const columns = ["id", "target", "pattern", "required"];
            const extractLoop = ["loop_", ...columns.map(column => "_sequential_fit_extract." + column),
                ...rules.map(([id, target, pattern, required]) => `${id} ${target} "${pattern}" ${required}`)].join("\n");
            verify(analysis.length > 0 && SettingsProof.write(location, file, analysis.trim() + "\n\n" + extractLoop + "\n"),
                "The scratch analysis gets the complete temperature, pressure and field extract loop");
            for (const [index, dataset] of ["01.xy", "02.xy"].entries()) {
                const relative = "experiments/scan/";
                const points = SettingsProof.text(location, relative + dataset);
                verify(points.length > 0 && SettingsProof.write(location, relative + names[index] + ".xy",
                       "# TEMP 295\n# PRESS 12.5\n# FIELD 3.7\n" + points) &&
                       SettingsProof.remove(location, relative + dataset),
                    "Each real scan file carries its own long name and independently supplied extract values");
            }
            Session.closeProject();
            verify(Session.openProject(location), "The scratch project opens as an Experiments scan: " + Session.lastError);
            const loadedRules = Probe.rows(Session.project.analysis.sequentialExtract)
                .map(rule => columns.map(column => rule[column]));
            compare(JSON.stringify(loadedRules), JSON.stringify(rules),
                "The loaded scratch project retains each extract rule's id, target, pattern and required flag in order");
        }
        function assertDatablockRowFits(table, row, header) {
            const cells = Render.cells(row).reduce((parts, cell) => parts.concat(cell.showsParts
                ? Render.descendants(cell).filter(item => item.objectName.startsWith("datasets.header.value.")
                    || typeof item.shownNumber === "string")
                : [cell]), []).filter(cell => Ui.rendered(cell) && cell.opacity > 0);
            verify(cells.length > 0, "The minimum-width observation finds the actual " + header + " cells");
            let last = 0;
            for (const [index, cell] of cells.entries()) {
                const left = cell.mapToItem(table, 0, 0).x;
                const right = cell.mapToItem(table, cell.width, 0).x;
                const name = cell.objectName || cell.text || "column " + (index + 1);
                verify(cell.width > 0 && left >= last - 0.6,
                    "Every visible " + header + " cell has width and does not overlap its neighbour: " + name);
                verify(right <= table.width + 0.6,
                    "The " + header + " cell " + name + " overflows the minimum-width table: "
                    + right + " in " + table.width + " px");
                last = right;
            }
        }
        function assertExtractCells(table, parent, entries) {
            const texts = Render.texts(parent);
            for (const entry of entries)
                assertWholeTableText(table, texts.find(item => item.text === entry), entry);
        }
        function assertWholeTableText(table, label, text) {
            verify(label && Ui.rendered(label) && label.opacity > 0 && label.color.a > 0,
                "The table draws the authored text: " + text);
            compare(label.text, text, "The label has the full authored spelling");
            const room = label.width - label.leftPadding - label.rightPadding;
            verify(!label.truncated && room + 0.6 >= advance(text, label.font),
                `${table.width} px: ${text} fits unshortened in its ${room} px text area`);
            const bounds = inkBounds(label, table);
            verify(bounds !== null && bounds.left >= -0.6 && bounds.right <= table.width + 0.6,
                `${table.width} px: all of ${text} is inside the visible table`);
        }
        function trailingRemove(row, name) {
            const cell = Render.descendants(row).find(item => item.objectName === name);
            return cell?.children.find(item => typeof item.clicked === "function");
        }
        function assertTrailingRemoveFits(table, row, name) {
            const button = trailingRemove(row, name);
            verify(button && button.enabled && Ui.rendered(button) && button.width > 0,
                `${table.width} px: the Remove control is visible and reachable for ${name}`);
            const left = button.mapToItem(table, 0, 0).x;
            const right = button.mapToItem(table, button.width, 0).x;
            verify(left >= -0.6 && right <= table.width + 0.6,
                `${table.width} px: the entire Remove control fits for ${name}, from ${left} to ${right} px`);
            const point = Ui.visiblePointerPoint(surface.Window.window, button);
            verify(point && !Ui.pointerCover(surface.Window.window, button, point),
                "The whole Remove control accepts a real press: " + name);
            return button;
        }
        function scrollExperimentTable(table, group, key, reached, pinned) {
            verify(table.scrollsSideways && table.ScrollBar.horizontal?.visible,
                "The narrow table offers its real sideways scroll bar");
            table.forceActiveFocus(Qt.TabFocusReason);
            for (let turn = 0; turn < 24 && !reached(); ++turn) {
                const from = table.contentX;
                keyClick(key);
                tryVerify(() => Math.abs(table.contentX - from) > 0.5, 1500,
                    "A real arrow key moves to the next whole column");
                settleGeometry(table, group);
                verify(waitForRendering(table), "The scrolled table renders before inspecting its cells");
                pinned();
            }
            verify(reached(), "The sideways scroll reaches the requested whole table column");
        }
        function wholeExperimentCell(table, cell) {
            return cell && Ui.rendered(cell) && cell.opacity > 0 &&
                cell.mapToItem(table, 0, 0).x >= -0.6 &&
                cell.mapToItem(table, cell.width, 0).x <= table.width + 0.6;
        }
        function assertDatablockHover(cell, name) {
            const level = Preferences.toolTipLevel;
            try {
                Preferences.toolTipLevel = "All";
                const point = Ui.clickPoint(cell);
                verify(point !== null, "The shortened Datablock cell has a reachable hover point");
                mouseMove(cell, point.x, point.y);
                tryVerify(() => SettingsProof.tooltipObjects(cell).some(tip =>
                    SettingsProof.tooltipOwnedBy(tip, cell) && tip.opened && tip.visible
                    && tip.text === name && tip.contentItem && tip.contentItem.width > 0), 3000,
                    "Hovering the shortened Datablock opens its own visible tooltip with the full unelided name");
            } finally {
                mouseMove(surface, surface.width - 1, surface.height - 1);
                Preferences.toolTipLevel = level;
            }
        }
        function checkDatablockNamesFit(data) {
            const longName = data.scan ? "experimentLongCalibrationNameForTheWarmDetectorAndDownstreamMonitor2026"
                : "experimentCalibrationForTheWarmDetector2026";
            const names = [data.scan ? longName + "A" : "experiment1", data.scan ? longName + "B" : longName];
            const headings = ["Temperature", "Pressure", "Field"];
            const values = ["295 K", "12.5", "3.7"];
            if (data.scan) {
                openDatablockScan(names);
            } else {
                Session.project.currentExperiment.name = names[0];
                verify(Session.project.createExperiment(), "The real project gains a second ordinary experiment");
                Session.project.currentExperiment.name = names[1];
                compare(Probe.rows(Session.project.experimentGroups).map(row => row.name), names,
                        "The production model owns both independent experiment names");
            }
            compare(Session.project.scan, data.scan, "The name actor uses the requested real project mode");
            const narrowWidth = 360;
            const widths = data.instrumentHeaderOnly ? [930, narrowWidth] : data.scan
                ? [1150, narrowWidth] : [1150, 930, narrowWidth];
            const owner = data.scan ? datasets : experiments;
            const prefix = data.scan ? "datasets" : "experiments";
            for (const width of widths) {
                const group = createTemporaryObject(owner, surface, {width, project: Session.project, pageShown: true});
                verify(group !== null, "The names appear in their production experiment or dataset group");
                const table = Ui.find(group, prefix + ".list");
                verify(table !== null, "The expanded group exposes its production table");
                if (data.scan)
                    compare(Array.from(group.scanColumns), headings,
                        "The production Datasets table receives the configured extract columns in order");
                table.width = width;
                compare(table.width, width, "The production table receives the requested content width");
                table.maxRowCountShow = names.length;
                table.forceLayout();
                tryCompare(table, "count", names.length, 2000, "Both independently supplied names reach the table");
                if (data.scan)
                    tryVerify(() => Probe.rows(table.sourceModel).every(row =>
                        JSON.stringify(row.extracted) === JSON.stringify(values)), 3000,
                        "The actual visible scan rows have loaded all three independently supplied extracts");
                settleGeometry(table, group);

                const atMinimum = width === narrowWidth;
                const left = index => Render.cells(table.itemAtIndex(index))[0].mapToItem(table, 0, 0).x;
                const numberX = names.map((_, index) => left(index));
                const pinned = () => {
                    for (let index = 0; index < table.count; ++index) {
                        const number = Render.cells(table.itemAtIndex(index))[0];
                        assertWholeTableText(table, number, String(index + 1));
                        fuzzyCompare(left(index), numberX[index], 0.6, "The row number stays pinned throughout the scroll");
                    }
                };
                const firstName = () => Ui.find(table.itemAtIndex(0), prefix + ".name.0", true);
                const firstStart = firstName().mapToItem(table, 0, 0).x;
                const exposed = () => {
                    pinned();
                    assertDatablockRowFits(table, table.headerItem, "header");
                    for (let index = 0; index < table.count; ++index)
                        assertDatablockRowFits(table, table.itemAtIndex(index), "row " + (index + 1));
                };
                const scroll = (key, reached) => {
                    scrollExperimentTable(table, group, key, reached, exposed);
                    exposed();
                };
                const returnToFirst = () => {
                    scroll(Qt.Key_Left, () => table.atXBeginning);
                    verify(wholeExperimentCell(table, firstName()), "Scrolling back restores the whole first name cell");
                    fuzzyCompare(firstName().mapToItem(table, 0, 0).x, firstStart, 0.6,
                        "The first scrollable name column returns to its starting place");
                    pinned();
                };
                if (atMinimum) {
                    verify(waitForRendering(table), "The settled minimum-width table draws before inspecting its contents");
                    verify(table.atXBeginning, "Each narrow table starts at its first column");
                    exposed();
                }
                if (data.instrumentHeaderOnly) {
                    const instrument = Render.cells(table.headerItem)
                        .find(cell => cell.objectName === "experiments.header.instrument");
                    if (atMinimum)
                        scroll(Qt.Key_Right, () => wholeExperimentCell(table, instrument));
                    assertWholeTableText(table, instrument, "Instrument file");
                    if (atMinimum)
                        returnToFirst();
                    group.destroy();
                    continue;
                }
                for (let index = 0; index < names.length; ++index) {
                    const name = names[index];
                    const row = table.itemAtIndex(index);
                    verify(row !== null && row.visible, "Each independently named block has a real visible row");
                    const cell = Ui.find(row, prefix + ".name." + index);
                    verify(cell !== null && cell.visible, "The real Datablock name cell is displayed");
                    verify(cell.mapToItem(table, cell.width, 0).x <= table.width + 0.6,
                        "The Datablock cell must fit inside the table even at its minimum width");
                    if (!atMinimum || (!data.scan && index === 0)) {
                        assertWholeTableText(table, cell, name);
                        continue;
                    }
                    const renderer = Render.texts(cell).find(item => item.truncated === true && item.color.a > 0);
                    verify(renderer !== undefined, "The long name visibly elides at the minimum width");
                    compare(renderer.text, name, "The elider receives the complete authored Datablock name");
                    compare(renderer.elide, Text.ElideMiddle, "The name elides in the middle");
                    nameMetrics.font = renderer.font;
                    const room = renderer.width - renderer.leftPadding - renderer.rightPadding;
                    const drawn = nameMetrics.elidedText(name, renderer.elide, room);
                    const ends = drawn.split("…");
                    verify(ends.length === 2 && ends.every(part => part.length > 0)
                        && name.startsWith(ends[0]) && name.endsWith(ends[1])
                        && ends[0].length + ends[1].length >= 10,
                        "The middle ellipsis preserves both ends and at least ten name characters: "
                        + drawn + " in " + room + " px");
                    if (index === names.length - 1)
                        assertDatablockHover(cell, name);
                }
                if (data.scan && atMinimum) {
                    for (const [index, title] of headings.entries()) {
                        const label = Render.descendants(table.headerItem).find(item => item.text === title);
                        verify(label, "The scan declares the authored heading " + title);
                        scroll(Qt.Key_Right, () => wholeExperimentCell(table, label));
                        assertWholeTableText(table, label, title);
                        for (let row = 0; row < names.length; ++row)
                            assertExtractCells(table, table.itemAtIndex(row), [values[index]]);
                    }
                    returnToFirst();
                } else if (data.scan) {
                    for (let index = 0; index < names.length; ++index)
                        assertExtractCells(table, table.itemAtIndex(index), values);
                    assertExtractCells(table, table.headerItem, headings);
                } else if (atMinimum) {
                    scroll(Qt.Key_Right, () => wholeExperimentCell(table,
                        trailingRemove(table.itemAtIndex(1), "experiments.remove.1")));
                    for (let index = 0; index < names.length; ++index)
                        assertTrailingRemoveFits(table, table.itemAtIndex(index), `experiments.remove.${index}`);
                    const remove = assertTrailingRemoveFits(table, table.itemAtIndex(1), "experiments.remove.1");
                    Ui.clickDrawn(test, surface.Window.window, remove);
                    tryCompare(table, "count", 1, 2000, "A real press removes only the named second experiment");
                    compare(Probe.rows(Session.project.experimentGroups).map(row => row.name), [names[0]],
                        "The first experiment survives the press on the last column");
                    returnToFirst();
                }
                group.destroy();
            }
        }
        function openNarrowBankTable(supplyLongInstrumentName = false) {
            const source = Probe.repoUrl("docs/user/cli/pd-neut-tof_ncaf-wish-2bank_start-3/project");
            const location = SettingsProof.copyProject(source);
            const wideName = "WWWWMMMMWWWWMMMMWWWWMMMMWWWWMMMM_WISH";
            for (const file of ["experiments/wish.edi", "analysis/analysis.edi"]) {
                const input = SettingsProof.text(location, file);
                let prepared = input.replace(/wish_5_6/g, wideName);
                if (supplyLongInstrumentName && file === "experiments/wish.edi")
                    prepared = prepared.replace(/_instrument.name WISH/g, '_instrument.name WISH\n' +
                        '_instrument_file.name "WWWMMMM_long_detector_resolution_calibration_file.irf"');
                verify(input.includes("wish_5_6") && SettingsProof.write(location, file, prepared),
                    "The real WISH project keeps both authored bank identities and calibrations");
            }
            Session.closeProject();
            verify(Session.openProject(location), "The two-bank WISH project opens: " + Session.lastError);
            const {group, table} = narrowExperimentFixture(banks, "banks.list");
            return {group, table, wideName};
        }
        function narrowExperimentFixture(component, name) {
            const group = createTemporaryObject(component, surface, {width: 360, project: Session.project});
            verify(group, "The production group opens at a 360 px table width");
            const table = Ui.find(group, name, true);
            verify(table, "The narrow group contains its real table: " + name);
            table.width = 360;
            table.maxRowCountShow = 2;
            table.forceLayout();
            tryCompare(table, "count", 2, 3000, "Both real model rows are present");
            settleGeometry(table, group);
            verify(table.scrollsSideways, "The real narrow table can be scrolled to its covered columns");
            return { group, table };
        }
        function test_covered_experiment_cell_activates_its_row_data() {
            return [false, true].reduce((cases, bank) => cases.concat([false, true].map(right => ({
                tag: (bank ? "bank" : "experiment") + (right ? "-right" : "-left"), bank, right
            }))), []);
        }
        function test_covered_experiment_cell_activates_its_row(data) {
            const projectFixture = data.bank ? openNarrowBankTable(true) : null;
            if (!data.bank) {
                Session.project.currentExperiment.name = "original";
                verify(Session.project.createExperiment(), "The real project gains the other experiment");
                Session.project.currentExperiment.name = "WWWWMMMMWWWWMMMMWWWW_second_experiment";
            }
            const {group, table} = projectFixture ?? narrowExperimentFixture(experiments, "experiments.list");
            const project = Session.project;
            if (data.bank)
                project.currentBank = 0;
            else
                project.selectExperimentGroup(0);
            const current = () => data.bank ? project.currentBank : project.currentExperimentGroup;
            tryVerify(() => current() === 0, 3000, "The other row is the selected project bank or experiment before the click");
            const rows = Probe.rows(table.sourceModel);
            const target = rows[1].name;
            compare(project.currentExperiment.name, rows[0].name, "The other named experiment is the one actually shown");
            const row = table.itemAtIndex(1);
            const cells = Render.cells(row);
            const pin = cells[0];
            const edge = data.right ? table.width : cellEdge(pin, table, pin.width);
            const end = table.contentWidth - table.width;
            const origin = table.contentX - table.originX;
            const clipping = item => [
                Math.max(0, cellEdge(item, table) + origin - edge),
                Math.min(end, cellEdge(item, table, item.width) + origin - edge)
            ];
            const cellsAtEdge = cells.slice(1, data.right && !data.bank ? -1 : cells.length);
            const cell = cellsAtEdge.reverse().find(item => {
                const [least, most] = clipping(item);
                return item.visible && item.width > 4 && most - least > 2;
            });
            verify(cell, "A real cell can be partly covered by the chosen edge while scrolled: " + data.tag);
            const [least, most] = clipping(cell);
            scrollFrame(table, (least + most) / 2);
            compare(cell.opacity, 0, "The cell's controls are masked at the selected edge");
            const cover = Render.descendants(row).filter(item => item.objectName === "table.cellCover").find(item => {
                const start = cellEdge(item, table), finish = cellEdge(item, table, item.width);
                return Math.min(table.width, finish, cellEdge(cell, table, cell.width)) -
                    Math.max(0, start, cellEdge(cell, table)) > 1;
            });
            verify(cover, "The viewport cover overlaps the actual hidden control");
            const left = Math.max(0, cellEdge(cover, table), cellEdge(cell, table));
            const right = Math.min(table.width, cellEdge(cover, table, cover.width), cellEdge(cell, table, cell.width));
            const point = Qt.point((left + right) / 2, cell.mapToItem(table, 0, cell.height / 2).y);
            let menus = 0;
            const requested = () => ++menus;
            const menu = data.bank ? null : findChild(group, "experiments.instrumentMenu");
            if (data.bank)
                group.instrumentMenuRequested.connect(requested);
            try {
                let coverPressed = false;
                const notePress = () => coverPressed = coverPressed || cover.pressed;
                cover.pressedChanged.connect(notePress);
                try {
                    mouseClick(table, point.x, point.y, Qt.LeftButton, Qt.NoModifier, Ui.pressDelayFor(cover));
                } finally {
                    cover.pressedChanged.disconnect(notePress);
                }
                verify(coverPressed, "The real input reaches the target row's cover: " + data.tag);
                verify(menus === 0 && !menu?.visible, "The hidden instrument menu receives no press");
                compare(Probe.rows(table.sourceModel).map(item => item.name), rows.map(item => item.name),
                    "The covered press neither renames nor removes any row");
                verify(!Render.descendants(cell).some(item => item.activeFocus && item.cursorPosition !== undefined ||
                    item.pressed === true || item.popupOpen === true),
                    "The hidden control takes no editor, popup or held press");
                tryVerify(() => current() === 1 && project.currentExperiment.name === target, 3000,
                    "The covered click makes the named bank or experiment the one shown: " + target);
            } finally {
                if (data.bank)
                    group.instrumentMenuRequested.disconnect(requested);
            }
        }
        function test_wide_letter_bank_name_and_angle_at_360() {
            const {group, table, wideName} = openNarrowBankTable();
            const row = table.itemAtIndex(1);
            const name = Render.descendants(row).find(item => item.objectName === "banks.name.1");
            const angle = Render.descendants(row).find(item => item.objectName === "banks.angle.1");
            verify(name && angle, "The bank row has its own name and detector angle");
            compare(name.text, wideName, "The name label gets the complete independent WISH identifier");
            verify(wholeExperimentCell(table, name) && name.color.a > 0, "The bank name is visible in the narrow row");
            nameMetrics.font = name.font;
            const shown = nameMetrics.elidedText(wideName, name.elide, name.width - name.leftPadding - name.rightPadding);
            const ends = shown.split("…");
            const kept = shown === wideName || (ends.length === 2 && ends.every(Boolean) &&
                wideName.startsWith(ends[0]) && wideName.endsWith(ends[1]) && ends[0].length + ends[1].length >= 10);
            if (!wholeExperimentCell(table, angle))
                scrollExperimentTable(table, group, Qt.Key_Right, () => wholeExperimentCell(table, angle), () => {});
            assertWholeTableText(table, angle, "152.827°");
            verify(kept, "The bank's wide-letter name keeps at least ten authored characters and both ends: " + shown);
        }
        function test_generic_id_width_stays_fixed_when_rows_scroll_or_change() {
            const p = parameter(), last = 111, wideText = "model.identifier.111";
            for (let index = 0; index <= last; ++index)
                rows.append({id: index === last ? wideText : "r" + index,
                    position: 12, intensity: p});
            const group = createTemporaryObject(background, surface, {
                width: 930, experiment: Session.project.currentExperiment});
            verify(group !== null, "The whole-model ID witness uses the genuine production background owner");
            const table = Ui.find(group, "background.list");
            verify(table !== null, "The actual generic auto-fitted table is present");
            table.sourceModel = rows;
            table.width = 930;
            table.maxRowCountShow = 4;
            table.forceLayout();
            settleGeometry(table);
            compare(table.count, last + 1, "The whole independently authored model remains populated");
            compare(table.itemAtIndex(last), null, "The later wider ID is genuinely unseen initially");
            const before = Render.cells(table.itemAtIndex(0))[1].width;
            table.positionViewAtIndex(last, ListView.Contain);
            table.forceLayout();
            tryVerify(() => table.itemAtIndex(last) !== null && geometrySettled(table), 2000,
                "Ordinary actual scrolling instantiates the wider authored row within the original clock");
            const shown = table.itemAtIndex(last), shownCell = Render.cells(shown)[1];
            const top = shown.mapToItem(table, 0, 0).y;
            verify(shown.visible && top >= 0 && top + shown.height <= table.height + 0.6,
                "The later identifier really reaches the current viewport, not a hidden cache entry");
            assertSuppliedTextFits(shownCell, wideText, Session.label("background.id"));
            const visited = shownCell.width;
            compare(visited, before, "Scrolling cannot change the width declared by the column type");
            table.positionViewAtIndex(0, ListView.Contain);
            table.forceLayout();
            tryVerify(() => table.itemAtIndex(0) !== null && table.itemAtIndex(last) === null
                && geometrySettled(table), 2000,
                "Returning to the first real row releases the later delegate under the same clock");
            compare(Render.cells(table.itemAtIndex(0))[1].width, before,
                "Releasing the wider delegate leaves the whole-model width unchanged");
            const longer = "longer.late.identifier.with.room.111";
            rows.setProperty(last, "id", longer);
            table.forceLayout();
            settleGeometry(table);
            table.positionViewAtIndex(last, ListView.Contain);
            table.forceLayout();
            tryVerify(() => table.itemAtIndex(last) !== null && geometrySettled(table), 2000,
                "The changed late row becomes visible after measuring its new identifier");
            const changed = Render.cells(table.itemAtIndex(last))[1];
            assertSuppliedTextFits(changed, longer, Session.label("background.id"));
            verify(changed.width > before, "The text column uses spare row width when a later identifier needs it");
            compare(rows.get(last).id, longer, "Measurement preserves the independently changed source ID");
            compare(table.count, last + 1, "Fitting the changed text preserves all model rows");
        }
        function test_loop_table_boundaries_align_for_identical_identifiers() {
            const p = parameter();
            for (let i = 0; i < 12; ++i)
                rows.append({
                    id: "phase",
                    position: 12,
                    intensity: p,
                    start: 10,
                    end: 20,
                    waiting: false,
                    refused: false,
                    structureId: "phase",
                    colorIndex: 0,
                    axis: "",
                    indexH: 1,
                    indexK: 0,
                    indexL: 0,
                    marchR: p,
                    marchRandomFract: p
                });
            // The contents of two neighbouring columns stand two thirds of an em apart (the owner, 2026-12-08).
            const contentsApart = EaStyle.Sizes.fontPixelSize * 2 / 3;
            const boundaries = [];
            const sources = [
                {component: background, uid: "background.id", column: 1},
                {component: exclusions, uid: "excluded_region.id", column: 1},
                // The mark of the structure stands before its name.
                {component: orientation, uid: "preferred_orientation.structure_id", column: 2}
            ];
            for (const source of sources) {
                const group = createTemporaryObject(source.component, surface, {
                    width: 800,
                    experiment: Session.project.currentExperiment
                });
                verify(group !== null, "The loop-alignment witness uses each real production group");
                const table = Render.descendants(group).find(item => typeof item.sourceModel !== "undefined" && typeof item.itemAtIndex === "function");
                verify(table !== undefined, "Each actual loop table is discoverable");
                table.width = 800;
                table.sourceModel = rows;
                table.forceLayout();
                settleGeometry(table);
                const body = Render.cells(table.itemAtIndex(0));
                const head = Render.cells(table.headerItem);
                const id = source.column;
                compare(head[id].uid, source.uid, "Each table keeps its own declared semantic heading");
                const title = Session.label(source.uid);
                compare(head[id].text, title, "The ID or Structure title comes from its declared dictionary item");
                assertSuppliedTextFits(body[id], "phase", title);
                const shown = Render.texts(body[id]).find(item => item.text === "phase");
                verify(shown !== undefined, "The first visible ID retains the independently supplied stored key");
                const start = column => body[column].mapToItem(table, 0, 0).x;
                const marks = id === 1 ? 0 : body[1].width + EaStyle.Sizes.tableColumnSpacing;
                boundaries.push({
                    starts: [start(0), start(id) - marks, start(id + 1) - marks], width: body[id].width,
                    need: Math.max(advance("phase", shown.font), advance(title, head[id].font))
                        + contentsApart - EaStyle.Sizes.tableColumnSpacing});
            }
            compare(loopStartErrors(boundaries).length, 0,
                "Common numbering/ID starts agree; each next start fits its own declared heading, chrome and margin");
            verify(Math.abs(boundaries[2].need - boundaries[0].need) > 1,
                "The source-declared Structure and ID headings independently distinguish this boundary exercise");
            const broken = JSON.parse(JSON.stringify(boundaries));
            broken[2].starts[2] += 2;
            verify(loopStartErrors(broken).includes("per-heading ID boundary"),
                "An offset from the declared Structure column cannot satisfy the observed boundary");
        }
        function test_real_overflow_keeps_the_number_whole_data() {
            return [
                {
                    tag: "table-cell",
                    component: cell,
                    width: 35
                },
                {
                    tag: "standalone-field",
                    component: field,
                    width: 80
                }
            ];
        }
        function test_real_overflow_keeps_the_number_whole(data) {
            const parent = createTemporaryObject(canvas, surface);
            const input = createTemporaryObject(data.component, parent, {
                width: data.width,
                item: parameter()
            });
            verify(input !== null && waitForPolish(input), "Both actual parameter consumers complete the narrow layout");
            input.focus = false;
            ink.font = input.fullMetrics.font;
            const widthOf = text => {
                ink.text = text;
                return ink.advanceWidth;
            };
            const plain = "22900000";
            const normalSize = ink.font.pixelSize;
            // ADR-0017 §21: 23000000 is as wide as every digit, so two digits take a power of ten.
            const short = "2.3×10⁷";
            const shortWidth = Math.ceil(widthOf(short)) + 1;
            input.width = shortWidth + input.leftPadding + input.rightPadding;
            verify(waitForPolish(input), "The production narrow number finishes real layout");
            compare(Ui.numericText(input.item.fileValue), 22900000, "The supplied IUCr99 pair retains its canonical written value");
            compare(Ui.numericText(input.item.fileSu), 100000, "The supplied pair retains its written uncertainty");
            const room = () => input.width - input.leftPadding - input.rightPadding;
            verify(widthOf(plain) > room(), "The allocated width cannot show the complete ordinary token");
            tryCompare(input, "text", short, 2000, "The narrow numeric input shows two digits times a power of ten");
            compare(input.font.pixelSize, normalSize, "The narrow numeric input keeps its font size");
            verify(input.contentWidth <= room() + 0.5, "The entire shortened number fits the native input");
            const one = "2×10⁷";
            const oneWidth = (widthOf(one) + widthOf(short)) / 2;
            input.width = oneWidth + input.leftPadding + input.rightPadding;
            verify(waitForPolish(input), "The still narrower number finishes real layout");
            verify(widthOf(one) <= room() && room() < widthOf(short),
                   "One complete significant digit and its power fit where the two-digit form cannot");
            tryCompare(input, "text", one, 2000, "One digit replaces the two-digit form without losing its exponent");
            compare(input.font.pixelSize, normalSize, "The one-digit number keeps its font size");
            verify(input.contentWidth <= room() + 0.5, "The one-digit number is wholly inside the native input");
            verify(!String(input.text).includes("…"), "Numeric text does not substitute an ellipsis");
            const ownerWindow = parent.Window.window;
            verify(ownerWindow !== null && ownerWindow === surface.Window.window
                && ownerWindow === test.Window.window && windowShown && ownerWindow.visible
                && ownerWindow.visibility !== Window.Hidden && ownerWindow.visibility !== Window.Minimized,
                "The overflow item belongs to the same exposed QuickTest viewing window");
            ownerWindow.update();
            verify(waitForRendering(parent), "The actual overflow frame is rendered before pixel inspection");
            const image = grabImage(parent);
            for (let x = Math.ceil(input.x + input.width + 2); x < parent.width - 2; ++x)
                for (let y = Math.ceil(input.y + 8); y < input.y + input.height - 8; ++y)
                    compare(image.pixel(x, y), parent.color, "Numerical glyphs cannot paint beyond the real narrow input boundary");
            const popup = Ui.parameterPopup(test, input);
            const editor = Ui.parameterValue(test, input, popup);
            Ui.focusParameter(test, editor);
            tryCompare(editor, "text", input.item.fileEditValue, 2000, "The full editing route takes the canonical value");
            compare(Ui.numericText(editor.text), 22900000, "The full editing route exposes the complete supplied value");
            popup.close();
        }
    }
}
