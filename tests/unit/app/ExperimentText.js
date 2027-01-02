.pragma library

// A calculated value may differ in its final digits between platforms.
// All other writer fields, row order, spacing, and identities stay byte-exact.
const experimentCalculated = new Set([
    "_data.d_spacing", "_data.intensity_calc", "_data.intensity_bkg",
    "_refln.d_spacing", "_refln.sin_theta_over_lambda", "_refln.f_calc",
    "_refln.f_squared_calc", "_refln.two_theta", "_refln.time_of_flight"
]);
const structureCalculated = new Set([
    "_expanded_atom_site.cartn_x", "_expanded_atom_site.cartn_y",
    "_expanded_atom_site.cartn_z", "_geom_bond.distance"
]);
const decimal = /^-?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?$/;

function rowProblem(actual, expected, headers, allowed, line) {
    const left = actual.match(/\s+|\S+/g) || [];
    const right = expected.match(/\s+|\S+/g) || [];
    if (left.length !== right.length)
        return "line " + line + ": calculated row token or spacing count changed";
    let column = 0;
    for (let i = 0; i < right.length; ++i) {
        if (/^\s+$/.test(right[i])) {
            if (left[i] !== right[i]) return "line " + line + ": row spacing changed";
            continue;
        }
        if (column >= headers.length)
            return "line " + line + ": extra row field";
        if (left[i] !== right[i]) {
            if (!allowed.has(headers[column]) || !decimal.test(left[i]) ||
                    !decimal.test(right[i]))
                return "line " + line + " " + headers[column] + ": writer token " +
                    JSON.stringify(left[i]) + " != " + JSON.stringify(right[i]);
            const a = Number(left[i]);
            const b = Number(right[i]);
            if (!isFinite(a) || !isFinite(b) ||
                    Math.abs(a - b) > 1e-12 * Math.max(1, Math.abs(a), Math.abs(b)))
                return "line " + line + " " + headers[column] + ": calculated value " +
                    JSON.stringify(left[i]) + " != " + JSON.stringify(right[i]);
        }
        ++column;
    }
    return column === headers.length ? "" : "line " + line + ": missing row field";
}

function writerProblem(actual, expected, allowed, prefixes, kind) {
    if (actual === expected) return "";
    const left = actual.split("\n");
    const right = expected.split("\n");
    if (left.length !== right.length) return kind + " Text line count changed";
    let headers = [];
    let readingHeaders = false;
    let calculatedRows = false;
    for (let i = 0; i < right.length; ++i) {
        const e = right[i];
        const a = left[i];
        if (e === "loop_") {
            if (a !== e) return "line " + (i + 1) + ": loop header changed";
            headers = [];
            readingHeaders = true;
            calculatedRows = false;
            continue;
        }
        if (readingHeaders && e.startsWith("_")) {
            if (a !== e) return "line " + (i + 1) + ": column header changed";
            headers.push(e);
            continue;
        }
        if (readingHeaders) {
            readingHeaders = false;
            calculatedRows = headers.length > 0 && headers.every(h =>
                prefixes.some(prefix => h.startsWith(prefix)));
        }
        if (e === "" || e.startsWith("_") || e.startsWith("data_"))
            calculatedRows = false;
        if (calculatedRows) {
            const difference = rowProblem(a, e, headers, allowed, i + 1);
            if (difference) return difference;
        } else if (a !== e) {
            return "line " + (i + 1) + ": " + kind + " writer bytes " +
                JSON.stringify(a.slice(0, 120)) + " != " + JSON.stringify(e.slice(0, 120));
        }
    }
    return "";
}

function problem(actual, expected) {
    return writerProblem(actual, expected, experimentCalculated,
                         ["_data.", "_refln."], "experiment");
}

function structureProblem(actual, expected) {
    return writerProblem(actual, expected, structureCalculated,
                         ["_expanded_atom_site.", "_geom_bond."], "structure");
}

// The Cartesian frame of a right-angled cell has exact zeros, and a save writes them as 0. A file of an earlier save
// has there what the rounding of a cosine left, such as 0.000000000000000293915. This is its text with those calculated
// numbers as 0; every other character stays.
function exactZeros(text) {
    if (["alpha", "beta", "gamma"].some(angle => !new RegExp("^_cell\\.angle_" + angle + "[ \\t]+90\\.?0*$", "m").test(text)))
        return text;
    const left = word => /^-?0\.0{12,}\d+$/.test(word) ? "0" : word;
    let columns = [], heading = false;
    return text.split("\n").map(line => {
        if (line === "loop_") {
            columns = [];
            heading = true;
        } else if (heading && line.startsWith("_")) {
            columns.push(line);
        } else if (line === "" || line.startsWith("_")) {
            columns = [];
            if (/^_atom_sites_cartn_transform\.mat_(12|13|23) /.test(line))
                return line.split(" ").map(left).join(" ");
        } else {
            heading = false;
            return line.split(" ").map((word, index) =>
                /^_expanded_atom_site\.cartn_[xyz]$/.test(columns[index] ?? "") ? left(word) : word).join(" ");
        }
        return line;
    }).join("\n");
}

// A save keeps a given 90. or 6.0 as typed (ADR-0152 point 7); the reference writer wrote 90 and 6.
function withoutEndPoints(text) {
    return text.replace(/(^|[ \t])(-?\d+)(?:\.0*|(\.\d*[1-9])0+)(?=[ \t(]|$)/gm, (all, before, whole, part) =>
        before + whole + (part ?? ""));
}

// Where the text and the given file differ in such an end: a line that lost it though the reference has the line, and
// a single item or a table's number that got a point the file does not give. Only a parameter keeps its typed digits:
// these two are settings, and the app writes their numbers in the short form, as it does a table's number without the
// bracket of a fitted value.
const settings = ["_geom.min_bond_distance_cutoff", "_peak_profile.cutoff_widths"];
function lostEndPoints(text, source, reference) {
    const kept = line => line.startsWith("_") ? line :
        line.split(" ").map(word => word.includes("(") ? word : withoutEndPoints(word)).join(" ");
    const held = text.split("\n").map(kept), known = withoutEndPoints(reference).split("\n");
    return source.split("\n").filter(line => withoutEndPoints(line) !== line &&
        !settings.includes(line.split(/[ \t]/)[0]) && known.includes(withoutEndPoints(line)) &&
        !held.includes(kept(line))).concat(addedEndPoints(text, source));
}
function pointed(text) {
    return text.split(/[\s(]+/).filter(word => /^-?\d+\.$/.test(word));
}
function addedEndPoints(text, source) {
    const plain = line => line.trim().replace(/[ \t]+/g, " ");
    const given = new Set(source.split("\n").map(plain));
    const numbers = new Set(pointed(source));
    return text.split("\n").filter(line => /^_\S+[ \t]+-?\d+\.$/.test(line) ? !given.has(plain(line)) :
        pointed(line).some(number => !numbers.has(number)))
        .map(line => "added: " + line);
}
