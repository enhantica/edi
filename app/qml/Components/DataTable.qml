// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtQml.Models

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

EaComponents.ListView {
    id: table

    function revealRow(index: int): bool {
        return ApplicationInfo.tableRevealRow(index);
    }
    function revealItem(item: Item): bool {
        return ApplicationInfo.tableRevealItem(item);
    }

    // The selection model needs an explicit empty model while a page is being attached.
    property var sourceModel: null
    // An item model is shown through a mirror: another block's model of the same kind (the next experiment's rows)
    // keeps the rows made for the last one, each reading its new data (ADR-0102 rule 2). A plain list is shown as it
    // is. Code that calls the model's own functions uses sourceModel.
    readonly property bool mirrorsRows: sourceModel !== null && typeof sourceModel === "object" && typeof sourceModel.rowCount === "function"
    readonly property ListModelMirror rowsMirror: ListModelMirror {
        source: table.mirrorsRows ? table.sourceModel : null
        // A table not shown (its page, tab or group hidden) takes its rows' changes once, when it is shown again.
        held: !table.visible
    }
    model: mirrorsRows && rowsMirror ? rowsMirror : (sourceModel ?? null)
    multiSelection: false
    // A click on any cell makes its row current, an editable cell's too (the owner, 2026-10-22): an editor taking
    // focus selects its row, as a click on the row's background does.
    selectOnEdit: true
    // A row the user made current, by a click on any of its cells or by moving into one of its editors: a table whose
    // page holds its current row (marksCurrentRow) sets it from this.
    signal rowActivated(int row)
    // The row a button under the table acts on ("Duplicate selected"): the marked one. currentIndex follows only the keys
    // and a click beside the cells, and setting it would take the focus from the cell just clicked.
    readonly property int chosenRow: markerRow >= 0 ? markerRow : Math.max(currentIndex, 0)

    // Up and Down move the current row as a click does (the owner, 2026-10-22): the row is selected in a selectable
    // table and reported as activated, so a page holding its current row moves too. A passive table (nothing
    // selectable and no current row) keeps the keys, and a text editor keeps its own.
    Keys.onPressed: event => {
        // Left and right move the view of a table wider than its room to its next column. A field in use keeps them, and at
        // the end they are not taken.
        if (scrollsSideways && table.Window.activeFocusItem?.cursorPosition === undefined && event.modifiers === Qt.NoModifier && (event.key === Qt.Key_Left || event.key === Qt.Key_Right)) {
            const next = placeBeside(event.key === Qt.Key_Right);
            event.accepted = Math.abs(next - contentX) > 0.5;
            if (event.accepted)
                contentX = next;
            return;
        }
        ApplicationInfo.tableKeyPressed(event);
    }
    // Rows are made when they come into view, never ahead of it: rows made ahead are built a few per frame in
    // the background, and a page's tables kept laying out for about a second after a project opened. The columns fit
    // every row of the model, measured when the content changes (fitWholeModel), so scrolling never moves one (the
    // owner, 2026-10-27).
    cacheBuffer: 0
    // A table in a sidebar shows all its rows, or takes all the free height, its last row cut where the height ends
    // (ADR-0017 §3); the scroll bar, always shown then, says that there are more. A table elsewhere (a dialog) keeps the
    // cap, as does one that sets its own.
    property EaComponents.SideBarColumn roomColumn: null
    // The height the column gives the table (0 until it does), its header included, and the rows that is, a part of the
    // last one included; roomRows is that count rounded up.
    property real givenHeight: 0
    readonly property real roomShown: roomColumn !== null && givenHeight > 0 ? rowsFor(Math.min(givenHeight, fullHeight) - _headerHeight - barRoom) : 0
    readonly property int roomRows: Math.ceil(roomShown)
    // Rows of another height than the table's (tableRowHeight, a list's least row: an example's description takes as
    // many lines as it needs): what each has over it, by its row. A row says each height it takes (noteRowHeight), and
    // the last one counts: a row made before the sidebar has its width is taller for a while. A new count, width or least
    // row height reads the rows that are made once more. A row's height never follows the table's, so a room placed cannot
    // ask for another.
    property var rowExtras: ({})
    property var notedExtras: ({})
    readonly property real readWidth: Math.round(width)
    onReadWidthChanged: Qt.callLater(readRowHeights)
    onTableRowHeightChanged: Qt.callLater(readRowHeights)
    function noteRowHeight(row: int, height: real): void {
        const extra = Math.max(0, height - tableRowHeight);
        if (row < 0 || row >= count || Math.abs(extra - (notedExtras[row] ?? rowExtras[row] ?? 0)) <= 0.5)
            return;
        notedExtras[row] = extra;
        Qt.callLater(placeRowHeights);
    }
    function placeRowHeights(): void {
        // A queued call may come as the table goes away.
        if (!columnFitLife.alive || !roomColumn || Object.keys(notedExtras).length === 0)
            return;
        rowExtras = Object.assign({}, rowExtras, notedExtras);
        notedExtras = {};
    }
    function readRowHeights(): void {
        if (!columnFitLife.alive || !roomColumn)
            return;
        const extras = {};
        for (const row of contentItem.children)
            if (row.index >= 0 && row.index < count && row.listView === table && itemAtIndex(row.index) === row && row.height - tableRowHeight > 0.5)
                extras[row.index] = row.height - tableRowHeight;
        notedExtras = {};
        if (JSON.stringify(extras) !== JSON.stringify(rowExtras))
            rowExtras = extras;
    }
    // The height of the table's first `rows` rows, a half row included.
    function rowsHeight(rows: real): real {
        let height = rows * tableRowHeight;
        for (const row in rowExtras)
            height += rowExtras[row] * Math.max(0, Math.min(1, rows - Number(row)));
        return height;
    }
    // The rows a room shows: all of them, or whole rows and half the next, never under 2.5 (T7).
    function rowsIn(room: real): real {
        if (count === 0 || rowsHeight(count) <= room + 0.01)
            return Math.max(1, count);
        let rows = Math.max(2.5, Math.floor(room / tableRowHeight - 0.5) + 0.5);
        while (rows > 2.5 && rowsHeight(rows) > room + 0.01)
            --rows;
        return rows;
    }
    function findRoomColumn() {
        // The sidebar's scrolling column, the nearest around the table.
        for (let item = parent; item; item = item.parent)
            if (item instanceof EaComponents.SideBarColumn)
                return item;
        return null;
    }
    // The rows that take `height`, to the pixel: all of them, or as many as fit and a part of the next.
    function rowsFor(height: real): real {
        let left = height;
        let row = 0;
        // Those before the next taller one are equally high, so none is looked at.
        for (const taller of Object.keys(rowExtras).map(Number).filter(taller => taller < count).sort((one, other) => one - other).concat(count)) {
            const whole = Math.min(taller - row, Math.max(0, Math.floor((left + 0.01) / tableRowHeight)));
            row += whole;
            left -= whole * tableRowHeight;
            if (row === count)
                break;
            const rowHeight = tableRowHeight + (row === taller ? rowExtras[row] : 0);
            if (rowHeight > left + 0.01)
                return Math.max(0, row + left / rowHeight);
            left -= rowHeight;
            ++row;
        }
        return Math.max(1, count);
    }
    // The table's height with all its rows, and with `rows` of them at most.
    readonly property real fullHeight: count === 0 ? 2 * EaStyle.Sizes.tableRowHeight : _headerHeight + rowsHeight(count) + barRoom
    function heightFor(rows: real): real {
        return count === 0 ? fullHeight : _headerHeight + rowsHeight(Math.min(rows, count)) + barRoom;
    }
    onFullHeightChanged: roomColumn?.heightsChanged()
    // T7, one rule for every sidebar table (ADR-0103; ADR-0017 §3): the column alone gives it its height, from the heights
    // of all it shows (SideBarColumn.plan).
    function takeHeight(height: real): void {
        givenHeight = height;
    }
    // The sidebar group it is in, which the column asks for its tables.
    property Item roomGroup: null
    function findRoomGroup() {
        for (let item = parent; item && item !== roomColumn; item = item.parent)
            if (item.holdTable !== undefined)
                return item;
        return null;
    }
    // A sidebar table's columns span its panel, at the side and below (the owner, 2026-11-22; tableColumnWidths).
    readonly property bool spansWidth: roomColumn !== null
    // The header's cells start at the left, as the rows' do (TableRow.anchorContentLeft).
    onHeaderItemChanged: {
        if (!headerItem)
            return;
        for (const item of headerItem.children)
            if (item instanceof Row) {
                item.anchors.horizontalCenter = undefined;
                item.anchors.left = headerItem.left;
                if (scrollsInSidebar)
                    pinColumns(item, () => headerItem.color);
            }
    }
    // A sidebar table that scrolls sideways rather than cut a title (Measured data, where every linked structure adds a
    // column): its row numbers stay at the left edge, over their row's own background, while it scrolls (the owner,
    // 2026-11-30, item (i)).
    property bool scrollsInSidebar: false
    // The current row's marker stays with its number.
    markerX: EaStyle.Sizes.borderThickness + (scrollsInSidebar ? contentX - originX : 0)
    // Such a table narrows its number columns before it scrolls, as far as the shortest whole forms of its own numbers, a
    // kind's columns equal (Atom sites, Atomic displacement): `columnNumbers` gives a column's text in a row, by the
    // column's index.
    property bool narrowsFirst: false
    property var columnNumbers: ({})
    // Its model keeps the widths of the rows' texts (ColumnWidths, edi ADR-0105): columnTexts are then all roles, and
    // numberRoles names the role of each of columnNumbers. Every row counts, however many, and a change reads its rows.
    property bool keepsWidths: false
    property var numberRoles: ({})
    // Whether the columns are to be laid out anew, for another model or font, so that one may get narrower too.
    property bool textsFresh: true
    // Where such a table hears that a width is out of date, whatever changed the text: it takes all of them together, once
    // at rest as its numbers (readNumbers). A column sized outside, a type's with its icon, asks again with widthsTaken.
    property int widthsTaken: 0
    property bool widthsDue: false
    Connections {
        target: table.keepsWidths ? table.sourceModel?.widths ?? null : null
        function onRevisionChanged() {
            table.numbersChanged();
        }
    }
    // The width each such column needs for its numbers, in the bold of a free value; a read-only table has none, so its
    // numbers are measured as they are drawn. It is held: another model starts it afresh, and after that a column only
    // gains, when a number no longer fits, and only at rest, a second after the last change with no field in use, no
    // slider held, no calculation and no fit. An edit or a fit that fits moves nothing.
    property var numberNeeds: ({})
    // The rows read are all of a short model, else its first and last and those in view, which are read again once others
    // are in view and at rest: a row further down asks for its room when it is seen.
    readonly property int numbersAtOnce: 200
    property bool numbersFresh: true
    property bool numbersStale: true
    // What waits is numbersStale, since when is numbersLater, which each change starts again, and what holds it back is
    // numbersHeld. A table that keeps its widths takes them by these three alone, whoever asks: at once only when it is
    // laid out anew (numbersFresh), else once the second has passed.
    property bool numbersRested: false
    onSourceModelChanged: startNumbers()
    function startNumbers(): void {
        numbersFresh = true;
        textsFresh = true;
        numbersChanged();
        Qt.callLater(readNumbers);
    }
    function numbersChanged(): void {
        numbersStale = true;
        numbersRested = false;
        if (visible || keepsWidths)
            numbersLater.restart();
    }
    function numbersHeld(): bool {
        const project = Session.project;
        if (project !== null && (project.calculating || project.adjusting || project.fit !== null && project.fit.running))
            return true;
        // A field of this table in use; one elsewhere in the window holds nothing here.
        const field = table.Window.activeFocusItem;
        if (!(field instanceof TextInput) || field.readOnly)
            return false;
        let item = field;
        while (item !== null && item !== table)
            item = item.parent;
        // Return leaves the focus in its field, and a name entered so gets its room: there only a text being typed holds.
        return item === table && (!keepsWidths || field.inputMethodComposing || (field["draft"] ?? null) !== null);
    }
    // -1 until the rows in view are laid out.
    function firstRowInView(): int {
        return indexAt(contentX + 1, contentY + _headerHeight + 1);
    }
    function numberRows(): var {
        if (count <= numbersAtOnce)
            return Array.from({
                length: count
            }, (row, index) => index);
        const rows = [];
        const top = firstRowInView();
        const end = Math.min(count, top + numbersAtOnce, top + Math.ceil(height / tableRowHeight) + 1);
        for (let row = top; row >= 0 && row < end; ++row)
            rows.push(row);
        if (numbersStale)
            for (let row = 0; row < numbersAtOnce / 2; ++row)
                rows.push(row, count - 1 - row);
        return rows;
    }
    property bool numbersScrolled: false
    function readNumbers(): void {
        if (!columnFitLife.alive || !narrowsFirst || !numbersStale && !numbersScrolled || !visible && !keepsWidths)
            return;
        if (keepsWidths && !numbersFresh && !numbersRested)
            return;
        if (!numbersFresh && numbersHeld()) {
            numbersLater.restart();
            return;
        }
        const needs = numbersFresh ? {} : Object.assign({}, numberNeeds);
        const rows = keepsWidths ? [] : numberRows();
        const font = readOnly ? metrics : boldMetrics;
        for (const column in columnNumbers) {
            const textOf = columnNumbers[column];
            const widest = keepsWidths ? sourceModel?.widths.numberWidth(numberRoles[column], font.font, textOf, text => NumberText.widestShortest([text], font)) ?? 0 : NumberText.widestShortest(new Set(rows.map(row => textOf(row))), font);
            needs[column] = Math.max(needs[column] ?? 0, Math.ceil(widest) + 1 + 2 * AppSizes.tableCellMargin);
        }
        // A table without rows yet is read again with its first ones.
        numbersFresh = numbersFresh && count === 0;
        numbersStale = false;
        // Those in view that are not laid out yet are read once they are.
        numbersScrolled = !keepsWidths && count > numbersAtOnce && firstRowInView() < 0;
        if (numbersScrolled)
            numbersLater.restart();
        if (JSON.stringify(needs) !== JSON.stringify(numberNeeds))
            numberNeeds = needs;
        if (keepsWidths) {
            widthsDue = true;
            ++widthsTaken;
            refit();
        }
    }
    Timer {
        id: numbersLater
        interval: 1000
        onTriggered: {
            table.changeAtRest();
            table.numbersRested = true;
            table.readNumbers();
        }
    }
    Connections {
        target: table.narrowsFirst && !table.keepsWidths ? Session.project : null
        // A table may keep its model for another structure, whose numbers are others.
        function onCurrentStructureChanged() {
            table.startNumbers();
        }
        function onProjectEdited() {
            table.numbersChanged();
        }
        function onCalculatingChanged() {
            table.numbersChanged();
        }
    }
    Connections {
        target: table.narrowsFirst && !table.keepsWidths && Session.project !== null ? Session.project.fit : null
        function onRunningChanged() {
            table.numbersChanged();
        }
    }
    // What a table that sets its own widths changes at the same rest, once: a scan's wider value.
    property var waitingChange: null
    function waitForRest(change): void {
        waitingChange = change;
        numbersLater.restart();
    }
    function changeAtRest(): void {
        if (!columnFitLife.alive || waitingChange === null)
            return;
        if (!visible || moving || ScrollBar.vertical?.pressed || ScrollBar.horizontal?.pressed || numbersHeld()) {
            numbersLater.restart();
            return;
        }
        const change = waitingChange;
        waitingChange = null;
        keepPlace(change);
    }
    // Where each column beside the kept ones begins and ends in the row, a cell of several numbers by its parts
    // (`columnParts`, from the cell's left).
    property var columnParts: ({})
    readonly property real keptWidth: columnWidths.slice(0, pinnedColumns).reduce((sum, width) => sum + width, (pinnedColumns - 1) * EaStyle.Sizes.tableColumnSpacing)
    function columnPlaces(): var {
        const places = [];
        let at = 0;
        columnWidths.forEach((width, column) => {
            if (width <= 0.5)
                return;
            if (column >= pinnedColumns)
                for (const [from, to] of columnParts[column] ?? [[0, width]])
                    places.push([at + from, at + to]);
            at += width + EaStyle.Sizes.tableColumnSpacing;
        });
        return places;
    }
    // The scroll that shows the next column to the right, or to the left, whole.
    function placeBeside(right: bool): real {
        const at = contentX - originX;
        const places = columnPlaces().map(([from, to]) => right ? Math.min(from - keptWidth, to + rowPadding - width) : from - keptWidth);
        const next = right ? Math.min(contentWidth - width, ...places.filter(place => place > at + 0.5)) : Math.max(0, ...places.filter(place => place < at - 0.5));
        return originX + next;
    }
    // Other widths in a table scrolled sideways: its end stays its end, else the first column shown stays where it is.
    function keepPlace(change): void {
        const at = contentX - originX;
        const ends = at >= contentWidth - width - 1;
        const places = columnPlaces();
        const first = places.findIndex(place => place[0] + 0.01 >= at + keptWidth);
        change();
        combineWidths();
        if (at > 0)
            contentX = originX + Math.max(0, Math.min(contentWidth - width, ends || first < 0 ? contentWidth - width : at + columnPlaces()[first][0] - places[first][0]));
    }
    // How many columns stay so, the row number first: a reflections table keeps its Miller indices beside it.
    property int pinnedColumns: 1
    function pinColumns(cells, colour, row = null): void {
        for (const [column, cell] of Array.from(cells.children).slice(0, pinnedColumns).entries()) {
            cell.z = 1;
            const shift = pinShift.createObject(cell);
            shift.x = Qt.binding(() => table.contentX - table.originX);
            cell.transform = [shift];
            pinBackground.createObject(cell, {
                "row": row,
                "gap": Qt.binding(() => column === 0 ? table.rowPadding : cells.spacing),
                "color": Qt.binding(colour)
            });
        }
        // A column even partly under them is not shown, and keeps its place: the rest of its title or number would read as
        // another one. New cells (a structure's column) as well. One the right edge cuts is not shown either, unless it is
        // wider than the room, or being edited. A cell not shown takes no press (cellCover) and keeps its own enabled state;
        // the keyboard reaches it, and focused it is brought into view.
        const last = cells.children[pinnedColumns - 1];
        const followed = new Set();
        const follow = () => {
            for (const cell of Array.from(cells.children).slice(pinnedColumns)) {
                if (followed.has(cell))
                    continue;
                followed.add(cell);
                const clear = () => cell.x + 0.01 >= last.x + last.width + table.contentX - table.originX;
                if (cell.showsParts !== true)
                    cell.opacity = Qt.binding(() => clear() && !cutAtRight(cell, last) ? 1 : 0);
            }
        };
        follow();
        cells.childrenChanged.connect(follow);
        const cutFrom = () => {
            const first = Array.from(cells.children).slice(pinnedColumns).find(cell => cell.width > 0 && cutAtRight(cell, last));
            return first ? cells.x + first.x : cells.parent.width;
        };
        cellCover.createObject(cells.parent, {
            "row": row,
            "z": Qt.binding(() => cells.z + 1),
            "x": Qt.binding(cutFrom),
            "width": Qt.binding(() => Math.max(0, cells.parent.width - cutFrom())),
            "height": Qt.binding(() => cells.parent.height)
        });
        // Between the kept columns and the first one shown whole.
        const keptEnd = () => cells.x + last.x + last.width + table.contentX - table.originX;
        cellCover.createObject(cells.parent, {
            "row": row,
            "z": Qt.binding(() => cells.z + 1),
            "x": Qt.binding(keptEnd),
            "width": Qt.binding(() => {
                const under = Array.from(cells.children).slice(pinnedColumns).filter(cell => cell.width > 0 && cells.x + cell.x + 0.01 < keptEnd());
                return under.reduce((end, cell) => Math.max(end, cells.x + cell.x + cell.width), keptEnd()) - keptEnd();
            }),
            "height": Qt.binding(() => cells.parent.height)
        });
    }
    // Whether the right edge cuts `cell`, so that it is not shown: not one wider than the room beside the kept columns, whose
    // last is `last`, nor the field in use. A focused cell that takes no edit is hidden like any other; it came into view
    // when it got the focus.
    function cutAtRight(cell: Item, last: Item): bool {
        return cell.x + cell.width > width + contentX - originX + 0.01 && cell.width <= width - last.x - last.width && (cell !== focusedCell || table.Window.activeFocusItem?.readOnly === true);
    }
    // A cell of several numbers side by side (`showsParts`, a scan's values) shows each of them that is whole in view, from
    // `left` to `right` in the cell, as if each had its own column.
    function partInView(cell: Item, left: real, right: real): bool {
        const last = scrollsSideways && cell.parent !== null ? cell.parent.children[pinnedColumns - 1] : null;
        return last === null || cell.x + left + 0.01 >= last.x + last.width + contentX - originX && cell.x + right <= width + contentX - originX + 0.01;
    }
    // The cell that has the focus, itself or in its field or list. The keyboard may give it to one that is not shown, which
    // then comes into view; scrolled under the kept columns it loses it, as nobody types into a field that is not seen.
    readonly property Item focusedCell: {
        let cell = null;
        for (let item = scrollsInSidebar ? table.Window.activeFocusItem : null; item; item = item.parent) {
            if (item === table.contentItem)
                return cell;
            if (item.parent instanceof Row)
                cell = item;
        }
        return null;
    }
    // Where the kept columns end over `cell`'s row, in the row's own cells; -1 for a kept cell and none.
    function keptOver(cell: Item): real {
        const all = cell !== null ? Array.from(cell.parent.children) : [];
        return all.indexOf(cell) < pinnedColumns ? -1 : all[pinnedColumns - 1].x + all[pinnedColumns - 1].width;
    }
    onFocusedCellChanged: {
        const kept = keptOver(focusedCell);
        if (kept < 0)
            return;
        const end = focusedCell.x + focusedCell.width;
        if (focusedCell.x + 0.01 < kept + contentX - originX)
            contentX = Math.max(originX, originX + focusedCell.x - kept);
        else if (end > width + contentX - originX + 0.01)
            contentX = Math.max(originX, originX + end + rowPadding - width);
    }
    onContentXChanged: {
        if (waitingChange !== null)
            numbersLater.restart();
        const kept = keptOver(focusedCell);
        if (kept >= 0 && focusedCell.x + 0.01 < kept + contentX - originX)
            table.Window.activeFocusItem.focus = false;
    }
    // Over cells that are not shown: a press there is one on the row, as beside its cells, never on a button or a field that
    // is not seen. Over the titles it does nothing: one that sorts is not pressed unseen. A TapHandler in a cell gets the
    // press all the same: it is enabled only while its cell's opacity is not 0.
    Component {
        id: cellCover
        MouseArea {
            property Item row: null
            objectName: "table.cellCover"
            visible: width > 0
            hoverEnabled: true
            cursorShape: undefined
            onClicked: mouse => table.pressRow(row, mouse)
        }
    }
    // By the row's own click area, which lies in its tint.
    function pressRow(row: Item, mouse: var): void {
        for (const area of (row as TableRow)?.tint?.children ?? [])
            if (area instanceof MouseArea)
                area.clicked(mouse);
    }
    Component {
        id: pinShift
        Translate {}
    }
    Component {
        id: pinBackground
        Rectangle {
            // The space before its cell, which the columns scrolling under it would show through.
            property real gap: 0
            property Item row: null
            anchors.fill: parent
            anchors.leftMargin: -gap
            z: -1
            // As the rest of the row under the pointer.
            Rectangle {
                readonly property Rectangle tint: (parent.row as TableRow)?.tint ?? null
                anchors.fill: parent
                visible: tint !== null
                color: tint?.color ?? "transparent"
                opacity: tint?.opacity ?? 0
            }
            // Under the kept cell's own content, over the cells scrolled beneath it.
            MouseArea {
                anchors.fill: parent
                visible: table.contentX > table.originX
                hoverEnabled: true
                cursorShape: undefined
                onClicked: mouse => table.pressRow(parent.row, mouse)
            }
        }
    }
    // A dialog's room for the table, its header included (-1: none): the table shows its rows there by the sidebar's
    // rule, all of them or whole rows and half the next, the cue that it scrolls (owner, 2026-11-29: the app's tables
    // end on a half row). shownHeight is the height that takes, for the dialog's layout.
    property real roomHeight: -1
    readonly property real roomRowsShown: roomHeight >= 0 ? rowsIn(Math.max(0, roomHeight - _headerHeight - barRoom)) : 0
    readonly property real shownHeight: count === 0 ? 2 * tableRowHeight : (roomHeight >= 0 ? rowsHeight(roomRowsShown) + barRoom : rowsHeight(visibleRowCount)) + _headerHeight
    maxRowCountShow: roomColumn && roomShown > 0 ? Math.floor(roomShown) : roomHeight >= 0 ? Math.floor(roomRowsShown) : EaStyle.Sizes.tableMaxRowCountShow
    // Counted in the table's rows: its own rows' heights, where they are another (rowExtras), and the sideways bar's strip.
    visibleRowCount: roomColumn && givenHeight > 0 ? (Math.min(givenHeight, fullHeight) - _headerHeight) / tableRowHeight : roomHeight >= 0 ? (rowsHeight(roomRowsShown) + barRoom) / tableRowHeight : (hasMoreRows ? maxRowCountShow : count) + barRoom / tableRowHeight
    // Shown only while its rows overflow the height it was given (a dialog may size a table past the row cap):
    // AsNeeded showed a bar for seconds after any move, rows that fit included (the owner, 2026-11-23).
    scrollBarPolicy: contentHeight > height - barRoom + 0.5 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
    // The row-number column fits the widest number in the bold the current row's number takes, measured again when
    // the font changes (a web font arriving after the first layout).
    // From the row count alone: a measuring pass advances modelRevision while rows that read this are made.
    readonly property real numberColumnWidth: numberColumnWidthFor(count)
    // The row-number column's width for a number of rows: a list that sizes itself from its whole catalogue rather
    // than the rows it shows asks for that count.
    function numberColumnWidthFor(rows: int): real {
        return Math.ceil(boldMetrics.advanceWidth(String(Math.max(1, rows)))) + AppSizes.tableCellMargin * 2;
    }
    property int modelRevision: 0
    // The one column rule (ADR-0029; the owner, 2026-10-24 and 2026-10-27). The row-number column and every flex
    // column (-1) fit their header and their widest cell, each with the same margin, so every two neighbours sit as
    // far apart. Numbers are right-aligned under right-aligned headers, text left-aligned, icons centred. An empty
    // filler cell after the last data column takes the rest of the row, so nothing moves towards the row buttons,
    // which keep their widths at the right. `equalColumns` keeps the flex columns equal instead (atom sites, atomic
    // displacements, the Analysis parameters), and `spreadColumns` shares the rest among those columns after their
    // fitted widths (Measured data). A row too narrow for its texts loses the margins first, then narrows its text
    // columns; a number column keeps its widest text, and a row still too wide scrolls sideways. Widths follow the content: a change of the content fits them again,
    // and scrolling changes none.
    // The shared column model (ADR-0103 decision 4): a table declares each column's kind and nothing else, and the
    // widths, the spare width and the alignments follow from the kinds, the same for every table (the owner,
    // 2026-11-22). A kind is one of
    //   "index"   the row number;
    //   "mark"    a small icon at the row's start (a colour, a datablock's icon);
    //   "name"    text a user gave: cut in its middle only when the sidebar cannot fit it;
    //   "text", "short"    fixed text, at a long or a short text's width;
    //   "code"    a short text at the right, like a number, one and a half em after its neighbour (a Wyckoff position);
    //   "number", "value", "uncertainty", "displacement", "change"    a number at its content type's width;
    //   "bracketed" a value with its uncertainty in brackets behind it, at the width of both;
    //   "unit"    a unit, right after its value;
    //   "control" a check box or a button: at the table's right edge;
    // or a number, a fixed width (a selector sized from its options). A number, unit, mark, control or the row number
    // takes its kind's width or its header's, whichever is wider; a text column its header or its widest text. The spare
    // is left before the controls, or at the right end; nothing scrolls sideways (the owner, 2026-11-23). A table that
    // sets `columns` itself (the parameter table, which drops columns) keeps its own rule.
    property var columnKinds: []
    // The left padding of a "code" column, which makes its gap one and a half em, and the room its title and plain texts
    // leave at the right for the arrow of the lists in it, so that all of them end at one edge.
    readonly property real codeInset: EaStyle.Sizes.fontPixelSize * 1.5 - AppSizes.tableCellMargin - columnSpacing
    property real codeArrowRoom: 0
    onCodeArrowRoomChanged: {
        if (keepsWidths)
            numbersChanged();
        Qt.callLater(refit);
    }
    // The longest text of a number column that shows every digit, by the column's index: the column is as wide as it, and
    // wider than its kind's others.
    property var columnSamples: ({})
    onColumnSamplesChanged: fitKinds()
    // Where a text column's texts are, by column: the model role it shows, or {role, edited: true} for a column of
    // inputs (measured in bold with room for the caret), or {role, bold: true} for bold labels, or {role, bare: true} for
    // cells that draw it without the cell margins. A text put together from roles is a function of the row, in place of
    // the role. When every text column names one, the widths come from the kinds, the headers and the model alone: no row
    // is made to measure them, so they are known while the table's group is folded and a first unfold changes nothing (edi
    // ADR-0105). A table whose text comes with more than its letters (icons, a selector) is measured from its rows.
    property var columnTexts: []
    onColumnTextsChanged: {
        textsFresh = true;
        Qt.callLater(refit);
    }
    readonly property bool kindModel: columnKinds.length > 0
    function kindIsControl(kind: var): bool {
        return kind === "control" || kind === "mark";
    }
    // The gap between two neighbouring columns' content: each cell's margin and the column spacing, as in the Analysis
    // table (the owner, 2026-11-23; the layout check's limit).
    readonly property real contentGap: AppSizes.tableCellMargin * 2 + EaStyle.Sizes.tableColumnSpacing
    readonly property real columnSpacing: EaStyle.Sizes.tableColumnSpacing
    // The columns a table gives up when they do not all fit, the first first, each step a list (ADR-0103 decision 2).
    // Empty: every column stays.
    property var dropOrder: []
    // Which of `shown` a table drops: the next step of dropOrder while the rest, each `widthOf(column)` wide, pass
    // `roomFor(dropped)`, the room those columns have.
    function droppedFor(shown: var, widthOf: var, roomFor: var): var {
        let dropped = [];
        for (const step of dropOrder) {
            const kept = shown.filter(column => !dropped.includes(column));
            if (kept.reduce((total, column) => total + widthOf(column), 0) <= roomFor(dropped))
                break;
            dropped = dropped.concat(step.filter(column => !dropped.includes(column)));
        }
        return dropped;
    }
    // The titles of a table whose text columns drop. Each column keeps at least its whole title and five characters, which
    // the titles alone give, so the columns shown are known before any row is measured (T6).
    property var columnTitles: []
    property var columnMinimums: columnTitles.map(title => title === "" ? 0 : Math.max(5 * EaStyle.Sizes.fontPixelSize, Math.ceil(metrics.advanceWidth(title))))
    property var columns: kindModel ? columnKinds.map((kind, index) => typeof kind === "number" ? kind : kind === "index" ? numberColumnWidth : kind === "control" ? (pitchedButtons ? AppSizes.iconButtonPitch - columnSpacing : controlColumnWidth + (index < columnKinds.length - 1 ? AppSizes.tableCellMargin : 0)) : kind === "mark" ? AppSizes.tableControlWidth : -1) : []
    // A row ending in icon buttons alone: they stand the app bar's pitch apart (AppSizes.iconButtonPitch).
    property bool pitchedButtons: false
    // A row button's box, as wide as a button in a data cell, and the cell margins that part it from its neighbours; the
    // last one ends at its column's edge (T1, T3). A mark's column is its icon's and the margins.
    readonly property real controlColumnWidth: EaStyle.Sizes.tableRowHeight - 4 + AppSizes.tableCellMargin
    // Whether the row buttons' boxes keep that margin: the columns above are that wide.
    property bool insetButtons: kindModel
    // One type per column ("number", "short", "text", or "" for an icon, a check box or a column sized by its header):
    // when given, the widths come from the types and no row is measured, so changing data never moves a column
    // (ADR-0103 rule 4). A table without it fits its columns to its rows (ADR-0029).
    property var columnTypes: kindModel ? columnKinds.map(kind => typeof kind === "number" || kind === "index" || kindIsControl(kind) ? "" : kind) : []
    // The type of every flex column (-1) that columnTypes leaves untyped, e.g. "number" for a table of values.
    property string defaultColumnType: ""
    // The width the columns need. A number column is never narrower than its widest text, so a row wider than the
    // table scrolls sideways, its header with it.
    // A hidden (zero-width) column takes no spacing: the row's positioner skips it.
    readonly property real rowsWidth: columnWidths.reduce((sum, width) => sum + Math.max(0, width), 0) + EaStyle.Sizes.tableColumnSpacing * Math.max(0, columnWidths.filter(width => width > 0.5).length - 1) + rowPadding * 2
    // A sidebar table never scrolls sideways: its columns are sized to its width (ADR-0103 decision 4); only a table
    // outside the sidebar (a dialog's) may, when its rows are wider, and one that keeps its titles whole
    // (scrollsInSidebar).
    readonly property bool scrollsSideways: (!spansWidth || scrollsInSidebar) && rowsWidth > width + 0.5
    contentWidth: scrollsSideways ? rowsWidth : width
    flickableDirection: scrollsSideways ? Flickable.AutoFlickDirection : Flickable.VerticalFlick
    // Shown all the time the columns are wider than the table, as the vertical one is while the rows are taller: at rest it
    // is the only sign of more columns to the right.
    ScrollBar.horizontal: EaElements.ScrollBar {
        // Over its strip.
        z: 1
        policy: table.scrollsSideways ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        interactive: table.scrollBarInteractive
    }
    // The bar's own strip below the rows, as high as the bar under the pointer: the table is that much higher, so no row
    // moves when it comes, and the last row scrolls clear of it.
    readonly property real barRoom: scrollsSideways && count > 0 ? 12 : 0
    bottomMargin: barRoom
    Rectangle {
        objectName: "table.barStrip"
        parent: table
        z: 0.5
        visible: table.barRoom > 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: table.barRoom
        color: EaStyle.Colors.themeBackground
        // A row passing under the strip takes no press through it.
        MouseArea {
            anchors.fill: parent
        }
    }
    Binding {
        target: table.ScrollBar.vertical
        property: "bottomPadding"
        value: table.barRoom
        when: table.barRoom > 0
    }
    Binding {
        target: table.ScrollBar.vertical
        property: "bottomInset"
        value: table.barRoom
        when: table.barRoom > 0
    }
    // A table of values the user does not edit (calculated, or read from a file): its rows take no hover tint and its
    // value cells (CellLabel, NumberLabel) the grey of a cell shown, not edited, so editable tables stand out.
    property bool readOnly: false
    // On the Info tab, whose values are all read-only text (ADR-0140): its rows take the read-only role.
    property bool infoValues: false
    function placeInfo() {
        infoValues = ApplicationInfo.sidebarInInfoTab(table);
    }
    onParentChanged: Qt.callLater(placeInfo)
    // Its values as text: a cell's whole value (a number shown shorter, in full), and a row's cells tab-separated, the
    // row number left out.
    // A cell that shows no text of its own (an icon, a parameter's name drawn with its icons) says what it copies in
    // `copyText`.
    function cellText(cell): string {
        // A number cell showing nothing (no calculation yet, an excluded point) copies nothing, not its NaN.
        if (cell.copyText === undefined && cell.number !== undefined && cell.number === "")
            return "";
        return String(cell.copyText ?? cell.full ?? cell.fullText ?? cell.text ?? "");
    }
    function rowCells(row): var {
        const cells = [];
        for (const scope of row.children)
            for (const item of scope.children)
                if (item instanceof Row)
                    for (const cell of item.children)
                        if (cell.visible && cell.width > 0 && !cell.marksCurrentRow)
                            cells.push(cell);
        return cells;
    }
    function rowText(row): string {
        return rowCells(row).map(cell => cellText(cell)).join("\t");
    }
    function openCopyMenu(row, point): void {
        const cell = rowCells(row).find(c => {
            const at = c.mapFromItem(row, point.x, point.y);
            return c.opacity > 0 && at.x >= 0 && at.x < c.width;
        });
        const menu = copyMenuComponent.createObject(row, {
            value: cell ? cellText(cell) : "",
            hidden: (cell?.number ?? cell?.shownValue) !== undefined && cell.shortened === true,
            whole: rowText(row)
        });
        menu.popup();
    }
    Component {
        id: copyMenuComponent
        EaElements.Menu {
            id: copyMenu
            property string value: ""
            // The cell shows its number shorter: the menu says it in full.
            property bool hidden: false
            property string whole: ""
            onClosed: destroy()
            EaElements.MenuItem {
                objectName: "table.copyValue"
                text: copyMenu.hidden ? qsTr("Copy value %1").arg(copyMenu.value) : qsTr("Copy value")
                allowed: copyMenu.value !== ""
                onTriggered: ApplicationInfo.copyText(copyMenu.value)
            }
            EaElements.MenuItem {
                objectName: "table.copyRow"
                text: qsTr("Copy row")
                onTriggered: ApplicationInfo.copyText(copyMenu.whole)
            }
        }
    }
    // Ctrl+C on an Info table copies its current row.
    Shortcut {
        sequences: [StandardKey.Copy]
        enabled: table.infoValues && table.activeFocus && table.currentItem !== null
        onActivated: ApplicationInfo.copyText(table.rowText(table.currentItem))
    }
    property bool equalColumns: false
    property var spreadColumns: []
    // The column margin is separate from the cell's own measured insets (ADR-0029).
    // A kind-model table's columns are at their content's width with no margin (the cell's inset is its padding).
    autoColumnPadding: kindModel ? 0 : EaStyle.Sizes.tableColumnSpacing * 3
    // A final name can use the rest of the row. With trailing controls, the
    // last data column holds the spare space before them.
    readonly property int fillerIndex: {
        if (equalColumns || spreadColumns.length > 0 || !kindFloors)
            return -1;
        if (kindModel) {
            let trailingControl = false;
            for (let index = columnKinds.length - 1; index > 0; --index) {
                const kind = columnKinds[index];
                if (kind === "control")
                    trailingControl = true;
                else if (typeof kind === "number" ? kind > 0.5 : kind !== "index" && !kindIsControl(kind))
                    return trailingControl || kind === "name" ? index : -1;
            }
            return -1;
        }
        // Without kinds too: the last flexible column, so the spare is one block just before the controls (T4).
        const flexible = columns.map((width, index) => width === -1 ? index : -1).filter(index => index >= 0);
        return flexible.length > 0 ? flexible[flexible.length - 1] : -1;
    }
    // Each column's widest text, its header's or a cell's, without the margin; the cells' alone, as last measured.
    property var fittedWidths: []
    // The width every column needs at its content, with the spacings, the row padding and the border (the width check
    // reads it).
    readonly property real naturalWidth: {
        if (!kindModel || fittedWidths.length !== columns.length)
            return 0;
        let sum = 0, taking = 0;
        for (let index = 0; index < columns.length; ++index) {
            const column = columns[index];
            if (column === -1) {
                sum += fittedWidths[index] ?? 0;
                ++taking;
            } else if (column > 0.5) {
                sum += column;
                ++taking;
            }
        }
        return sum + EaStyle.Sizes.tableColumnSpacing * Math.max(0, taking - 1) + rowPadding * 2;
    }
    property var contentWidths: []
    property bool refitting: true
    // The widths the rule gives, set as columnWidths only when one of them changes: each change makes every row apply
    // the widths again, and the rule is worked out again whenever the table's width moves during a page's layout.
    // Worked out only while the table can be seen: a sidebar width change on a page switch otherwise re-ruled every
    // table of every page (ADR-0102: hidden views do no work, the owner, 2026-11-23); shown again, it takes the width
    // it then has.
    readonly property var ruledWidths: visible ? ApplicationInfo.tableColumnWidths() : columnWidths
    // Hidden, the rule is the widths themselves; applying them would write the value it is read from (a binding loop
    // after a row load in Experiments).
    onRuledWidthsChanged: if (visible)
        ApplicationInfo.tableApplyRuledWidths(false)
    // The spare width the last data column holds after its content, as empty space before the row buttons: its
    // cells keep their text where it fits, a right-aligned number by its neighbours.
    property real fillerWidth: 0
    // Each padded cell's own paddings and alignment kind, by cell.
    property var basePaddings: new Map()
    property var cellKinds: new Map()
    // A cell's padding: its own, at least the cell margin on the side it aligns to, as much as its column keeps on the
    // other side, so neighbouring contents are one em apart whatever their alignment (T1), and in the last data column
    // the spare width after it. A
    // check box, which centres itself in its room, is pushed to the right edge by its left padding. A `fresh` cell, made
    // only to be measured, keeps its own paddings in no map, and the base paddings are returned.
    function columnRowOwner(row) {
        return ApplicationInfo.tableColumnRowOwner(row);
    }
    // Same width distribution as the pinned base ListView, with the original
    // row/cell lifetime retained across each observable width assignment.
    function applyWidths(row) {
        ApplicationInfo.tableApplyWidths(row);
    }
    function padForFiller(cell, column, kind = undefined, fresh = false) {
        return ApplicationInfo.tablePadForFiller(cell, column, kind, fresh);
    }
    property var checkCells: new Set()
    // A cell's kind, which sets how it aligns: a number, an icon or button, or text. A row button is checkable too, so
    // it is told from a check box by its icon first.
    // A cell's styling kind: from the column's declared kind in the kind model (numbers right, text left, controls as
    // the cell is), else from the cell itself.
    function kindOf(cell, index) {
        if (kindModel && index !== undefined && index < columnKinds.length) {
            const kind = columnKinds[index];
            if (kind === "code")
                return "code";
            if (typeof kind === "string" && !kindIsControl(kind) && kind !== "index")
                return ["number", "value", "uncertainty", "displacement", "change", "bracketed"].includes(kind) ? "number" : "text";
        }
        return ApplicationInfo.tableCellKind(cell);
    }
    function alignCell(cell, kind, fresh = false) {
        ApplicationInfo.tableAlignCell(cell, kind, fresh);
    }
    property var columnFitLife: ({
            alive: true,
            queued: false
        })
    function scheduleFitColumns() {
        ApplicationInfo.tableScheduleFitColumns();
    }
    Component.onDestruction: {
        // Nothing to say to a group that goes with it.
        if (roomGroup?.removed === false)
            roomGroup.holdTable(table, false);
        ApplicationInfo.tableDestroyed();
    }

    // Styles the cells of `rows` (alignment and padding), the view's rows when null, and returns the widths their cells
    // need, at least `from` (a part of the model measured before). Only the whole model is measured (fitWholeModel); a
    // row the view makes, scrolled into view, is only styled and takes the widths the model was measured to (the owner,
    // 2026-10-27).
    function fitColumns(rows = null, from = null) {
        return ApplicationInfo.tableFitColumns(rows, from);
    }
    // The fitted widths: each column's header or its widest measured cell. A change of the header alone needs no new
    // measure of the rows.
    function combineWidths() {
        ApplicationInfo.tableCombineWidths();
    }
    // Columns that come or go, or a longer longest text, take their kinds' widths at once: measuring the rows again can
    // take seconds, and until then every number column had an equal share, too narrow for a long position.
    function fitKinds() {
        if (kindModel && contentWidths.length > 0)
            Qt.callLater(combineWidths);
    }
    // Another title in a header cell: the rows' widths are used again as measured, but only while that measure holds. It
    // is these columns', and neither runs nor has been asked for again; else the rows are measured again.
    function measureHolds(): bool {
        return contentWidths.length > 0 && measuredKinds === kindsInOrder && !measureRunning && !refitting && !unfitted;
    }
    function refitTitles() {
        if (measureHolds())
            Qt.callLater(fitHeader);
        else
            refit();
    }
    // Late, when all that changed with the title is known. A measure asked for since then takes the title in.
    function fitHeader() {
        if (!columnFitLife.alive)
            return;
        if (measureHolds())
            combineWidths();
        else if (!measureRunning && !refitting)
            refit();
    }
    // The columns' kinds, a fixed column's without its width, and those the measured widths are of.
    readonly property string kindsInOrder: columnKinds.map(kind => typeof kind === "number" ? "fixed" : kind).join()
    property string measuredKinds: ""
    onContentWidthsChanged: measuredKinds = kindsInOrder
    // A change of the content fits the columns afresh to every row of the model (fitWholeModel), once the table shows.
    function refit() {
        ApplicationInfo.tableRefit();
    }
    // The cells of rows the view made, styled as the measured ones are.
    function styleCells() {
        ApplicationInfo.tableStyleCells();
    }
    // Forgets the cells of a row the view dropped, which would otherwise stay in the maps, each lookup scanning them.
    function forgetCells(cells) {
        ApplicationInfo.tableForgetCells(cells);
    }
    // Every row of the model is made beside the view, measured with the header, and dropped: the columns fit the widest
    // row wherever it is, and scrolling changes no width. A table not shown waits until it is.
    function fitWholeModel() {
        ApplicationInfo.tableFitWholeModel();
    }
    // A model of up to this many rows is measured at once, so a table settles while its group unfolds (a 112-point
    // background did not, measured a frame at a time). A larger one (a pattern's points) is measured a frame's worth
    // of rows at a time, so the window keeps responding; a new change of the content starts it again.
    readonly property int measuredAtOnce: 200
    // A refit of a table that has its widths already is measured in slices like a long model, whatever its length, and
    // the columns keep their widths until it ends (ADR-0102 rule 2); only the first fit is made at once.
    property bool liveRefit: false
    // Parameter columns reserve their kind's typical width, a kind's columns equal (tableCombineWidths); a table that
    // sets its own widths turns it off.
    // Drawn only once its columns have their widths from a finished measure and, in a sidebar, its room is placed: its
    // first drawn frame is its
    // layout, which then holds (T6, T7; the owner, 2026-11-23: tables changing their layout while a group opens). It
    // takes its place meanwhile.
    readonly property bool laidOut: columnWidths.length > 0 && columnWidths.every(width => width !== -1) && (roomColumn === null || roomShown > 0) && (!measureRunning || measuredEnough)
    property bool drawn: false
    onLaidOutChanged: if (laidOut)
        drawn = true
    opacity: drawn ? 1 : 0
    // A table whose layout never resolves (nothing left to measure) still shows; one being measured waits for it.
    Timer {
        running: table.visible && !table.drawn
        interval: 1500
        repeat: true
        onTriggered: if (!table.measureRunning && !table.refitting)
            table.drawn = true
    }
    property bool kindFloors: true
    // The titles' widths of the kind-reserved columns, kept for the rule's floors (tableColumnWidths).
    property var kindHeadings: []
    property bool measureSliced: false
    // A measure in progress, and whether the content changed meanwhile (it then runs once more when it ends).
    property bool measureRunning: false
    // A first measure that has run for 400 ms: the table shows with the rows it has measured, and the rest follow.
    property bool measuredEnough: false
    property double measureSince: 0
    property bool measureAgain: false
    // The whole model measured again a second after its values last changed (tableFitWholeModel).
    Timer {
        id: quietRefit
        interval: 1000
        onTriggered: table.refit()
    }
    property int measureRun: 0
    // The rows a measure started with. The view reports a new count late, often after they were measured: that report is
    // no new content.
    property int measuredCount: -1
    property int measuredRevision: -1
    onMeasureRunChanged: {
        measuredCount = count;
        measuredRevision = modelRevision;
    }
    property var measuredWidths: null
    function measureRows(run, from) {
        ApplicationInfo.tableMeasureRows(run, from);
    }
    Timer {
        id: measureLater
        property int run: 0
        property int from: 0
        // Not 0 ms, which keeps a slice always due (PageIncubation in engine_setup.cpp).
        interval: 1
        onTriggered: table.measureRows(run, from)
    }
    // Rows not made while their page is still built in the background are measured a little later, when they can be
    // made, for at most ten seconds. Measured without them, a column fits only its header.
    property int unmadeRetries: 0
    Timer {
        id: measureMade
        property int run: 0
        property int from: 0
        interval: 100
        onTriggered: table.measureRows(run, from)
    }
    // Content that changed while the table was not shown, measured once it is.
    property bool unfitted: false
    // onScreen can miss the change that shows the table (a large table on the page a project opened onto stayed
    // unmeasured, Name taking the whole width): a visible table still waiting looks again a few times a second.
    Timer {
        interval: 250
        repeat: true
        running: table.unfitted && table.visible
        onTriggered: if (ApplicationInfo.tableOnScreen())
            table.refit()
    }
    onVisibleChanged: {
        ApplicationInfo.tableVisibleChanged();
        Qt.callLater(readNumbers);
        roomColumn?.heightsChanged();
        // Rows made while it was hidden may have had another width's heights.
        Qt.callLater(readRowHeights);
    }
    onOnScreenChanged: ApplicationInfo.tableOnScreenChanged()
    // Whether the table can be seen: in no collapsed group, and on the current item of every SwipeView it is in (a page,
    // a sidebar tab). A large model waits until its table can be seen: a pattern's points kept the window busy for many
    // seconds after a project opened. A small one is measured as soon as it is visible, as it takes little time.
    readonly property bool onScreen: ApplicationInfo.tableOnScreen()
    // Outside the window: its rows are only measured, and a row in a window costs far more to make and to drop (each
    // cell joins and leaves the window's signals, a scan of all of them).
    readonly property Item measuringHost: Item {
        width: table.width
        DelegateModel {
            id: measuringRows
            model: null
            delegate: table.delegate
        }
    }
    // A column that comes, goes or turns flexible measures the rows again, unless it holds only controls; a fixed
    // column's new width only works out the rule again.
    property string flexLayout: ""
    onColumnsChanged: {
        ApplicationInfo.tableColumnLayoutChanged();
        if (fittedWidths.length !== columns.length) {
            // At once, for the frame painted before the later fit, which takes the new titles too.
            if (kindModel && contentWidths.length > 0)
                combineWidths();
            fitKinds();
        }
    }
    // The spare width follows the columns: the last data column's cells take it as padding after their content.
    onColumnWidthsChanged: ApplicationInfo.tableColumnsChanged(true)
    onModelRevisionChanged: {
        ApplicationInfo.tableColumnsChanged(false);
        Qt.callLater(repairRows);
    }
    onCountChanged: {
        snapIntoBounds();
        // The first rows count at once, later ones as any new text.
        if (!keepsWidths || numbersFresh) {
            numbersStale = true;
            Qt.callLater(readNumbers);
        }
        if (count !== measuredCount || modelRevision !== measuredRevision || !(measureRunning || measureHolds()))
            ApplicationInfo.tableColumnsChanged(false);
        Qt.callLater(repairRows);
        Qt.callLater(readRowHeights);
    }
    // Fewer rows (a filter, a removal) leave the old scroll beyond the new end, which ListView then eases back, so the
    // rows slid in under a blank band (the owner, 2026-11-17). The view moves at once instead: to the top when every row
    // fits, else to the nearest position that shows rows.
    onContentHeightChanged: {
        snapIntoBounds();
        rowsInViewChanged();
    }
    onOriginYChanged: snapIntoBounds()
    function snapIntoBounds() {
        if (moving || dragging || flicking)
            return;
        const top = originY;
        const bottom = count <= maxRowCountShow ? top : Math.max(top, originY + contentHeight + barRoom - height);
        if (contentY < top - 0.5 || contentY > bottom + 0.5)
            contentY = Math.min(Math.max(contentY, top), bottom);
    }
    Component.onCompleted: {
        if (laidOut)
            drawn = true;
        ApplicationInfo.tableApplyRuledWidths(true);
        refit();
        roomColumn = findRoomColumn();
        roomGroup = findRoomGroup();
        roomGroup?.holdTable(table, true);
        Qt.callLater(readRowHeights);
    }
    onHeightChanged: {
        snapIntoBounds();
        rowsInViewChanged();
        Qt.callLater(repairRows);
        Qt.callLater(keepHeaderOnTop);
    }
    // The header stays at the top of the view, over the rows scrolled under it. A scroll set while the view was laying
    // out could leave it where the previous scroll put it, with a slice of an earlier row above it.
    onContentYChanged: {
        Qt.callLater(keepHeaderOnTop);
        if (waitingChange !== null)
            numbersLater.restart();
        rowsInViewChanged();
    }
    // A scroll, another height or other rows' heights show other rows of a long model, whose numbers are read at rest.
    function rowsInViewChanged(): void {
        if (!narrowsFirst || keepsWidths || count <= numbersAtOnce)
            return;
        numbersScrolled = true;
        numbersLater.restart();
    }
    function keepHeaderOnTop() {
        if (headerItem && headerPositioning === ListView.OverlayHeader && Math.abs(headerItem.y - contentY) >= 0.5)
            headerItem.y = contentY;
    }
    // A view whose rows were all replaced before it laid out again could stop filling and show one stale row of what
    // its count promised (the owner, 2026-11-03): once it has laid out, such a view is rebuilt (ViewRows).
    function repairRows() {
        if (!columnFitLife.alive || !visible || count === 0)
            return;
        forceLayout();
        ViewRows.refill(table);
    }
    Connections {
        property var ownerLife: null
        Component.onCompleted: ApplicationInfo.tableOwnerCallback(3)
        target: table.contentItem
        function onChildrenChanged() {
            ApplicationInfo.tableOwnerCallback(0);
        }
    }
    // A header whose cells change after it was made (a column per structure arriving with the calculation) has
    // them sized and the columns fitted again.
    Connections {
        property var ownerLife: null
        Component.onCompleted: ApplicationInfo.tableOwnerCallback(3)
        target: table.headerItem
        ignoreUnknownSignals: true
        function onImplicitColumnWidthsChanged() {
            ApplicationInfo.tableOwnerCallback(1);
        }
    }
    // Long IDs and paths must leave room for the numeric cells and row controls.
    property real maximumTextColumnShare: 0.25
    // Each measured role's text width per row. An update measures only the rows it names, and the column
    // only changes when one of those widths did: a scan's rows update one by one, hundreds of times.
    property var rowWidths: ({})

    function textWidth(row: int, role: string): real {
        return ApplicationInfo.tableTextWidth(row, role);
    }
    // The width of `text` in the table's font.
    function advance(text: string): real {
        return ApplicationInfo.tableAdvance(text);
    }
    // The same with a long text cut to its first and last six characters, the narrowest a name gets.
    function advanceCut(text: string): real {
        return text.length > 12 ? Math.min(advance(text), advance(text.slice(0, 6) + "…" + text.slice(-6))) : advance(text);
    }
    function textColumnWidth(role: string, title: string): real {
        return ApplicationInfo.tableTextColumnWidth(role, title, false);
    }
    // A fixed column sized by its type ("number", "short", "text") and its title, never by its rows (ADR-0103 rule 4).
    function typeColumnWidth(type: string, title: string): real {
        return ApplicationInfo.tableTypeColumnWidth(type, title);
    }
    // The widest of the column's texts and its title, with a cell's margins, however wide the table is.
    function naturalTextColumnWidth(role: string, title: string): real {
        return ApplicationInfo.tableTextColumnWidth(role, title, true);
    }
    // Cleared in place: the bindings that read the cache depend on modelRevision, never on the cache itself.
    function forgetWidths() {
        ApplicationInfo.tableForgetWidths();
    }
    function remeasure() {
        ApplicationInfo.tableRemeasure();
    }

    // A table with a current row (the base's `currentRow`, which its moving accent marker shows; edi ADR-0017 §11)
    // selects no row, since the base draws a bar on a selected (clicked) row, which would show at once beside the
    // marker (the owner, 2026-10-13).
    property bool marksCurrentRow: clickMarksRow
    selectable: !marksCurrentRow
    // A table whose current row is the one last clicked, on any of its cells (TableRow), as in the k-vector dialog: every
    // table in a dialog marks its row as the sidebar's tables do (the owner, 2026-11-30).
    property bool clickMarksRow: false
    currentRow: clickMarksRow ? currentIndex : -1

    onModelChanged: forgetWidths()
    // While traced, each model reset and its row count: rows remade on a reset are a GUI-thread cost.
    Connections {
        target: ApplicationInfo.traceTables() ? table.sourceModel : null
        ignoreUnknownSignals: true
        function onModelReset() {
            console.warn(`table reset: ${table.objectName} ${table.count}`);
        }
        function onLayoutChanged() {
            console.warn(`table layout: ${table.objectName} ${table.count}`);
        }
    }

    FontMetrics {
        id: metrics
        property var ownerLife: null
        Component.onCompleted: ApplicationInfo.tableOwnerCallback(3)
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        onFontChanged: ApplicationInfo.tableOwnerCallback(2)
    }
    FontMetrics {
        id: boldMetrics
        property var ownerLife: null
        Component.onCompleted: ApplicationInfo.tableOwnerCallback(3)
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        font.bold: true
        onFontChanged: {
            ApplicationInfo.tableOwnerCallback(2);
            if (table.keepsWidths)
                table.startNumbers();
        }
    }
    Connections {
        property var ownerLife: null
        Component.onCompleted: ApplicationInfo.tableOwnerCallback(3)
        // Only an item model signals changed rows; a plain list has nothing to connect.
        target: table.mirrorsRows ? table.rowsMirror : null
        ignoreUnknownSignals: true
        function onDataChanged(topLeft, bottomRight) {
            ApplicationInfo.tableDataChanged(topLeft, bottomRight);
        }
        function onCountChanged() {
            ApplicationInfo.tableOwnerCallback(2);
        }
        function onModelReset() {
            ApplicationInfo.tableOwnerCallback(2);
        }
        function onRowsMoved() {
            ApplicationInfo.tableOwnerCallback(2);
        }
        function onLayoutChanged() {
            ApplicationInfo.tableOwnerCallback(2);
        }
    }
}
