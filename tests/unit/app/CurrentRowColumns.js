.pragma library

// Use the visual row's direct children, including Repeater cells and spacer
// columns. A nested editor's order alone cannot identify its visible column.
function cells(row) {
    const first = Array.from(row?.contentRowData ?? []).find(item =>
        item && typeof item.horizontalAlignment === "number" && item.parent);
    return first ? Array.from(first.parent.children).filter(item =>
        item.visible && item.width > 0.5 && item.height > 0) : [];
}

function bounds(item, table) {
    const left = item.mapToItem(table, 0, 0).x;
    const right = item.mapToItem(table, item.width, 0).x;
    return [left, right];
}

function inside(cell, header, table) {
    const [left, right] = bounds(cell, table);
    const [start, end] = bounds(header, table);
    const midpoint = (left + right) / 2;
    return midpoint >= start - 1 && midpoint <= end + 1;
}

function heading(header) {
    return header.uid || header.objectName || header.text || "(unlabelled)";
}

function namedError(table, editor, expected) {
    const headers = cells(table.headerItem);
    const matches = headers.filter(header => heading(header) === expected);
    if (matches.length !== 1)
        return table.objectName + " needs one visible heading " + expected;
    if (!inside(editor, matches[0], table))
        return editor.objectName + " is not under " + expected;
    return "";
}

function numericErrors(table, row) {
    const headers = cells(table.headerItem);
    const errors = [];
    for (const [index, slot] of cells(row).entries()) {
        const editor = numericEditor(slot);
        if (!editor)
            continue;
        const identity = editor.item?.uid || editor.uid;
        const header = (identity && headers.find(item => item.uid === identity)) || headers[index];
        if (!header || !inside(editor, header, table))
            errors.push((editor.objectName || identity || ("numeric column " + index))
                + " is not under " + (header ? heading(header) : "a visible header cell"));
    }
    return errors;
}

function numericEditor(item) {
    if (!item.visible || item.width <= 0.5 || item.height <= 0)
        return null;
    // Include locked parameters with a numeric popup. Plain NumberLabels
    // without an editor or popup have no input to route to a column.
    if (item.showsNumber === true || item.accepts === "integer" ||
            (item.popupOpen !== undefined && (item.valueText !== undefined || item.fullValue !== undefined)))
        return item;
    for (const child of item.children ?? []) {
        const editor = numericEditor(child);
        if (editor)
            return editor;
    }
    return null;
}
