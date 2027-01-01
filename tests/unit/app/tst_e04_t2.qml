// live_examples: The visible example filters must agree with the release vocabulary.
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "UiInteraction.js" as Ui
import "E04Review.js" as Review
import "FileSpelling.js" as FileSpelling

TestCase {
    id: test
    name: "E04T2OwnerReview"
    when: windowShown
    property var appWindow
    property var oracle
    // ADR-0140 and the independent gui-components ink pairs.
    readonly property var textPairs: [
        ["#1a1a1a", "#f2f2f2"], ["#aaaaaa", "#888888"], ["#bbbbbb", "#666666"],
        ["#222222", "#eeeeee"], ["#444444", "#cccccc"], ["#777777", "#888888"],
        ["#999999", "#666666"], ["#00a3e3", "#4ec1ef"], ["#8ad6ed", "#4d9dbd"],
        ["#ff5722", "#ffab91"], ["#39abdf", "#81d4fa"], ["#7aaa42", "#c5e1a5"],
        ["#666666", "#222222"], ["#ff9800", "#ffcc80"],
        //  idea 12: gui-components v0.9.1 models and chartForegroundsExtra.
        ["#009688", "#80cbc4"], ["#e91e63", "#f48fb1"],
        ["#4caf50", "#a5d6a7"], ["#03a9f4", "#81d4fa"], ["#795548", "#bcaaa4"]
    ]
    readonly property var fonts: [
        "Edi Sans", "Edi Mono", "Edi Sans Light", "Edi Sans ExtraLight", "Baloo 2", "Encode Sans",
        "Font Awesome 5 Free", "Font Awesome 5 Free Solid", "ED Stock Icons",
        "ED Icons Solid", "ED Icons Light", "ED Icons Technical"
    ]
    Component { id: application; Main {} }
    Component { id: textWitness; Text { text: "theme witness"; color: Style.Colors.themeForeground } }
    Component { id: readOnlyWitness; TextField { text: "read-only witness"; readOnly: true } }
    Component { id: plainFields; Column { TextField { text: "1" } } }
    Component { id: tableWitness; ListView {
        width: 200; height: 100; model: ["witness"]
        header: Text { text: "label" }
        delegate: Text { required property string modelData; text: modelData }
    } }
    Component { id: paneWitness; Flickable {
        width: 160; height: 80; contentWidth: 160; contentHeight: 400; clip: true
    } }
    Component { id: groupWitness; Item {
        width: 140; height: 48; objectName: "group.peak"
        property string title: "Peak"
        property bool collapsible: true
        property bool collapsed: true
        property alias titleArea: header
        property alias contentItem: body
        Item { id: header; width: 140; height: 24; visible: parent.title !== "" }
        Item { id: body; y: 24; width: 140; height: 24 }
    } }

    function init() {
        failOnWarning(Probe.softwareOffscreenWithoutGl()
            ? /\A(?!(?:QRhiGles2: Failed to create (?:temporary context|context)|window doesn\x27t exist\.)\z)[\s\S]*\z/ : /.*/);
        oracle = JSON.parse(Probe.readFile("tests/fixtures/e04_t2/loops.json"));
        appWindow = application.createObject(null);
        verify(appWindow !== null, ": acceptance runs the real application window");
        verify(waitForRendering(appWindow.contentItem), ": application renders before inspection");
    }
    function cleanup() {
        Session.closeProject();
        verify(waitForRendering(appWindow.contentItem), ": pending layouts settle before destruction");
        Style.Colors.theme = Style.Colors.LightTheme;
        appWindow.destroy();
    }
    function click(name) {
        const item = Ui.control(Probe, appWindow, name);
        if (item && item.checked === true) return;
        Ui.click(test, Probe, appWindow, name);
    }
    function open(path) {
        Session.closeProject();
        Session.openProject(Probe.repoUrl(path || "tests/fixtures/e04_t1/editable-project"));
        verify(Session.hasProject, ": frozen project opens: " + Session.lastError);
        //  ideas 24/25 replace the automatic banner with the central dialog.
        verify(findChild(appWindow, "warning.banner") === null,
               " idea 24: project loading never creates the retired warning toast");
        const messages = findChild(appWindow, "warnings");
        verify(messages !== null && !messages.opened,
               " idea 24: loading leaves the Messages dialog closed until requested");
    }
    function pane(page, tier) {
        click("appBar.tab." + page);
        tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem, 0, 0).x) < 1,
                  2000, ": workflow page reaches the main viewport before sidebar input");
        let tab = Ui.control(Probe, appWindow, "sideBar.tab." + tier);
        if (tier === "text") {
            tryVerify(() => {
                tab = Ui.control(Probe, appWindow, "sideBar.tab.text");
                return tab && tab.enabled;
            }, 2000, "The sidebar has drawn and enabled its Text tab before input");
        }
        if (tab && !tab.checked) {
            click("sideBar.tab." + tier);
            verify(waitForRendering(appWindow.contentItem), ": sidebar transition starts rendering");
            tryVerify(() => !Ui.moving(Ui.page(appWindow)), 2000,
                      ": sidebar transition settles before category discovery");
        }
        verify(waitForPolish(appWindow, 2000), ": sidebar content layout is polished");
        tryVerify(() => Review.descendants(Ui.page(appWindow)).filter(item =>
            item.visible && item.interactive === false && item.count === 3 && item.currentItem)
            .every(view => Math.abs(view.currentItem.mapToItem(view, 0, 0).x) < 0.1),
            2000, ": selected sidebar pane reaches its final viewport position");
    }
    function group(name) {
        const found = Review.findGroup(Ui.page(appWindow), "group." + name);
        verify(found !== null, ": .edi category has a rendered group: " + name);
        Ui.scrollIntoView(Ui.target(found));
        Ui.expandGroup(test, Probe, appWindow, "group." + name);
        compare(Ui.control(Probe, appWindow, "group." + name), found,
                ": discovery and real expansion inspect the same active-pane group");
        return found;
    }
    function test_cutoff_in_extras_peak() {
        open(); pane("experiment", "basic");
        const basic = group("peak_profile");
        verify(Review.find(basic, "peak_profile.cutoff_widths") === null,
               "note 5: Basic peak does not display cutoff_fwhm");
        pane("experiment", "extras");
        const extra = group("peak_profile");
        const cutoff = Review.find(extra, "peak_profile.cutoff_widths");
        verify(cutoff !== null && !cutoff.readOnly, "note 5: Extras peak exposes editable cutoff_fwhm");
    }
    function test_analysis_groups_fixed_and_untitled_data() {
        return [{tag: "parameters", group: "parameters"}, {tag: "fitting", group: "fitting"}];
    }
    function test_analysis_groups_fixed_and_untitled(data) {
        open(); pane("analysis", "basic");
        if (data.group === "fitting") {
            verify(Review.findGroup(Ui.page(appWindow), "group.fitting") === null,
                   "Analysis Basic leaves fitting controls to the status bar");
            tryVerify(() => Ui.control(Probe, appWindow, "statusBar.fit.button") !== null, 2000,
                      "The actual status bar retains the Fit action while Analysis is open");
            return;
        }
        const box = Review.findGroup(Ui.page(appWindow), "group." + data.group);
        verify(box !== null, "note 8: Analysis retains the requested group content");
        compare(box.title, "", "note 8: original Analysis groups have no title");
        compare(box.collapsible, false, "note 8: original Analysis groups cannot fold");
        compare(box.collapsed, false, "note 8: Analysis content stays expanded");
    }
    function test_slider_limit_boxes() {
        open(); pane("analysis", "basic");
        const box = group("parameters");
        const rows = Probe.rows(Session.project.parameters);
        const parameter = rows.find(row => row.path === "structure.cell.length_a").parameter;
        ["lengthA", "lengthB", "lengthC"].forEach(name => {
            const cell = Session.project.currentStructure.cell[name];
            box.selected = cell;
            tryVerify(() => cell.sliderLower() <= cell.value - .05 + 1e-10 && cell.sliderUpper() >= cell.value + .05 - 1e-10 && Math.abs(cell.sliderLower() * 100 - Math.round(cell.sliderLower() * 100)) < 1e-9 && Math.abs(cell.sliderUpper() * 100 - Math.round(cell.sliderUpper() * 100)) < 1e-9,
                      2000, "All three lattice constants retain at least the declared 0.05 A half width with rounded endpoints");
        });
        const angle = Session.project.currentStructure.cell.angleAlpha;
        box.selected = angle;
        tryVerify(() => angle.sliderLower() <= angle.value / 2 && angle.sliderUpper() >= angle.value * 1.5,
                  2000, "Rounded angle limits contain the prior half-magnitude range");
        const list = Review.find(box, "parameters.list");
        list.sourceModel.nameFilter = "length_a";
        tryCompare(list, "count", 1, 2000, "The parameter name filter selects the lattice constant whose limits are checked");
        box.selected = parameter;
        const slider = Review.find(box, "parameters.slider");
        verify(slider !== null, "note 9: selected parameter has its real slider");
        const fields = Review.descendants(slider.parent).filter(item =>
            item !== slider && item.visible && typeof item.text === "string" && typeof item.getText === "function");
        compare(fields.length, 2, "note 9: slider has left and right native text boxes");
        const ordered = fields.sort((a,b) => a.x - b.x);
        verify(ordered[0].x < slider.x && ordered[1].x >= slider.x + slider.width,
               "note 9: limit boxes flank the slider");
        [{value: 1.2866603586797143, lower: 1.23, upper: 1.34}, {value: 2.718281828459045, lower: 2.66, upper: 2.77}].forEach(witness => {
            const value = witness.value;
            parameter.value = value;
            tryVerify(() => Math.abs(slider.from - witness.lower) < 1e-10 && Math.abs(slider.to - witness.upper) < 1e-10,
                      2000, "Nontrivial cell limits round outward to hundredths while containing the 0.05 A half width");
            tryCompare(ordered[0], "text", String(witness.lower), 2000,
                       "The rounded minimum omits trailing zeros");
            tryCompare(ordered[1], "text", String(witness.upper), 2000,
                       "The rounded maximum omits trailing zeros");
            compare(parameter.value, value, "note 14: rounded slider labels preserve the selected stored value");
        });
    }
    function test_slider_file_spelling() {
        open(); pane("analysis", "basic");
        const box = group("parameters");
        const parameter = Session.project.currentStructure.cell.lengthA;
        const list = Review.find(box, "parameters.list");
        list.sourceModel.nameFilter = "length_a";
        tryCompare(list, "count", 1, 2000, "The parameter name filter selects the lattice constant whose limits are checked");
        box.selected = parameter;
        const slider = Review.find(box, "parameters.slider");
        verify(slider !== null, "The file-spelling witness reaches the real selected slider");
        const fields = [Review.find(box, "parameters.slider.from"), Review.find(box, "parameters.slider.to")];
        verify(fields.every(field => field !== null), "Both real slider limit fields are present");
        for (const witness of [{value: 1.25001, labels: ["1.2", "1.31"]}, {value: 2.75001, labels: ["2.7", "2.81"]}]) {
            parameter.value = witness.value;
            for (let index = 0; index < 2; ++index)
                tryCompare(fields[index], "text", witness.labels[index], 2000,
                           "Slider endpoints use compact decimal spelling without changing their rounded value");
            compare(parameter.value, witness.value, "Reading rounded slider labels preserves every stored digit");
        }
    }

    function test_effective_tolerance_and_no_calculator() {
        open(); pane("analysis", "extras");
        verify(!Ui.groupNames(Ui.page(appWindow)).includes("calculator"),
               "note 11: fixture analysis.edi has fitting_mode/minimizer/joint_fit, no calculator category");
        const box = group("minimizer");
        const field = Review.find(box, "minimizer.chiSquareTolerance");
        verify(field !== null && field.text.trim() !== "", "note 10: tolerance displays the effective default");
        // crysta's default since 2026-11-17: a smaller change does not move a fit's quality. No value in this fixture.
        compare(Number(field.text), 1e-4, "note 10: absent override uses the decided default 1e-4");
    }
    function test_explicit_tolerance_override() {
        open(ExampleRoots.fixed("pd-neut-tof_si-sepd_start-2/project"));
        pane("analysis", "extras");
        const field = Review.find(group("minimizer"), "minimizer.chiSquareTolerance");
        verify(field !== null, "note 10: explicit project tolerance has a rendered field");
        // This committed analysis.edi declares 1e-4: it is an override, not the producer default.
        compare(Number(field.text), 1e-4, "note 10: declared project override replaces the producer default");
        Session.project.analysis.chiSquareTolerance = 0.0025;
        tryCompare(field, "text", "0.0025", 2000, "note 10: explicit nondefault tolerance is displayed");
    }
    function test_round_display_preserve_storage() {
        open(); pane("structure", "basic");
        const box = group("cell");
        const field = Review.find(box, "cell.length_a");
        verify(field !== null, "note 14: production parameter field is exposed");
        const initial = field.item.value;
        const value = 1.2866603586797143;
        verify(!field.item.hasUncertainty, "The retained cell value starts without an uncertainty");
        verify(!Session.project.canUndo, "The display witness starts with an empty Undo history");
        field.item.value = value;
        const written = FileSpelling.parameter(Session.project.currentStructure.text.text, "cell.length_a");
        compare(Number(written), 1.28666, "The file still stores the six-digit spelling of the independently typed value");
        tryCompare(field, "text", "1.28666", 2000, "The idle cell shows at most six significant digits");
        compare(field.text.includes("("), false, "A value field keeps the uncertainty in its separate column");
        compare(field.item.value, value, "The idle display preserves stored full precision");
        field.forceActiveFocus();
        tryVerify(() => Ui.numericText(field.text) === value, 2000,
                  "Focusing an unchanged field exposes every digit of the entered value");
        keyClick(Qt.Key_Tab);
        tryCompare(field, "text", "1.28666", 2000, "Leaving the field restores the abbreviated display");
        compare(field.item.value, value, "Leaving an unedited field preserves stored full precision");
        Session.project.undo();
        tryCompare(field.item, "value", initial, 2000, "One Undo restores the value before the real edit");
        verify(!Session.project.canUndo, "Focusing and leaving the field leaves no Undo entry");
    }
    function test_plain_value_rounding_preserves_storage() {
        open(); pane("analysis", "extras");
        const box = group("minimizer");
        const field = Review.find(box, "minimizer.chiSquareTolerance");
        const value = 0.0025646436261;
        Session.project.analysis.chiSquareTolerance = value;
        const written = FileSpelling.parameter(Session.project.analysis.text.text, "minimizer.chi_square_tolerance");
        tryCompare(field, "text", written, 2000,
                   "A plain numeric field follows the same value spelling as file/Text");
        compare(Session.project.analysis.chiSquareTolerance, value,
                "note 14: plain-field display does not round the stored value");
        field.forceActiveFocus(); keyClick(Qt.Key_Tab);
        compare(Session.project.analysis.chiSquareTolerance, value,
                "note 14: leaving an unedited plain field preserves full precision");
    }
    // One of eight runs of neighbouring rows, each a test of its own, so the file's pieces share the 185 rows.
    function loopRows(share) {
        // Parsed file data, never Session.*.categories. Include every project/block loop.
        const rows = JSON.parse(Probe.readFile("tests/fixtures/e04_t2/loops.json")).loops;
        // The table lists opposite reflections as one row and leaves out those the space group makes absent; some
        // files still hold them. reflections.py counts the listed ones from the same files, without edi or crysta.
        const listed = JSON.parse(Probe.readFile("tests/fixtures/e04_t2/reflections.json"));
        return rows.filter((row, index) => Math.floor(index * 8 / rows.length) === share - 1)
                   .map(row => row.category === "refln" ? Object.assign({}, row, {rows: listed[row.file]}) : row);
    }
    function checkLoopTable(data) {
        open(data.project);
        const scan = /^_fitting_mode\.type\s+sequential\s*$/m.test(
            Probe.readFile(ExampleRoots.fixedArchivePath(data.project + "/analysis/analysis.edi")));
        const groupedWish = data.page === "experiment" &&
            /pd-neut-tof_ncaf-wish-(2bank_start-3|3bank_start-5|5bank_start-5)\/project$/.test(data.project);
        if (groupedWish) {
            const project = Session.project;
            compare(project.experimentGroups.count, 1, "The WISH banks share one experiment setup");
            project.currentExperimentGroup = 0;
            compare(project.datasets.count, 1, "The WISH banks share one measured dataset");
            compare(project.datasets.text(0, "name"), "wish", "Select the authored WISH dataset");
            const bank = project.bankLabels.indexOf(data.block);
            verify(bank >= 0, "gate 3: the authored block is selectable as a WISH bank");
            project.currentBank = bank;
            tryCompare(project, "currentBank", bank, 2000, "The sidebar selects the requested bank");
            compare(project.currentExperiment.name, data.block, "The loop is read from the exact authored bank");
        } else if (scan && data.page === "experiment") {
            // A scan is one experiment, and its files are the datasets of that experiment (ADR-0026).
            const project = Session.project;
            compare(project.experimentGroups.count, 1, "The scan is one experiment");
            compare(project.experimentGroups.text(0, "name"), data.block, "The experiment has the name of its file");
            compare(project.currentExperiment.name, data.block, "The loop is read from the scan's experiment");
        } else if (["structure", "experiment"].includes(data.page)) {
            const model = Session.project[data.page === "structure" ? "structures" : "experiments"];
            const index = Probe.rows(model).findIndex(row => row.name === data.block);
            verify(index >= 0, "gate 3: fixture block is selectable by its file identity");
            Session.project[data.page === "structure" ? "currentStructureIndex" : "currentExperimentIndex"] = index;
        }
        // Measured data, reflections and start values are listed on Info (ADR-0118); the weights of a joint fit only for one.
        const onInfo = ["data", "refln", "fit_parameter"].includes(data.category);
        const tiers = onInfo ? ["info"] : ["basic", "extras"];
        if (data.category === "joint_fit" &&
            !/^_fitting_mode\.type\s+joint\s*$/m.test(Probe.readFile(ExampleRoots.fixedArchivePath(data.file)))) {
            for (const tier of tiers) {
                pane(data.page, tier);
                verify(!Ui.groupNames(Ui.page(appWindow)).includes(data.category),
                       "A fit that is not joint shows no weights of one in " + tier);
            }
            verify(Ui.groupNames(Ui.page(appWindow)).includes("minimizer"), "Extra lists its other groups, the minimizer among them");
            return;
        }
        if (scan && data.category === "fit_parameter") {
            // A dataset without a row in the scan's results has no start value (ADR-0026).
            verify(!SettingsProof.fileFacts(Probe.repoUrl(ExampleRoots.fixedArchivePath(data.project)), "analysis/results.csv").readable,
                   "The scan has no results");
            pane(data.page, "info");
            const tab = Ui.control(Probe, appWindow, "sideBar.tab.info");
            verify(tab && tab.checked, "The Info tab is the one shown");
            verify(!Ui.groupNames(Ui.page(appWindow)).includes(data.category),
                   "A scan that was not fitted shows no start values of a fit");
            pane(data.page, "extras");
            const extra = Ui.groupNames(Ui.page(appWindow));
            verify(extra.includes("minimizer") && !extra.includes(data.category),
                   "Extra lists its groups, the minimizer among them, and no start values either");
            return;
        }
        let box = null;
        for (const tier of tiers) {
            pane(data.page, tier);
            if (Ui.groupNames(Ui.page(appWindow)).includes(data.category)) {
                box = group(data.category); break;
            }
        }
        verify(box !== null, "gate 3: the fixture loop appears in " + tiers.join(" or ") + ": " + data.category);
        let rows = data.rows;
        if (scan && data.category === "data") {
            // The table holds the points of the scan's chosen file, not the template's: three numbers on a line.
            const project = Session.project;
            const file = data.project + "/experiments/d20_scan/" + project.experiments.text(project.currentExperimentIndex, "name") + ".dat";
            rows = Probe.readFile(file).split("\n").filter(line => /^\s*[\d.]+\s+[\d.]+\s+[\d.]+\s*$/.test(line)).length;
            verify(rows > 1000, "The scan's chosen file holds a measured pattern");
        }
        if (groupedWish || onInfo)
            tryVerify(() => Review.tableProblem(box, rows) === "", 5000,
                      "The selected dataset finishes displaying the authored loop");
        compare(Review.tableProblem(box, rows), "", "gate 3: loop renders as a populated table: " + data.tag);
    }
    function test_loop_tables_1_data() {
        return loopRows(1);
    }
    function test_loop_tables_1(data) {
        checkLoopTable(data);
    }
    function test_loop_tables_2_data() {
        return loopRows(2);
    }
    function test_loop_tables_2(data) {
        checkLoopTable(data);
    }
    function test_loop_tables_3_data() {
        return loopRows(3);
    }
    function test_loop_tables_3(data) {
        checkLoopTable(data);
    }
    function test_loop_tables_4_data() {
        return loopRows(4);
    }
    function test_loop_tables_4(data) {
        checkLoopTable(data);
    }
    function test_loop_tables_5_data() {
        return loopRows(5);
    }
    function test_loop_tables_5(data) {
        checkLoopTable(data);
    }
    function test_loop_tables_6_data() {
        return loopRows(6);
    }
    function test_loop_tables_6(data) {
        checkLoopTable(data);
    }
    function test_loop_tables_7_data() {
        return loopRows(7);
    }
    function test_loop_tables_7(data) {
        checkLoopTable(data);
    }
    function test_loop_tables_8_data() {
        return loopRows(8);
    }
    function test_loop_tables_8(data) {
        checkLoopTable(data);
    }
    function test_theme_system_seam() {
        verify(Probe.writable(AppState, "platformColorScheme"), "note 1: app exposes its platform appearance seam");
        Style.Colors.theme = Style.Colors.SystemTheme;
        AppState.platformColorScheme = Qt.ColorScheme.Dark;
        tryCompare(Style.Colors, "isDarkPalette", true, 2000, "note 1: system follows injected dark appearance");
        AppState.platformColorScheme = Qt.ColorScheme.Light;
        tryCompare(Style.Colors, "isDarkPalette", false, 2000, "note 1: system follows live light appearance");
        Style.Colors.theme = Style.Colors.DarkTheme;
        compare(Style.Colors.isDarkPalette, true, "note 1: explicit dark overrides light system appearance");
        Style.Colors.theme = Style.Colors.LightTheme;
    }
    function test_every_text_theme_and_font_data() {
        let rows = [];
        ["project", "structure", "experiment", "analysis", "report"].forEach(page =>
            (page === "project" || page === "report" ? ["basic", "text"] : ["basic", "extras", "text"]).forEach(tier => rows.push({tag: page + "-" + tier, page: page, tier: tier})));
        return rows;
    }
    function legacyAtomPair(item) {
        // EasyDiffractionBeta v0.9.9 easyDiffractionApp/Logic/Tables.py
        // used the Font Awesome atom glyph for these four elements.
        if (item.font.family !== "Font Awesome 5 Free" || item.text !== "atom")
            return null;
        const color = String(item.color).toLowerCase();
        return ["#70d4ff", "#00c900", "#f090a0", "#ff0d0d"].includes(color) ? [color, color] : null;
    }
    function atomPair(item) {
        const icon = item.text === "\ue253" && item.modelData?.icon === "ed:atom-sites"
            && item.font.family === "ED Icons Solid";
        let symbol = "";
        let legend = false;
        let parameterName = false;
        for (let owner = item.parent; owner; owner = owner.parent) {
            if (/^atomSite\.icon\.\d+$/.test(owner.objectName) && icon) {
                symbol = owner.parent.type;
                break;
            }
            if (/^parameters\.name\.\d+$/.test(owner.objectName))
                parameterName = true;
            if (parameterName && /^parameters\.row\.\d+$/.test(owner.objectName)) {
                const parameter = owner.parameter;
                if (parameter && (icon || (item.modelData?.elides === true
                        && item.text === parameter.rowLabel)))
                    symbol = parameter.elementSymbol;
                break;
            }
            if (owner.objectName === "chart.legend.entry" && owner.mark === "atom" && icon) {
                symbol = owner.label;
                legend = true;
                break;
            }
        }
        // ADR-0022 element colours for this project's four elements, with the flat-ink
        // contrast correction (ADR-0047). The print legend has a different underlay.
        return {La: [legend ? "#5ec2ed" : "#53b8e3", "#70d4ff"],
                Ba: ["#00c900", "#00c900"], Co: ["#f090a0", "#f090a0"],
                O: ["#ff0d0d", "#ff0d0d"]}[symbol] ?? null;
    }
    function allowedLight(entry) {
        const item = entry.item;
        const ink = String(item.color);
        return rendererPairs(item).some(pair => pair[0] === ink) && inlineMatches(entry, entry.inline, false);
    }
    function inReportFigure(item) {
        let axisLetter = false;
        for (let ancestor = item.parent; ancestor; ancestor = ancestor.parent) {
            // The structure's a/b/c letters use the figure palette. The other
            // toolbar controls use the live app theme, including in the preview.
            if (ancestor.objectName === "structure.toolbar." + item.text && /^[abc]$/.test(item.text))
                axisLetter = true;
            if (/^(chart|structure|singleCrystal|evolution)\.toolbar$/.test(ancestor.objectName) && !axisLetter)
                return false;
            if (/^report\.(structure\.\d+|pattern\.\d+|singleCrystal|evolution)$/.test(ancestor.objectName))
                return true;
        }
        return false;
    }
    function allowedPair(item, light) {
        return Review.themeProblem(light, item.color, rendererPairs(item)) === "";
    }
    function rendererPath(item, root) {
        const path = [];
        for (let node = item; node && node !== root; node = node.parent) {
            path.push(node.objectName || (typeof node.index === "number" && node.index >= 0 ? node.index
                : Array.from(node.parent.children).indexOf(node)));
        }
        return path.reverse();
    }
    function observeMarkup(item) {
        const inline = [];
        let unaccounted = false;
        const record = value => inline.push(value.trim().toLowerCase());
        const readStyle = style => style.split(";").map(declaration => {
            if (!declaration.trim()) return declaration;
            const property = /^(\s*)([-\w]+)(\s*:\s*)(.*)$/.exec(declaration);
            if (property?.[2].toLowerCase() === "color") {
                record(property[4]);
                return property[1] + property[2] + property[3];
            }
            if (!property || !/^(font-(family|size|style|weight)|text-decoration|vertical-align|white-space)$/i.test(property[2]))
                unaccounted = true;
            return declaration;
        }).join(";");
        const text = item.text.replace(/<[a-z][\w:-]*(?:[^"'<>]|"[^"]*"|'[^']*')*>/gi, tag => {
            const element = /^<([\w:-]+)/.exec(tag)[1].toLowerCase();
            return tag.replace(/(\s)([\w:-]+)(\s*=\s*)(?:"([^"]*)"|'([^']*)'|([^\s"'=<>`]+))/g,
                (attribute, space, key, equals, double, single, bare) => {
                    const name = key.toLowerCase(), value = double ?? single ?? bare;
                    const quote = double !== undefined ? '"' : single !== undefined ? "'" : "";
                    if (name === "href" && element === "a")
                        record(String(item.linkColor));
                    if (name === "style")
                        return space + key + equals + quote + readStyle(value) + quote;
                    if (name === "color" && element === "font") {
                        record(value);
                        return space + key + equals + quote + quote;
                    }
                    if (/color|^(background|link|vlink|alink|text)$/.test(name))
                        unaccounted = true;
                    return attribute;
                });
        });
        return {text, inline, unaccounted};
    }
    function textScene() {
        const root = Ui.windowRoot(appWindow);
        return Review.textItems(root).map(item => {
            // Styled chart legends and rich selector labels encode some ink in markup.
            // Compare those pigments independently and retain the rest of the text verbatim.
            const {text, inline, unaccounted} = [Text.StyledText, Text.RichText, Text.AutoText].includes(item.textFormat)
                ? observeMarkup(item) : {text: item.text, inline: [], unaccounted: false};
            return {item, inline, unaccounted, key: JSON.stringify([text, item.font.family, item.font.pixelSize,
                item.font.bold, item.font.styleName, rendererPath(item, root)])};
        }).sort((a, b) => a.key.localeCompare(b.key));
    }
    function inlineMatches(entry, light, dark) {
        const expected = inlinePairs(entry.item);
        return !entry.unaccounted && entry.inline.length === light.length && entry.inline.length === expected.length
            && entry.inline.every((ink, i) => light[i] === expected[i][0] && ink === expected[i][dark ? 1 : 0]);
    }
    function entryMatches(entry, pinned, dark) {
        return entry.key === pinned.key && inlineMatches(entry, pinned.inline, dark)
            && (dark ? allowedPair(entry.item, pinned.color) : String(entry.item.color) === pinned.color);
    }
    function sceneMatches(light, dark) {
        // IconLine delegates may be recreated on a theme change. Match their full
        // text, font and place in the control tree with the original light sample.
        const current = textScene();
        return current.length === light.length
            && current.every((entry, index) => entryMatches(entry, light[index], dark));
    }
    function test_every_text_theme_and_font(data) {
        if (data.page !== "report") {
            verifyTextThemeAndFont(data);
            return;
        }
        // Keep Contents and Export open together while sampling the preview.
        const autoCollapse = Preferences.autoCollapse;
        Preferences.autoCollapse = false;
        try {
            verifyTextThemeAndFont(data);
        } finally {
            Preferences.autoCollapse = autoCollapse;
        }
    }
    function verifyTextThemeAndFont(data) {
        open();
        tryVerify(() => Ui.preparingWorkflowTabs(appWindow).length === 0
                && Ui.find(Ui.windowRoot(appWindow), "statusBar.opening") === null,
            15000, "The project finishes building its pages before the steady palette is sampled");
        pane(data.page, data.tier);
        // Expand all groups so hidden default-collapsed text cannot evade the sweep.
        Review.descendants(Ui.page(appWindow)).forEach(item => {
            if (item.visible && item.objectName.startsWith("group.") && item.collapsed !== undefined)
                item.collapsed = false;
        });
        // Sidebar groups can cross the last pointer position while the layout
        // changes. Compare both themes with the pointer outside those groups.
        mouseMove(appWindow.contentItem, 1, 1);
        Style.Colors.theme = Style.Colors.LightTheme;
        tryCompare(Style.Colors, "themeForeground", "#1a1a1a", 2000, "ADR-0140: light primary ink reaches its declared value");
        // A theme change can recreate delegates while the expanded sidebar settles.
        // Wait for a stable light scene before pairing every renderer and its ink.
        let previous = "", light = [];
        try {
            tryVerify(() => {
                const current = textScene();
                const sample = JSON.stringify(current.map(entry => [entry.key, String(entry.item.color), entry.inline]));
                const stable = sample === previous;
                previous = sample;
                if (!stable || !current.length || !current.every(allowedLight))
                    return false;
                light = current.map(entry => ({key: entry.key, color: String(entry.item.color), inline: entry.inline}));
                for (const entry of current)
                    verify(fonts.includes(entry.item.font.family),
                           "Every native text renderer uses a bundled family: " + entry.item.font.family);
                return true;
            }, 4000, "Every rendered text colour converges to an approved light-theme token");
        } finally {
            const unexpected = textScene().filter(entry => !allowedLight(entry));
            if (unexpected.length)
                console.info("Unexpected light text ink: " + JSON.stringify(unexpected.slice(0, 30).map(entry => ({
                    text: entry.item.text.slice(0, 100), ink: String(entry.item.color), key: entry.key,
                    inline: entry.inline, unaccounted: entry.unaccounted,
                    kind: kind(entry.item), parent: kind(entry.item.parent)
                }))));
        }
        Style.Colors.theme = Style.Colors.DarkTheme;
        try {
            tryVerify(() => sceneMatches(light, true), 2000,
                      "Every native text renderer, including status bar, follows its dark token");
        } finally {
            const dark = textScene();
            const unmatched = dark.filter((entry, index) => !light[index] ||
                !entryMatches(entry, light[index], true));
            if (unmatched.length)
                console.info("Unmatched dark text renderers (" + light.length + " light, "
                    + dark.length + " dark): " + JSON.stringify(unmatched.slice(0, 8).map(entry => ({
                        key: entry.key, light: light.find(item => item.key === entry.key)?.color,
                        dark: String(entry.item.color), darkInline: entry.inline,
                        lightInline: light.find(item => item.key === entry.key)?.inline
                    }))));
        }
        if (Probe.writable(AppState, "platformColorScheme")) {
            Style.Colors.theme = Style.Colors.SystemTheme;
            AppState.platformColorScheme = Qt.ColorScheme.Light;
            tryVerify(() => sceneMatches(light, false),
                      3000, "note 1: every text item follows system light through the app seam");
            AppState.platformColorScheme = Qt.ColorScheme.Dark;
            tryVerify(() => sceneMatches(light, true),
                      3000, "note 1: every text item follows a live system dark transition");
        } else {
            fail("note 1: theme text sweep requires the app platform seam");
        }
        Style.Colors.theme = Style.Colors.LightTheme;
    }
    function test_full_width_append() {
        open(); pane("structure", "extras");
        const scattering = group("scattering_length");
        const append = Review.find(scattering, "scatteringLengths.append");
        verify(append !== null, "note 3: scattering-length append exists");
        fuzzyCompare(append.width, Style.Sizes.sideBarContentWidth, 1,
                     "note 3: append spans the full content width as in the original QML");
    }
    function test_full_width_cw_instrument() {
        open(); pane("experiment", "basic");
        const instrument = group("instrument");
        const fields = Review.descendants(instrument).filter(item =>
            item.visible && item.objectName.startsWith("instrument.") && typeof item.text === "string");
        verify(fields.length >= 2, "note 4: CW instrument exposes every available parameter field");
        const right = Math.max.apply(null, fields.map(item => item.mapToItem(instrument, item.width, 0).x));
        const left = Math.min.apply(null, fields.map(item => item.mapToItem(instrument, 0, 0).x));
        fuzzyCompare(right - left, Style.Sizes.sideBarContentWidth, 1,
                     "note 4: CW instrument fields fill the row for both two- and four-field dictionaries");
        compare(fields.length, Probe.rows(Session.project.currentExperiment.instrument).length,
                "note 4: all available CW parameters receive a field, including later  additions");
    }
    function test_text_tabs_selector_and_alignment_data() {
        return ["project", "structure", "experiment", "analysis", "report"].map(page => ({tag: page, page: page}));
    }
    function test_text_tabs_selector_and_alignment(data) {
        open(); pane(data.page, "text");
        let view;
        tryVerify(() => {
            const tab = Ui.control(Probe, appWindow, "sideBar.tab.text");
            if (!tab || !tab.checked)
                return false;
            view = Ui.control(Probe, appWindow, "text.view");
            return view !== null;
        }, 2000, "Each selected Text tab renders its block text after its pane opens");
        verify(Ui.control(Probe, appWindow, "sideBar.blocks") === null,
               "ADR-0017: the Text tab has no separate block selector");
        const selector = Ui.control(Probe, appWindow, "mainArea.blocks");
        if (["structure", "experiment", "analysis"].includes(data.page)) {
            verify(selector !== null, "ADR-0017: the shared selector remains in the main area when Text is open");
            const project = Session.project;
            const index = data.page === "structure" ? project.currentStructureIndex : project.currentExperimentIndex;
            compare(selector.currentIndex, index, "The shared selector shows the current project block");
            verify(selector.count > index && index >= 0 && selector.currentText.trim() !== "",
                   "The shared selector displays the name of a selected real block");
        } else {
            verify(selector === null, "ADR-0017: the singleton Project and Report pages need no block selector");
        }
        const show = Ui.control(Probe, appWindow, "text.show");
        verify(show !== null, "ADR-0017: the Show control is above the block text");
        const top = view.mapToItem(show, 0, 0);
        verify(top.y >= show.height, "The block text begins below the Text tab controls");
        verify(Math.abs(top.x) <= Style.Sizes.fontPixelSize * 2,
               "The block text starts at the same sidebar content edge as Show");
    }
    function test_atom_color_exception_does_not_admit_ordinary_text() {
        const ordinary = createTemporaryObject(textWitness, appWindow.contentItem,
                                              {text: "ordinary theme text", color: "#70d4ff"});
        verify(!allowedLight({item: ordinary, inline: []}), "idea 12: a fixed atom colour cannot bypass theme checks for ordinary text");
        ordinary.text = "\ue253";
        ordinary.font.family = "ED Icons Solid";
        ordinary.color = "#5ec2ed";
        verify(!allowedLight({item: ordinary, inline: []}),
               "The atom glyph alone cannot bypass the palette check outside the rendered Structure legend");
    }
    function test_bundled_fonts_data() { return test_every_text_theme_and_font_data(); }
    function test_bundled_fonts(data) {
        open(); pane(data.page, data.tier);
        const items = Review.textItems(Ui.windowRoot(appWindow));
        verify(items.length > 0, "note 17: bundled-font sweep observes native text");
        items.forEach(item => verify(fonts.includes(item.font.family),
            "note 17: each text font is bundled: " + item.font.family));
    }
    function test_observer_escapes() {
        const viewport = createTemporaryObject(paneWitness, appWindow.contentItem);
        const inactive = createTemporaryObject(groupWitness, viewport.contentItem, {x: -200});
        const active = createTemporaryObject(groupWitness, viewport.contentItem, {y: 240});
        compare(Review.findGroup(viewport, "group.peak"), active,
                "observer selection: a visible offscreen duplicate cannot replace the active below-fold group");
        compare(Ui.find(viewport, "group.peak"), null,
                "observer selection: discovery does not pretend a below-fold header is exposed for input");
        Ui.scrollIntoView(Ui.target(active));
        verify(viewport.contentY > 0,
               "observer selection: the active below-fold group scrolls its enclosing viewport");
        compare(Ui.find(viewport, "group.peak"), active,
                "observer selection: the discovered group becomes the actual exposed input target");
        active.x = 200; inactive.x = 0;
        compare(Review.findGroup(viewport, "group.peak"), inactive,
                "observer selection: switching the horizontal pane changes the selected duplicate");
        inactive.visible = false;
        compare(Review.findGroup(viewport, "group.peak"), null,
                "observer selection: an absent active group cannot fall back to an offscreen duplicate");
        active.x = 0; active.title = ""; active.collapsible = false; active.collapsed = false;
        compare(Review.findGroup(viewport, "group.peak"), active,
                "note 8: untitled fixed-open groups are discovered through active-pane content");
        const fields = createTemporaryObject(plainFields, appWindow.contentItem);
        const table = createTemporaryObject(tableWitness, appWindow.contentItem);
        verify(waitForRendering(appWindow.contentItem), "gate escapes: native controls render");
        compare(Review.tableProblem(table, 1), "", "gate escapes: a real populated table is admitted");
        verify(Review.tableProblem(fields, 1) !== "", "gate escapes: loop replaced by fields is rejected");
        Style.Colors.theme = Style.Colors.LightTheme;
        const witness = createTemporaryObject(textWitness, appWindow.contentItem);
        const light = String(witness.color);
        Style.Colors.theme = Style.Colors.DarkTheme;
        compare(Review.themeProblem(light, witness.color, textPairs), "", "gate escapes: bound native text pair is admitted");
        witness.color = light;
        verify(Review.themeProblem(light, witness.color, textPairs) !== "",
               "gate escapes: a native text item with hard-coded colour is rejected by the same observer");
        const rendered = item => textScene().find(entry => entry.item === item);
        const accepts = (item, lightInk, darkInk) => {
            item.color = lightInk;
            const first = rendered(item);
            const pinned = {key: first.key, inline: first.inline, color: lightInk};
            const validLight = allowedLight(first);
            item.color = darkInk;
            return validLight && entryMatches(rendered(item), pinned, true);
        };
        verify(accepts(witness, "#1a1a1a", "#f2f2f2"), "The ordinary label follows primary ink");
        verify(!accepts(witness, "#f2f2f2", "#1a1a1a"), "An ordinary label cannot take the inverted Fit ink");
        verify(!accepts(witness, "#bada55", "#bada55"), "An ordinary label cannot keep a wrong ink in both themes");
        const readOnly = createTemporaryObject(readOnlyWitness, appWindow.contentItem);
        verify(accepts(readOnly, "#555555", "#cccccc"), "A read-only field takes its own palette");
        verify(!accepts(readOnly, "#c4c4c4", "#5a5a5a"), "A read-only field cannot take disabled ink");
        witness.textFormat = Text.StyledText;
        witness.text = '<font color="#bada55">meas</font>';
        compare(rendered(witness).inline[0], "#bada55", "The observer records the actual inline colour");
        verify(!accepts(witness, "#1a1a1a", "#f2f2f2"), "Constant wrong inline ink fails on ordinary text");
        witness.text = '<font color="magenta">meas</font>';
        verify(!accepts(witness, "#1a1a1a", "#f2f2f2"), "A named inline colour cannot bypass the observer");
        witness.textFormat = Text.RichText;
        witness.text = '<span title="literal color: red" style="font-weight:bold; color:#bada55">meas</span>';
        compare(rendered(witness).inline, ["#bada55"], "Only the later CSS colour is recorded as ink");
        verify(!accepts(witness, "#1a1a1a", "#f2f2f2"), "A colour after another style property must still fail");
        witness.text = '<span style="font-weight:bold; background:#bada55">meas</span>';
        verify(!accepts(witness, "#1a1a1a", "#f2f2f2"), "An unaccounted inline background must fail");
        witness.objectName = "sideBar.note.invite";
        witness.text = 'Nothing here yet. What would you like this tab to hold? <a href="idea">Share your idea</a>';
        witness.color = "#858585";
        witness.linkColor = "#00a3e3";
        verify(allowedLight(rendered(witness)), "The invitation link takes its own light ink");
        witness.color = "#00a3e3";
        verify(!allowedLight(rendered(witness)), "Link ink cannot colour the surrounding invitation");
        witness.color = "#858585";
        witness.linkColor = "#bada55";
        verify(!allowedLight(rendered(witness)), "The exact invitation fragment cannot carry arbitrary ink");

        const figure = createTemporaryObject(printInkWitness, appWindow.contentItem);
        const axis = findChild(figure, "structure.toolbar.a").children[0];
        verify(accepts(axis, "#d32f2f", "#d32f2f"), "The report's a axis keeps its print red");
        verify(!accepts(axis, "#1a1a1a", "#1a1a1a"), "The report's a axis cannot use constant primary ink");
        verify(!accepts(axis, "#1565c0", "#1565c0"), "The report's a axis cannot use another axis's print ink");
        const title = findChild(figure, "chart.title.y");
        title.text = '<font color="#618ec8">meas</font>';
        verify(accepts(title, "#333333", "#333333"), "Measured print title keeps its series ink");
        title.text = '<font color="#bada55">meas</font>';
        verify(!accepts(title, "#333333", "#333333"), "Constant wrong inline ink fails in a report figure");
    }

    Component {
        id: printInkWitness
        Item {
            Item {
                objectName: "report.structure.0"
                Item {
                    objectName: "structure.toolbar.a"
                    Text { text: "a" }
                }
            }
            Item {
                objectName: "report.pattern.0"
                Text {
                    objectName: "chart.title.y"
                    textFormat: Text.StyledText
                }
            }
        }
    }

    // Exact roles from ADR-0140. The independent pairs live here, while the
    // renderer or its model determines which role it is allowed to use.
    readonly property var ink: ({
        primary: ["#1a1a1a", "#f2f2f2"],
        readOnly: ["#555555", "#cccccc"],
        title: ["#858585", "#8f8f8f"],
        secondary: ["#696969", "#b1b1b1"],
        disabled: ["#c4c4c4", "#5a5a5a"],
        fitted: ["#4a7a1c", "#c5e1a5"],
        inviteLink: ["#00a3e3", "#4ec1ef"], // WorkflowPage's invitation uses the accent on its link.
        alert: ["#b52a2a", "#ff9b9b"],
        fitButton: ["#f2f2f2", "#1a1a1a"],
        check: ["#ffffff", "#ffffff"],
        // FigureColors and ADR-0038. This project's first structure and
        // measured series occupy the orange and blue slots respectively.
        axisA: ["#d32f2f", "#ef5350"],
        axisB: ["#2e7d32", "#66bb6a"],
        axisC: ["#1565c0", "#42a5f5"],
        chartLabel: ["#333333", "#333333"],
        calculated: ["#db7a12", "#f5961a"],
        measured: ["#618ec8", "#6e92cb"]
    })
    readonly property var tagTones: ({
        // The families in the published tag vocabulary. Keyed by the displayed
        // tag identity below, independently of TagChip.ink.
        type: ["#0168a6", "#64b5f6"],
        structure: ["#ad1457", "#f48fb1"],
        workflow: ["#276b2b", "#81c784"],
        neutral: ["#424242", "#dedede"]
    })
    readonly property var tags: JSON.parse(Probe.readFile(ExampleRoots.liveApp("tags.json"))).tags

    function kind(item) {
        return item ? String(item).split("_QML")[0].split("(")[0] : "";
    }
    function owner(item, predicate) {
        for (let node = item; node; node = node.parent)
            if (predicate(node)) return node;
        return null;
    }
    function printPair(pair) {
        return [pair[0], pair[0]];
    }
    function figureAxisPair(item) {
        if (!/^[abc]$/.test(item.text) || !owner(item, node => node.objectName === "structure.toolbar." + item.text))
            return null;
        return {a: ink.axisA, b: ink.axisB, c: ink.axisC}[item.text];
    }
    function tagPair(item) {
        const chip = owner(item, node => kind(node) === "TagChip");
        if (!chip || chip.label !== item.text && !item.resolvedIcon)
            return null;
        if (/^×\d+$/.test(chip.label))
            return tagTones.workflow;
        for (const family of Object.values(tags))
            for (const tag of Object.values(family))
                if (tag.label === chip.label && tag.default === true) return tagTones[tag.tone];
        return null;
    }
    function fieldRole(item) {
        const type = kind(item);
        const parent = item.parent;
        if (type === "QQuickPlaceholderText")
            return parent?.unit === item.text || parent?.units === item.text
                || parent?.parameter?.units === item.text ? ink.secondary : ink.title;
        if (type === "Label" && parent && item.text !== "" &&
            item.text === (parent.shortPrettyName ?? parent.label ?? parent.title) &&
            /^(ParameterField|ParamTextField|ValueField|SelectorField|SearchableComboBox)$/.test(kind(parent)))
            return ink.title;
        if (/^(ParameterField|ParameterCell|DisplacementCell|ValueMark)$/.test(type)) {
            const field = type === "ValueMark" ? parent : item;
            if (!field.warned && (field.valueBadge?.constrained || field.readOnly || field.usable === false ||
                !field.enabled) && !field.item?.shared)
                return ink.readOnly;
            if (!field.warned && field.item?.free && field.canFit && !field.item.shared)
                return ink.fitted;
        }
        if (/^(linkedStructure\.weightFraction|data\.intensityMeasSu|parameters\.units)\.\d+$/.test(item.objectName))
            return ink.secondary;
        if (/^parameters\.su\.\d+$/.test(item.objectName)) {
            const row = owner(item, node => /^parameters\.row\.\d+$/.test(node.objectName));
            return row?.parameter?.suFlagged ? null : ink.secondary;
        }
        if (type === "DerivedCell" && (!item.active || !item.editable))
            return ink.readOnly;
        if (/^(TextInput|TextField|QQuickTextField|ValueField|TextCell|MeasuredCell)$/.test(type) &&
            !item.warned && (!item.enabled || item.readOnly || item.minored || item.greyed))
            return ink.readOnly;
        if (/^(CellLabel|NumberLabel)$/.test(type) && !item.currentRow && !item.titled &&
            (item.readOnlyRow || !item.enabled || /^parameters\.start\./.test(item.objectName) ||
             item.objectName === "" && Array.from(parent?.children ?? []).some(node => /^parameters\.value\.\d+$/.test(node.objectName))))
            return ink.readOnly;
        if (kind(parent) === "SelectorField" && !parent.writable &&
            (item.text === parent.displayText || item.text === "\uf0d7") && parent.options?.count > 0)
            return ink.readOnly;
        return null;
    }
    function rendererPairs(item) {
        const type = kind(item);
        const parent = item.parent;
        const atom = atomPair(item);
        const mark = kind(parent) === "ValueMark" ? fieldRole(parent) : null;
        const axis = figureAxisPair(item);
        const figure = inReportFigure(item);
        if (item.objectName === "structure.view.unavailable"
            && owner(item, node => kind(node) === "StructureView"))
            return [figure ? printPair(ink.secondary) : ink.secondary];
        if (atom || axis)
            return [figure ? printPair(atom ?? axis) : atom ?? axis];
        if (item.text === "\uf00c" && item.font.family === "Font Awesome 5 Free")
            return [ink.check]; // CheckIndicator.qml
        if (figure) {
            const pair = printRendererPair(item);
            return pair ? [printPair(pair)] : [];
        }
        const legacyAtom = legacyAtomPair(item);
        if (legacyAtom) return [legacyAtom];
        const chip = tagPair(item);
        if (chip) return [chip];
        if (type === "Label" && kind(parent) === "ChartToolButton" && !parent.active)
            return [ink.disabled];
        const fit = owner(item, node => node.objectName === "statusBar.fit.button");
        if (fit) return [fit.clickable ? ink.fitButton : ink.disabled];
        const status = owner(item, node => kind(node) === "StatusBarItem");
        if (status && item.text === status.keyText) return [ink.secondary];
        if (status?.objectName === "statusBar.experiments" && item.resolvedIcon) return [ink.title];
        if (owner(item, node => node.objectName === "statusBar.button.update")) return [ink.alert];
        const field = fieldRole(item);
        if (mark || field) return [mark ?? field];
        if (item.titled && !item.currentRow || type === "EmptyStateLabel" || type === "TabNote"
            || item.objectName === "sideBar.note.invite"
            || parent?.objectName === "parameters.freeHeader" && !parent.currentRow)
            return [ink.title];
        const line = owner(item, node => kind(node) === "IconLine");
        if (item.isIcon || item.font.family === "ED Icons Solid") {
            const structureIcon = owner(item, node =>
                /^(structures|linkedStructure|preferredOrientation)\.color\.\d+$/.test(node.objectName));
            const experiment = owner(item, node =>
                /^(project\.experiments|experiments\.row)\.\d+$/.test(node.objectName));
            // ParameterNames precedes the name with its datablock and category
            // icons. Element glyphs have their separate atom role above.
            const parameterName = owner(item, node => /^parameters\.name\.\d+$/.test(node.objectName));
            if (parameterName) {
                if (item.text === "\ue20b") return [ink.calculated];
                if (item.text === "\ue20c") return [ink.measured];
                return [ink.secondary, ...textPairs];
            }
            if (/^project\.structures\.\d+$/.test(line?.objectName ?? "") || structureIcon ||
                line?.objectName === "mainArea.blocks.line" && item.text === "\ue20b")
                return [ink.calculated];
            if (item.text === "\ue20c" && experiment)
                return [Math.max(experiment.datasetCount, experiment.bankCount) > 1 ? ink.title : ink.measured];
            if (line?.objectName === "mainArea.blocks.line" && item.text === "\ue20c") {
                const selector = owner(line, node => node.objectName === "mainArea.blocks");
                const counts = ["datasetCount", "bankCount"].map(role => Number(selector?.blocks?.text(selector.blockIndex, role)));
                return [Math.max(...counts) > 1 ? ink.title : ink.measured];
            }
        }
        // Roles shared by renderers with both a value and a note or title.
        // Match their named owner, plus the non-colour data identifying the role.
        if (line?.objectName === "mainArea.blocks.line" && /^\d+$/.test(item.text))
            return [ink.secondary];
        const pairs = textPairs.slice();
        if (type === "Label" && [
            "Several Crystal rows match. Choose the parent you want to analyse.",
            "Choose the Crystal parent to analyse this structure's propagation vectors.",
            "Find magnetic space groups of the crystal for the selected propagation vectors.",
            "Load the matching Crystal parent to analyse this magnetic structure."
        ].includes(item.text) && owner(item, node => node.objectName === "group.magnetic_analysis"))
            return [ink.secondary];
        if (owner(item, node => /^recentProjects\.status\.\d+$/.test(node.objectName)))
            pairs.push(ink.fitted);
        const disabledControl = node => !node.enabled && (typeof node.pressed === "boolean" &&
            typeof node.clicked === "function" ||
            /^(ToolbarComboBox|ColourMapComboBox|NumberBox|SearchableComboBox)$/.test(kind(node)));
        if (owner(item, disabledControl) ||
            !item.enabled && owner(item, node => kind(node) === "DescriptionRow") ||
            owner(item, node => /^(mainArea\.(?:(project|report)\.)?tab\.|(?:mainArea\.blocks|evolution\.parameters)\.(up|down)$)/
                .test(node.objectName) && !node.enabled))
            pairs.push(ink.disabled);
        return pairs;
    }
    function printRendererPair(item) {
        if (/^chart\.title\.[xy]$/.test(item.objectName) ||
            owner(item, node => /^chart\.view\.(main|residual|bragg)$/.test(node.objectName)))
            return ink.chartLabel;
        const legend = owner(item, node => node.objectName === "chart.legend.entry");
        return legend?.mark === "atom" && item.text === legend.label ? ink.primary : null;
    }
    function inlinePairs(item) {
        const parent = item.parent;
        if (kind(parent) === "SelectorField" && parent.showsResolved && item.text === parent.displayText)
            return [ink.secondary];
        if (item.objectName === "chart.title.y" && />meas<\/font>/.test(item.text))
            return [inReportFigure(item) ? printPair(ink.measured) : ink.measured];
        if (item.objectName === "sideBar.note.invite" && /<a href="idea">Share your idea<\/a>/.test(item.text))
            return [ink.inviteLink];
        return [];
    }
}
