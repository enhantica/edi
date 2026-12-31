import QtQuick
import QtQuick.Window
import QtTest
import edi.app
import EdiAcceptance 1.0
import EdiStructureReference 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "../../fixtures/current_row_style/reference.js" as RowStyle

Rectangle {
    id: surface
    color: Style.Colors.mainContentBackground
    width: 1000
    height: 900
    Component {
        id: tableFactory
        AtomSitesGroup {
            width: 950
        }
    }
    Component {
        id: viewFactory
        StructureView {
            width: 950
            height: 700
        }
    }
    Component {
        id: parameterFactory
        ParametersGroup {
            width: 950
            y: 220
            tableViewportHeight: 500
        }
    }
    ListModel {
        id: parameterRows
        dynamicRoles: true
    }
    TestCase {
        name: "ElementContrast"
        when: windowShown
        property int oldTheme
        property var reference
        function initTestCase() {
            oldTheme = Style.Colors.theme;
            const lines = Probe.readFile(Qt.resolvedUrl("../../fixtures/e04_t10/published-elements.tsv").toString().replace("file://", "")).trim().split("\n");
            reference = lines.slice(1).map(line => {
                const cells = line.split("\t");
                return {
                    symbol: cells[0],
                    jmol: cells[1].toLowerCase(),
                    vesta: (cells[2] || cells[1]).toLowerCase()
                };
            });
            compare(reference.length, 118, "The independent published inventory covers every element H through Og");
        }
        function cleanup() {
            Session.closeProject();
            Style.Colors.theme = oldTheme;
        }
        function test_observe_data() {
            const rows = [];
            for (const scheme of ["jmol", "vesta"])
                for (const dark of [false, true])
                    rows.push({
                        tag: scheme + (dark ? "-dark" : "-light"),
                        scheme,
                        dark
                    });
            return rows;
        }
        function test_underlays_data() {
            return test_observe_data();
        }
        function test_underlays(data) {
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            const source = Qt.resolvedUrl("../../fixtures/element_contrast/project");
            const shifted = SettingsProof.emptyDirectory();
            const file = "structures/elements.edi";
            const original = SettingsProof.text(source, file);
            const first = /^H H a Biso .+$/m;
            verify(first.test(original), "The authored element order starts with the hydrogen site");
            verify(SettingsProof.write(shifted, "project.edi", SettingsProof.text(source, "project.edi"))
                && SettingsProof.write(shifted, file, original.replace(first, "UnderlayAnchor H a Biso 0.06 0.06 0.06 1 0.5\n$&")),
                "A leading site places the same 118 authored sites on the opposite alternating underlays");
            const samples = [];
            underlayRows(source, data, 0, samples);
            underlayRows(shifted, data, 1, samples);
            console.log("ELEMENT_UNDERLAYS " + JSON.stringify({tag: data.tag, samples}));
        }
        function underlayRows(project, data, anchor, samples) {
            verify(Session.openProject(project), "The complete element project supplies actual atom and parameter items");
            Session.project.structureViewOptions.colorScheme = data.scheme;
            const atoms = createTemporaryObject(tableFactory, surface, {structure: Session.project.currentStructure});
            const parameters = createTemporaryObject(parameterFactory, surface);
            verify(atoms !== null && parameters !== null, "Both actual production element table owners instantiate");
            const atomList = findChild(atoms, "atomSites.list"), parameterList = findChild(parameters, "parameters.list");
            verify(atomList !== null && parameterList !== null, "Both element-bearing lists expose their real delegates");
            const sites = Probe.rows(atoms.sites);
            compare(sites.length, reference.length + anchor, "The fixture has one row per element plus the optional parity anchor");
            if (anchor)
                compare(sites[0].label, "UnderlayAnchor", "The extra site shifts every authored element's row parity");
            parameterRows.clear();
            for (let i = 0; i < sites.length; ++i) {
                const parameter = atoms.sites.item(i, "fractX");
                verify(parameter !== null && parameter.elementSymbol === sites[i].typeSymbol,
                    "Each Analysis row uses its corresponding authored atom coordinate");
                parameterRows.append({parameter, path: parameter.fullName, units: "", minimum: -Infinity, maximum: Infinity});
            }
            parameterList.sourceModel = parameterRows;
            for (const [use, list] of [["table", atomList], ["parameter", parameterList]]) {
                list.maxRowCountShow = 2;
                for (let index = anchor; index < sites.length; ++index) {
                    const published = reference[index - anchor], site = sites[index];
                    compare(site.typeSymbol, published.symbol, "The drawn row starts with the actual authored element");
                    list.positionViewAtIndex(index, ListView.Beginning);
                    list.forceLayout();
                    let row;
                    tryVerify(() => (row = list.itemAtIndex(index)) !== null,
                        1500, "The actual authored atom or Analysis row is rendered for " + published.symbol);
                    const line = use === "table" ? findChild(row, "atomSite.icon." + index)
                        : Render.descendants(findChild(row, "parameters.name." + index)).find(item => item.segments !== undefined);
                    verify(line !== null && line !== undefined, "The shown row exposes its original foreground for " + published.symbol);
                    const label = use === "table" ? published.symbol : site.label;
                    if (use === "parameter")
                        compare(row.parameter.elementSymbol, published.symbol, "The live Analysis delegate owns the same element");
                    const cells = Render.cells(row);
                    const left = cells[0].mapToItem(surface, cells[0].width, 4), right = cells[1].mapToItem(surface, 0, 4);
                    const point = {x: (left.x + right.x) / 2, y: left.y};
                    for (const hovered of [false, true]) {
                        const place = hovered ? point : {x: surface.width - 2, y: surface.height - 2};
                        mouseMove(surface, place.x, place.y, 0);
                        const parity = index % 2, theme = data.dark ? "dark" : "light";
                        let sample = samples.find(item => item.use === use && item.index === parity && item.hovered === hovered);
                        if (!sample) {
                            const expected = (hovered ? RowStyle.reference.hover : parity ? RowStyle.reference.even : RowStyle.reference.odd)[theme];
                            function pixel() {
                                surface.Window.window.update();
                                return String(grabImage(surface).pixel(Math.round(point.x), Math.round(point.y))).toLowerCase();
                            }
                            tryVerify(() => pixel() === expected, 1500,
                                "The actual gap pixel matches the independent alternating or hovered underlay: " + use + " " + parity + " " + hovered);
                            sample = {use, index: parity, hovered, background: pixel(), facts: []};
                            samples.push(sample);
                        }
                        const pieces = Render.texts(line);
                        const icon = pieces.find(piece => piece.isIcon && piece.index === (use === "table" ? 0 : 1));
                        const text = pieces.find(piece => !piece.isIcon && piece.text === label);
                        verify(icon && text, "The actual icon and matching text are both rendered for " + published.symbol);
                        sample.facts.push({
                            symbol: published.symbol, source: published[data.scheme],
                            color: String(icon.color), labelColor: String(text.color)
                        });
                    }
                }
            }
            parameters.destroy();
            atoms.destroy();
            Session.closeProject();
        }
        function lightReport(source, scheme) {
            // A powder experiment in the full fixture links only its separate calculation phase.
            // Use the very same element structure in a structure-only report, where it is visible.
            const location = SettingsProof.emptyDirectory();
            for (const file of ["project.edi", "structures/elements.edi"])
                verify(SettingsProof.write(location, file, SettingsProof.text(source, file)),
                    "The structure-only report fixture retains the authored " + file);
            verify(Session.openProject(location), "The structure-only report project opens through the real loader");
            Session.project.structureViewOptions.colorScheme = scheme;
            const model = Session.project.report;
            model.active = true; // This stand-alone figure has no ReportPage binding.
            const figure = createTemporaryObject(viewFactory, surface, {report: model, reportStructure: "elements"});
            verify(figure !== null, "The report witness uses the same production structure figure as preview and print");
            figure.colors.light = true;
            tryVerify(() => figure.current && figure.atomCount === 118, 10000,
                "The real report model publishes every element in its light figure");
            const legend = findChild(figure, "structure.view.legend");
            verify(legend !== null, "The structure-only report has its real light figure legend");
            let entries = [];
            tryVerify(() => {
                entries = Render.descendants(legend).filter(item => item.objectName === "chart.legend.entry");
                return entries.length === 118;
            }, 3000, "The report figure produces a real legend entry for every element");
            const observation = {
                colours: entries.map(entry => ({symbol: entry.label, color: String(entry.segments[0].color)})),
                background: String(figure.color),
                legendFill: String(legend.color)
            };
            figure.destroy();
            Session.closeProject();
            return observation;
        }
        function test_observe(data) {
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            const source = Qt.resolvedUrl("../../fixtures/element_contrast/project");
            const report = lightReport(source, data.scheme);
            verify(Session.openProject(source), "The complete independent element input opens through the real project reader: " + Session.lastError);
            Session.project.structureViewOptions.colorScheme = data.scheme;
            const table = createTemporaryObject(tableFactory, surface, {
                structure: Session.project.currentStructure
            });
            verify(table !== null, "The colour witness instantiates the real atom-sites table");
            const list = findChild(table, "atomSites.list");
            verify(list !== null, "The real table exposes its list for the complete inventory");
            list.maxRowCountShow = 1;
            verify(waitForPolish(table), "The complete table performs its real delegate layout");
            const view = createTemporaryObject(viewFactory, surface, {
                structure: Session.project.currentStructure,
                options: Session.project.structureViewOptions
            });
            verify(view !== null, "The witness creates the production structure view and its legend");
            tryVerify(() => view.current && view.atomCount === 118, 10000, "The sparse P1 scene contains one real sphere per independent element");
            const legend = findChild(view, "structure.view.legend");
            verify(legend !== null, "The colour witness reaches the real structure legend");
            let entries = [];
            tryVerify(() => {
                entries = Render.descendants(legend).filter(item => item.objectName === "chart.legend.entry");
                return entries.length === 118;
            }, 3000, "Every element creates its real legend mark and label");
            const instanceTable = findChild(view, "structure.view.spheres");
            const spheres = StructureOracle.instances(instanceTable).map((point, index) => {
                const shade = instanceTable.instanceColor(index);
                return {
                    x: point.x,
                    y: point.y,
                    z: point.z,
                    linear: [shade.r, shade.g, shade.b]
                };
            });
            compare(spheres.length, 118, "The 3D observer reads every actual instance colour before shading");
            const liveColours = entries.map(entry => ({
                        symbol: entry.label,
                        color: String(entry.segments[0].color)
                    }));
            view.shown = false;
            const siteRows = new Map(Probe.rows(table.sites).map((site, index) => [site.typeSymbol, index]));
            compare(siteRows.size, 118, "The original atom table has exactly one authored site per element");
            const facts = [];
            for (let i = 0; i < reference.length; ++i) {
                const row = reference[i];
                const index = siteRows.get(row.symbol);
                verify(index !== undefined, "The atom table has an independently authored row for " + row.symbol);
                list.positionViewAtIndex(index, ListView.Contain);
                let icon = null;
                tryVerify(() => {
                    icon = findChild(table, "atomSite.icon." + index);
                    return icon !== null && icon.segments.length >= 2 && icon.segments[1].text === row.symbol;
                }, 1000, "The actual table delegate observes the requested element identity " + row.symbol);
                const entry = liveColours.find(item => item.symbol === row.symbol);
                const printEntry = report.colours.find(item => item.symbol === row.symbol);
                verify(entry !== undefined && printEntry !== undefined, "Live and report legends both retain the independent element identity: " + row.symbol);
                const position = [3 + 6 * (i % 5), 3 + 6 * (Math.floor(i / 5) % 5), 3 + 6 * Math.floor(i / 25)];
                const sphere = spheres.find(point => Math.abs(point.x - position[0]) < 1e-5 && Math.abs(point.y - position[1]) < 1e-5 && Math.abs(point.z - position[2]) < 1e-5);
                verify(sphere !== undefined, "The independent P1 Cartesian position identifies each real sphere: " + row.symbol);
                const parameter = ParameterNames.segments({
                    elementSymbol: row.symbol,
                    phaseIndex: -1,
                    blockKind: "structure",
                    blockIndex: 0,
                    category: "atom_site",
                    categoryIcon: "atom",
                    rowLabel: row.symbol,
                    name: "fract_x",
                    shortName: "x"
                });
                facts.push({
                    symbol: row.symbol,
                    source: row[data.scheme],
                    table: String(icon.segments[0].color),
                    accessor: String(AppColors.element(row.symbol)),
                    parameter: String(parameter[1].color),
                    parameterLabel: String(parameter[2].color),
                    legend: entry.color,
                    report: printEntry.color,
                    sphereLinear: sphere.linear,
                    background: String(surface.color),
                    viewBackground: String(view.color),
                    legendFill: String(legend.color),
                    reportBackground: report.background,
                    reportLegendFill: report.legendFill
                });
            }
            const selector = findChild(view, "structure.toolbar.colors");
            verify(selector !== null, "The production structure view retains its scheme selector");
            console.log("ELEMENT_CONTRAST " + JSON.stringify({
                tag: data.tag,
                facts,
                names: [selector.textAt(0), selector.textAt(1)],
                tooltip: selector.toolTip
            }));
        }
    }
}
