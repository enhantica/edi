import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtTest
import EasyApplication.Gui.Style as EaStyle
import edi.app
import EdiAcceptance 1.0
import "UiInteraction.js" as Ui
import "DisplayedText.js" as Displayed
import "FileSpelling.js" as FileSpelling
import "../../fixtures/e04_t1/display_oracle.js" as Oracle

TestCase {
    id: test
    name: "E04T1DisplayedValues"
    when: windowShown
    property var appWindow
    property bool firstDisplayCase: true
    // Type of <experiment>, while a case reads it.
    property var typeDialog: null
    // The example that is open.
    property string opened: ""
    Component {
        id: application
        Main {}
    }
    Component {
        id: textWitness
        Text {
            width: 160
            height: 30
            text: "powder"
        }
    }
    Component {
        id: fieldWitness
        TextField {
            width: 160
            height: 30
            readOnly: true
            text: "62"
        }
    }
    Component {
        id: comboWitness
        ComboBox {
            width: 160
            height: 30
            enabled: false
            model: ["powder"]
            currentIndex: 0
        }
    }
    Component {
        id: clipWitness
        Item {
            width: 160
            height: 30
            clip: true
        }
    }

    Component {
        id: fixedGroupWitness
        Item {
            width: 140
            height: 24
            objectName: "group.fixedWitness"
            property string title: ""
            property bool collapsible: false
            property bool collapsed: false
            property alias titleArea: header
            property alias contentItem: body
            Item {
                id: header
                visible: false
                width: 140
                height: 0
            }
            Item {
                id: body
                anchors.fill: parent
            }
        }
    }

    function initTestCase() {
        failOnWarning(/.*/);
        appWindow = application.createObject(null);
        verify(appWindow !== null, "gate 3: displayed values run against production Main");
        verify(waitForRendering(appWindow.contentItem), "gate 3: production window renders before value checks");
    }
    function cleanupTestCase() {
        Session.closeProject();
        verify(waitForRendering(appWindow.contentItem), "gate 3: pending layouts settle before window destruction");
        appWindow.destroy();
    }
    function cleanup() {
        closeTypeDialog();
    }
    function closeTypeDialog() {
        if (!typeDialog)
            return;
        const dialog = typeDialog;
        typeDialog = null;
        dialog.close();
        tryVerify(() => !dialog.visible, 2000, "The experiment type dialog closes before the next page is read");
    }
    function click(name) {
        const selected = Ui.control(Probe, appWindow, name);
        // Re-selecting the same tab need not schedule a new rendered frame.
        if (selected && selected.checked === true)
            return;
        Ui.click(test, Probe, appWindow, name);
    }
    function findAny(root, name) {
        if (root.objectName === name)
            return root;
        const children = root.children || [];
        for (let i = 0; i < children.length; ++i) {
            const found = findAny(children[i], name);
            if (found)
                return found;
        }
        return null;
    }
    // ADR-0017 21: a number without an uncertainty shows up to six significant digits in a field.
    function sixDigits(written) {
        return String(Number(Number(written).toPrecision(6)));
    }
    function renderers(root) {
        let found = [];
        if (root.visible && typeof root.text === "string" && (typeof root.getText === "function" || typeof root.lineCount === "number"))
            found.push(root);
        (root.children || []).forEach(child => found = found.concat(renderers(child)));
        return found;
    }
    function test_loaded_display_data() {
        // Before: every page of every example. After: each different set of texts once, a scan's apart. Most examples
        // share theirs, and tst_e04_t1_projects.qml compares the values of each one.
        const seen = {};
        return Oracle.frozen.cases.filter(data => {
            const shown = JSON.stringify([data.group, data.scan === true, data.fields]);
            const first = !seen[shown];
            seen[shown] = true;
            return first;
        });
    }
    function test_loaded_display(data) {
        failOnWarning(firstDisplayCase ? /\A(?!QRhiGles2: Failed to create (?:temporary context|context)\z)[\s\S]*\z/ : /.*/);
        firstDisplayCase = false;
        // Reuse only the same unedited, read-only input; a different example is always reopened. The app opens a copy
        // of it, so its own path does not tell. Selection and page setup below run for every row.
        if (!Session.hasProject || opened !== data.path) {
            opened = data.path;
            Session.openProject(Probe.repoUrl(data.path));
        }
        verify(Session.hasProject, "gate 3: independent display fixture opens: " + data.path + " " + Session.lastError);
        if (data.scan) {
            // A scan lists its data files, not its template: the first of them stands for it.
            tryVerify(() => Session.project.scan && Session.project.experiments.count > 0, 5000, "The scan lists its data files: " + data.path);
            Session.project.currentExperimentIndex = 0;
            for (let bank = 0; Session.project.series && bank < Session.project.bankLabels.length; ++bank) {
                Session.project.currentBank = bank;
                if (Session.project.currentExperiment.name === data.selection)
                    break;
            }
            tryCompare(Session.project, "calculating", false, 60000, "The scan's first pattern finishes its reading");
            verify(!Session.project.series || Session.project.currentExperiment.name === data.selection, "The scan lists the detector bank under test: " + data.selection);
        } else if (data.selection) {
            const collection = data.page === "structure" ? "structures" : "experiments";
            const index = Probe.rows(Session.project[collection]).findIndex(row => row.name === data.selection);
            verify(index >= 0, "gate 3: selected block comes from the frozen file name");
            Session.project[data.page === "structure" ? "currentStructureIndex" : "currentExperimentIndex"] = index;
        }
        click("appBar.tab." + data.page);
        tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem, 0, 0).x) < 1, 2000, "The workflow page reaches the viewport before its sidebar is selected");
        click("sideBar.tab." + data.tier);
        tryVerify(() => !Ui.moving(Ui.page(appWindow)), 2000, "The sidebar transition settles before the frozen field is inspected");
        let root = Ui.page(appWindow);
        if (data.group === "experiment_type") {
            // The six selectors stand in the dialog a click on the experiment's Type cell opens.
            Ui.expandGroup(test, Probe, appWindow, "group.experiments");
            const shown = Session.project.currentExperimentIndex;
            typeDialog = Ui.openExperimentType(test, Probe, appWindow, Session.project.currentExperimentGroup);
            compare(Session.project.currentExperimentIndex, shown, "The Type cell opens the dialog of the experiment under test");
            root = typeDialog.contentItem;
        } else if (data.group !== "engines") {
            Ui.expandGroup(test, Probe, appWindow, "group." + data.group);
            root = Ui.control(Probe, appWindow, "group." + data.group);
        } else {
            root = Ui.windowRoot(appWindow);
        }
        // The status bar stands outside the page; every other field moves with its group.
        const settles = data.group === "engines" ? null : root;
        let failures = [], choices = 0;
        data.fields.forEach(field => {
            const name = field[0], expected = field[1], kind = field[2];
            const control = typeDialog ? Ui.experimentTypeField(test, typeDialog, name.split(".")[1]) : kind === "label" ? Ui.find(root, name) : findAny(root, name);
            verify(control !== null, "gate 3: every frozen display field exists in its selected group: " + name);
            verify(waitForPolish(appWindow, 2000), "gate 3: selected block layout settles before scrolling");
            tryVerify(() => {
                Ui.scrollIntoView(control);
                return !(settles && Ui.moving(settles)) && Ui.rendered(control);
            }, 2000, "gate 3: the selected block field scrolls into its settled viewport");
            // Repeated blocks can show identical text without scheduling a frame.
            // Request one explicitly before retaining the rendering assertion.
            appWindow.update();
            verify(waitForPolish(appWindow, 2000) && waitForRendering(appWindow.contentItem), "gate 3: field layout and rendering settle before observing displayed text");
            verify(Ui.rendered(control), "gate 3: field is exposed in the actual viewport: " + name);
            if (kind === "choice" && control.enabled)
                ++choices;
            if (kind === "disabled")
                verify(!control.enabled, "gate 3: loaded experiment axes remain disabled");
            // The range of a pattern that is only calculated is there to be changed, its number of points is not.
            if (kind === "readonly" || kind === "number")
                compare(control.readOnly, data.group !== "data_range" || name === "range.points", "gate 3: only measured and derived fields are read-only");
            const isCombo = typeof control.displayText === "string" && control.popup !== undefined;
            const items = kind === "label" ? renderers(control) : isCombo ? renderers(control.contentItem) : [control];
            verify(items.length > 0, "gate 3: each field has an actual native glyph renderer");
            const rangeField = name.startsWith("range.");
            // Before: a limit showed every digit of its file. After: six of them, and every digit in the model below.
            const displayedExpected = name === "range.minimum" || name === "range.maximum" ? sixDigits(expected) : expected;
            if (rangeField && typeof expected === "number" && name !== "range.step")
                fuzzyCompare(Session.project.currentExperiment.measuredRange[name.split(".")[1]], expected, 1e-9, "Field formatting preserves the independently frozen measured value");
            if (kind === "check") {
                // Before: a read-only word. After: a check box that can be changed.
                const box = findAny(root, name + ".box");
                verify(box !== null && Ui.rendered(box), "The option shows a check box in the actual viewport: " + name);
                if (box.checked !== (expected === "true"))
                    failures.push(name + ": the check box shows " + box.checked);
                return;
            }
            // Derived step intervals use decimal input differences.
            const errors = items.map(item => Displayed.problem(item, displayedExpected, kind === "number" && !rangeField));
            if (!errors.includes(""))
                failures.push(name + ": " + errors.join("; "));
        });
        verify(choices > 0 || !data.fields.some(field => field[2] === "choice"), "An experiment without measured data can change its type");
        closeTypeDialog();
        // Collect every field in a group so a blank first axis cannot hide the
        // other three blanks. Each project/group is a separate QtTest data row.
        compare(failures.join("\n"), "", "gate 3: native rendered text equals independent .edi/ITA values");
    }
    function test_display_oracle_escape_controls() {
        const file = "data_a\n_cell.length_a 1.28666035868(12)\nloop_\n_atom_site.id\n_atom_site.fract_x\nA 0.17\nB 0.23\n";
        compare(FileSpelling.parameter(file, "cell.length_a"), "1.28666035868", "The field oracle reads the exact value spelling and separates parenthesised uncertainty");
        compare(FileSpelling.parameter(file, "atom_site.fract_x", 1), "0.23", "The field oracle keeps distinct loop rows and quantities separate");
        let refused = false;
        try {
            FileSpelling.parameter(file, "cell.length_b");
        } catch (error) {
            refused = true;
        }
        verify(refused, "An absent file item cannot become a blank passing field expectation");
        const label = createTemporaryObject(textWitness, appWindow.contentItem);
        const field = createTemporaryObject(fieldWitness, appWindow.contentItem);
        const combo = createTemporaryObject(comboWitness, appWindow.contentItem);
        verify(waitForRendering(appWindow.contentItem), "gate 3 controls: native witnesses render");
        compare(Displayed.problem(label, "powder", false), "", "gate 3 controls: a correct label passes");
        compare(Displayed.problem(field, 62, true), "", "gate 3 controls: a correct native field passes");
        compare(Displayed.problem(combo.contentItem, "powder", false), "", "gate 3 controls: a correct disabled combo passes");
        ["", "neutron"].forEach(wrong => {
            combo.contentItem.text = wrong;
            verify(Displayed.problem(combo.contentItem, "powder", false) !== "", "gate 3 controls: correct combo model/index cannot hide blank or wrong rendered text");
            field.text = wrong;
            verify(Displayed.problem(field, 62, true) !== "", "gate 3 controls: blank or wrong number text fails despite the expected model value");
        });
        label.visible = false;
        verify(Displayed.problem(label, "powder", false) !== "", "gate 3 controls: hidden correct text fails");
        label.visible = true;
        label.opacity = 0;
        verify(Displayed.problem(label, "powder", false) !== "", "gate 3 controls: transparent correct text fails");
        label.opacity = 1;
        label.color = "transparent";
        verify(Displayed.problem(label, "powder", false) !== "", "gate 3 controls: invisible glyph colour fails");
        const viewport = createTemporaryObject(clipWitness, appWindow.contentItem);
        const clipped = createTemporaryObject(textWitness, viewport, {
            x: 200
        });
        verify(Displayed.problem(clipped, "powder", false) !== "", "gate 3 controls: a correct label outside its clipped viewport fails");
    }
    function test_fixed_group_exposure_controls() {
        const pane = createTemporaryObject(clipWitness, appWindow.contentItem);
        const group = createTemporaryObject(fixedGroupWitness, pane);
        const inactive = createTemporaryObject(clipWitness, appWindow.contentItem);
        const other = createTemporaryObject(fixedGroupWitness, inactive);
        const window = {
            contentArea: [pane, inactive],
            appBarCentralTabs: {
                currentIndex: 0
            }
        };
        compare(Ui.control(Probe, window, group.objectName), group, "note 8: fixed untitled groups are discovered through rendered content in the active pane");
        group.visible = false;
        compare(Ui.control(Probe, window, group.objectName), null, "note 8: an inactive pane cannot substitute its same-named visible group");
        window.appBarCentralTabs.currentIndex = 1;
        compare(Ui.control(Probe, window, group.objectName), other, "note 8: selecting the other pane exposes only its own group");
        group.visible = true;
        window.appBarCentralTabs.currentIndex = 0;
        [[200, 0], [0, 50]].forEach(position => {
            group.x = position[0];
            group.y = position[1];
            compare(Ui.control(Probe, window, group.objectName), null, "note 8: fixed content outside either clipped viewport axis is not exposed");
        });
        group.x = 0;
        group.y = 0;
        group.collapsible = true;
        compare(Ui.control(Probe, window, group.objectName), null, "note 8: a foldable group cannot bypass its missing rendered header");
        group.collapsible = false;
        group.collapsed = true;
        compare(Ui.control(Probe, window, group.objectName), null, "note 8: collapsed content cannot masquerade as a fixed-open group");
        group.collapsed = false;
        group.title = "Titled";
        compare(Ui.control(Probe, window, group.objectName), null, "note 8: a titled group still requires its rendered header");
    }
    function test_parameter_readonly_columns_data() {
        // Seams 2 and 4: independent admissible ranges, and an uncertainty written as the last digits of its value.
        // A name is the icons of the block, the category and the item around what names them: the row, and the item's
        // short name in crysta's dictionary with a capital first letter (ADR-0017 8). An empty piece is an icon.
        return [
            {
                tag: "bounded",
                path: "structure.atom_sites[La].occupancy",
                block: "structure",
                namePieces: ["", "", "La", "", "Occ"],
                error: "",
                units: "",
                bounds: ["0", "1"]
            },
            {
                tag: "half-bounded",
                path: "experiment.absorption.mu_r",
                block: "experiment",
                namePieces: ["", "", "", "μR"],
                error: "",
                units: "",
                bounds: ["0", "inf"]
            },
            {
                tag: "unbounded",
                path: "experiment.linked_structures[lbco].scale",
                block: "experiment",
                namePieces: ["", "", "lbco", "", "Scale"],
                error: "",
                units: "",
                bounds: ["-inf", "inf"]
            },
            {
                // The file writes 8.48071(11).
                tag: "decimal-uncertainty",
                fixture: "pd-xray-cwl_pbso4-lab_pawley",
                path: "structure.cell.length_a",
                block: "structure",
                namePieces: ["", "", "", "a"],
                error: "0.00011",
                units: "Å"
            }
        ];
    }
    function test_parameter_readonly_columns(data) {
        opened = "";
        Session.openProject(ExampleRoots.fixedUrl((data.fixture || "pd-neut-cwl_lbco-hrpt_start-2") + "/project"));
        verify(Session.hasProject, "seam 4: parameter display witness opens");
        // A narrow window hides the table's side columns.
        appWindow.width = 1300;
        appWindow.height = 1000;
        click("appBar.tab.analysis");
        click("sideBar.tab.basic");
        Ui.expandGroup(test, Probe, appWindow, "group.parameters");
        const table = Ui.control(Probe, appWindow, "parameters.list");
        verify(table !== null, "seam 4: real parameter table is visible");
        // The table lists what its filters let through, so a row's place is its place there.
        const index = Probe.rows(table.sourceModel).findIndex(row => row.path === data.path);
        verify(index >= 0, "seam 4: independent canonical parameter path is present");
        Ui.scrollIntoView(table);
        verify(waitForPolish(appWindow, 2000), "seam 4: table viewport layout settles before positioning the parameter row");
        table.forceLayout();
        table.positionViewAtIndex(index, ListView.Center);
        tryVerify(() => findAny(table, "parameters.row." + index) !== null, 2000, "seam 4: scrolling instantiates the selected parameter row");
        const row = findAny(table, "parameters.row." + index);
        const cells = row.contentRowData;
        // Name, start, value, units, s.u., change, minimum and maximum follow the row number.
        verify(cells.length >= 9, "seams 2/4: real row exposes the named read-only columns");
        let columns = [[4, data.units], [5, data.error]];
        if (data.bounds)
            columns = columns.concat([[7, data.bounds[0]], [8, data.bounds[1]]]);
        // Positioning the ListView alone does not settle its enclosing sidebar.
        // A later layout can move the row back outside that clipped viewport.
        // Retry exposure, never the expected values: wrong text must still fail.
        tryVerify(() => {
            Ui.scrollIntoView(row);
            return waitForPolish(appWindow, 2000) && !Ui.moving(appWindow.contentItem) && columns.every(column => Ui.rendered(cells[column[0]]));
        }, 5000, "seam 4: parameter labels settle inside every enclosing viewport before reading");
        const nameRenderers = renderers(cells[1]);
        compare(nameRenderers.length, data.namePieces.length, "idea 12/seam 4: the native name composition has exactly the declared pieces");
        nameRenderers.forEach((item, i) => {
            // Before: the icons' names, as the font drew them. After: their characters in the shared icon fonts.
            const icon = data.namePieces[i] === "";
            if (icon)
                verify(/^[\uE000-\uF8FF]$/.test(item.text), "Every icon of a parameter's name is one character of an icon font");
            const wanted = i === 0 ? EaStyle.Fonts.icon("ed:" + data.block).text : icon ? item.text : data.namePieces[i];
            compare(Displayed.problem(item, wanted, false), "", "idea 12/seam 4: every native icon, row label and short name renders its frozen declaration");
        });
        columns.forEach(column => compare(Displayed.problem(cells[column[0]], column[1], false), "", "seams 2/4: native units, error and bound labels display independent values"));
    }
}
