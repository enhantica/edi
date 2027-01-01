import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import EdiChartReference 1.0
import EdiRefreshReference 1.0
import "UiInteraction.js" as Ui
import "E04Review.js" as Review

// The owner instruction of 2026-10-02. Counts come from Qt's real series replacements;
// new curve values come independently from crysta, not from the app's own calculation.
TestCase {
    id: test
    name: "E04T9VisibleRefresh"
    when: windowShown
    property var appWindow
    Component { id: application; Main {} }
    Component {
        id: frameDriver
        Rectangle {
            width: 2; height: 2; color: "transparent"
            NumberAnimation on x { from: 0; to: 20; duration: 200; loops: Animation.Infinite }
        }
    }
    property var animation
    function init() {
        Session.closeProject();
        appWindow = application.createObject(null);
        verify(appWindow !== null, " owner redraw gate requires the production app window");
        animation = frameDriver.createObject(appWindow.contentItem);
    }
    function cleanup() {
        RefreshObserver.disarm();
        animation.destroy();
        Session.closeProject();
        appWindow.destroy();
    }
    function renderedFrames() {
        verify(waitForPolish(appWindow, 2000), " owner redraw gate drains queued layout before observing counts");
        for (let frame = 0; frame < 4; ++frame)
            verify(waitForRendering(appWindow.contentItem), " owner redraw gate observes complete rendered frames without sleeping");
    }
    function curveProblem(chart, expected) {
        const points = ChartOracle.points(ChartOracle.object(chart, "chart.series.calc"));
        if (!points.length) return "calculated curve absent";
        let high = -Infinity;
        for (const point of points) {
            if (!isFinite(point.x)) continue;
            const row = expected.x.indexOf(point.x);
            if (row < 0 || point.y !== expected.calc[row]) return "curve differs from independently requested crysta result";
            if (isFinite(point.y)) high = Math.max(high, point.y);
        }
        return high === expected.maximum ? "" : "curve loses the independently requested maximum";
    }
    function test_silicon_sepd_visible_refresh() {
        checkVisibleRefresh("D1");
    }
    function test_ncaf_wish_visible_refresh() {
        checkVisibleRefresh("D2");
    }
    function test_echidna_stress_visible_refresh() {
        checkVisibleRefresh("D3");
    }
    function checkVisibleRefresh(tag) {
        const data = ChartOracle.datasets().find(dataset => dataset.tag === tag);
        verify(data !== undefined, "The redraw check has its independently declared dataset: " + tag);
        Session.openProject(Probe.repoUrl(data.path));
        verify(Session.hasProject, " owner redraw gate opens the independent dataset");
        tryVerify(() => !Session.project.calculating, 15000, " owner redraw gate excludes initial project calculation from edit counts");
        Ui.click(test, Probe, appWindow, "appBar.tab.experiment");
        Ui.waitForWorkflowPage(test, appWindow);
        const experiment = ChartOracle.object(Ui.page(appWindow), "chart");
        verify(experiment !== null, " owner redraw gate creates the real Experiment chart");
        renderedFrames();
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        Ui.waitForWorkflowPage(test, appWindow);
        const analysis = ChartOracle.object(Ui.page(appWindow), "chart");
        verify(analysis !== null && analysis !== experiment, " owner redraw gate keeps two distinct production charts alive");
        renderedFrames();
        const slider = Ui.control(Probe, appWindow, "parameters.slider");
        const group = Review.findGroup(Ui.page(appWindow), "group.parameters");
        verify(slider !== null && slider.enabled && group && group.selected && group.selected.name === "length_a",
            " owner redraw gate changes the real selected length-a slider");
        // SwipeView can retain visible=true on an offscreen page. Clipping geometry, rather than
        // the controller's own active/visible property, independently identifies what users see.
        tryVerify(() => Ui.rendered(analysis) && !Ui.rendered(experiment), 5000,
            " owner redraw gate starts with Analysis onscreen and Experiment outside the clipped viewport");
        verify(RefreshObserver.arm(Session.project, analysis, experiment), " owner redraw gate attaches to actual calc background residual series and publication");
        const problems = [];
        let expected, edits = 0;
        const spies = {analysis: watch(analysis), experiment: watch(experiment)};
        // What happened in one chart since `before`: each series whose points changed was replaced once, the others were
        // left alone. `changed` names the curves that had to change; the residual is drawn by more than one series.
        function asked(chart, name, before, changed, when) {
            const now = state(chart, spies[name]);
            for (const curve of Object.keys(drawn)) {
                let moved = false;
                for (const series of drawn[curve]) {
                    const other = now[series].points !== before[series].points, replaced = now[series].count - before[series].count;
                    moved = moved || other;
                    if (replaced !== (other ? 1 : 0))
                        problems.push(name + " " + series + (other ? " changes" : " stays as it is") + " and is replaced " + replaced + " times " + when);
                }
                if (moved !== changed.includes(curve))
                    problems.push(name + " " + curve + (moved ? " gets other points " : " keeps its old points ") + when);
            }
        }
        function published(when) {
            ++edits;
            tryVerify(() => RefreshObserver.counts().publications >= edits && !Session.project.calculating, 15000,
                " owner redraw gate waits for the changed request's real publication");
            renderedFrames();
            const counts = RefreshObserver.counts();
            console.log(" owner redraw " + when + " " + data.tag + " " + JSON.stringify(counts));
            if (counts.publications !== edits) problems.push("publication count " + when + ": " + counts.publications);
            if (!counts.traceAvailable) problems.push("missing actual calculation-entry/exit seam: calculationStarted()/calculationFinished() on ProjectViewModel");
            else if (counts.starts !== edits || counts.finishes !== edits)
                problems.push("actual calculations " + when + ": " + counts.starts + "/" + counts.finishes);
        }
        function showPage(name, chart) {
            Ui.click(test, Probe, appWindow, "appBar.tab." + name);
            Ui.waitForWorkflowPage(test, appWindow);
            renderedFrames();
            verify(chart === ChartOracle.object(Ui.page(appWindow), "chart"), " owner redraw gate shows the retained chart rather than a replacement instance");
            if (RefreshObserver.counts().publications !== edits || RefreshObserver.counts().starts !== edits)
                problems.push("showing the " + name + " page calculates again");
        }
        // The cell length moves the peaks: the calculated and residual curves change, the background does not.
        const shownState = state(experiment, spies.experiment);
        for (let edit = 1; edit <= 2; ++edit) {
            const when = "after edit " + edit + " of the cell length";
            const before = state(analysis, spies.analysis), value = group.selected.value;
            // One real pointer click, in the selected slider's actual handle geometry. The two
            // nearby fractions keep inputs physical while making the final hidden result distinct.
            const handle = slider.handle ? slider.handle.width : 0;
            const fraction = .52 + edit * .01;
            const x = slider.leftPadding + handle / 2 + fraction * (slider.availableWidth - handle);
            mouseClick(slider, x, slider.height / 2);
            verify(group.selected.value !== value, " owner redraw gate one input actually changes the selected parameter");
            expected = ChartOracle.reference(data.path, group.selected.value);
            published(when);
            asked(analysis, "analysis", before, ["Calc", "Resid"], when);
            asked(experiment, "experiment", shownState, [], when);
            const visibleProblem = curveProblem(analysis, expected);
            if (visibleProblem) problems.push("visible " + when + ": " + visibleProblem);
        }
        let before = state(analysis, spies.analysis);
        let when = "when the page is shown after the cell length";
        showPage("experiment", experiment);
        asked(experiment, "experiment", shownState, ["Calc", "Resid"], when);
        asked(analysis, "analysis", before, [], when);
        const latestProblem = curveProblem(experiment, expected);
        if (latestProblem) problems.push("shown latest result: " + latestProblem);

        // A background value changes the background, the calculated curve that stands on it, and the residual.
        when = "when Analysis is shown again";
        showPage("analysis", analysis);
        asked(analysis, "analysis", before, [], when);
        const hidden = state(experiment, spies.experiment);
        const level = backgroundValue();
        const raised = level.value + Math.max(1, Math.abs(level.value) * 0.25);
        level.value = raised;
        compare(level.value, raised, "The background value is changed");
        when = "after an edit of the background";
        published(when);
        asked(analysis, "analysis", before, ["Calc", "Bkg", "Resid"], when);
        asked(experiment, "experiment", hidden, [], when);
        before = state(analysis, spies.analysis);
        when = "when the page is shown after the background";
        showPage("experiment", experiment);
        asked(experiment, "experiment", hidden, ["Calc", "Bkg", "Resid"], when);
        asked(analysis, "analysis", before, [], when);

        for (const problem of problems)
            console.info(" owner redraw problem " + data.tag + ": " + problem);
        verify(problems.length === 0, " owner redraw gate requires one actual calculation per change, one replacement of each visible curve whose points change, none of the others or of a hidden chart, and the same once on show: " + problems.join("; "));
    }
    readonly property var drawn: ({
        Calc: ["calc"],
        Bkg: ["bkg"],
        Resid: ["resid", "resid.band.top", "resid.band.bottom"]
    })
    Component {
        id: replacement
        SignalSpy {
            signalName: "pointsReplaced"
        }
    }
    function watch(chart) {
        const spies = {};
        for (const series of [].concat(drawn.Calc, drawn.Bkg, drawn.Resid)) {
            spies[series] = createTemporaryObject(replacement, test, {target: ChartOracle.object(chart, "chart.series." + series)});
            verify(spies[series] !== null && spies[series].valid, "The check watches the drawn series " + series);
        }
        return spies;
    }
    // The points of each drawn series, as text to compare, and how often they were set.
    function state(chart, spies) {
        const found = {};
        for (const series of Object.keys(spies))
            found[series] = {
                count: spies[series].count,
                points: JSON.stringify(ChartOracle.points(ChartOracle.object(chart, "chart.series." + series)))
            };
        return found;
    }
    function backgroundValue() {
        const experiment = Session.project.currentExperiment;
        const values = experiment.backgroundType === "line-segment" ? Probe.rows(experiment.background).map(row => row.intensity)
                                                                    : Probe.rows(experiment.backgroundTerms).map(row => row.coef);
        verify(values.length > 0, "The dataset has a background of its own");
        return values[Math.floor(values.length / 2)];
    }
}
