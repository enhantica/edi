import QtQuick
import QtQuick.Controls
import QtTest
import EasyApplication.Gui.Style as EaStyle
import edi.app
import EdiAcceptance 1.0

// The names a parameter shows (sidebar title, Analysis name, tooltip) and the text roles of its field, against the
// owner's approved names table of 2026-12-11 with the owner choices applied (tests/fixtures/parameter_names) and the
// owner's text role values. Neither reference comes from the code under test.
Item {
    id: surface
    width: 900
    height: 700

    Component {
        id: fieldComponent
        ParameterField {
            property string shownTip: ToolTip.text
            y: 20
            width: 220
        }
    }

    TestCase {
        id: test
        name: "ParameterOwnerNames"
        when: windowShown
        property var field: null

        // Projects that together hold constant wavelength, time-of-flight, absorption, extinction, asymmetry and
        // sample shift parameters.
        readonly property var projects: [
            "../../fixtures/e04_t1/eta-project",
            "../../fixtures/background_estimate/basis-loader/tof",
            "../../fixtures/c34_t28_baseline/freshness-input",
            "../../fixtures/single_crystal/example_fits/taurine_converged/project",
            "../../fixtures/fit_quality/fcj"
        ]
        readonly property var programCodes: ["ABSCOR1", "Eta0", "SyCos", "SySin", "Dtt1", "Dtt2", "Dtt1t", "Zero", "Extinc", "EXTI"]

        function init() {
            EaStyle.Colors.theme = EaStyle.Colors.LightTheme;
        }
        function cleanup() {
            if (field !== null)
                field.destroy();
            field = null;
            wait(0);
            EaStyle.Colors.theme = EaStyle.Colors.LightTheme;
            Session.closeProject();
            Probe.releaseScratchProjects();
        }

        function reference() {
            const lines = Probe.readFile("tests/fixtures/parameter_names/owner-names.tsv").split("\n").filter(line => line !== "");
            const rows = {};
            for (const line of lines.slice(1)) {
                const cells = line.split("\t");
                rows[cells[0]] = {full: cells[1], table: cells[2], sidebar: cells[3]};
            }
            return rows;
        }
        function parameters() {
            const model = Session.project.parameters;
            const items = [];
            for (let i = 0; i < model.count; ++i)
                items.push(model.item(i, "parameter"));
            return items;
        }
        function analysisName(item) {
            const pieces = ParameterNames.segments(item).filter(piece => piece.text !== undefined && String(piece.text) !== "");
            return pieces.length === 0 ? "" : String(pieces[pieces.length - 1].text);
        }
        function texts(root) {
            const found = [];
            const walk = node => {
                for (const child of node.children) {
                    if (child.visible && child.text !== undefined && child !== root)
                        found.push({item: child, text: String(child.text)});
                    walk(child);
                }
            };
            walk(root);
            return found;
        }
        function show(item) {
            if (field !== null)
                field.destroy();
            field = createTemporaryObject(fieldComponent, surface, {item: item});
            verify(field !== null, "A parameter field is created for " + item.uid);
            wait(0);
            return field;
        }
        function hasCode(text) {
            return programCodes.some(code => new RegExp("(^|[^A-Za-z0-9_])" + code + "($|[^A-Za-z0-9_])").test(text));
        }

        function test_names_follow_the_owner_table_data() {
            return projects.map(path => ({tag: path.split("/").slice(-2).join("/"), path: path}));
        }
        function test_names_follow_the_owner_table(data) {
            verify(Session.openProject(Qt.resolvedUrl(data.path)), "The fixture project opens: " + data.path);
            const rows = reference();
            let checked = 0;
            for (const item of parameters()) {
                const row = rows[item.uid];
                if (row === undefined)
                    continue;
                ++checked;
                if (row.table !== "")
                    compare(analysisName(item), row.table, "The Analysis table name of " + item.uid + " is the owner's table name");
                const shown = show(item);
                verify(String(shown.shownTip).indexOf(row.full) >= 0,
                       "The tooltip of " + item.uid + " shows the owner's full name '" + row.full + "', not '" + shown.shownTip + "'");
                if (row.sidebar !== "")
                    verify(texts(shown).some(entry => entry.text === row.sidebar),
                           "The sidebar title of " + item.uid + " is the owner's title '" + row.sidebar + "'");
            }
            verify(checked > 0, "The fixture project holds parameters named in the owner's table: " + data.path);
        }

        function test_no_program_code_in_shown_names_data() {
            return test_names_follow_the_owner_table_data();
        }
        function test_no_program_code_in_shown_names(data) {
            verify(Session.openProject(Qt.resolvedUrl(data.path)), "The fixture project opens: " + data.path);
            for (const item of parameters()) {
                verify(!hasCode(analysisName(item)), "The Analysis name of " + item.uid + " carries no program code");
                const shown = show(item);
                verify(!hasCode(String(shown.shownTip)), "The tooltip of " + item.uid + " carries no program code");
                verify(!texts(shown).some(entry => hasCode(entry.text)), "The sidebar field of " + item.uid + " carries no program code");
            }
        }

        // The roles of ADR-0140: field titles #858585 (dark #8f8f8f) and units #696969 (dark #b1b1b1) at 13 px, an
        // editable value #1a1a1a (dark #f2f2f2) at 14 px.
        function test_field_text_roles_data() {
            return [
                {tag: "light", theme: EaStyle.Colors.LightTheme, title: "#858585", units: "#696969", value: "#1a1a1a"},
                {tag: "dark", theme: EaStyle.Colors.DarkTheme, title: "#8f8f8f", units: "#b1b1b1", value: "#f2f2f2"}
            ];
        }
        function test_field_text_roles(data) {
            verify(Session.openProject(Qt.resolvedUrl("../../fixtures/e04_t1/eta-project")), "The constant wavelength fixture opens");
            const cell = parameters().find(item => item.uid === "cell.length_a" && item.refinable);
            verify(cell !== undefined, "The fixture has an editable cell length a");
            EaStyle.Colors.theme = data.theme;
            const shown = show(cell);
            wait(0);
            const entries = texts(shown);
            const title = entries.find(entry => entry.text === "Length a");
            verify(title !== undefined, "The field shows the owner's title 'Length a'");
            compare(String(title.item.color), data.title, "A field title has the title role colour in the " + data.tag + " theme");
            compare(title.item.font.pixelSize, 13, "A field title is 13 px");
            const units = entries.find(entry => entry.text === cell.displayUnits && entry.text !== "");
            verify(units !== undefined, "The field shows the units of cell length a");
            compare(String(units.item.color), data.units, "Units have the units role colour in the " + data.tag + " theme");
            compare(units.item.font.pixelSize, 13, "Units are 13 px");
            compare(String(shown.color), data.value, "An editable value has the primary role colour in the " + data.tag + " theme");
            compare(shown.font.pixelSize, 14, "An editable value is 14 px");
        }
    }
}
