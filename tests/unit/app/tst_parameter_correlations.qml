import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "MeasuredLoad.js" as MeasuredLoad
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "ParameterCorrelations"
    when: windowShown
    property var appWindow
    property int savedTheme
    Component {
        id: application
        Main {}
    }

    function initTestCase() {
        savedTheme = Style.Colors.theme;
        Style.Colors.theme = Style.Colors.LightTheme;
        appWindow = application.createObject(null);
        verify(appWindow !== null, "The production window must load for correlation and editing checks");
        verify(waitForRendering(appWindow.contentItem), "The production window must render before input");
    }
    function init() {
        Session.closeProject();
        AppState.reached = AppState.Page.Home;
    }
    function cleanupTestCase() {
        Session.closeProject();
        appWindow.destroy();
        Style.Colors.theme = savedTheme;
    }
    function click(name) {
        Ui.click(test, Probe, appWindow, name);
    }
    function control(name) {
        return Ui.control(Probe, appWindow, name);
    }
    function open(path) {
        const input = SettingsProof.copyProject(Probe.repoUrl(path));
        verify(Session.openProject(input), "The independently authored project opens from a disposable copy without changing later cases' input: " + path);
    }
    function saveAs(name, message) {
        const destination = SettingsProof.childUrl(SettingsProof.emptyDirectory(), name);
        const location = SettingsProof.localPath(destination);
        verify(Session.saveAs(destination) || Session.lastError === "", message + ": " + Session.lastError);
        tryVerify(() => !Session.needsSaveAs && SettingsProof.sameExistingPath(Session.projectLocation, location) &&
            Session.projectDirectoryExists(location), 15000, message);
        return destination;
    }
    function test_creation_uses_a_normalized_chosen_directory() {
        AppState.reached = AppState.Page.Project;
        click("appBar.tab.project");
        click("project.create");
        const dialogs = Probe.visibleDialogs(appWindow).filter(item => typeof item.projectName === "string");
        compare(dialogs.length, 1, "Create project must expose exactly one project description dialog");
        const dialog = dialogs[0];
        verify(dialog !== null, "Create project must show its production dialog");
        dialog.projectParentDirectory = SettingsProof.emptyDirectory().toString() + "/";
        dialog.projectName = "created";
        const location = findChild(dialog.contentItem, "createProject.location");
        verify(location !== null && location.visible, "Create project must expose its Location field");
        verify(location.text.length > 0, "The Location field shows the chosen parent directory");
        verify(!location.text.includes("//"), "The chosen native directory must not acquire doubled separators");
        dialog.projectName = "renamed";
        const chosen = location.text.replace(/\/$/, "") + "/renamed";
        compare(dialog.chosenLocation(), chosen, "Changing the name joins the normalized parent and short name once");
        dialog.accept();
        tryVerify(() => Session.hasProject, 2000, "Accepting the create dialog must create the project");
        verify(SettingsProof.sameExistingPath(Session.projectLocation, chosen), "The created project must be saved in the chosen location");
        verify(Session.projectDirectoryExists(chosen), "The chosen location must contain the saved project directory");
    }

    function test_save_as_is_needed_once_then_save_stays_in_place() {
        verify(Session.createProject("unsaved", "Save lifecycle witness"), "A new unsaved project must be created");
        verify(Session.needsSaveAs, "The first save of an unsaved project must ask for its directory");
        saveAs("correlation-save", "Save As must save at the chosen directory");
        verify(!Session.needsSaveAs, "A successful Save As must remove the need for another directory dialog");
        const location = Session.projectLocation;
        Session.project.name = "changed";
        verify(Session.save(), "The second save after an edit must save in place");
        compare(Session.projectLocation, location, "Saving an edited project must retain its chosen directory");
        verify(!Session.needsSaveAs, "The second save must not request Save As again");
    }

    function test_appended_atom_is_random_general_and_has_no_text_error() {
        open("tests/fixtures/e04_t1/editable-project");
        const sites = Session.project.currentStructure.atomSites;
        const count = sites.count;
        const existing = Probe.rows(sites).map(site => site.typeSymbol);
        sites.append();
        compare(sites.count, count + 1, "Appending must add exactly one atom site");
        const row = Probe.rows(sites)[count];
        const supported = JSON.parse(Probe.readFile("tests/fixtures/correlations/atom-reference.json")).supported;
        verify(supported.includes(row.typeSymbol), "The random atom must be supported by the engine’s neutron and X-ray tables");
        verify(!existing.includes(row.typeSymbol), "A new atom must prefer an element absent from this structure");
        compare(row.wyckoffLetter, "n", "The cctbx Pm-3m catalogue requires a new atom on general position 48n");
        verify(/^[A-Z][a-z]?\d+$/.test(row.label), "A new atom label must be its element and a free number");
        compare(row.label.replace(/\d+$/, ""), row.typeSymbol, "The new atom label must use its selected element");
        for (const coordinate of [row.fractX.value, row.fractY.value, row.fractZ.value]) {
            verify(coordinate >= 0 && coordinate < 1, "New atom coordinates must lie in the fractional unit cell");
            verify(Math.abs(coordinate * 1000 - Math.round(coordinate * 1000)) < 1e-8, "New atom coordinates must have three decimal places");
        }
        const symmetry = JSON.parse(Probe.readFile("tests/fixtures/c34_t25_fullprof/wyckoff.json")).groups["Pm-3m"];
        const xyz = [row.fractX.value, row.fractY.value, row.fractZ.value];
        const orbit = new Set(symmetry.operations.map(op => [0, 1, 2].map(axis => {
                const image = op.t[axis] + op.r[3 * axis] * xyz[0] + op.r[3 * axis + 1] * xyz[1] + op.r[3 * axis + 2] * xyz[2];
                return Math.round(((image % 1 + 1) % 1) * 1e9) / 1e9;
            }).join(",")));
        compare(orbit.size, symmetry.general, "The new atom must have the independent general-position orbit rather than a special-position orbit");
        click("appBar.tab.structure");
        click("sideBar.tab.text");
        verify(!Ui.text(Ui.windowRoot(appWindow)).includes("Wyckoff letter ''"), "The appended atom must not create a model error in Text");
    }

    function test_positions_show_multiplicity_letter_and_coordinates() {
        open("tests/fixtures/e04_t1/editable-project");
        click("appBar.tab.structure");
        Ui.expandGroup(test, Probe, appWindow, "group.atom_site");
        const position = control("atomSite.wyckoffLetter.0");
        verify(position !== null, "The atom-site WP control must be present");
        verify(typeof position.currentIndex === "number", "The WP field must offer a combobox choice");
        verify(/^\d+[a-z]: /.test(position.currentText), "Open-list Wyckoff entries must show multiplicity, letter, colon and coordinates");
        verify(/^\d+[a-z]$/.test(position.displayText), "The closed Wyckoff box must show only multiplicity and letter");
        verify(position.model.includes("24m: ½x+½y, ½x+½y, z"), "The Pm-3m catalogue’s 24m entry must use fraction glyphs");
        verify(position.model.includes("12i: 0, ½y+½z, ½y+½z"), "The Pm-3m catalogue’s 12i entry must retain its coordinates");
        const catalogue = JSON.parse(Probe.readFile("tests/fixtures/c34_t25_fullprof/wyckoff.json")).groups;
        const fractions = {
            "1/2": "½",
            "1/3": "⅓",
            "2/3": "⅔",
            "1/4": "¼",
            "3/4": "¾",
            "1/6": "⅙",
            "5/6": "⅚",
            "1/8": "⅛",
            "3/8": "⅜",
            "5/8": "⅝",
            "7/8": "⅞"
        };
        for (const group of ["Pm-3m", "Pnma"]) {
            Session.project.currentStructure.spaceGroup.nameHM = group;
            const expected = catalogue[group].wyckoff.map(wp => wp.multiplicity + wp.letter + ": " + wp.special_op.replace(/\d+\/\d+/g, value => fractions[value] || value).replace(/\*/g, "").replace(/-/g, "−").replace(/,/g, ", "));
            compare(JSON.stringify(Array.from(position.model).sort()), JSON.stringify(expected.sort()), "Every displayed WP choice must match the independent catalogue with fraction and minus glyphs");
            verify(/^\d+[a-z]$/.test(position.displayText), "Changing the space group must retain a WP-only closed display");
        }
        const glyphs = /[½⅓⅔¼¾⅙⅚⅛⅜⅝⅞−]/;
        const destination = saveAs("wyckoff-display", "The displayed Wyckoff choices must permit saving the project");
        const saved = SettingsProof.text(destination, "structures/lbco.edi");
        verify(saved.includes("_atom_site.wyckoff_letter"), "The saved structure must retain its ASCII Wyckoff field");
        verify(!glyphs.test(saved), "Unicode Wyckoff display must not change saved .edi text");
        click("sideBar.tab.text");
        verify(!glyphs.test(Ui.text(Ui.windowRoot(appWindow))), "The structure Text tab must retain ASCII data");
    }

    function test_removing_last_structure_disables_dependent_pages() {
        open("tests/fixtures/e04_t1/editable-project");
        for (let left = Session.project.structures.count; left > 0; --left) {
            Session.project.removeStructure(0);
            tryCompare(Session.project.structures, "count", left - 1, 5000, "Each removal takes exactly one structure out of the project");
        }
        verify(!AppState.experimentPageEnabled, "Experiment must disable after the final structure is removed");
        verify(!AppState.analysisPageEnabled, "Analysis must disable after the final structure is removed");
        verify(!AppState.reportPageEnabled, "Summary must disable after the final structure is removed");
    }

    function test_removing_last_experiment_disables_analysis_and_summary() {
        open("tests/fixtures/e04_t1/editable-project");
        MeasuredLoad.removeExperiments(test, appWindow, Session.project);
        verify(AppState.experimentPageEnabled, "Experiment must remain available while a structure exists");
        verify(!AppState.analysisPageEnabled, "Analysis must disable after the final experiment is removed");
        verify(!AppState.reportPageEnabled, "Summary must disable after the final experiment is removed");
    }

    function test_supported_only_choices_explain_their_disabled_state() {
        open("tests/fixtures/e04_t1/editable-project");
        click("appBar.tab.experiment");
        Ui.expandGroup(test, Probe, appWindow, "group.experiments");
        const type = Ui.openExperimentType(test, Probe, appWindow);
        for (const name of ["sampleForm", "scatteringType"]) {
            const field = Ui.experimentTypeField(test, type, name);
            verify(!field.enabled, "The Type popup keeps this supported-only choice disabled: " + name);
            verify(Ui.text(field).length > 0, "The disabled choice must still display its supported value");
        }
    }

    function test_scan_correlations_data() {
        return [
            {
                tag: "sequential",
                mode: "sequential"
            },
            {
                tag: "independent",
                mode: "independent"
            }
        ];
    }

    function checkExperiment(reference, index, readPoint) {
        Session.project.currentExperimentIndex = index;
        tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project), 3000, "Selecting an experiment must finish its own dataset projection");
        Session.project.correlations.level = 0;
        Session.project.correlations.maxParameters = 3;
        tryVerify(() => control("mainArea.tab.correlations")?.enabled, 2000, "The selected dataset exposes its Correlations tab");
        if (!control("mainArea.tab.correlations").checked)
            click("mainArea.tab.correlations");
        const chart = control("correlations");
        verify(chart !== null, "The selected experiment must have the production Correlations chart");
        compare(chart.count, 3, "Each completed experiment retains three independently correlated parameters at " + readPoint + "; dataset=" + index + "; actual count=" + chart.count);
        const truth = reference.cases[index];
        for (let row = 0; row < 3; ++row) {
            for (let column = 0; column < row; ++column) {
                const i = truth.names.indexOf(chart.labels[row]);
                const j = truth.names.indexOf(chart.labels[column]);
                verify(i >= 0 && j >= 0, "The selected experiment must show the independent parameter identities");
                const raw = truth.matrix[i][j];
                const stored = readPoint.includes("reopened");
                const expected = stored ? Number(raw.toPrecision(Math.abs(raw) >= 0.95 ? 3 : 2)) : raw;
                verify(Math.abs(chart.valueAt(row * 3 + column) - expected) < (stored ? 1e-14 : 2e-4), "Dataset selection retains its signed external covariance, IUCr-rounded only after persistence; read point=" + readPoint + " actual=" + chart.valueAt(row * 3 + column) + " expected=" + expected);
            }
        }
    }

    function test_scan_correlations(data) {
        const reference = JSON.parse(Probe.readFile("tests/fixtures/correlations/scan-reference.json"));
        const input = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/correlations/scan-" + data.mode));
        verify(Session.openProject(input), "The scan fits a disposable copy without changing its committed independent fixture");
        click("appBar.tab.analysis");
        Ui.waitForWorkflowPage(test, appWindow);
        tryVerify(() => control("mainArea.tab.correlations") !== null, 2000, "The Analysis page shows the Correlations tab");
        verify(!control("mainArea.tab.correlations").enabled, "The Correlations tab is disabled until a scan fit has a matrix");
        tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project), 3000, "The scan witness must finish its initial experiment projection before fitting");
        Session.project.fit.start();
        tryCompare(Session.project.fit, "running", false, 5000, "The two independent polynomial experiment fits must complete");
        compare(Session.project.fit.scanFitted, 2, "The switching witness must really fit both experiments");
        const results = findChild(appWindow, "statusBar.fitResults");
        if (results && results.visible)
            results.close();
        for (const index of [0, 1, 0, 1])
            checkExperiment(reference, index, "live before save");
        const saved = saveAs("correlation-scan-" + data.mode,
                             "The app saves only the effective first dataset matrix while retaining all live matrices");
        Session.closeProject();
        verify(Session.openProject(saved), "The app must reopen persisted per-experiment correlations");
        click("appBar.tab.analysis");
        // Before: all reloaded datasets had matrices. After: only the effective first template does.
        for (const index of [1, 0, 1, 0]) {
            if (index === 0) {
                checkExperiment(reference, index, "reopened effective template");
            } else {
                Session.project.currentExperimentIndex = index;
                tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project), 3000, "The non-template dataset completes its actual reopened projection");
                compare(Session.project.correlations.labels.length, 0, "Only the effective first template matrix persists; other live dataset matrices remain memory-only");
                tryVerify(() => control("mainArea.tab.correlations")?.enabled === false && control("mainArea.tab.pattern")?.checked,
                    2000, "Without a persisted matrix the Correlations tab is disabled and the Pattern page is visible");
                verify(Session.project.correlations.emptyText.toLowerCase().includes("template"), "The reopened non-template dataset explains the template-only persistence rule");
            }
        }
    }

    function test_data_file_header_label_and_free_width() {
        verify(Session.createProject("empty-experiment", "Data file layout witness"), "The data-file witness must create a project");
        verify(Session.project.createStructure(), "The data-file witness must create a structure");
        verify(Session.project.createExperiment(), "The data-file witness must create an experiment");
        tryVerify(() => Session.project.readyForEdit(), 10000, "The newly created experiment is ready to load measurements");
        click("appBar.tab.experiment");
        Ui.waitForWorkflowPage(test, appWindow);
        Ui.expandGroup(test, Probe, appWindow, "group.experiments");
        const loadName = "experiments.loadData.0";
        tryVerify(() => {
            const item = Ui.find(Ui.page(appWindow), loadName, true);
            if (item)
                Ui.scrollIntoView(item);
            return control(loadName) !== null;
        }, 2000, "The empty experiment's Load action is visible in the Datasets cell");
        const empty = control(loadName);
        verify(empty.enabled && empty.text === "Load" && empty.caretVisible,
               "An empty experiment offers its enabled Load caption and caret");
        verify(empty.width > 0, "The empty experiment's Load action has usable width in its column");
        open("tests/fixtures/correlations/scan-sequential");
        click("appBar.tab.experiment");
        Ui.waitForWorkflowPage(test, appWindow);
        Ui.expandGroup(test, Probe, appWindow, "group.datasets");
        const list = control("datasets.list");
        verify(list !== null, "The Datasets group shows its own production ListView");
        verify(Ui.text(list).includes("Data file"), "The Datasets table labels the data column");
        verify(Session.project.scan, "The fixture supplies multiple rows of the actual Datasets group");
        compare(list.columns[4], list.fileColumnWidth, "A scan shares available width with its Data file column");
        compare(list.columnWidths[4], list.fileColumnWidth, "The Data file column uses its allocated rendered width");
        verify(list.columnWidths[4] >= list.fileLeast && list.fileLeast > 0,
               "The rendered file column preserves its measured minimum width");
        const loaded = control("datasets.file.0");
        verify(loaded !== null && loaded.text.length > 0, "A loaded dataset shows its actual data filename");
        const filename = loaded.text;
        compare(loaded.horizontalAlignment, Text.AlignLeft, "The data filename stays left aligned");
        compare(filename, Session.project.datasets.text(0, "fileLabel"), "The rendered filename matches the first loaded dataset");
        compare(String(loaded.color), String(Style.Colors.themeForeground), "The filename uses the normal text color");
        const saved = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "saved-project");
        verify(Session.saveAs(saved) || Session.lastError === "", "The measured experiment must save for reload");
        tryVerify(() => !Session.needsSaveAs && SettingsProof.sameExistingPath(Session.projectLocation, SettingsProof.localPath(saved)) &&
                  Session.projectDirectoryExists(Session.projectLocation), 10000, "Save As publishes the measured project at the requested destination");
        verify(Session.openProject(saved), "The saved measured experiment must reopen");
        click("appBar.tab.experiment");
        Ui.expandGroup(test, Probe, appWindow, "group.datasets");
        compare(control("datasets.file.0").text, filename, "The same dataset filename is displayed after save and reopen");
    }

    function test_diagnostics_button_matches_the_preferences_control_column() {
        click("appBar.button.preferences");
        const dialogs = Probe.visibleDialogs(appWindow);
        const dialog = dialogs.find(item => findChild(item, "preferences.tab.advanced") !== null);
        verify(dialog !== undefined, "The actual Preferences dialog exposes its Advanced tab; actual dialogs=" + dialogs.length);
        const appearance = findChild(dialog, "preferences.tab.appearance");
        mouseClick(appearance, appearance.width / 2, appearance.height / 2);
        tryCompare(appearance, "checked", true, 1000, "Appearance opens before taking the actual combo control width");
        const names = ["colours", "mapColours"];
        tryVerify(() => names.every(name => findChild(dialog, "preferences." + name) !== null && findChild(dialog, "preferences." + name).width > 0), 2000, "All actual Appearance colour controls are laid out before measuring their shared column");
        const columns = names.map(name => findChild(dialog, "preferences." + name).width);
        const tab = findChild(dialog, "preferences.tab.advanced");
        mouseClick(tab, tab.width / 2, tab.height / 2);
        tryCompare(tab, "checked", true, 1000, "The actual Advanced tab opens before Diagnostics geometry is read");
        const button = findChild(dialog, "preferences.diagnostics");
        verify(button !== null && button.text === "Show diagnostics", "The visible Advanced tab exposes its actual Diagnostics button");
        tryVerify(() => button.visible && button.width > 0, 2000, "The actual Diagnostics control finishes its Preferences slide before measuring");
        columns.forEach(column => fuzzyCompare(button.width, column, 1, "Diagnostics Show shares the actual Appearance combo control column, independent of a private layout property; actual button=" + button.width + "; actual colour control width=" + column));
        dialog.reject();
    }

    function test_correlation_scale_empty_state_and_fit_values() {
        open("tests/fixtures/correlations/polynomial-3");
        click("appBar.tab.analysis");
        // The tab opens once a fit has correlations to show.
        tryVerify(() => control("mainArea.tab.correlations") !== null, 2000, "The Analysis page shows its Correlations tab before a fit");
        verify(!control("mainArea.tab.correlations").enabled, "The Correlations tab stays disabled before a fit");
        compare(Session.project.correlations.labels.length, 0, "A project before fitting has no correlations");
        const reference = JSON.parse(Probe.readFile("tests/fixtures/correlations/reference.json")).cases["3"];
        Session.project.fit.start();
        tryCompare(Session.project.fit, "running", false, 5000, "The small polynomial fit must complete");
        tryCompare(control("mainArea.tab.correlations"), "enabled", true, 2000, "The Correlations tab opens after a fit with correlations");
        const results = findChild(appWindow, "statusBar.fitResults");
        if (results && results.visible)
            results.close();
        click("mainArea.tab.correlations");
        const chart = control("correlations");
        verify(chart !== null, "The selected Correlations tab shows its actual chart");
        compare(String(chart.cellColor(-1)), "#d73027", "Negative unit correlation must use the external red endpoint");
        compare(String(chart.cellColor(0)), "#ffffff", "Zero correlation on the light chart must be white");
        compare(String(chart.cellColor(1)), "#4575b4", "Positive unit correlation must use the external blue endpoint");
        Session.project.correlations.level = 0;
        Session.project.correlations.maxParameters = 3;
        tryCompare(chart, "count", 3, 2000, "The actual completed fit shows all three independently free parameter identities at explicit level zero");
        const labels = chart.labels;
        for (let row = 0; row < 3; ++row) {
            for (let col = 0; col < row; ++col) {
                const i = reference.names.indexOf(labels[row]);
                const j = reference.names.indexOf(labels[col]);
                verify(i >= 0 && j >= 0, "Each heatmap label must identify an independently chosen free parameter");
                verify(Math.abs(chart.valueAt(row * 3 + col) - reference.matrix[i][j]) < 2e-4, "Each shown coefficient must match the external correlation matrix");
            }
        }
        Session.project.correlations.level = 0.8;
        compare(chart.count, 3, "The level chooses three parameters through their strongest pairs");
        const row = chart.labels.indexOf(reference.names[2]);
        const column = chart.labels.indexOf(reference.names[0]);
        const cells = findChild(chart, "correlations.cells");
        verify(cells !== null, "The chart must expose its actual cell delegates");
        const weak = cells.itemAt(row * 3 + column);
        verify(Math.abs(weak.value - reference.matrix[2][0]) < 2e-4, "A below-level pair between shown parameters must keep its independent coefficient");
        compare(String(weak.color), String(chart.cellColor(weak.value)), "The below-level pair must retain its diverging colour");
        const pointer = control("correlations.pointer");
        mouseMove(pointer, (column + 0.5) * pointer.width / 3, (row + 0.5) * pointer.height / 3);
        const popup = findChild(chart, "correlations.toolTip");
        verify(popup !== null, "A shown weak pair must retain its coefficient popup");
        tryVerify(() => popup.visible, 2000, "Hovering a below-level finite pair must show its popup");
        verify(popup.text.includes(reference.matrix[2][0].toFixed(2)), "The weak pair's popup must name its independent coefficient");
        Session.project.correlations.maxParameters = 2;
        compare(chart.count, 2, "The parameter-count control must keep exactly the two strongest-correlated parameters");
        Session.project.correlations.level = 1;
        compare(chart.count, 0, "A level above every finite pair must select no parameters");
    }

    SignalSpy {
        id: typeClosed
        signalName: "closed"
    }
    SignalSpy {
        id: appendClicked
        signalName: "clicked"
    }
    // The titles of the closed groups lie over the sidebar's lower rows (ADR-0017), so a row is scrolled clear first.
    function reach(name) {
        let row = null;
        tryVerify(() => (row = Ui.find(Ui.page(appWindow), name, true)) !== null, 2000, "The open group holds the row: " + name);
        Ui.scrollIntoView(row);
        return row;
    }
    function test_background_coefficients_have_editing_parity() {
        open("tests/fixtures/correlations/polynomial-3");
        click("appBar.tab.experiment");
        click("sideBar.tab.basic");
        Ui.expandGroup(test, Probe, appWindow, "group.background");
        const experiment = Session.project.currentExperiment;
        const terms = experiment.backgroundTerms;
        verify(control("background.terms") !== null, "Polynomial must show its term table");
        const count = terms.count;
        reach("background.appendTerm");
        click("background.appendTerm");
        compare(terms.count, count + 1, "Append must add exactly one coefficient");
        compare(Probe.rows(terms)[count].order, 3, "Append must choose the lowest unused order");
        verify(!terms.setOrder(count, 0), "A duplicate coefficient order must be refused");
        verify(!terms.setOrder(count, 6), "Polynomial orders above five must be refused");
        verify(terms.setOrder(count, 5), "A unique supported order must be editable");
        const coefficient = reach("background.coef.0");
        const popup = Ui.parameterPopup(test, coefficient);
        const editor = Ui.parameterValue(test, coefficient, popup);
        Ui.focusParameter(test, editor);
        verify(SettingsProof.type(editor, "6.25"), "Actual key input goes to the coefficient popup in its app window");
        verify(SettingsProof.key(editor, Qt.Key_Return), "Return commits the popup's typed value");
        popup.close();
        // Before: the wait ended when the popup began to fade, and a click in the fade was lost. After: it is gone.
        tryVerify(() => !popup.visible && !popup.opened, 2000, "Closing the value popup releases input for coefficient removal");
        compare(Probe.rows(terms)[0].coef.value, 6.25, "Actual keyboard input plus Return commits the independently entered background coefficient; actual first term=" + JSON.stringify(Probe.rows(terms)[0]));
        const list = control("background.terms");
        Ui.scrollIntoView(list);
        list.positionViewAtIndex(count, ListView.Contain);
        reach("background.removeTerm." + count);
        click("background.removeTerm." + count);
        compare(terms.count, count, "Remove must erase exactly the selected coefficient");
        console.log("BACKGROUND_POLYNOMIAL_PARITY editing=typed append=clicked remove=clicked");
    }

    function test_background_type_popup_append_has_editing_parity() {
        open("tests/fixtures/correlations/polynomial-3");
        click("appBar.tab.experiment");
        click("sideBar.tab.basic");
        Ui.expandGroup(test, Probe, appWindow, "group.background");
        const experiment = Session.project.currentExperiment;
        const terms = experiment.backgroundTerms;
        const count = terms.count;
        const coefficient = control("background.coef.0");
        verify(coefficient !== null, "The type-cancel control must expose its actual coefficient editor");
        const valuePopup = Ui.parameterPopup(test, coefficient);
        const editor = Ui.parameterValue(test, coefficient, valuePopup);
        Ui.focusParameter(test, editor);
        verify(SettingsProof.type(editor, "6.25"), "Type-cancel begins with a real keyboard edit in the popup");
        verify(SettingsProof.key(editor, Qt.Key_Return), "Return commits the changed value before type confirmation");
        valuePopup.close();
        tryVerify(() => !valuePopup.visible && !valuePopup.opened, 2000, "Closing the value popup releases input for choosing the background type");
        compare(Probe.rows(terms)[0].coef.value, 6.25, "Type-cancel must witness a real prior numeric edit");
        const selector = control("background.type");
        verify(selector !== null, "Coefficient backgrounds must retain the type selector");
        selector.selected("chebyshev");
        const background = control("group.background");
        const question = findChild(background, "background.typeQuestion") || findChild(appWindow.contentItem, "background.typeQuestion");
        verify(question !== null, "The actual background group retains its type confirmation popup; actual group=" + (background ? background.objectName : "absent"));
        tryCompare(question, "visible", true, 2000, "Changing an existing background opens the actual confirmation popup owned by its group, including its real overlay transition; actual type=" + experiment.backgroundType);
        typeClosed.target = question;
        verify(typeClosed.valid, "The actual type popup must expose its closed signal before Cancel");
        typeClosed.clear();
        question.reject();
        tryVerify(() => typeClosed.count === 1 && !question.visible && !question.opened, 1000, "Cancel must close the actual type popup and its overlay before another type selection");
        compare(experiment.backgroundType, "polynomial", "Cancel must retain the existing background type");
        compare(terms.count, count, "Cancel must preserve every coefficient row");
        compare(Probe.rows(terms)[0].coef.value, 6.25, "Cancel must preserve edited coefficient values");
        selector.selected("chebyshev");
        tryVerify(() => question.visible && question.opened, 1000, "The second actual type popup must finish opening before Accept");
        typeClosed.clear();
        question.accept();
        tryVerify(() => typeClosed.count === 1 && !question.visible && !question.opened, 1000, "Accept must close the actual type popup and its overlay before the underlying append click");
        tryCompare(experiment, "backgroundType", "chebyshev", 2000, "Accept must apply the chosen type");
        compare(terms.count, 0, "A new background type must start with no retained terms");
        compare(experiment.background.count, 0, "A coefficient background must not retain hidden points");
        compare(experiment.backgroundXMin, 40, "Chebyshev must initialize its domain from measured minimum");
        compare(experiment.backgroundXMax, 72, "Chebyshev must initialize its domain from measured maximum");
        verify(control("background.terms") !== null, "Chebyshev must show its term table");
        appendClicked.target = control("background.appendTerm");
        verify(appendClicked.target !== null && appendClicked.valid, "Chebyshev append must expose its actual enabled button and clicked signal");
        appendClicked.clear();
        click("background.appendTerm");
        tryCompare(appendClicked, "count", 1, 1000, "The real Chebyshev append button must receive exactly one clicked action after popup closure");
        compare(terms.count, 1, "Chebyshev must offer the same append operation");
        verify(terms.setOrder(0, 23), "Chebyshev must permit its highest supported order");
        verify(!terms.setOrder(0, 24), "Chebyshev must refuse orders beyond its supported range");
        click("background.removeTerm.0");
        compare(terms.count, 0, "Chebyshev must offer the same remove operation");
        console.log("BACKGROUND_COEFFICIENT_PARITY popup=closed append=clicked order=23 remove=clicked");
    }
}
