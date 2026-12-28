import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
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
    ].concat(viewTextPairs)
    readonly property var fonts: [
        "Edi Sans", "Edi Mono", "Edi Sans Light", "Edi Sans ExtraLight", "Baloo 2", "Encode Sans",
        "Font Awesome 5 Free", "Font Awesome 5 Free Solid", "ED Stock Icons",
        "ED Icons Solid", "ED Icons Light", "ED Icons Technical"
    ]
    Component { id: application; Main {} }
    Component { id: textWitness; Text { text: "theme witness"; color: Style.Colors.themeForeground } }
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
        const tab = Ui.control(Probe, appWindow, "sideBar.tab." + tier);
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
        const basic = group("peak");
        verify(Review.find(basic, "peak_profile.cutoff_widths") === null,
               "note 5: Basic peak does not display cutoff_fwhm");
        pane("experiment", "extras");
        const extra = group("peak");
        const cutoff = Review.find(extra, "peak_profile.cutoff_widths");
        verify(cutoff !== null && !cutoff.readOnly, "note 5: Extras peak exposes editable cutoff_fwhm");
    }
    function test_analysis_groups_fixed_and_untitled_data() {
        return [{tag: "parameters", group: "parameters"}, {tag: "fitting", group: "fitting"}];
    }
    function test_analysis_groups_fixed_and_untitled(data) {
        open(); pane("analysis", "basic");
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
        // Producer include/crysta/fit.hpp kDefaultChiSquareTolerance; no value in this fixture.
        compare(Number(field.text), 1e-6, "note 10: absent override uses independent crysta default 1e-6");
    }
    function test_explicit_tolerance_override() {
        open("docs/user/cli/pd-neut-tof_si-sepd_start-2/project");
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
    function test_loop_tables_data() {
        // Parsed file data, never Session.*.categories. Include every project/block loop.
        return JSON.parse(Probe.readFile("tests/fixtures/e04_t2/loops.json")).loops;
    }
    function test_loop_tables(data) {
        open(data.project);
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
        } else if (["structure", "experiment"].includes(data.page)) {
            const model = Session.project[data.page === "structure" ? "structures" : "experiments"];
            const index = Probe.rows(model).findIndex(row => row.name === data.block);
            verify(index >= 0, "gate 3: fixture block is selectable by its file identity");
            Session.project[data.page === "structure" ? "currentStructureIndex" : "currentExperimentIndex"] = index;
        }
        const tiers = groupedWish && ["data", "refln"].includes(data.category) ? ["info"] : ["basic", "extras"];
        let box = null;
        for (const tier of tiers) {
            pane(data.page, tier);
            if (Ui.groupNames(Ui.page(appWindow)).includes(data.category)) {
                box = group(data.category); break;
            }
        }
        verify(box !== null, "gate 3: the fixture loop appears in " + tiers.join(" or ") + ": " + data.category);
        if (groupedWish)
            tryVerify(() => Review.tableProblem(box, data.rows) === "", 5000,
                      "The selected WISH bank finishes displaying the authored loop");
        compare(Review.tableProblem(box, data.rows), "", "gate 3: loop renders as a populated table: " + data.tag);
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
    function fixedAtomColor(item) {
        // Independent EasyDiffractionBeta v0.9.9 easyDiffractionApp/Logic/Tables.py.
        // Only the four elements declared by editable-project/structures/lbco.edi.
        const elements = {"La": "#70d4ff", "Ba": "#00c900", "Co": "#f090a0", "O": "#ff0d0d"};
        const color = String(item.color).toLowerCase();
        if (item.font.family === "Font Awesome 5 Free" && item.text === "atom")
            return Object.values(elements).includes(color) ? color : "";
        return elements[item.text] === color ? color : "";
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
    function allowedLight(item) {
        const atom = atomPair(item);
        if (atom) return String(item.color) === atom[0];
        if (inReportFigure(item) && String(item.color) === "#333333") return true;
        if (fixedAtomColor(item) !== "") return true;
        return (item.text === "\uf00c" && item.font.family === "Font Awesome 5 Free" && String(item.color) === "#ffffff") ||
            textPairs.some(pair => String(item.color) === pair[0]);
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
        // ReportPreview renders these named figures in the print palette in either theme.
        if (inReportFigure(item))
            return String(item.color) === light && allowedLight(item);
        const atom = atomPair(item);
        if (atom) return light === atom[0] && String(item.color) === atom[1];
        if (fixedAtomColor(item) !== "") return fixedAtomColor(item) === light;
        // Upstream CheckIndicator.qml: the check glyph is white in both palettes.
        return (item.text === "\uf00c" && item.font.family === "Font Awesome 5 Free" &&
                String(item.color) === "#ffffff" && light === "#ffffff") ||
            Review.themeProblem(light, item.color, textPairs) === "";
    }
    function rendererPath(item, root) {
        const path = [];
        for (let node = item; node && node !== root; node = node.parent) {
            path.push(node.objectName || (typeof node.index === "number" && node.index >= 0 ? node.index
                : Array.from(node.parent.children).indexOf(node)));
        }
        return path.reverse();
    }
    function textScene() {
        const root = Ui.windowRoot(appWindow);
        return Review.textItems(root).map(item => {
            const inline = [];
            // Styled chart legends and rich selector labels encode some ink in markup.
            // Compare those pigments independently and retain the rest of the text verbatim.
            const text = [Text.StyledText, Text.RichText, Text.AutoText].includes(item.textFormat)
                ? item.text.replace(/(<font color="|<span style="color:\s*)(#[\da-f]{6})(?=[";])/gi,
                    (_, prefix, ink) => {
                        inline.push(ink.toLowerCase());
                        return prefix;
                    })
                : item.text;
            return {item, inline, key: JSON.stringify([text, item.font.family, item.font.pixelSize,
                item.font.bold, item.font.styleName, rendererPath(item, root)])};
        }).sort((a, b) => a.key.localeCompare(b.key));
    }
    function entryMatches(entry, pinned, dark) {
        return entry.key === pinned.key && entry.inline.length === pinned.inline.length
            && entry.inline.every((ink, index) => ink === pinned.inline[index]
                || dark && !inReportFigure(entry.item)
                    && Review.themeProblem(pinned.inline[index], ink, textPairs) === "")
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
                if (!stable || !current.length || !current.every(entry => allowedLight(entry.item)))
                    return false;
                light = current.map(entry => ({key: entry.key, color: String(entry.item.color), inline: entry.inline}));
                for (const entry of current)
                    verify(fonts.includes(entry.item.font.family),
                           "Every native text renderer uses a bundled family: " + entry.item.font.family);
                return true;
            }, 4000, "Every rendered text colour converges to an approved light-theme token");
        } finally {
            const unexpected = textScene().map(entry => entry.item).filter(item => !allowedLight(item));
            if (unexpected.length)
                console.info("Unexpected light text ink: " + unexpected.map(item =>
                    item.text.slice(0, 30) + "=" + item.color).join(", "));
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
        const view = Ui.control(Probe, appWindow, "text.view");
        verify(view !== null, "note 12: each Text tab renders its block text");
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
        verify(!allowedLight(ordinary), "idea 12: a fixed atom colour cannot bypass theme checks for ordinary text");
        ordinary.text = "\ue253";
        ordinary.font.family = "ED Icons Solid";
        ordinary.color = "#5ec2ed";
        verify(!allowedLight(ordinary),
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
        witness.textFormat = Text.StyledText;
        witness.text = '<font color="#618ec8">meas</font>';
        const rendered = () => textScene().find(entry => entry.item === witness);
        const first = rendered();
        verify(first !== undefined, "The rendered markup control reaches the palette observer");
        compare(first.inline[0], "#618ec8", "The observer records the actual inline colour");
        const pinned = {key: first.key, inline: first.inline, color: light};
        witness.color = "#f2f2f2";
        witness.text = '<font color="#6e92cb">meas</font>';
        verify(entryMatches(rendered(), pinned, true), "The matching dark markup colour is accepted");
        witness.text = '<font color="#bada55">meas</font>';
        verify(!entryMatches(rendered(), pinned, true), "An unrelated inline colour still fails");
    }
    readonly property var viewTextPairs: [
        // ADR-0140 sidebar roles and aliases.
        ["#555555", "#cccccc"], ["#858585", "#8f8f8f"], ["#696969", "#b1b1b1"],
        ["#c4c4c4", "#5a5a5a"], ["#4a7a1c", "#c5e1a5"], ["#0073ad", "#4ec1ef"],
        ["#b52a2a", "#ff9b9b"],
        // Tag tones, Main figure slots, crystallographic axes, and the inverted Fit button.
        ["#0168a6", "#64b5f6"], ["#ad1457", "#f48fb1"], ["#276b2b", "#81c784"],
        ["#424242", "#dedede"], ["#618ec8", "#6e92cb"], ["#db7a12", "#f5961a"],
        ["#d32f2f", "#ef5350"], ["#2e7d32", "#66bb6a"], ["#1565c0", "#42a5f5"],
        ["#f2f2f2", "#1a1a1a"],
        // Syntax colours of the Text view, declared in AppColors.qml.
        ["#b3540b", "#f2a65a"], ["#1c5db8", "#79aef2"], ["#2b7a30", "#82c886"],
        ["#6e6e6e", "#a6a6a6"]
    ]
}
