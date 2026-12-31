import "TooltipSettings.js" as TooltipSettings
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ProjectTextAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Globals as Globals
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import "MeasuredLoad.js" as MeasuredLoad

TestCase {
    id: test
    name: "MeasuredDataControls"
    when: windowShown
    property var appWindow
    property string oldToolTips
    property int oldTheme
    ProjectTextProof {
        id: reference
    }
    Component {
        id: application
        Main {}
    }

    function init() {
        oldToolTips = TooltipSettings.level(Preferences);
        oldTheme = Style.Colors.theme;
        TooltipSettings.setLevel(Preferences, "All");
        Session.closeProject();
        appWindow = application.createObject(null, {
            width: 1300,
            height: 720,
            visible: true
        });
        verify(appWindow !== null, "Measured-data availability uses the production application window");
        verify(Session.openExample("pd-neut-cwl_lbco_simulation"), "The real bundled LBCO simulation opens: " + Session.lastError);
        ready();
        tryVerify(() => appWindow.pagesBuilt > 0 && appWindow.pagesBuilt === appWindow.pagesWanted, 10000, "The production window finishes preparing its pages before measured-data controls are inspected");
        verify(Session.project.currentExperiment.calculationOnly, "The initial example has no measured observations");
        verify(!Session.project.fit.measured, "The simulation has no measured experiment anywhere in its project");
        Session.project.currentExperiment.backgroundEstimateMode = "manual";
        ready();
    }
    function cleanup() {
        Session.closeProject();
        if (appWindow)
            appWindow.destroy();
        appWindow = null;
        TooltipSettings.setLevel(Preferences, oldToolTips);
        Style.Colors.theme = oldTheme;
    }
    function ready() {
        tryVerify(() => Session.project && !Session.project.calculating && !Session.project.currentExperiment.pattern.stale, 10000, "The real project finishes its current calculation before controls are inspected");
        compare(Session.project.currentExperiment.pattern.calculationError, "", "The availability witness has a valid calculated pattern");
    }
    function click(name) {
        Ui.click(test, Probe, appWindow, name);
    }
    function page(name, tier) {
        click("appBar.tab." + name);
        const current = Ui.page(appWindow);
        if (tier) {
            let tab;
            tryVerify(() => (tab = Ui.find(current, "sideBar.tab." + tier)) !== null, 2000, "The selected page finishes sliding into view before its sidebar tab is inspected: " + tier);
            if (!tab.enabled)
                return null;
            click("sideBar.tab." + tier);
        }
        return current;
    }
    function active(root, predicate) {
        return Render.descendants(root).filter(item => predicate(item) && Ui.inPane(Ui.target(item)));
    }
    function groups(root, id) {
        return active(root, item => item.titleArea && (item.categoryId === id || item.objectName === "group." + id));
    }
    function exposed(item) {
        Ui.scrollIntoView(Ui.target(item));
        verify(waitForPolish(appWindow.contentItem), "The inspected control completes layout");
        appWindow.update();
        verify(waitForRendering(appWindow.contentItem), "The inspected control renders a real frame");
        verify(Ui.exposed(Ui.target(item)), "The inspected control can be reached in the current sidebar");
    }
    function expand(group) {
        exposed(group);
        if (group.collapsed)
            Ui.expandGroup(test, Probe, appWindow, group.objectName);
    }
    function loadMeasurements() {
        const original = Session.project;
        MeasuredLoad.run(this, appWindow, original, () =>
            verify(original.loadDataInto(original.currentExperiment, Probe.repoUrl("tests/fixtures/background_estimate/meas-lbco-hrpt.xye")), "The production data loader adds independent measured LBCO observations: " + original.lastError));
        ready();
        compare(Session.project, original, "Loading data keeps the same application project open");
        verify(!original.currentExperiment.calculationOnly && original.fit.measured, "Loaded observations change actual experiment and project data presence");
        original.currentExperiment.backgroundEstimateMode = "manual";
        ready();
    }
    function tooltipNeedsMeasurements(button) {
        exposed(button);
        function renderedReason() {
            return Render.texts(Ui.windowRoot(appWindow)).some(item => Ui.rendered(item) && /measur|observ/i.test(item.text) && /data|pattern/i.test(item.text) && /need|require|load|without|first|available/i.test(item.text));
        }
        mouseMove(appWindow.contentItem, 1, 1);
        tryVerify(() => !renderedReason(), 1500, "The measured-data explanation is not already rendered away from Estimate");
        mouseMove(button, button.width / 2, button.height / 2);
        tryVerify(renderedReason, 2500, "Hovering disabled Estimate displays a tooltip explaining that measured data must be loaded");
        mouseMove(appWindow.contentItem, 1, 1);
        tryVerify(() => !renderedReason(), 1500, "The measured-data tooltip disappears after leaving Estimate");
    }
    function experimentControls(measured) {
        const basic = page("experiment", "basic");
        const background = groups(basic, "background");
        compare(background.length, 1, "A simulation retains its main Background points group");
        expand(background[0]);
        const estimates = active(background[0], item => item.objectName === "background.estimate");
        compare(estimates.length, 1, "The actual background table exposes its Estimate action");
        exposed(estimates[0]);
        compare(estimates[0].enabled, measured, "Estimate is available exactly when this manual-background experiment holds measured data");
        if (!measured)
            tooltipNeedsMeasurements(estimates[0]);
        let exclusions = groups(basic, "excluded_region").length;
        const extras = page("experiment", "extras");
        verify(extras !== null, "A simulation keeps its Extras tab for calculation settings");
        exclusions += groups(extras, "excluded_region").length;
        compare(exclusions > 0, measured, "Excluded regions are hidden without measurements and return after loading data");
        const cutoff = groups(extras, "peak_profile");
        compare(cutoff.length, 1, "The peak cutoff group remains available with and without measured data");
        exposed(cutoff[0]);
        verify(cutoff[0].title.trim().length > 0 && cutoff[0].title.trim().toLowerCase() !== "peak profile", "The cutoff group has its own name instead of appearing as a second Peak profile group");
        expand(cutoff[0]);
        const cutoffField = active(cutoff[0], item => item.objectName === "peak_profile.cutoff_widths");
        compare(cutoffField.length, 1, "The retained group contains the real peak-cutoff editor");
        verify(cutoffField[0].enabled, "Peak cutoff remains a usable calculation setting without measured data");
        const analysis = page("analysis", "basic");
        const correlations = active(analysis, item => item.objectName === "mainArea.tab.correlations");
        compare(correlations.length, 1, "The real Analysis page retains its Correlations tab");
        verify(Session.project.correlations.available < 2, "These measured-data transitions have no completed correlation matrix");
        compare(correlations[0].enabled, false, "The Correlations tab stays disabled before a fit produces a matrix");
        const tools = page("experiment", "tools");
        compare(tools !== null, measured, "Experiment Tools can be opened only when the experiment has measured data");
        if (measured)
            compare(groups(tools, "background_estimate").length, 1, "Experiment Tools exposes the measured-data Background estimation group");
    }
    function listingControls(root) {
        return active(root, item => /^(?:parameters\.(?:datablock|category|variability|nameFilter|clearFilters|shown|listing)|group\.(?:shownParameters|shown_parameters))$/.test(item.objectName) || String(item).startsWith("ShownParametersGroup"));
    }
    function freeMenu() {
        return Probe.visiblePopups(appWindow).find(popup =>
            Render.descendants(popup.contentItem ?? popup).some(item => /^parameters\.freeHeader\.(free|fixed|mixed)$/.test(item.objectName)));
    }
    function analysisControls(measured) {
        const basic = page("analysis", "basic");
        const parameters = groups(basic, "parameters");
        compare(parameters.length, 1, "The Analysis parameter values remain available for a calculation");
        expand(parameters[0]);
        const table = active(parameters[0], item => item.objectName === "parameters.list")[0];
        verify(table !== undefined && table.count > 0, "The retained Analysis table contains actual parameter rows");
        table.forceLayout();
        const first = table.itemAtIndex(0);
        verify(first !== null, "The retained table creates a real value row");
        const values = active(first, item => /^parameters\.value\./.test(item.objectName));
        verify(values.length > 0, "The simulation's parameter values are rendered rather than an empty table shell");
        const titles = Render.texts(table.headerItem).map(item => item.text.toLowerCase());
        for (const title of ["value", "min", "max"])
            verify(titles.includes(title), "Values and their limits stay in Analysis without measured data");
        const row = Probe.rows(table.sourceModel)[0];
        verify(typeof row.units === "string", "The retained parameter row still carries its units");
        if (row.units !== "")
            verify(Render.texts(first).some(item => item.text === row.units), "The retained parameter row actually displays its units");
        const drawn = (root, predicate) => active(root, predicate).filter(item => item.width > 0 && Ui.exposed(item));
        const headers = () => drawn(table.headerItem, item => item.objectName === "parameters.freeHeader");
        const checks = () => drawn(table, item => /^parameters\.free\.\d+$/.test(item.objectName));
        tryVerify(() => (headers().length > 0) === measured && (checks().length > 0) === measured, 1000,
                  "The settled Free header and Free checkboxes are drawn only when measured data is loaded");
        verify(listingControls(basic).length > 0, "The parameter listing filters remain visible for simulation and measured data");
        const variability = active(basic, item => item.objectName === "parameters.variability");
        compare(variability.length, 1, "The variability selector remains visible without measured data");
        compare(variability[0].enabled, measured, "Measured data enables variability without hiding the other listing filters");
        if (!measured)
            verify(String(variability[0].toolTip || variability[0].ToolTip.text || "").trim().length > 0, "The disabled simulation variability selector explains why in its tooltip");
        if (measured) {
            exposed(headers()[0]);
            click("parameters.freeHeader");
            let menu;
            tryVerify(() => (menu = freeMenu()) && menu.opened, 2000, "Measured data restores the real free-header menu");
            const target = menu.contentItem ?? menu;
            target.forceActiveFocus();
            verify(SettingsProof.key(target, Qt.Key_Escape), "A real Escape reaches the Free header popup");
            tryVerify(() => !freeMenu(), 2000, "The measured-data free menu closes before navigation");
        } else {
            exposed(table.headerItem);
            mouseClick(table.headerItem, table.headerItem.width - 2, table.headerItem.height / 2);
            verify(!freeMenu(), "A reparented or hidden header input area cannot expose the free menu without data");
        }
        const fit = active(Ui.windowRoot(appWindow), item => item.objectName === "statusBar.fit.button");
        compare(fit.length, 1, "The status-bar Fit action remains discoverable while Analysis shows a simulation");
        if (!measured)
            verify(fit[0].clickable === false && !Session.project.fit.available, "The simulation disables the status-bar Fit action and its command without measured data");
        const dictionary = reference.dictionary();
        verify(dictionary.categories && dictionary.categories.length > 0, "Fit-only category identities come from the captured dictionary reference");
        const reflectionSelection = dictionary.categories.find(item => item.title === "Fitted reflections");
        verify(reflectionSelection !== undefined, "The dictionary declares the single-crystal fitted-reflection selection category");
        const hidden = ["minimizer", "fitting_mode", reflectionSelection.id, "joint_fit", "fit_parameter", "sequential_fit", "sequential_fit_extract"];
        if (!measured) {
            for (const category of hidden.concat(["patternUpdates"]))
                compare(groups(basic, category).length, 0, "Fit-only groups cannot escape the no-data rule by living in Basic");
        }
        const extras = page("analysis", "extras");
        if (!measured) {
            if (extras) {
                for (const category of hidden)
                    compare(groups(extras, category).length, 0, "Fit-only Analysis groups are hidden when no experiment has measured data");
                compare(groups(extras, "patternUpdates").length, 0, "Pattern updates cannot escape the no-data rule by living in Extras");
                compare(groups(extras, "shownParameters").length, 0, "The fit-only Parameters shown group stays hidden without measurements, including in Extras");
            }
        } else {
            verify(extras !== null, "Measured data restores the Analysis fit-settings pane");
            const carried = Session.project.analysis.text.text;
            for (const category of hidden) {
                if (["minimizer", "fitting_mode"].includes(category) || new RegExp("^_" + category + "\\.", "m").test(carried))
                    verify(groups(extras, category).length > 0, "Measured data restores every applicable declared fit-settings category");
            }
        }
        for (const category of ["alias", "constraint"])
            verify(extras !== null && groups(extras, category).length > 0, "Aliases and constraints can affect calculations, so their editors remain available even before the first relation is added");
        const settings = page("analysis", "settings");
        compare(settings ? groups(settings, "patternUpdates").length : 0, 0,
                "A single experiment does not show the scan-only Pattern updates setting after loading data");
        if (!measured && settings) {
            compare(groups(settings, "shownParameters").length, 0, "The fit-only Parameters shown settings stay hidden without measurements; the general parameter filter bar remains available");
            for (const category of hidden)
                compare(groups(settings, category).length, 0, "Fit-only groups cannot escape the no-data rule by living in Settings");
        }
    }
    function test_experiment_and_correlations_transition_data() {
        return [
            {
                tag: "light",
                theme: Style.Colors.LightTheme
            },
            {
                tag: "dark",
                theme: Style.Colors.DarkTheme
            }
        ];
    }
    function test_experiment_and_correlations_transition(data) {
        Style.Colors.theme = data.theme;
        experimentControls(false);
        loadMeasurements();
        experimentControls(true);
    }
    function test_analysis_transition() {
        analysisControls(false);
        loadMeasurements();
        analysisControls(true);
    }
    function test_project_wide_correlations_keep_data_from_other_experiments() {
        loadMeasurements();
        verify(Session.project.createExperiment(), "The measured project can create another calculation-only experiment");
        ready();
        verify(Session.project.currentExperiment.calculationOnly, "The mixed-project witness selects its unmeasured experiment");
        verify(Session.project.fit.measured, "The mixed project retains measurements in its original experiment");
        Session.project.currentExperiment.backgroundEstimateMode = "manual";
        ready();
        experimentControls(false);
    }
    function test_calculation_constraints_remain_available() {
        const project = Session.project;
        project.analysis.aliases.append();
        verify(project.analysis.aliases.setText(0, "id", "edge"), "The calculation witness declares a named cubic-cell edge alias");
        verify(project.analysis.aliases.setText(0, "parameter", "lbco.cell.length_a"), "The alias targets the cubic simulation's independent a parameter; symmetry ties b and c to a");
        project.analysis.constraints.append();
        verify(project.analysis.constraints.setText(0, "expression", "edge = 4.125"), "A nontrivial independent cell-edge constraint is applied through the real project editor");
        ready();
        compare(project.currentStructure.cell.lengthA.value, 4.125, "A calculation without observations actually adopts the declared constraint value");
        analysisControls(false);
        loadMeasurements();
        analysisControls(true);
        compare(project.currentStructure.cell.lengthA.value, 4.125, "Loading measurements preserves the calculation's applied constraint");
    }
}
