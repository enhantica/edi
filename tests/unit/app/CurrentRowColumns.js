.pragma library

// These controls either have no schema UID or use the UID of an edited value
// rather than that of the column. Match their stable names, excluding the row.
const numericHeadings = {
    "atomSiteAdp.ani11": "atom_site_aniso.adp_11",
    "atomSiteAdp.ani22": "atom_site_aniso.adp_22",
    "atomSiteAdp.ani33": "atom_site_aniso.adp_33",
    "atomSiteAdp.ani12": "atom_site_aniso.adp_12",
    "atomSiteAdp.ani13": "atom_site_aniso.adp_13",
    "atomSiteAdp.ani23": "atom_site_aniso.adp_23",
    "magneticFormFactor.c2": "magnetic_form_factor.j2_coefficient",
    "magneticFormFactor.c4": "magnetic_form_factor.j4_coefficient",
    "magneticFormFactor.c6": "magnetic_form_factor.j6_coefficient",
    "preferredOrientation.indexH": "preferred_orientation.index_h",
    "preferredOrientation.indexK": "preferred_orientation.index_k",
    "preferredOrientation.indexL": "preferred_orientation.index_l",
    // The background input fixture opens a constant-wavelength experiment.
    "background.position": "data.two_theta",
    "background.order": "background.order",
    "parameters.value": "Value",
    "generated.atom_site.fract_x": "x",
    "generated.atom_site.fract_y": "y",
    "generated.atom_site.fract_z": "z",
    "generated.atom_site.occupancy": "Occ",
    "generated.atom_site.adp_iso": "Iso/eq"
};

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
    const name = editor.objectName || editor.item?.uid || heading(editor);
    const matches = cells(table.headerItem).filter(header => heading(header) === expected);
    if (matches.length !== 1)
        return name + " in " + table.objectName + " needs one visible heading " + expected;
    if (!inside(editor, matches[0], table))
        return name + " is not under " + expected;
    return "";
}

function numericErrors(table, row) {
    const errors = [];
    for (const slot of cells(row)) {
        const editor = numericEditor(slot);
        if (!editor)
            continue;
        const name = (editor.objectName || "").replace(/\.\d+$/, "");
        const expected = numericHeadings[name] || editor.item?.uid || editor.uid;
        const error = expected ? namedError(table, editor, expected) :
            (editor.objectName || "Unnamed numeric editor") + " in " + table.objectName +
                " needs a heading identified by its name or UID";
        if (error)
            errors.push(error);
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
