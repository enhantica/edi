// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Window
import QtTest
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "ExampleProjects.js" as Examples
import QtQuick.Controls
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents
import edi.app
import "UiInteraction.js" as Ui
import "TableBoundary.js" as Boundary
import "RenderedTable.js" as Render

Item {
    id: surface
    width: 1100
    height: 900
    Component { id: numberLabel; NumberLabel {} }
    Component { id: application; Main { width: 1400; height: 900; visible: true } }
    ListModel {
        id: scrollRows
    }
    Component {
        id: scrollComponent
        EaComponents.SideBarColumn {
            id: sidebar
            width: 800
            height: 700
            property alias testTable: scrollTable
            property alias testGroup: scrollGroup

            SideBarGroup {
                id: scrollGroup
                width: sidebar.width
                title: "Values"
                collapsible: false
                collapsed: false

                Column {
                    width: sidebar.width
                    DataTable {
                        id: scrollTable
                        width: sidebar.width
                        sourceModel: scrollRows
                        columnKinds: ["name"]
                        columnWidths: [-1]
                        header: EaComponents.ListViewHeader {
                            TextCell { text: "Value" }
                        }
                        delegate: EaComponents.ListViewDelegate {
                            required property int index
                            required property string label
                            TextCell { text: label }
                        }
                    }
                }
            }
        }
    }
    Component {
        id: experimentsComponent
        ExperimentsGroup {
            width: 800
        }
    }
    Component {
        id: datasetsComponent
        DatasetsGroup {
            width: 800
            pageShown: true
            collapsed: false
        }
    }
    Component {
        id: backgroundComponent
        BackgroundGroup {
            width: 800
        }
    }
    Component {
        id: atomsComponent
        AtomSitesGroup {
            width: 800
        }
    }
    Component {
        id: parametersComponent
        ParametersGroup {
            width: 800
        }
    }
    TestCase {
        id: test
        name: "TableNotes"
        when: windowShown
        function init() {
            failOnWarning(/.*/);
            Session.closeProject();
        }
        function cleanup() {
            Session.closeProject();
        }
        function test_experiment_fit_column_retains_icon_and_word_tooltip() {
            verify(Examples.fixture(Session, "pd-neut-cwl_cosio-d20"), "The supplied experiment opens for its fit status column");
            const group = createTemporaryObject(experimentsComponent, surface, {
                project: Session.project
            });
            verify(group !== null && waitForPolish(group), "The experiment fit column completes actual layout");
            const cell = Ui.find(group, "experiments.fit.0");
            verify(cell !== null, "The actual experiment row exposes its fit status cell");
            compare(cell.toolTip, "Not fitted", "The unfitted experiment names its state in the tooltip");
            const piece = Render.descendants(cell).find(item => item.fitMark === "empty" && Ui.rendered(item));
            const ring = piece ? Array.from(piece.children).find(item => item instanceof Rectangle
                && Ui.rendered(item) && item.border.width > 0 && item.radius === item.width / 2
                && item.color.a === 0) : undefined;
            verify(ring, "An unfitted experiment renders the fit-family hollow circle");
            verify(ring.border.color.a > 0, "The unfitted circle has a visible outline");
            tryVerify(() => {
                const rect = ring.mapToItem(cell, 0, 0, ring.width, ring.height);
                const drawn = Render.clippedBounds(ring, cell, rect);
                return drawn.shown && drawn.right - drawn.left >= ring.width - 0.6
                    && drawn.bottom - drawn.top >= ring.height - 0.6;
            }, 2000, "The whole hollow circle is drawable inside the unfitted cell");
            verify(!Ui.text(cell).includes("Not fitted"), "The Fit column keeps the status word in the tooltip");
        }
        function test_scrollable_tables_use_the_sidebar_height_to_the_pixel() {
            scrollRows.clear();
            for (let i = 0; i < 12; ++i)
                scrollRows.append({label: "row " + i});
            const sidebar = createTemporaryObject(scrollComponent, surface);
            verify(sidebar !== null, "The real sidebar and its table are instantiated");
            const table = sidebar.testTable;
            tryVerify(() => table.drawn && table.itemAtIndex(0) !== null
                      && table.roomColumn === sidebar && sidebar.testGroup.height >= table.height,
                      2000, "The roomy sidebar lays out the real first row and its surrounding group");
            verify(waitForPolish(sidebar), "The sidebar finishes its initial layout");
            const chrome = sidebar.testGroup.height - table.height;
            const rowHeight = table.itemAtIndex(0).height;
            const headerHeight = table.headerItem.height;
            // Keep the title and margins fixed while the sidebar cuts the next row at different heights.
            for (const fraction of [0.25, 0.5, 0.75]) {
                const budget = Math.round(headerHeight + rowHeight * (4 + fraction));
                sidebar.height = chrome + budget;
                const fitsBudget = () => Math.abs(table.height - budget) < 0.5;
                tryVerify(fitsBudget, 2000, "ADR-0103 T7: the table uses its available " + budget + " pixels");
                verify(!sidebar.scrolls, "The sidebar stays in place while the table scrolls");
                let next;
                tryVerify(() => (next = table.itemAtIndex(4)) !== null, 2000,
                          "The actual next delegate intersects the viewport");
                Boundary.check(test, table, next, surface, fraction !== 0.5);
            }
            tryVerify(() => table.ScrollBar.vertical.visible, 2000, "The real scroll bar shows more rows are available");
            const before = table.contentY;
            const sidebarBefore = sidebar.contentY;
            mouseWheel(table, table.width / 2, table.height / 2, 0, -240);
            tryVerify(() => table.contentY > before, 2000, "The visible table scrolls on wheel input");
            compare(sidebar.contentY, sidebarBefore, "The wheel leaves the sidebar itself in place");
        }
        function openScanStart(expectedRow, file) {
            const files = ["all594687.dat", "all594791.dat", "all594842.dat"];
            verify(Session.project.scan, "The supplied project opens as a real scan");
            compare(Session.project.templateIndex, expectedRow, "The scan resolves the authored Start row");
            const group = createTemporaryObject(datasetsComponent, surface, {project: Session.project});
            verify(group !== null && waitForPolish(group), "The actual Datasets group finishes layout");
            const table = Ui.find(group, "datasets.list");
            verify(table !== null, "The Datasets group shows the scan table");
            compare(table.count, files.length, "Every authored scan file keeps its dataset row");
            const heading = Render.texts(table.headerItem).find(item => item.text === "Start");
            verify(heading !== undefined, "The radio buttons have their own visible Start column");
            for (let index = 0; index < files.length; ++index) {
                const radio = Ui.find(table, "datasets.start." + index);
                const data = Ui.find(table, "datasets.dataMore." + index);
                verify(radio !== null && data !== null, "Each scan dataset shows its file and Start radio");
                compare(data.toolTip.split(/[\\/]/).pop(), files[index], "Each Start radio belongs to the exact authored file in its row");
                compare(radio.checked, files[index] === file, "Only the intended Start dataset is marked");
                const ring = radio.indicator;
                verify(ring && ring.visible && ring.width > 0, "The Start radio draws its indicator");
                tryVerify(() => {
                    const left = heading.mapToItem(table, 0, 0).x;
                    const rect = ring.mapToItem(table, 0, 0, ring.width, ring.height);
                    const drawn = Render.clippedBounds(ring, table, rect);
                    return drawn.shown && drawn.right - drawn.left >= ring.width - 0.6
                        && drawn.bottom - drawn.top >= ring.height - 0.6
                        && rect.x >= left - 0.6 && rect.x + ring.width <= left + heading.width + 0.6;
                }, 2000, "The drawn radio settles under the Start heading");
            }
        }

        function loadedStartDeclaration() {
            const model = Session.project.analysis.text;
            const text = model.text;
            verify(model.error === "" && text.includes("_sequential_fit.data_dir"),
                   "The loaded model exposes its serialized scan settings");
            const field = /^_sequential_fit\.template_file[ \t]+(.+)$/m.exec(text);
            return field ? field[1].trim().replace(/^["']|["']$/g, "") : null;
        }

        function test_scan_start_radio_follows_the_designated_file() {
            const root = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-cwl_cosio-d20_scan-3f/project"));
            const file = "all594791.dat";
            verify(SettingsProof.fileFacts(root, "experiments/d20_scan/" + file).bytes > 0, "The declared Start names an authored scan dataset");
            const analysis = SettingsProof.text(root, "analysis/analysis.edi");
            verify(analysis.length > 0 && !analysis.includes("_sequential_fit.template_file"), "The disposable scan has no explicit Start before the edit");
            verify(SettingsProof.write(root, "analysis/analysis.edi", analysis + "\n_sequential_fit.template_file " + file + "\n"),
                   "The positive fixture explicitly designates the second file as Start");
            verify(Session.openProject(root), Session.lastError);
            compare(Session.project.currentExperimentIndex, 1, "The app initially shows the explicitly designated dataset");
            openScanStart(1, file);
            compare(loadedStartDeclaration(), file, "The loaded model retains the authored Start declaration");
        }

        function test_scan_start_radio_defaults_to_its_first_file() {
            const root = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-cwl_cosio-d20_scan-3f/project"));
            const analysis = SettingsProof.text(root, "analysis/analysis.edi");
            verify(analysis.length > 0 && !analysis.includes("_sequential_fit.template_file"), "The negative fixture has no explicit Start");
            verify(Session.openProject(root), Session.lastError);
            openScanStart(0, "all594687.dat");
            compare(loadedStartDeclaration(), null, "The visible first-file fallback leaves Start undeclared in the loaded model");
        }

        function checkDatasetStart(file) {
            const app = createTemporaryObject(application, null);
            verify(app !== null, "The scan opens the actual workflow");
            Ui.waitForWorkflowPage(test, app);
            Ui.click(test, Probe, app, "appBar.tab.experiment");
            Ui.waitForWorkflowPage(test, app);
            const selector = Ui.find(Ui.page(app), "mainArea.datasets");
            verify(selector && selector.count === 3, "All three scan files reach the actual dataset selector");
            const closed = findChild(selector, "mainArea.datasets.line");
            verify(Render.texts(closed).some(text => text.text === "Start"),
                "The closed dataset selector draws Start for the effective template");
            Ui.click(test, Probe, app, "mainArea.datasets.box");
            tryCompare(selector.popup, "opened", true, 2000, "The real dataset picker opens");
            let marked = [];
            tryVerify(() => {
                const items = Render.texts(selector.popup.contentItem);
                const names = items.filter(item => item.objectName.startsWith("datasets.popup.name."));
                marked = items.filter(item => item.objectName.startsWith("datasets.popup.start.")
                    && item.text === "Start");
                return names.length === 3 && marked.length === 1;
            }, 2000, "All three filenames and exactly one Start marker render in the picker");
            const marker = marked[0];
            const name = Array.from(marker.parent.children).find(item =>
                item.objectName.startsWith("datasets.popup.name."));
            verify(Ui.rendered(name) && name.text === file.replace(/\.dat$/, "")
                && marker.x + 0.5 >= name.x + name.width,
                "The only Start marker follows the exact dataset name on its own row: "
                + JSON.stringify({file, name: name?.text, markerX: marker.x, nameRight: name ? name.x + name.width : null}));
            tryCompare(marker, "color", EaStyle.Colors.themeAccent, 2000,
                "The Start marker draws in the declared accent");
            selector.popup.close();
        }
        function test_template_marker_follows_its_filename() {
            const root = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-cwl_cosio-d20_scan-3f/project"));
            const file = "all594791.dat";
            verify(SettingsProof.fileFacts(root, "experiments/d20_scan/" + file).bytes > 0,
                "The positive template names an actual independently supplied scan dataset");
            const analysis = SettingsProof.text(root, "analysis/analysis.edi");
            verify(analysis.length > 0 && !analysis.includes("_sequential_fit.template_file"),
                "The original disposable scan source has no designated template");
            verify(SettingsProof.write(root, "analysis/analysis.edi", analysis + "\n_sequential_fit.template_file " + file + "\n"),
                "The positive source explicitly designates its actual template file before loading");
            verify(Session.openProject(root), Session.lastError);
            verify(Session.project.scan && Session.project.templateIndex >= 0,
                "The real loaded scan resolves its designated template index");
            checkDatasetStart(file);
        }
        // Keep the historical selector for the no-designation case. ADR-0034 uses the first file
        // as the effective template, and ADR-0134 places Start in the dataset selector.
        function test_scan_without_a_designated_template_marks_the_first_file() {
            const root = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-cwl_cosio-d20_scan-3f/project"));
            const analysis = SettingsProof.text(root, "analysis/analysis.edi");
            verify(analysis.length > 0 && !analysis.includes("_sequential_fit.template_file"),
                "The default-path fixture leaves the scan template unset");
            verify(Session.openProject(root), Session.lastError);
            compare(Session.project.templateIndex, 0,
                "The unmodified project opens on the first scan file as its effective template");
            checkDatasetStart("all594687.dat");
        }
        function test_number_thresholds_data() {
            return [
                {
                    tag: "below-large",
                    value: 999999,
                    text: "1000000"
                },
                {
                    tag: "at-large",
                    value: 1000000,
                    text: "1000000"
                },
                {
                    tag: "at-small",
                    value: 0.0001,
                    text: "0.0001"
                },
                {
                    tag: "below-small",
                    value: 0.0000999,
                    text: "9.99×10⁻⁵"
                },
                {
                    tag: "zero",
                    value: 0,
                    text: "0"
                },
                {
                    tag: "negative-large",
                    value: -1000000,
                    text: "-1000000"
                },
                {
                    tag: "negative-small",
                    value: -0.00001,
                    text: "-1×10⁻⁵"
                },
                {
                    tag: "owner-intensity",
                    value: 22900000,
                    text: "22900000"
                }
            ];
        }
        function test_number_thresholds(data) {
            compare(NumberText.parameter(data.value, 0, 64), data.text, "Nonzero magnitudes below 0.0001 use a power of ten and the boundary stays decimal");
            compare(NumberText.parameter(data.value, 0, 3), data.text, "The three-digit cap preserves the fixed notation boundary");
        }
        function test_explicit_digit_caps_data() {
            return [
                {tag: "positive-three", value: 123.456, digits: 3, text: "123"},
                {tag: "negative-three", value: -123.456, digits: 3, text: "-123"},
                {tag: "positive-five", value: 123.456, digits: 5, text: "123.46"},
                {tag: "small-three", value: 0.00123456, digits: 3, text: "0.00123"},
                {tag: "zero", value: 0, digits: 3, text: "0"},
                {tag: "carry-one", value: 999.999, digits: 1, text: "1000"}
            ];
        }
        function test_explicit_digit_caps(data) {
            compare(NumberText.parameter(data.value, 0, data.digits), data.text, "The original no-SU decimal cap rounds the authored sign, scale and carry cases");
        }
        function test_plain_number_helpers() {
            compare(NumberText.plainFull(8.3e-9), "0.0000000083", "A small number is written with every digit and no exponent");
            compare(NumberText.plainFull(-2.5e-7), "-0.00000025", "The sign stays in front of the leading zeros");
            compare(NumberText.plainFull(1.5e21), "1500000000000000000000", "A large number is padded with zeros");
            compare(NumberText.plainFull(12.5), "12.5", "A number the script writes without an exponent is unchanged");
            compare(NumberText.exponentOf("1.5e-7"), -7, "The exponent of a written number");
            compare(NumberText.exponentOf("2e+21"), 21, "A plus sign in the exponent is read");
            compare(NumberText.scientificExponent(9999600), 7, "9999600 rounds to 1.000e7");
            // The two limits of scientific, 1e6 and 1e-4, are a pin of today's output.
            compare(NumberText.scientific(999999), false, "Below a million a number is not scientific");
            compare(NumberText.scientific(1000000), true, "From a million on it is");
            compare(NumberText.scientific(0.0001), false, "From a ten-thousandth on it is not");
            compare(NumberText.scientific(0.00009), true, "Below a ten-thousandth it is");
            compare(NumberText.scientific(0), false, "Zero is never scientific");
            compare(NumberText.sharedExponent(12340, 4), "1.234", "12340 at the power 4 is 1.234");
            compare(NumberText.sharedExponent(500, 4), "0.050", "500 at the power 4 is 0.050, three decimals");
            compare(NumberText.exponent(1234.5, 3), "1.23e+3", "Three significant digits");
            compare(NumberText.exponent(1000, 3), "1e+3", "Trailing zeros of the mantissa and its point are dropped");
            const small = NumberText.decimal("0.0123");
            compare(small.sign + "|" + small.digits + "|" + small.power + "|" + small.whole, "|123|-2|false", "0.0123 is 1.23e-2");
            const whole = NumberText.decimal("120");
            compare(whole.digits + "|" + whole.power + "|" + whole.whole, "120|2|true", "120 is 1.20e2, written without a point");
            compare(NumberText.decimal("abc"), null, "A text that is not a decimal number gives null");
        }
        function test_pixel_room_shortens_the_number_at_fixed_font_size() {
            const text = "125000000000";
            const label = createTemporaryObject(numberLabel, surface, {number: text, width: 240});
            verify(label !== null && waitForPolish(label), "The shared numeric label reaches its ordinary layout");
            compare(label.text, text, "A roomy label displays the complete selected decimal token");
            const ordinary = label.contentWidth;
            const normalSize = label.font.pixelSize;
            const room = Math.ceil(ordinary * 0.65);
            verify(room < ordinary, "The narrowed label has less room than the full-size decimal needs");
            label.width = room + label.leftPadding + label.rightPadding;
            tryVerify(() => label.shortened && label.text !== text, 2000,
                      "Packet item 1: the narrow label shortens the visible token");
            compare(label.font.pixelSize, normalSize, "Packet item 1: the rendered font stays fixed");
            compare(label.full, text, "Packet item 1: the full chosen token remains available");
            verify(label.contentWidth <= room + 0.5, "The shortened numeric token fits");
            label.width = 240;
            tryCompare(label, "text", text, 2000, "Widening restores the complete token");
            compare(label.font.pixelSize, normalSize, "Widening uses the same fixed font");
        }
        function test_scientific_uncertainty_editing_and_clipping() {
            verify(Session.openProject(Qt.resolvedUrl("../../fixtures/table_display")), Session.lastError);
            const group = createTemporaryObject(backgroundComponent, surface, {
                experiment: Session.project.currentExperiment
            });
            verify(group !== null, "The declared scientific-number fixture opens its actual background table");
            verify(waitForPolish(group), "The scientific-number table completes layout");
            const cell = Ui.find(group, "background.intensity.0");
            verify(cell !== null && cell.item.hasUncertainty, "The independent fixture supplies both a value and its s.u.");
            compare(Ui.numericText(cell.item.fileValue), 22900000, "The supplied pair has its independently specified written value");
            compare(Ui.numericText(cell.item.fileSu), 100000, "The supplied IUCr99 uncertainty has its independent written value");
            compare(cell.error, cell.item.fileSu, "The editable cell's menu retains the canonical written uncertainty");
            const room = cell.width - cell.leftPadding - cell.rightPadding;
            compare(cell.text, "22900000", "The actual table keeps the chosen rounded integer and all its digits");
            verify(cell.contentWidth <= room + 0.5 && !cell.text.includes("…"), "The shown numeric token is fully visible");
            const popup = Ui.parameterPopup(this, cell);
            const editor = Ui.parameterValue(this, cell, popup);
            Ui.focusParameter(this, editor);
            tryCompare(editor, "text", cell.item.fileEditValue, 2000, "Editing uses the complete canonical value through the popup");
            compare(Ui.numericText(editor.text), 22900000, "The original full authored value is available for editing");
            popup.close();
            tryCompare(cell, "cursorPosition", 0, 2000, "An unfocused number is visible from its start");
        }
        function test_analysis_filter_units_heading_and_free_colour() {
            verify(Examples.fixture(Session, "pd-neut-cwl_cosio-d20"), Session.lastError);
            const group = createTemporaryObject(parametersComponent, surface, {
                project: Session.project
            });
            verify(group !== null, "The actual analysis sidebar is instantiated");
            verify(waitForPolish(group), "The actual analysis sidebar completes layout");
            let picker;
            tryVerify(() => (picker = Ui.find(group, "parameters.category")) !== null && picker.enabled && picker.count > 1,
                      2000, "The measured example exposes a usable picker with several scientific categories");
            const table = Ui.find(group, "parameters.list");
            verify(table !== null && table.count > 0, "Analysis retains a populated table after adding the category filter");
            verify(!Ui.text(table.headerItem).split(/\s+/).includes("Units"), "The analysis units column has no Units heading");
            let freeCell = null;
            for (let i = 0; i < Math.min(table.count, 12); ++i) {
                const cell = Ui.find(group, "parameters.value." + i);
                if (cell && cell.item && cell.item.refinable && cell.item.fittable) {
                    cell.item.free = true;
                    freeCell = cell;
                    break;
                }
            }
            verify(freeCell !== null, "The fixture exposes a fittable parameter cell");
            const owner = Session.project, held = freeCell.item;
            console.info("TableNotes free-colour precondition", JSON.stringify({
                calculating: owner.calculating, free: held.free, fittable: held.fittable,
                refinable: held.refinable, enabled: freeCell.enabled, readOnly: freeCell.readOnly,
                bold: freeCell.font.bold, color: String(freeCell.color)
            }));
            verify(held.free && held.fittable && held.refinable && freeCell.enabled && !freeCell.readOnly, "The same live free/fittable control reaches its enabled editable colour rule");
            tryCompare(freeCell, "color", EaStyle.Colors.green, 2000, "A free parameter settles through its normal colour Behavior to the declared base green");
            verify(Session.project === owner && group.project === owner && freeCell.item === held && held.free && held.fittable && held.refinable, "Colour settlement observes the same current model and live free/fittable parameter item");
            verify(freeCell.font.bold, "A free parameter remains bold as well as green");
        }
    }
}
