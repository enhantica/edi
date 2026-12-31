import QtQuick
import QtQuick.Controls
import QtQuick.Window
import QtTest
import "NativeTurn.js" as Turn
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import TooltipAcceptance 1.0
import "SelectorCallers.js" as Inventory
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import "ExampleProjects.js" as Examples

TestCase {
    id: test
    property string gateTurnSelector: ""
    name: "SelectorCallers"
    when: windowShown
    property var app
    property var group
    property var appearanceWindow
    property var factories: ({})
    property url magneticSource
    Component {
        id: application
        Window {}
    }
    Component {
        id: production
        Main {}
    }
    function test_caller_policy_data() {
        const data = [];
        for (const item of Inventory.callers)
            for (const level of ["Off", "Important", "All"])
                data.push({
                    tag: item.component + "-" + level,
                    record: item,
                    level
                });
        return data;
    }
    function selectors() {
        return Array.from(new Set(Render.descendants(group).concat(Probe.objectsWithProperty(group, "refusal")))).filter(item => typeof item.refusal === "string" && typeof item.token === "string" && item.popup && item.options !== undefined);
    }
    function initTestCase() {
        magneticSource = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/selector_callers/project"));
        for (const record of Inventory.callers)
            factories[record.component] = Qt.createComponent("edi.app", record.component);
        app = application.createObject(null, {
            visible: true,
            width: 1280,
            height: 720
        });
    }
    function cleanupTestCase() {
        if (app) {
            app.close();
            app.destroy();
        }
        app = null;
    }
    function init() {
        gateTurnSelector = Turn.begin(test, Probe);
        verify(magneticSource.toString() !== "", "ADR-0070: this actor owns one immutable-input magnetic project copy");
        for (const record of Inventory.callers)
            compare(factories[record.component].status, Component.Ready,
                    "ADR-0076: each real caller type compiles before rows share its factory: " + record.path);
        verify(TooltipClock.isolateSettings() !== "", "Each caller witness has isolated real settings");
        app.update();
        verify(app !== null && waitForRendering(app.contentItem), "ADR-0076: the original caller runs in a rendered real Qt window");
        Preferences.toolTipDelay = 0;
        Preferences.toolTipLevel = "All";
    }
    function cleanup() {
        if (appearanceWindow)
            appearanceWindow.destroy();
        else if (group)
            group.destroy();
        appearanceWindow = null;
        group = null;
        SettingsProof.endAnimationClock();
        Session.closeProject();
        Turn.end(gateTurnSelector);
    }
    function caller(data) {
        const record = data.record;
        if (record.magnetic) {
            const source = magneticSource;
            verify(Session.openProject(source), "ADR-0070: the committed cobalt fixture supplies real magnetic selector owners");
            verify(Session.project.currentStructure.magnetic && Session.project.analysis.magnetic, "ADR-0070: the moment and near-zero selectors have actual magnetic model inputs");
        } else if (record.fixture) {
            verify(Examples.fixture(Session, record.fixture), "The reflection selectors use a real single-crystal project");
            const experiment = Session.project.currentExperiment;
            verify(experiment.sampleForm === ExperimentViewModel.SingleCrystal && experiment.beamMode === ExperimentViewModel.ConstantWavelength, "The admission witness opens a single-crystal experiment with both choices enabled");
        } else {
            // The surface roughness group is offered for X-ray data only, so it names its own example.
            const example = record.example ?? "pd-neut-cwl_lbco_simulation";
            verify(Session.openExample(example), "Real caller models come from the bundled project " + example);
            Examples.waitForOpen(test, Session, example);
        }
        if (data.name === "structure.appearance.momentView") {
            appearanceWindow = production.createObject(null, {width: 1280, height: 900, visible: true});
            verify(appearanceWindow && waitForRendering(appearanceWindow.contentItem),
                   "Moment View is exercised in the rendered production window");
            appearanceWindow.requestActivate();
            tryCompare(appearanceWindow, "active", true, 2000, "The production window receives sidebar input");
            Ui.click(test, Probe, appearanceWindow, "appBar.tab.structure");
            Ui.waitForWorkflowPage(test, appearanceWindow);
            Ui.selectSidebarTab(test, Ui.page(appearanceWindow), "settings");
            Ui.expandGroup(test, Probe, appearanceWindow, "group.appearance");
            group = Ui.control(Probe, appearanceWindow, "group.appearance");
            verify(group !== null, "Structure Settings exposes the real Appearance group");
            Preferences.toolTipLevel = data.level;
            return;
        }
        verify(SettingsProof.beginAnimationClock(), "The public animation clock settles exposed caller layouts");
        group = factories[record.component].createObject(app.contentItem);
        verify(group !== null, "The sweep instantiates the original production caller " + record.path);
        group.width = record.owner === "appearance" || record.owner === "polyhedra" ? app.width / 2 : 400;
        group.z = 1000;
        if (record.owner === "analysis")
            group.analysis = Session.project.analysis;
        else if (record.owner === "appearance") {
            group.options = Session.project.structureViewOptions;
            group.structure = Session.project.currentStructure;
            group.collapsed = false;
        } else if (record.owner === "polyhedra") {
            group.options = Session.project.structureViewOptions;
            group.options.polyhedra = true;
            group.collapsed = false;
        } else if (record.owner === "moments") {
            group.options = Session.project.structureViewOptions;
            group.structure = Session.project.currentStructure;
        } else if (record.owner === "generated") {
            const source = Session.project.currentExperiment.text;
            group.source = source;
            group.categoryId = "experiment_type";
        } else {
            group.experiment = Session.project.currentExperiment;
            if (record.component === "ExperimentTypeGroup") {
                group.objectName = "experiments.typeDialog.type";
                group.project = Session.project;
                group.experimentIndex = 0;
            }
        }
        function matches(name, pattern) {
            return pattern.endsWith("*") ? name.startsWith(pattern.slice(0, -1)) : name === pattern;
        }
        tryVerify(() => record.names.every(pattern => selectors().some(item => matches(item.objectName, pattern))), 3000, "Every declared SelectorField caller is actually instantiated: " + record.path);
        verify(waitForPolish(group), "The production caller completes its initial layout");
        verify(SettingsProof.stepAnimationClock(2000), "Caller folds and layout animations settle on the injected clock");
        if (record.component === "FittingModeGroup")
            verify(group.onlyMode, "The fitting-mode witness reaches the disabled single-mode reason wrapper");
        Preferences.toolTipLevel = data.level;
    }
    function test_retained_descent_options() {
        const record = Inventory.callers.find(item => item.component === "MinimizerGroup");
        caller({
            record: record,
            level: "All"
        });
        const control = selectors().find(item => item.objectName === "minimizer.descent");
        verify(control !== undefined, "The gate must inspect the real Minimizer descent selector");
        const rows = Probe.rows(control.options);
        compare(JSON.stringify(rows.map(row => row.token).sort()), JSON.stringify(["combined", "fast_descent", "ladder"]), "The real GUI offers each of the three descents exactly once");
        compare(JSON.stringify(rows.filter(row => row.isDefault).map(row => row.token)), JSON.stringify(["fast_descent"]), "Only Fast descent carries the GUI default role");
        compare(control.token, "fast_descent", "The omitted project declaration selects Fast descent in the GUI");
        compare(rows[0].token, "fast_descent", "The owner decision lists Fast descent first");
    }
    function test_caller_policy(data) {
        caller(data);
        const failures = [];
        const typeAxes = ["sampleForm", "beamMode", "radiationProbe", "scatteringType"];
        for (const control of selectors()) {
            for (let item = control; item && item !== group; item = item.parent)
                item.visible = true;
            verify(waitForPolish(control.parent), "ADR-0076: a newly exposed selector finishes its actual row positioning before pointer coordinates are chosen");
            verify(waitForPolish(group), "A declared caller is exposed without changing its tooltip or refusal bindings");
            verify(SettingsProof.stepAnimationClock(2000), "Exposing the actual caller settles its geometry");
            const at = control.mapToItem(app.contentItem, 0, 0);
            group.x += 400 - at.x;
            group.y += 180 - at.y;
            verify(control.width > 0 && control.height > 0, "The actual caller has positive hover geometry: " + control.objectName);
            let unavailableReason = "";
            if (data.record.component === "ExperimentTypeGroup" && typeAxes.some(axis => control.objectName === group.objectName + "." + axis)) {
                verify(group.experiment.calculationOnly, "ADR-0054: the type selector witness reaches an experiment before measured data");
                const hasAlternative = Probe.rows(control.options).some(option => option.enabled && option.token !== control.token);
                compare(control.enabled, hasAlternative, "ADR-0054: a data-free type selector is enabled only with an available alternative: " + control.objectName);
                if (!hasAlternative)
                    unavailableReason = "No other value is available for this experiment type";
            }
            wait(0);
            verify(SettingsProof.stepAnimationClock(2000), "ADR-0076: the exposed caller and its model finish pending layout transitions before refusal input");
            wait(0);
            for (const level of [data.level]) {
                Preferences.toolTipLevel = level;
                for (const mode of ["help", "refusal"]) {
                    control.popup.close();
                    verify(SettingsProof.stepAnimationClock(1000), "The previous list finishes closing and releases its input grab");
                    wait(0);
                    verify(TooltipClock.movePointer(app.contentItem, 1100, 600), "Pointer input leaves the previous caller popup");
                    const refusal = "This choice was refused. Select a supported value";
                    control.refusal = mode === "refusal" ? refusal : "";
                    verify(TooltipClock.movePointer(control, control.width / 2, control.height / 2), "Pointer input reaches the actual caller and its surrounding reason wrapper");
                    for (let frame = 0; frame < 2; ++frame) {
                        wait(0);
                        verify(SettingsProof.stepAnimationClock(1000), "ADR-0076: hover-created and retiring popups settle on the test clock");
                    }
                    wait(0);
                    const visible = SettingsProof.tooltipObjects(group).filter(t => TooltipClock.isTooltip(t) && t.visible);
                    const wantsHelp = control.ToolTip.text !== "";
                    const expected = mode === "refusal" ? refusal : unavailableReason;
                    const count = level === "Off" ? 0 : expected !== "" || wantsHelp ? 1 : 0;
                    if (visible.length !== count || (expected !== "" && !visible.every(t => t.text === expected)))
                        failures.push(control.objectName + " " + level + " " + mode + " refusal=" + control.refusal + " token=" + control.token + " popup texts=" + JSON.stringify(visible.map(t => t.text)));
                }
            }
            control.popup.close();
            control.refusal = "";
            if (control.objectName === "peak_profile.width_model")
                checkPeakWidthChoices(control);
        }
        verify(failures.length === 0, "Every real SelectorField caller preserves refusal priority and one popup owner, including custom help and reason wrappers: " + failures.join("; "));
    }
    function choosePopupToken(control, token) {
        tryCompare(control.popup, "opened", true, 2000, "The pointer opens the real selector list: " + control.objectName);
        const index = control.options.indexOf(token), list = control.popup.contentItem;
        verify(index >= 0, "The real options model contains the requested token: " + token);
        list.positionViewAtIndex(index, ListView.Contain);
        list.forceLayout();
        tryVerify(() => list.itemAtIndex(index) !== null, 2000, "The selected token has a real popup delegate");
        const entry = list.itemAtIndex(index);
        mouseClick(entry, entry.width / 2, entry.height / 2);
    }
    function checkPeakWidthChoices(control) {
        const experiment = group.experiment;
        compare(Probe.rows(control.options).map(row => row.token).sort(), ["combined", "separate"],
                "ADR-0143 offers only the combined and separate peak width models");
        compare(experiment.widthModel, "combined", "The powder fixture initially combines its peak widths");
        control.popup.enter = null;
        control.popup.exit = null;
        function select(token) {
            verify(SettingsProof.stepAnimationClock(2000), "The peak width model and its layout settle before the next selection");
            verify(waitForPolish(group), "The Peak widths selector finishes layout before input");
            const at = control.mapToItem(app.contentItem, 0, 0);
            group.x += 400 - at.x;
            group.y += 180 - at.y;
            app.update();
            verify(waitForRendering(app.contentItem), "Peak widths renders at the current pointer position");
            const point = Ui.clickPoint(control);
            verify(point !== null && control.enabled, "The Peak widths selector receives input through its exposed item");
            mouseClick(control, point.x, control.height - 8);
            choosePopupToken(control, token);
            tryCompare(control.popup, "visible", false, 2000, "The chosen peak width model closes its list");
        }
        for (const token of ["separate", "combined", "separate"]) {
            select(token);
            compare(experiment.widthModel, token, "The clicked peak width option changes the real experiment model");
            compare(control.token, token, "The selector reads back the experiment's peak width model");
        }
        const phase = experiment.microstructureTable.text(0, "structureId");
        verify(phase !== "", "The powder fixture has a phase on which to set anisotropic strain");
        compare(experiment.selectMicrostructure(phase, "strain_model", "stephens"), "",
                "The Separate fixture has a real Stephens strain model before choosing Combined");
        select("combined");
        compare(experiment.widthModel, "separate", "Combined refuses to discard the anisotropic strain model");
        compare(control.token, "separate", "The selector still shows Separate after the refusal");
        verify(/stephens/i.test(experiment.lastError), "The refusal names the retained Stephens model");
    }
    function test_declared_choice_writeback_data() {
        const data = [];
        for (const record of Inventory.callers)
            for (const [name, choice] of Object.entries(record.choices || {}))
                for (const token of choice.tokens)
                    for (const level of ["Off", "Important", "All"])
                        data.push({tag: name + "-" + token + "-" + level, record, name, choice, token, level});
        return data;
    }
    function test_declared_choice_writeback(data) {
        Preferences.toolTipDelay = 1000;
        caller(data);
        const control = selectors().find(item => item.objectName === data.name);
        verify(control !== undefined && control.visible && control.enabled, "ADR-0017/0070: the declared magnetic selector is naturally visible and actionable: " + data.name);
        compare(JSON.stringify(Probe.rows(control.options).map(row => row.token)), JSON.stringify(data.choice.tokens), "ADR-0017/0070: the selector offers exactly its declared choices: " + data.name);
        const owner = data.record.owner === "analysis" ? Session.project.analysis : Session.project.structureViewOptions;
        const start = data.choice.tokens.find(token => token !== data.token);
        owner[data.choice.property] = start;
        tryCompare(control, "token", start, 2000, "ADR-0017/0070: each selection starts from a different real owner token");
        verify(waitForPolish(control.parent), "ADR-0017/0070: the declared selector finishes layout before real pointer input");
        if (appearanceWindow) {
            Ui.scrollIntoView(control);
            tryVerify(() => Ui.exposed(control), 2000, "Moment View is reachable inside Structure Settings");
        } else {
            const at = control.mapToItem(app.contentItem, 0, 0);
            group.x += 400 - at.x;
            group.y += 180 - at.y;
            SettingsProof.endAnimationClock();
        }
        control.popup.enter = null;
        control.popup.exit = null;
        if (appearanceWindow) {
            Ui.click(test, Probe, appearanceWindow, data.name);
        } else {
            mouseClick(control, control.width / 2, control.height - 8);
        }
        choosePopupToken(control, data.token);
        tryCompare(owner, data.choice.property, data.token, 2000, "ADR-0017/0070: the selected token reaches its real model owner: " + data.name);
        tryCompare(control, "token", data.token, 2000, "ADR-0017/0070: the caller reads back its selected model token");
        tryCompare(control.popup, "visible", false, 2000, "ADR-0076: a selected token closes its actual list");
    }
}
