.pragma library
.import "../../fixtures/scan_views/oklab.js" as Oklab
const activeSchemes = ["main", "colourBlindSafe"];

function activeColours(proof, token, dark) {
    const name = {"main": "Main", "colourBlindSafe": "Colour-blind safe"}[token];
    if (!name) throw Error("The shared figure palette must use an active ADR-0084 choice");
    // The owner-approved table in the published palette provenance, independent of the embedded TSVs.
    const document = proof.repoText("data/palettes/PROVENANCE.md");
    const section = document.split("### " + name + "\n")[1]?.split("\n### ")[0] ?? "";
    const colours = [];
    for (const row of section.split("\n")) {
        const values = /^\| figure \| (\d+) \| `(#[0-9A-F]{6})` \| `(#[0-9A-F]{6})` \|$/.exec(row);
        if (values) colours[Number(values[1])] = values[dark ? 3 : 2].toLowerCase();
    }
    if (colours.length !== 11 || colours.filter(Boolean).length !== 11)
        throw Error("Each approved active palette must provide all eleven positions: " + name);
    return colours;
}

function patternColours(proof, token, count, dark, occupied = []) {
    const palette = activeColours(proof, token, dark);
    const places = [0, 1, 5, 6, 7, 8, 9, 10].filter(position => !occupied.includes(position));
    if (count <= places.length) return places.slice(0, count).map(position => palette[position]);
    return Array.from({length: count}, (_, i) => Oklab.gradient(palette[0], palette[1], i / (count - 1)));
}

function owner(proof) {
    return JSON.parse(typeof proof.repoText === "function" ? proof.repoText("tests/fixtures/chart_controls/owner.json") : proof.readFile("tests/fixtures/chart_controls/owner.json"));
}
function reference(proof) {
    const recorded = owner(proof), tokens = ["earth", "classic", "soft", "natural", "colourBlindSafe"];
    const previous = JSON.parse(typeof proof.repoText === "function" ? proof.repoText("tests/fixtures/approved_palettes/colours.json") : proof.readFile("tests/fixtures/approved_palettes/colours.json")).palettes[0];
    return {default: tokens[0], schemes: recorded.palettes.map((row, index) => {
        const palette = {name: row.name};
        for (const theme of ["light", "dark"])
            palette[theme] = {measured: row[theme], structures: row[theme].slice(index === 0 ? 2 : 1), total_calculation: recorded.calc[theme], background: previous[theme].background, difference: previous[theme].difference};
        return {id: tokens[index], label: row.name, palette};
    })};
}
function colours(proof, token, role, count, dark, layout) {
    const names = ["earth", "classic", "soft", "natural", "colourBlindSafe"], index = names.indexOf(token);
    if (index < 0) throw Error("The independent figure reference requires an approved palette token");
    const palette = owner(proof).palettes[index][dark ? "dark" : "light"];
    const context = layout || {}, experiments = context.experiments === undefined ? 1 : context.experiments, structures = context.structures === undefined ? 1 : context.structures;
    const firstStructure = context.structureStart === undefined ? (context.scan ? 2 : Math.max(experiments, index === 0 ? 2 : 0)) : context.structureStart;
    const positions = [];
    if (role === "structures") {
        for (let i = 0; i < count; ++i) positions.push(firstStructure + i);
    } else if (context.scan) {
        for (let p = 0; positions.length < count; ++p)
            if (p < firstStructure || p >= firstStructure + structures) positions.push(p);
    } else {
        for (let i = 0; i < count; ++i) positions.push(i);
    }
    const size = Math.max(firstStructure + structures, positions.length ? positions[positions.length - 1] + 1 : 0);
    return positions.map((p, i) => context.scan && count > 11 ? Oklab.gradient(palette[0], palette[1], i / (count - 1)) : p < 11 ? palette[p].toLowerCase() : Oklab.gradient(palette[0], palette[1], (p - 10) / (size - 10)));
}
function getScheme(preferences) {
    if (typeof preferences.colourScheme !== "string") throw Error("The shared figure palette preference must exist");
    return preferences.colourScheme;
}
function setScheme(preferences, requested) { preferences.colourScheme = requested; }
function freshSchemeCode() {
    return 'import QtQuick; import edi.app; QtObject { property string scheme:Preferences.colourScheme; property string libraries:Preferences.newReportLibraries }';
}
