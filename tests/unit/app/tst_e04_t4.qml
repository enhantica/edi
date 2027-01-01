import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtTest
import "ExampleProjects.js" as Examples
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "UiInteraction.js" as Ui
import "E04Review.js" as Review
import "RenderedTable.js" as Render
import "MeasuredLoad.js" as MeasuredLoad

// Oracle: development hub 's owner quotations and FINAL feedback, not screenshots
// or values extracted from the implementation. Synthetic .edi axes are in
// tests/fixtures/e04_t4/generate.py. Every test creates a fresh window/session.
TestCase {
    id: test
    name: "E04T4FinalIdeas"
    when: windowShown
    property var appWindow
    property string originalTextMode
    Component {
        id: application
        Main {}
    }

    function init() {
        failOnWarning(/.*/);
        originalTextMode = Preferences.textShow;
        Session.closeProject();
        appWindow = application.createObject(null);
        verify(appWindow !== null, " gate 1: run the production application");
        verify(waitForRendering(appWindow.contentItem), " gate 1: render before inspection");
        Ui.click(test, Probe, appWindow, "appBar.tab.home");
        tryVerify(() => Ui.control(Probe, appWindow, "home.about") !== null, 2000, " gate 1: each fresh window reaches Home before its independent case");
    }
    function cleanup() {
        Preferences.textShow = originalTextMode;
        Session.closeProject();
        verify(waitForRendering(appWindow.contentItem), " gate 1: settle before destroying the window");
        appWindow.destroy();
    }
    function open(caseName) {
        Session.openProject(Qt.resolvedUrl("../../fixtures/e04_t4/" + (caseName || "uniform")));
        verify(Session.hasProject, " gate 1: independent synthetic project opens: " + Session.lastError);
    }
    function pane(page, tier) {
        if (!Ui.control(Probe, appWindow, "appBar.tab." + page).checked)
            Ui.click(test, Probe, appWindow, "appBar.tab." + page);
        tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem, 0, 0).x) < 1, 2000, " gate 1: selected page reaches the viewport");
        const tab = Ui.control(Probe, appWindow, "sideBar.tab." + tier);
        verify(tab !== null && tab.enabled, "The sidebar witness reaches its requested enabled tab");
        if (!tab.checked)
            Ui.click(test, Probe, appWindow, "sideBar.tab." + tier);
        tryCompare(tab, "checked", true, 2000, "The requested sidebar tab is actually selected before observing groups");
        verify(waitForPolish(appWindow, 2000), " gate 1: sidebar layout settles");
        const tabCount = Review.descendants(Ui.page(appWindow)).filter(item => item.objectName.startsWith("sideBar.tab.")).length;
        const views = Review.descendants(Ui.page(appWindow)).filter(item => item.visible && item.interactive === false && item.count === tabCount && item.currentItem && item.currentItem.sourceComponent !== undefined && item.contentItem && item.contentItem.currentItem === item.currentItem);
        compare(views.length, 1, "The sidebar witness finds one actual view matching its real tab inventory");
        const index = tab.TabBar.index;
        verify(index >= 0 && index < tabCount, "The requested sidebar tab has its actual toolkit position in the full tab inventory");
        tryCompare(views[0], "currentIndex", index, 2000, "The sidebar view displays the requested tab rather than the previous one");
        tryVerify(() => Math.abs(views[0].currentItem.mapToItem(views[0], 0, 0).x) < 0.1, 2000, "The requested sidebar pane reaches its viewport before group observations");
    }
    function group(name) {
        const found = Review.findGroup(Ui.page(appWindow), "group." + name);
        verify(found !== null, " gate 1: category is present: " + name);
        Ui.scrollIntoView(Ui.target(found));
        Ui.expandGroup(test, Probe, appWindow, "group." + name);
        return found;
    }
    function named(root, name) {
        const found = Review.find(root, name);
        verify(found !== null, " gate 1: required visible item: " + name);
        return found;
    }
    function closeEnough(actual, expected, message) {
        verify(Math.abs(actual - expected) < 1, " layout: " + message);
    }

    function test_about_description_and_documentation() {
        compare(ApplicationInfo.docsUrl, "https://easydiffraction.org/", "Documentation points to the EasyDiffraction site");
        Ui.click(test, Probe, appWindow, "home.about");
        const description = findChild(appWindow, "about.description");
        verify(description !== null, "idea 1: About exposes its description");
        compare(description.text, "EasyDiffraction is a software for calculating diffraction patterns based on structural models and refining their parameters against experimental data.", "idea 1: owner-supplied About description is preserved");
        verify(description.lineCount >= 2 && description.lineCount <= 3, "idea 1: description occupies two or three lines");
        compare(description.horizontalAlignment, Text.AlignHCenter, "idea 1: wrapped description is centered");
    }
    function test_home_about_logo_and_version_composition() {
        const home = Review.descendants(appWindow.contentItem).find(item => item.visible && item.markDiameter !== undefined);
        verify(home !== undefined, "idea 2: Home displays the logo lockup");
        const homeDiameter = home.markDiameter;
        const homeVersion = findChild(appWindow, "home.version");
        verify(homeVersion !== null, "ideas 2/3 final feedback: Home has an independent version line");
        closeEnough(home.x + home.width / 2, homeVersion.x + homeVersion.width / 2, "Home logo and version have the same horizontal center");
        verify(homeVersion.y >= home.y + home.height, "idea 3: Home version is below the logo");
        Ui.click(test, Probe, appWindow, "home.about");
        const version = findChild(appWindow, "about.version");
        verify(version !== null, "idea 3: About version is a separate line");
        const logo = Review.descendants(version.parent).find(item => item.markDiameter !== undefined);
        verify(logo !== undefined, "idea 2: About displays its logo");
        compare(logo.markDiameter, homeDiameter, "idea 2: Home and About logo sizes agree");
        closeEnough(logo.x + logo.width / 2, version.x + version.width / 2, "About logo and version have the same horizontal center");
        verify(version.y >= logo.y + logo.height, "idea 3: About version is below the logo");
    }
    function test_main_tabs_and_project_block_names() {
        open();
        const expected = [["project", "mainArea.project.tab.description", "Project", "ed:project"], ["structure", "mainArea.tab.structure", "Structure", "ed:structure"], ["experiment", "mainArea.tab.pattern", "Pattern", "ed:pattern"]];
        expected.forEach(row => {
            pane(row[0], "basic");
            const tab = named(Ui.page(appWindow), row[1]);
            compare(tab.text, row[2], "The main tab names the view");
            compare(tab.fontIcon, row[3], "idea 23: main tab includes its datablock icon");
        });
        pane("project", "basic");
        const location = named(Ui.page(appWindow), "project.location");
        verify(SettingsProof.sameExistingPath(location.text, SettingsProof.localPath(Qt.resolvedUrl("../../fixtures/e04_t4/uniform"))), "idea 21: project Location always displays the opened directory");
        ["structures", "experiments"].forEach(kind => {
            const name = "project." + kind;
            const list = Ui.find(Ui.page(appWindow), name, true);
            verify(list !== null, "Project provides the " + kind + " inventory");
            Ui.scrollIntoView(list);
            const label = kind === "structures" ? "Structures (1)" : "Experiments (1)";
            tryVerify(() => Ui.text(list.parent.parent).split("\n").includes(label), 2000, "The visible list is labelled " + label);
            const line = named(list, name + ".0");
            compare(line.segments[1].text, kind === "structures" ? "lbco" : "hrpt", "The visible list shows its authored datablock name");
        });
    }
    function test_selector_is_shared_across_all_tabs() {
        open("irregular");
        ["structure", "experiment"].forEach(page => {
            let selector = null;
            ["basic", "extras", "text"].forEach(tier => {
                pane(page, tier);
                const current = named(Ui.page(appWindow), "mainArea.blocks");
                verify(Ui.exposed(current), "The main-area selector is visible from every sidebar tab");
                if (selector !== null)
                    compare(current, selector, "idea 9: one selector serves all sidebar tabs");
                selector = current;
                if (page === "experiment") {
                    Session.project.currentExperimentIndex = 1;
                    tryCompare(current, "blockIndex", 1, 2000, "idea 9: selecting a non-first experiment stays synchronized");
                    compare(current.currentText, "second", "idea 9: selector displays the selected block name");
                }
            });
        });
    }
    function test_folded_defaults_and_last_visible_border() {
        open();
        ["structure", "experiment", "analysis"].forEach(page => {
            ["basic", "extras"].forEach(tier => {
                pane(page, tier);
                const groups = Review.descendants(Ui.page(appWindow)).filter(item => item.visible && item.objectName.startsWith("group.") && Ui.inPane(Ui.target(item)));
                // Folded groups with little room stand beside each other in one row, read from left to right.
                const drawnOrder = (a, b) => {
                    const first = a.mapToItem(appWindow.contentItem, 0, 0), second = b.mapToItem(appWindow.contentItem, 0, 0);
                    return Math.abs(first.y - second.y) > 1 ? first.y - second.y : first.x - second.x;
                };
                verify(groups.length > 0, "ideas 10/11: active pane has observable groups");
                for (const parent of new Set(groups.map(item => item.parent))) {
                    const siblings = groups.filter(item => item.parent === parent).sort(drawnOrder);
                    siblings.filter(item => item.collapsible).forEach(item => compare(item.collapsed, tier !== "basic" || item !== siblings[0], "Only the first Main group starts unfolded; all other foldable groups start closed"));
                    compare(siblings[siblings.length - 1].last, true, "The last shown group in each actual sidebar column suppresses its bottom border");
                    siblings.slice(0, -1).filter(item => item.collapsible).forEach(item => compare(item.last, false, "Preceding foldable groups in the same shown sidebar column retain their separators"));
                }
            });
        });
    }
    function test_everything_text_fills_the_sidebar() {
        open();
        Preferences.textShow = "everything";
        ["project", "structure", "experiment", "analysis", "report"].forEach(page => {
            pane(page, "text");
            const text = named(Ui.page(appWindow), "text.view");
            verify(text.readOnly, "idea 5: .edi text remains read-only");
            const viewport = text.tutorialContent;
            const frame = text.tutorialFrame;
            const workflow = Ui.page(appWindow);
            const show = named(workflow, "text.show");
            const textPane = named(workflow, "sideBar.content.text");
            verify(viewport.clip && viewport.height > 0, "The text scrolls inside its available clipped viewport");
            verify(viewport.mapToItem(frame, 0, 0).y >= show.mapToItem(frame, 0, show.height).y,
                   "The scrollable text starts below the visible Show control");
            verify(Review.find(workflow, "sideBar.continue") === null, "The workflow leaves the retired Continue strip free");
            const bottom = viewport.mapToItem(textPane, 0, viewport.height).y;
            closeEnough(bottom, textPane.height - Style.Sizes.fontPixelSize,
                        page + " text fills the sidebar to its standard bottom margin");
        });
    }
    function test_create_and_estimate_actions_and_disabled_url() {
        open();
        const project = Session.project;
        tryCompare(project, "calculating", false, 10000);
        [["structure", "structures"], ["experiment", "experiments"]].forEach(row => {
            pane(row[0], "basic");
            const name = row[1] + ".create";
            const item = named(group(row[1]), name);
            verify(item.enabled && item.text.startsWith("Create") && item.width > 0,
                   "The visible Create action is available for " + row[1]);
            Ui.click(test, Probe, appWindow, name);
            const dialog = findChild(appWindow, name + "Dialog");
            verify(dialog !== null, "Create opens the corresponding dialog");
            tryCompare(dialog, "opened", true, 2000);
            dialog.close();
            tryCompare(dialog, "visible", false, 2000);
        });
        const estimate = named(group("background"), "background.estimate");
        verify(estimate.enabled && estimate.width > 0, "Manual background points can be estimated from the measured data");
        compare(estimate.text, "Estimate", "The action uses the visible Estimate label");
        pane("project", "basic");
        Ui.expandGroup(test, Probe, appWindow, "group.getStarted");
        Ui.click(test, Probe, appWindow, "project.load");
        const url = named(Ui.windowRoot(appWindow), "project.load.url");
        compare(url.enabled, false, "idea 27: URL loading placeholder is disabled");
        verify(url.text.indexOf("URL") >= 0, "idea 27: URL loading placeholder is named");
        keyClick(Qt.Key_Escape);
    }
    function test_experiment_type_three_by_two_layout() {
        open();
        pane("experiment", "basic");
        Ui.expandGroup(test, Probe, appWindow, "group.experiments");
        const dialog = Ui.openExperimentType(test, Probe, appWindow);
        const box = dialog.contentItem;
        const fields = ["sampleForm", "beamMode", "radiationProbe", "scatteringType"].map(name => Ui.experimentTypeField(test, dialog, name));
        const positions = fields.map(item => item.mapToItem(box, 0, 0));
        closeEnough(positions[0].y, positions[1].y, "sample and beam share the first row");
        closeEnough(positions[1].y, positions[2].y, "beam and probe share the first row");
        verify(positions[0].x < positions[1].x && positions[1].x < positions[2].x, "idea 14: experiment type has three columns");
        closeEnough(positions[3].x, positions[0].x, "scattering starts the second row");
        verify(positions[3].y > positions[0].y, "idea 14: fourth selector occupies the second row");
    }
    function test_measured_data_and_increment_summary() {
        [["uniform", "0.125"], ["irregular", "0.125–0.375"]].forEach(row => {
            Session.closeProject();
            open(row[0]);
            pane("experiment", "info");
            const box = group("data");
            compare(box.title, "Measured data (4)", "idea 15: measured points group is named and counted");
            const field = named(box, "range.step");
            compare(field.text, row[1], "idea 16: independently defined nontrivial axis steps determine inc");
            const table = named(box, "data.list");
            compare(table.count, 4, "idea 15: measured data group includes the .edi points table");
        });
    }

    function test_measured_cwl_points_keep_the_authored_digits() {
        checkMeasuredPointDigits({
            source: "tests/fixtures/loop_parameter_ids/line-segment", file: "bank.edi",
            rows: ["40 5.0484848484848488 1", "44 5.1087878787878793 1"],
            positions: ["40.123400", "40.123401"]
        });
        checkImportedPositions(false);
    }

    function test_measured_tof_points_keep_the_authored_digits() {
        checkMeasuredPointDigits({
            source: ExampleRoots.fixed("pd-neut-tof_si-sepd/project"), file: "sepd.edi",
            rows: ["2000. 213.8 3.3", "2005. 213.8 3.3"],
            positions: ["2000.123400", "2000.123401"]
        });
        checkImportedPositions(true);
    }

    function checkImportedPositions(gsas) {
        // ADR-0136: the Mantid RALF/FXYE witness already writes bin centres in microseconds.
        // The plain XYE fixture below independently prescribes the tokens for both reader and writer.
        Session.closeProject();
        appWindow.width = 1280;
        const source = gsas ? ExampleRoots.fixed("pd-neut-tof_si-sepd/project") :
                              "tests/fixtures/loop_parameter_ids/line-segment";
        const folder = SettingsProof.copyProject(Probe.repoUrl(source));
        verify(Session.openProject(folder), "The private project supplies the appropriate beam mode");
        const project = Session.project;
        let file = Probe.repoUrl("tests/fixtures/instrument_banks/series_per_us/1001-1.gss");
        const expected = gsas ? ["20000.00000", "20020.00000", "20040.02000"] :
                                ["40.123400", "44.123400", "48.123400"];
        if (!gsas) {
            verify(SettingsProof.write(folder, "authored.xye",
                expected.map((position, index) => position + " " + (21 + index) + " 1").join("\n") + "\n"),
                   "The standalone plain file independently authors trailing zeros");
            file = SettingsProof.childUrl(folder, "authored.xye");
        }
        tryCompare(project, "calculating", false, 10000, "The original experiment settles before loading");
        MeasuredLoad.run(this, appWindow, project, () => {
            const experiment = project.currentExperiment;
            project.askReplacing(experiment, () => {
                verify(project.loadDataInto(experiment, file),
                       "The confirmed measured-file request starts: " + project.lastError);
            });
            const question = Ui.experimentDialog(this, appWindow, "datasets.replaceData");
            question.accept();
            tryVerify(() => !question || !question.visible, 3000,
                      "The accepted replacement question closes before data options open");
        });
        checkVisiblePositions(expected);
        if (!gsas) {
            const saved = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "plain-export");
            verify(Session.saveAs(saved), "Save As accepts the project with copied plain measurements");
            tryVerify(() => {
                const record = SettingsProof.fileObservation(saved, "experiments/bank.edi");
                return record.exists && expected.every(position => record.text.split(/\s+/).includes(position));
            }, 10000, "The saved inline measured loop keeps every authored position token");
            Session.closeProject();
            verify(Session.openProject(saved), "The real reader reopens the saved plain data project");
            checkVisiblePositions(expected);
        }
    }

    function checkVisiblePositions(expected) {
        pane("experiment", "info");
        const table = named(group("data"), "data.list");
        table.positionViewAtBeginning();
        table.forceLayout();
        for (const [index, position] of expected.entries()) {
            let cell;
            tryVerify(() => {
                cell = Render.cells(table.itemAtIndex(index))[1];
                return !!cell && Ui.rendered(cell);
            }, 5000, "The imported observation has a real visible position delegate");
            compare(cell.text, position, "Review 9 F3: a source-defined centre retains the file spelling");
        }
    }

    function numericToken(text) {
        return text.replace(/[\s\u202f]/g, "").replace(/−/g, "-");
    }

    function checkMeasuredPointDigits(data) {
        // The 04:31 owner decision keeps the position's written token and uses six significant digits for I and s.u.
        const full = ["1234.56789", "0.123456789"];
        const shown = ["1234.57", "0.123457"];
        const directory = SettingsProof.copyProject(Probe.repoUrl(data.source));
        const file = "experiments/" + data.file;
        const saved = SettingsProof.fileObservation(directory, file);
        let edited = saved.text;
        for (const [index, original] of data.rows.entries()) {
            const row = "\n" + original + "\n";
            verify(saved.exists && edited.includes(row), "The private fixture contains each authored source row");
            const values = index === 0 ? full : ["0", "1"];
            edited = edited.replace(row, "\n" + data.positions[index] + " " + values.join(" ") + "\n");
        }
        verify(SettingsProof.write(directory, file, edited), "The fixture stores adjoining positions and independent values");
        verify(Session.openProject(directory), "The edited measured project opens");
        tryCompare(Session.project, "calculating", false, 10000, "The real pattern settles before reading the table");
        appWindow.width = 1280;
        pane("experiment", "info");
        const table = named(group("data"), "data.list");
        try {
            for (const width of [1280, 360]) {
                appWindow.width = width;
                tryCompare(appWindow, "width", width, 5000, "The owner decision covers both requested viewport widths");
                tryCompare(appWindow.contentItem, "width", width, 5000, "The window's content takes the requested width");
                // A window with room for one side shows the chart until its button brings the sidebar (ADR-0103).
                tryVerify(() => AppSizes.appWidth === width && !AppState.sideMoving && !Ui.moving(appWindow.contentItem), 3000,
                          "The page has the width of the window and stands");
                if (AppSizes.oneSide && !AppState.sideShown)
                    Ui.click(test, Probe, appWindow, "appBar.button.sideBar");
                tryVerify(() => !AppState.sideMoving && Ui.exposed(Ui.control(Probe, appWindow, "sideBar.tab.info")), 3000,
                          "The sidebar stands in the window");
                verify(waitForPolish(appWindow), "The measured table reflows at the selected width");
                table.positionViewAtBeginning();
                table.forceLayout();
                for (const [index, position] of data.positions.entries()) {
                    let cells;
                    tryVerify(() => (cells = Render.cells(table.itemAtIndex(index))).length >= 4, 5000,
                              "The actual measured row lays out position, intensity and uncertainty");
                    compare(cells[1].text, position, "The coordinate keeps the file's digits including trailing zeros");
                    const expectedValues = index === 0 ? shown : ["0", "1"];
                    for (const [offset, expected] of expectedValues.entries())
                        compare(numericToken(cells[offset + 2].text), expected,
                                "The measured value keeps its six-significant-digit token, including exact zero and one");
                    for (const cell of cells.slice(1, 4)) {
                        Ui.scrollIntoView(cell);
                        tryVerify(() => Ui.rendered(cell), 2000, "The measured token is visible in the sidebar: " + cell.text);
                        // The columns take their widths once the rows are measured, a moment after the page opens.
                        const room = () => cell.width - cell.leftPadding - cell.rightPadding;
                        tryVerify(() => Number.isFinite(cell.contentWidth) && cell.contentWidth <= room() + 1 &&
                               cell.truncated !== true, 2000,
                               "The complete measured token fits its column: " + cell.text +
                               " needs " + cell.contentWidth + " px in " + room() + " px");
                    }
                    for (const [left, right] of [[cells[1], cells[2]], [cells[2], cells[3]]]) {
                        tryVerify(() => left.mapToItem(table, left.width, 0).x <= right.mapToItem(table, 0, 0).x + 1, 2000,
                                  "Neighbouring measured columns do not overlap at the tested width");
                    }
                    const completeValues = index === 0 ? full : ["0", "1"];
                    for (const [offset, expected] of completeValues.entries())
                        checkFullMeasuredValue(cells[offset + 2], expected);
                }
            }
        } finally {
            appWindow.width = 1280;  // the next window opens at the width this one had
        }
        const target = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "exact-positions");
        verify(Session.saveAs(target), "Save As writes the authored inline measured bank");
        tryVerify(() => {
            const saved = SettingsProof.fileObservation(target, file);
            return saved.exists && data.positions.every(value => saved.text.split(/\s+/).includes(value));
        }, 10000, "Both adjoining position spellings reach the saved measured loop");
        Session.closeProject();
        verify(Session.openProject(target), "The normal reader reopens the saved position tokens");
        appWindow.width = 1280;
        checkVisiblePositions(data.positions);
    }

    function checkFullMeasuredValue(cell, expected) {
        const point = Ui.clickPoint(cell);
        verify(point, "The measured value that fits its column exposes a pointer target");
        const screen = cell.mapToItem(appWindow.contentItem, point.x, point.y);
        verify(cell.clickOpensMenu, "The measured cell offers the menu that shows the complete value");
        verify(!cell.popupOpen, "The measured value's menu starts closed");
        mouseClick(appWindow.contentItem, screen.x, screen.y);
        tryCompare(cell, "popupOpen", true, 2000, "The pointer click opens this measured cell's menu");
        const popup = cell.contextMenu;
        tryCompare(popup, "opened", true, 3000, "The measured value popup finishes opening");
        const editorName = cell.objectName + ".popup.value";
        tryVerify(() => {
            const editor = findChild(popup.contentItem, editorName);
            return editor && Ui.rendered(editor) && numericToken(editor.text) === expected;
        }, 2000, "The rendered popup field shows the full authored value");
        popup.close();
        tryCompare(popup, "visible", false, 2000, "Dismiss the value popup before inspecting the next point");
    }
    function test_experiment_sidebar_columns() {
        open();
        pane("experiment", "basic");
        const failures = [];
        for (const [category, tableName, uid, rowControl] of [
            ["excluded_region", "excludedRegions.list", "excluded_region.end", "excludedRegion.end.0"],
            ["linked_structure", "linkedStructure.list", "linked_structure.weight_fraction", "linkedStructure.weightFraction.0"],
            ["background", "background.list", "background.intensity", "background.intensity.0"]
        ]) {
            const table = named(group(category), tableName);
            table.positionViewAtBeginning();
            table.forceLayout();
            const header = Review.descendants(table.headerItem).find(item => item.uid === uid);
            const cell = named(table.itemAtIndex(0), rowControl);
            if (!header || !header.visible || !cell.visible || header.width <= 0 ||
                Math.abs(header.mapToItem(table, 0, 0).x - cell.mapToItem(table, 0, 0).x) > 1 ||
                Math.abs(header.width - cell.width) > 1)
                failures.push(uid + " header does not align with its rendered column");
            if (category === "background" && (!header || !/intensity|^I(?: |$)/i.test(header.text) || header.form === "icon"))
                failures.push("Background intensity must have a text header");
        }
        pane("experiment", "extras");
        const absorption = group("absorption");
        const type = named(absorption, "absorption.type");
        const coefficient = named(absorption, "absorption.mu_r");
        const selectorY = type.mapToItem(absorption, 0, type.height / 2).y;
        const coefficientY = coefficient.mapToItem(absorption, 0, coefficient.height / 2).y;
        if (Math.abs(selectorY - coefficientY) > 1)
            failures.push("The absorption selector and CW coefficient must share a row");

        const info = Ui.control(Probe, appWindow, "sideBar.tab.info");
        if (!info) {
            failures.push("Measured data must have an Info tab");
        } else {
            pane("experiment", "info");
            const table = named(group("data"), "data.list");
            table.positionViewAtBeginning();
            table.forceLayout();
            const headers = Render.cells(table.headerItem);
            const row = table.itemAtIndex(0);
            const cells = Render.cells(row);
            verify(headers.length > 8 && cells.length === headers.length, "Measured data exposes matching header and body column inventories");
            for (const [i, header] of headers.entries()) {
                const cell = cells[i];
                if (header.truncated || header.paintedWidth > header.width + 1 ||
                    Math.abs(header.mapToItem(table, 0, 0).x - cell.mapToItem(table, 0, 0).x) > 1)
                    failures.push("Measured data header " + i + " is clipped or misaligned");
            }
        }
        Session.closeProject();
        const joint = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/magnetic_type_iv/gui/popup"));
        const path = "experiments/first.edi";
        const input = SettingsProof.fileObservation(joint, path);
        verify(input.exists && input.text.includes("\n20 0 1\n"),
            "The two-phase fixture contains an independent first measurement at 20 degrees");
        const exclusion = "\nloop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\nfirst-point 19.9 20.1\n";
        verify(SettingsProof.write(joint, path, input.text + exclusion),
            "The private two-phase fixture excludes only its first measurement");
        verify(Session.openProject(joint), "The two-phase, two-experiment fixture opens with the authored exclusion");
        tryCompare(Session.project, "calculating", false, 5000,
            "The two-phase pattern is calculated before reading its excluded-point status");
        if (info) {
            pane("experiment", "info");
            const table = named(group("data"), "data.list");
            table.forceLayout();
            let status;
            tryVerify(() => {
                const first = table.itemAtIndex(0);
                status = first && Review.find(first, "data.status.0");
                return status && status.status !== "pending";
            }, 5000, "The excluded-point readout settles on the loaded measurement");
            if (!/exclud/i.test(String(status.text ?? "") + " " + String(status.toolTip ?? "")))
                failures.push("The excluded 20 degree point has status " + status.status + " and tooltip " + status.toolTip);
            if (status.icon === "minus-circle")
                failures.push("The excluded point's icon must not look like a remove button");
        }
        pane("experiment", "basic");
        group("linked_structure");
        const ratios = () => Review.descendants(Ui.page(appWindow)).find(item => Ui.inPane(item) &&
            item.checked !== undefined && /ratio/i.test(item.text ?? ""));
        if (ratios())
            failures.push("The set-wide phase-ratio control is still in Experiment Main");
        pane("experiment", "extras");
        for (const owner of Review.descendants(Ui.page(appWindow))) {
            if (owner.objectName.startsWith("group.") && owner.collapsed && Ui.inPane(Ui.target(owner)))
                Ui.expandGroup(test, Probe, appWindow, owner.objectName);
        }
        const share = ratios();
        if (!share || share.text === "Phase ratios shared") {
            failures.push("Experiment Extra needs the clearly named shared-ratios control");
        } else {
            const tooltip = share.ToolTip.text;
            if (!/scale/i.test(tooltip) || !/ratio/i.test(tooltip) || !/experiment/i.test(tooltip))
                failures.push("The shared-ratios tooltip does not explain the other experiments' scales and ratios");
        }
        compare(failures.join("\n"), "", "Experiment table headings and controls follow their displayed columns");
    }
    function test_peak_has_no_subtitles_and_family_rows() {
        open();
        pane("experiment", "basic");
        const box = group("peak_profile");
        const text = Ui.text(box);
        verify(text.indexOf("Broadening") < 0 && text.indexOf("Asymmetry") < 0, "idea 18 withdrawn: neither broadening nor asymmetry subtitle remains");
        const widths = ["broad_gauss_u", "broad_gauss_v", "broad_gauss_w",
                        "broad_lorentz_x", "broad_lorentz_y", "broad_lorentz_z"]
            .map(name => named(box, "instrument_profile." + name).mapToItem(box, 0, 0));
        for (let index = 1; index < widths.length; ++index) {
            closeEnough(widths[index].y, widths[0].y, "The six CW instrument widths share one row");
            verify(widths[index].x > widths[index - 1].x, "The widths follow their published U V W X Y Z order");
        }
    }
    function test_plural_loops_and_linked_structure_icons() {
        open();
        pane("experiment", "basic");
        const linked = group("linked_structure");
        compare(linked.title, "Linked structures (1)", "idea 19: linked-structure loop title is plural");
        const icon = named(linked, "linkedStructure.color.0");
        compare(icon.icon, "ed:structure", "The linked row uses its structure’s datablock icon");
        const linkedColor = String(icon.iconColor);
        pane("structure", "basic");
        const structures = group("structures");
        compare(String(named(structures, "structures.color.0").iconColor), linkedColor, "ideas 12/20: linked row uses its structure's datablock colour");
        pane("experiment", "extras");
        compare(group("preferred_orientation").title, "Preferred orientations (1)", "idea 19: preferred-orientation loop title is plural");
    }
    function test_datablock_and_analysis_iconified_names() {
        open();
        pane("structure", "basic");
        const structureIcon = named(group("structures"), "structures.color.0");
        compare(structureIcon.icon, "ed:structure", "idea 12: structure table has a datablock icon");
        const structureColor = String(structureIcon.iconColor);
        const palette = Preferences.colourScheme === "colourBlindSafe" ? "colour-blind-safe" : "main";
        const figures = Probe.readFile("data/palettes/" + palette + ".tsv").trim().split(/\r?\n/)
            .map(line => line.split("\t")).filter(columns => columns[0] === "figure");
        const shadeColumn = Style.Colors.isDarkPalette ? 3 : 2;
        compare(structureColor.toLowerCase(), figures[2][shadeColumn].toLowerCase(), "idea 12: first structure follows its published contrast-safe palette shade");
        pane("experiment", "basic");
        const experimentIcon = named(group("experiments"), "experiments.color.0");
        compare(experimentIcon.icon, "ed:experiment", "idea 12: experiment table has a datablock icon");
        compare(String(experimentIcon.iconColor).toLowerCase(), figures[0][shadeColumn].toLowerCase(), "idea 12: first experiment follows its published contrast-safe palette shade");
        verify(String(experimentIcon.iconColor) !== structureColor, "idea 12: structure and experiment colours are distinct");
        pane("analysis", "basic");
        const rows = Probe.rows(Session.project.parameters);
        const occupancy = rows.find(row => row.parameter && row.parameter.name === "occupancy");
        verify(occupancy !== undefined, "idea 12: independent .edi atom occupancy is represented");
        const helper = Qt.createQmlObject('import QtQuick; import edi.app; QtObject { function pieces(item) { return ParameterNames.segments(item); } }', appWindow);
        const pieces = helper.pieces(occupancy.parameter);
        compare(pieces[0].icon, "ed:structure", "idea 12: Analysis name starts with the datablock icon");
        compare(String(pieces[0].color), structureColor, "idea 12: Analysis reuses the datablock colour");
        verify(pieces.some(piece => piece.icon === "ed:atom-sites") && pieces.some(piece => piece.icon === "ed:occupancy"), "idea 12: atom occupancy name includes atom and occupancy icons");
        verify(pieces.some(piece => piece.text === occupancy.parameter.rowLabel), "idea 12: Analysis name includes its atom label");
        helper.destroy();
    }
    function test_messages_counter_view_dismiss_and_reopen() {
        open("messages");
        pane("project", "basic");
        const messages = Session.loadWarnings;
        const rows = Probe.rows(messages);
        verify(rows.some(row => row.message.indexOf('unsupported _minimizer.type "bumps (lm)"') >= 0), "idea 26: independently declared unsupported minimizer becomes a message");
        verify(rows.some(row => row.message.indexOf('unsupported _calculator.type "cryspy"') >= 0), "idea 26: independently declared unsupported calculator becomes a message");
        verify(rows.some(row => row.severity === "error"), "idea 25: invalid zero-endpoint calculation becomes a central error");
        const status = findChild(appWindow, "statusBar.warnings");
        verify(status !== null && status.visible, "idea 24: central status item is present");
        compare(Number(status.valueText), messages.count, "idea 24: status counter follows listed messages");
        verify(status.alert, "idea 24: unread messages color the status value red");
        verify(Ui.text(Ui.page(appWindow)).indexOf("Warnings") < 0, "idea 24: Project description has no Warnings row");
        const point = Ui.clickPoint(status);
        verify(point !== null, "idea 24: message status item accepts actual input");
        mouseClick(status, point.x, point.y);
        const dialog = findChild(appWindow, "warnings");
        verify(dialog !== null, "idea 24: clicking status opens the central dialog");
        tryCompare(dialog, "opened", true, 2000, "idea 24: Messages popup opens");
        compare(messages.unviewedCount, 0, "idea 24: opening marks messages viewed");
        compare(status.alert, false, "idea 24: viewed messages clear the red alert");
        const count = messages.count;
        const dismiss = named(dialog.contentItem, "warnings.dismiss.0");
        mouseClick(dismiss, dismiss.width / 2, dismiss.height / 2);
        compare(messages.count, count - 1, "idea 24: each message can be dismissed independently");
        const all = findChild(dialog, "warnings.dismissAll");
        verify(all !== null && all.enabled, "idea 24: Dismiss all is enabled for remaining messages");
        mouseClick(all, all.width / 2, all.height / 2);
        compare(messages.count, 0, "idea 24: Dismiss all removes all messages");
        compare(Number(status.valueText), 0, "idea 24: empty list still has a zero counter");
        compare(all.enabled, false, "idea 24: empty list disables Dismiss all");
        tryVerify(() => findChild(dialog, "warnings.empty").visible, 2000, "final Messages feedback: empty state is visible");
        dialog.close();
        Session.closeProject();
        open("messages");
        verify(messages.count >= 3 && messages.unviewedCount > 0, "ideas 24–26: reopening independently unsupported project raises fresh messages");
    }
    function test_messages_geometry_and_neutral_experiment() {
        open("messages");
        pane("experiment", "basic");
        verify(Ui.text(Ui.page(appWindow)).indexOf("Calculation refused") < 0, "idea 25: Experiment has only a neutral placeholder, no local red diagnostic");
        const dialog = findChild(appWindow, "warnings");
        verify(dialog !== null, "ideas 24/25: shared dialog exists");
        dialog.open();
        tryCompare(dialog, "opened", true, 2000, "ideas 24/25: shared dialog opens");
        const list = findChild(dialog, "warnings.list");
        verify(list !== null && list.clip, "final Messages feedback: long message lists are clipped and scrollable");
        const width = dialog.width;
        const height = dialog.height;
        verify(width > appWindow.width / 4 && width < appWindow.width, "final Messages feedback: readable fixed width fits the window");
        verify(height < appWindow.height, "final Messages feedback: height fits within the app window");
        Session.loadWarnings.dismissAll();
        verify(waitForPolish(appWindow, 2000), "final Messages feedback: empty-list geometry settles");
        closeEnough(dialog.width, width, "Messages width stays fixed when emptied");
        verify(dialog.height < height && list.height > 0, "final Messages feedback: height follows rows with a nonzero empty row");
        verify(Review.descendants(list.parent).some(item => item.border && item.border.width > 0 && item.width >= list.width && item.height >= list.height && item.z >= list.z), "final Messages feedback: unbroken frame covers the list including its empty state");
        Session.closeProject();
        open("overflow");
        tryVerify(() => list.contentHeight > list.height, 2000, "final Messages feedback: overflowing rows are taller than the bounded list viewport");
        verify(dialog.height < appWindow.height, "final Messages feedback: overflowing messages keep the dialog within the app window");
        closeEnough(dialog.width, width, "overflow does not widen the Messages dialog");
        list.positionViewAtEnd();
        tryVerify(() => list.contentY > 0, 2000, "final Messages feedback: overflowing messages can actually scroll");
    }
    function test_demo_example_has_three_messages() {
        verify(Examples.fixture(Session, "pd-neut-tof_fe_pseudo-voigt"), "idea 26: the intentionally unsupported retained fixture opens");
        verify(Session.loadWarnings.count >= 3, "idea 26 final widening: example has calculator, minimizer and another unsupported-value message");
        Session.closeProject();
        verify(Examples.bundled(this, Session, "pd-neut-cwl_lbco-hrpt"), "The first-Save check opens a bundled measured example");
        Examples.waitForOpen(this, Session, "pd-neut-cwl_lbco-hrpt");
        verify(Session.needsSaveAs, "final saving feedback: an example's first Save requires Save as");
    }
    function test_messages_status_retains_viewed_messages() {
        open("messages");
        pane("project", "basic");
        const status = findChild(appWindow, "statusBar.warnings");
        verify(status !== null, "idea 24: Messages counter is always present");
        const messageCount = Session.loadWarnings.count;
        compare(Number(status.valueText), messageCount, "The status counter matches the messages list");
        verify(status.alert && Session.loadWarnings.unviewedCount > 0, "The alert marks unread messages");
        const point = Ui.clickPoint(status);
        verify(point !== null, "idea 24: Messages counter is actionable");
        mouseClick(status, point.x, point.y);
        const dialog = findChild(appWindow, "warnings");
        tryCompare(dialog, "opened", true, 2000, "idea 24: opening displays the message list");
        tryCompare(Session.loadWarnings, "unviewedCount", 0, 2000, "idea 24: opening marks the warnings viewed");
        compare(status.alert, false, "Viewing messages clears the alert");
        compare(Number(status.valueText), messageCount, "Viewing messages keeps them in the count");
    }
    function test_save_roundtrip_and_modified_state() {
        open();
        compare(Session.project.modified, false, "final saving feedback: opening starts with no unsaved edits");
        Session.project.description = "independent  save witness";
        compare(Session.project.modified, true, "final saving feedback: an edit marks the project modified");
        const target = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "saved");
        verify(Session.saveAs(target), "final saving feedback: Save as requests the real project write");
        tryVerify(() => (SettingsProof.fileObservation(target, "project.edi").text ?? "").includes("independent  save witness"),
                  10000, "final saving feedback: Save as writes the first description to the private project");
        tryCompare(Session.project, "modified", false, 3000, "final saving feedback: successful Save clears modified state");
        compare(Session.needsSaveAs, false, "final saving feedback: subsequent Save uses the chosen directory");
        Session.project.description = "independent  second save";
        verify(Session.save(), "final saving feedback: later Save requests another write in the chosen directory");
        tryVerify(() => (SettingsProof.fileObservation(target, "project.edi").text ?? "").includes("independent  second save"),
                  10000, "final saving feedback: the second description reaches disk before reopening");
        const before = [Session.project.name, Session.project.description, Session.project.currentStructure.cell.lengthA.value];
        Session.closeProject();
        verify(Session.openProject(target), "final saving feedback: the saved project reopens");
        compare(Session.project.name, before[0], "final saving feedback: project name round-trips");
        compare(Session.project.description, before[1], "final saving feedback: edited description round-trips");
        compare(Session.project.currentStructure.cell.lengthA.value, before[2], "final saving feedback: stored structural parameter round-trips");
        compare(Session.project.modified, false, "final saving feedback: reopened save starts unmodified");
    }
    // Route C: development hub decision-records 2026-10-02, b4ca288be. The save-as-crysta
    // gate moves to the crysta writer/seeds follow-up. The calculator load-warning
    // checks above and the ordinary save round-trip remain  requirements.
}
