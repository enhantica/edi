// live_examples: The visible example filters must agree with the release vocabulary.
// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import QtQuick.Templates as Templates
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import OnboardingAcceptance 1.0
import "NativeTurn.js" as Turn
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render
import "TutorialGeometry.js" as Geometry
import "ExampleProjects.js" as Examples
import EasyApplication.Gui.Style as Style
import "TutorialWalk.js" as Walk
TestCase {
    id: test
    name: "TutorialNavigation"
    when: windowShown
    property var app
    property string gateTurnSelector: ""
    property int geometryIndex: -1
    property string placementTutorial: ""
    property string placementExample: ""
    property bool placementScanned: false
    property bool placementUnmeasured: false
    property bool placementHomeEntered: false
    property var panel
    property var chooser
    property int savedEngineThreads: -1
    property var lastTutorialRowScroll: null
    property bool tourLogOpen: false
    property bool tourFitStarted: false
    property int requiredFitStarts: 0
    Connections {
        target: Session.project ? Session.project.fit : null
        function onRunningChanged() {
            if (Session.project && Session.project.fit.running)
                ++test.requiredFitStarts;
            if (test.panel && test.panel.tutorial && test.panel.tutorial.id === "interface" && Session.project.fit.running)
                test.tourFitStarted = true;
        }
    }
    FontMetrics {
        id: chevronMetrics
    }
    property int clockTicks: 0
    Timer {
        id: sentinel
        interval: 100
        repeat: true
        onTriggered: ++test.clockTicks
    }
    // Qt runs a lone Timer on real time: the injected clock drives it only while an animation runs too.
    property bool beating: false
    property real beat: 0
    NumberAnimation on beat {
        running: test.beating || sentinel.running
        loops: Animation.Infinite
        duration: 1000
        from: 0
        to: 1
    }
    // Leaves an item out of a picture. Written by hand, its opacity would no longer follow the card in the rows after.
    Binding { id: hidden; property: "opacity"; value: 0; when: false; restoreMode: Binding.RestoreBindingOrValue }
    function hideForPicture(item) {
        hidden.target = item;
        hidden.when = true;
    }
    SignalSpy { id: recipeBackgroundReset; signalName: "modelReset" }
    SignalSpy { id: recipeBackgroundInserted; signalName: "rowsInserted" }
    SignalSpy {
        id: clicked
        signalName: "clicked"
    }
    Component {
        id: application
        Main {}
    }
    function objects(root) {
        const owned = Array.from(Probe.objectsWithProperty(root, "objectName"));
        const seen = new Set(owned);
        // Preserve both original ownership trees, deduplicating identical native
        // objects once. A repeated full-array search starves popup input polling.
        for (const item of Render.descendants(root.contentItem || root)) {
            if (!seen.has(item)) {
                seen.add(item);
                owned.push(item);
            }
        }
        return owned;
    }
    function one(root, name) {
        const found = Array.from(Probe.objectsNamed(root, name));
        compare(found.length, 1, "The actual tutorial exposes exactly one control named " + name);
        return found[0];
    }
    function initTestCase() {
        Session.closeProject();
        tourFitStarted = false;
        savedEngineThreads = Preferences.engineThreads;
        Preferences.engineThreads = 1;
        app = Ui.createTestWindow(application, 1200, 800);
        verify(app !== null, "Tutorial navigation uses the real application window");
        app.requestActivate();
        tryVerify(() => app.active, 2000, "The original tutorial window is active before user input");
        AppState.open(AppState.Page.Home);
        verify(waitForRendering(app.contentItem), "The Home entry point is rendered before tutorial input");
        const homes = Probe.objectsWithProperty(app, "introRunning");
        compare(homes.length, 1, "Startup readiness observes the original Home animation owner");
        tryCompare(homes[0], "introRunning", false, 15000, "The startup intro visibly finishes before any tutorial input; it is neither skipped nor disabled");
        panel = one(app, "tutorialPanel");
        chooser = one(app, "tutorials");
        const selections = Qt.application.arguments.filter(value => value.startsWith("TutorialNavigation::test_"));
        if (selections.length && selections.every(value => /TutorialNavigation::test_(callout_is_next_to_its_named_control|pointer_faces_and_reaches_the_named_control):/.test(value)))
            reach(0);
        if (selections.length && selections.every(value => /::test_field_(has_an_explicit_group_and_tab_predecessor|pointer_aims_at_the_input_center):/.test(value))) {
            const first = /:([^:]+)-(\d+)$/.exec(selections[0]);
            verify(first !== null, "Placement fixture setup retains the exact selected lesson and step identity");
            const steps = scripts().find(entry => entry.id === first[1]).steps;
            preparePlacementTutorial(first[1], stepExample(first[1], steps, Number(first[2]) - 1));
        }
    }
    function placementRow() {
        return /^test_field_(has_an_explicit_group_and_tab_predecessor|pointer_aims_at_the_input_center)$/.test(test.qtest_results.functionName);
    }
    function sequentialTourRow() {
        return /^test_(callout_is_next_to_its_named_control|pointer_faces_and_reaches_the_named_control|elapsed_time_never_advances_the_tour|tour_omits_expected_state_lines)$/.test(test.qtest_results.functionName);
    }
    function init() {
        gateTurnSelector = Turn.begin(test, Probe);
        // The rows that place a single card leave their lesson running for the next one of them.
        if (!placementRow() && placementTutorial !== "") {
            endLesson();
            OnboardingProbe.stopClock();
        } else if (!sequentialTourRow() && !placementRow() && geometryIndex >= 0) {
            resetContext();
        }
        tourFitStarted = false;
        requiredFitStarts = 0;
        const viewport = /@(\d+)x(\d+)$/.exec(test.qtest_results.dataTag);
        app.width = viewport ? Number(viewport[1]) : 1200;
        app.height = viewport ? Number(viewport[2]) : 800;
        if ((!sequentialTourRow() || geometryIndex < 0) && !placementRow())
            AppState.open(AppState.Page.Home);
        app.requestActivate();
        tryVerify(() => app.active, 2000, "Each row receives the same original active tutorial window");
    }
    function resetContext() {
        sentinel.stop();
        beating = false;
        lessonWalking = false;
        if (tourLogOpen)
            OnboardingProbe.finishHostLog();
        tourLogOpen = false;
        OnboardingProbe.stopClock();
        clicked.target = null;
        if (panel && panel.visible)
            panel.stop();
        if (app) {
            for (const dialog of Probe.visibleDialogs(app))
                if (dialog.contentItem)
                    SettingsProof.key(dialog.contentItem, Qt.Key_Escape);
            OnboardingProbe.incubate(app);
        }
        // The assistant a lesson opened stays open, as a user's would, and covers the sidebar of the next row.
        Preferences.assistantShown = false;
        Session.closeProject();
        geometryIndex = -1;
        placementTutorial = "";
    }
    function endLesson() {
        resetContext();
        OnboardingProbe.startClock();
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            return panel.tutorial === null;
        }, 2000, "The previous original popup fully closes before the next isolated lesson context begins");
    }
    function cleanup() {
        if (!sequentialTourRow() && !placementRow())
            resetContext();
        else if (placementRow()) {
            for (const dialog of Probe.visibleDialogs(app))
                if (dialog.contentItem)
                    SettingsProof.key(dialog.contentItem, Qt.Key_Escape);
            OnboardingProbe.advanceClock(1000);
            OnboardingProbe.incubate(app);
        }
        Turn.end(gateTurnSelector);
    }
    function cleanupTestCase() {
        resetContext();
        if (savedEngineThreads >= 0) Preferences.engineThreads = savedEngineThreads;
        if (app)
            app.destroy();
        app = null;
        panel = null;
        chooser = null;
    }
    // While one card gives way to the next the app takes no press, so the user's comes after it (AppState.cardMoving).
    function waitForCard() {
        tryVerify(() => {
            if (AppState.cardMoving) {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
            }
            return !AppState.cardMoving;
        }, cardLimit, "The change to the next card ends before the user's press");
    }
    function press(item, why, startsFit, settle = true) {
        waitForCard();
        tryVerify(() => item.visible && item.enabled && Ui.exposed(item), 2000, "The real tutorial action is exposed and enabled: " + why);
        verify(waitForPolish(item), "Tutorial input follows its control's layout: " + why);
        app.update();
        clicked.target = item;
        clicked.clear();
        verify(clicked.valid, "Tutorial navigation uses a button's real clicked signal: " + why);
        const point = Ui.clickPoint(item);
        verify(point !== null, "Tutorial input stays in the visible control rectangle: " + why);
        mouseClick(item, point.x, point.y);
        compare(clicked.count, 1, "One user click reaches the real tutorial action: " + why);
        if (settle)
            settleTour(startsFit ? item : null);
    }
    function settleTour(polishTarget) {
        const fitting = () => Session.project?.fit.running || Session.project?.fit.waitingForData;
        const fitWasActive = fitting();
        OnboardingProbe.advanceClock(1000);
        OnboardingProbe.advanceClock(1000);
        // The fit can keep the window busy for more than the ordinary transition budget.
        const limit = !polishTarget && (fitWasActive || fitting()) ? 20000 : 5000;
        verify(waitForPolish(polishTarget || app, limit), "The injected transition settles its clicked control during a fit and the whole window for ordinary inputs");
    }
    // The list makes the rows below its visible part while the app is idle.
    function tutorialRow(id) {
        const name = "tutorials.row." + id;
        tryVerify(() => {
            OnboardingProbe.incubate(app);
            return Array.from(Probe.objectsNamed(chooser, name)).length > 0;
        }, 5000, "The Tutorials list makes the row of " + id);
        return one(chooser, name);
    }
    function showTutorialRow(row) {
        const table = one(chooser, "tutorials.list");
        fuzzyCompare(table.height, Math.min(6.5 * table.tableRowHeight, chooser.listRoom), 0.1, "The Tutorials viewport shows up to six and a half rows within the available dialog room");
        function fullyVisible() {
            const rect = Geometry.rect(row, table);
            return rect.y >= -1 && rect.y + rect.height <= table.height + 1;
        }
        const before = table.contentY;
        let wheels = 0;
        // Real wheel input changes the viewport; no delegate or selected-row property is set.
        for (let attempt = 0; attempt < table.count * 4 && !fullyVisible(); ++attempt) {
            const direction = Geometry.rect(row, table).y < 0 ? 360 : -360;
            mouseWheel(table, table.width / 2, table.height / 2, 0, direction, Qt.NoButton, Qt.NoModifier, 0);
            ++wheels;
            settleTour();
        }
        verify(fullyVisible(), "The requested tutorial row is fully inside the real list viewport before its click");
        lastTutorialRowScroll = {before: before, after: table.contentY, wheels: wheels};
    }
    function clickTutorialRow(row, fraction) {
        showTutorialRow(row);
        verify(waitForPolish(row), "The tutorial row finishes layout before pointer input");
        verify(Ui.exposed(row) && row.enabled, "The actual tutorial row is exposed and enabled");
        mouseClick(row, row.width * fraction, row.height / 2, Qt.LeftButton, Qt.NoModifier, 0);
    }
    function tagChips(row) {
        return Render.descendants(row).filter(item => item.radius > 0 && item.border !== undefined && item.border.width > 0 && item.ink !== undefined && Render.texts(item).length > 0);
    }
    // The row's colours, read from the whole window: a grab of a list's row alone shows another place of the window.
    function rowColours(row) {
        const root = Ui.windowRoot(app), image = grabImage(root), scale = image.width / root.width, box = Geometry.rect(row, root);
        const colours = [];
        for (let x = 0.05; x < 1; x += 0.1)
            for (let y = 0.1; y < 1; y += 0.2)
                colours.push(String(image.pixel(Math.floor((box.x + x * box.width) * scale), Math.floor((box.y + y * box.height) * scale))));
        return colours.join();
    }
    function hoverTreatment(row) {
        mouseMove(app.contentItem, 1, 1, 0);
        OnboardingProbe.advanceClock(1000);
        app.update();
        verify(waitForRendering(row), "The unhovered Examples-style row is rendered");
        const before = rowColours(row);
        mouseMove(row, row.width * 0.85, row.height / 2, 0);
        OnboardingProbe.advanceClock(1000);
        app.update();
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            return rowColours(row) !== before;
        }, 2000, "Pointer hover visibly highlights an actionable row");
        const areas = Probe.objectsWithProperty(row, "cursorShape");
        verify(areas.some(item => item.cursorShape === Qt.PointingHandCursor && (item.containsMouse || item.hovered)), "The hovered row shows the same pointing-hand cursor as Examples");
    }
    function start(id, inspectIntroduction = null) {
        const links = Probe.objectsWithProperty(app, "text").filter(item => item.visible && item.text === "Tutorials" && typeof item.clicked === "function");
        compare(links.length, 1, "The tour starts through the Home Tutorials link");
        // The injected clock completes popup transitions without waiting for wall time.
        OnboardingProbe.startClock();
        settleTour();
        press(links[0], "Home Tutorials");
        OnboardingProbe.advanceClock(1000);
        tryCompare(chooser, "opened", true, 2000, "Home opens the real Tutorials chooser");
        const popupButton = chooser.standardButton(Dialog.Close);
        verify(popupButton !== null && popupButton.flat, "The popup supplies the independent light-button component reference");
        clickTutorialRow(tutorialRow(id), 0.5);
        OnboardingProbe.advanceClock(1000);
        settleTour();
        tryCompare(chooser, "visible", false, 2000, "The chooser closes before tutorial navigation");
        tryCompare(panel, "opened", true, 2000, "The selected tutorial opens before navigation");
        if (panel.introducing) {
            tryVerify(() => {
                settleTour();
                return panel.introShown && !panel.settling && panel.opacity === 1;
            }, cardLimit, "The introduction's original modal controls finish appearing before input");
            if (inspectIntroduction !== null)
                inspectIntroduction();
            press(one(panel, "tutorial.start"), "Start the tutorial from its introduction");
            tryVerify(() => {
                settleTour();
                // Until it has settled, the card still lies where the introduction was, over the first step's control.
                return panel.underway && panel.shownStep === panel.firstStep && !panel.settling && panel.opacity === 1;
            }, cardLimit, "The introduction's Start reaches the first authored card");
        }
    }
    function progress(number, total, fast = false) {
        const label = one(panel, "tutorial.progress"), expected = "Step " + number + " of " + total;
        tryVerify(() => {
            if (fast && label.text === expected)
                return true;
            OnboardingProbe.advanceClock(fast ? 150 : 16);
            OnboardingProbe.incubate(app);
            return label.text === expected;
        }, cardLimit, "Every actual navigation input publishes the requested step and total after its injected transition");
    }
    function next(number, total) {
        press(one(panel, "tutorial.next"), "Next at step " + (number - 1));
        progress(number, total);
    }
    function tourSteps(id = "interface") {
        // The script is content under test, never a source for expected geometry or behavior.
        const entries = scripts();
        const tour = entries.find(entry => entry.id === id);
        verify(tour && tour.steps.length > 1, "The selected tour has a nonempty sequence of written controls");
        return tour.steps;
    }
    function reach(index) {
        const reuse = sequentialTourRow() && geometryIndex >= 0 && index >= geometryIndex;
        if (!reuse) {
            if (panel.visible)
                panel.stop();
            verify(Session.openProject(SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"))), "A populated real project exposes every workflow control for callout placement");
            AppState.open(AppState.Page.Home);
            finishPages();
            settleTour();
            start("interface");
            geometryIndex = 0;
        }
        const steps = tourSteps();
        verify(index < steps.length, "The requested tour step exists in the shipped script");
        progress(geometryIndex + 1, steps.length);
        for (let n = geometryIndex + 1; n <= index; ++n)
            next(n + 1, steps.length);
        geometryIndex = index;
        finishPages();
        verify(waitForPolish(app), "The callout and target finish their layout before scene measurement");
        return steps[index];
    }
    function finishPages() {
        OnboardingProbe.advanceClock(1000);
        tryVerify(() => {
            // Spend each readiness poll incubating real pages, rather than adding
            // a timer gap after every small incubation slice.
            for (let slice = 0; slice < 10 && app.pagesBuilt !== app.pagesWanted; ++slice)
                OnboardingProbe.incubate(app);
            return app.pagesBuilt === app.pagesWanted;
        }, 5000, "The actual asynchronous workflow pages finish incubating before tutorial state is checked");
    }
    function target(name) {
        const matches = Array.from(Probe.visualObjectsNamed(Ui.windowRoot(app), name, false)).filter(item => Ui.rendered(item));
        compare(matches.length, 1, "A visible named target is measured independently of the tour locator: " + name);
        return matches[0];
    }
    function targetRows() {
        return tourSteps().map((step, index) => ({
                    tag: String(index + 1) + "-" + step.target,
                    index: index,
                    target: step.target
                })).filter(row => row.target);
    }
    function test_callout_is_next_to_its_named_control_data() {
        const rows = [];
        for (const size of [[1200, 800], [1440, 1000]])
            for (const target of targetRows())
                rows.push({tag: target.tag + "@" + size[0] + "x" + size[1], index: target.index,
                    width: size[0], height: size[1]});
        return rows;
    }
    function test_callout_is_next_to_its_named_control(data) {
        const step = reach(data.index);
        compare(app.width, data.width, "Each geometry row observes its declared actual window width");
        compare(app.height, data.height, "Each geometry row observes its declared actual window height");
        verify(waitForPolish(app), "Callout placement responds to the actual resized window");
        if (mainAreaStep(step)) {
            pageAreaCallout(step);
            return;
        }
        const item = target(step.target);
        const bodyBox = test.bodyBox(), targetBox = Geometry.rect(item, app.contentItem);
        const anchor = calloutAnchor(step.target, targetBox);
        const reference = calloutReference(step, targetBox);
        const gap = Math.max(Geometry.distance(bodyBox, anchor), Geometry.distance(bodyBox, reference));
        verify(Geometry.overlap(bodyBox, targetBox) <= 0.05 * Math.min(bodyBox.width * bodyBox.height, targetBox.width * targetBox.height), "An adjacent callout does not obscure the control it explains");
        verify(gap <= 2 * one(panel, "tutorial.text").font.pixelSize, "A callout is within two text heights of its anchor: " + step.target + " gap=" + gap);
    }
    function test_pointer_faces_and_reaches_the_named_control_data() {
        return targetRows();
    }
    function bodyBox() {
        const origin = panel.contentItem.mapToItem(app.contentItem, -panel.leftPadding, -panel.topPadding);
        return {
            x: origin.x,
            y: origin.y,
            width: panel.width,
            height: panel.height
        };
    }
    function wholeViewStep(step) {
        return ["structure.view.plot", "chart.view.main", "measCalc.points", "correlations.grid",
                "scanView.stacked", "scanView.map", "evolution.view"].includes(step.target);
    }
    function calloutReference(step, controlBox) {
        // ADR-0120 frames the entire view when the step describes the view itself.
        // Read the tab strip and main content edges independently of the callout locator.
        if (!wholeViewStep(step))
            return controlBox;
        const main = Ui.page(app)?.item?.pageViewItem;
        verify(main && main.bar, "The whole-view step has its visible main view and tab strip: " + step.target);
        const content = Geometry.rect(main, app.contentItem), tabs = Geometry.rect(main.bar, app.contentItem);
        const top = tabs.y + tabs.height, bottom = content.y + content.height;
        verify(content.width > 0 && bottom > top, "The framed view has room below its tabs");
        const view = Qt.rect(content.x, top, content.width, bottom - top);
        const frame = targetFrame();
        for (const edge of ["left", "right", "top", "bottom"])
            fuzzyCompare(frame[edge], view[edge], 1, "The outline follows the whole view at its " + edge + " edge");
        compare(Geometry.overlap(bodyBox(), view), 0, "The callout leaves the whole framed view clear");
        return view;
    }
    function verifyPointerTarget(step, pointer, rect) {
        const card = bodyBox();
        if (!wholeViewStep(step)) {
            verify(Geometry.pointDistance(pointer.tip, rect) <= 2 * one(panel, "tutorial.text").font.pixelSize,
                   "The painted pointer reaches the visible named control: " + JSON.stringify({step: step.target, tip: pointer.tip, card: card, target: rect}));
            return;
        }
        // ADR-0120: the arrow reaches the middle of the facing edge, within 2 px.
        const midpoint = Geometry.center(rect);
        if (pointer.horizontal) {
            const left = card.x + card.width <= rect.x;
            verify(left || card.x >= rect.right, "The horizontal arrow comes from beside the framed view: " + step.target);
            midpoint.x = left ? rect.x : rect.right;
        } else {
            const above = card.y + card.height <= rect.y;
            verify(above || card.y >= rect.bottom, "The vertical arrow comes from above or below the framed view: " + step.target);
            midpoint.y = above ? rect.y : rect.bottom;
        }
        verify(Math.hypot(pointer.tip.x - midpoint.x, pointer.tip.y - midpoint.y) <= 2,
               "The painted tip is within 2 px of the facing view edge midpoint: " + JSON.stringify({step: step.target, tip: pointer.tip, midpoint: midpoint, card: card, view: rect}));
    }
    function outline() {
        const shapes = Render.descendants(panel.background).filter(item => OnboardingProbe.inheritsType(item, "QQuickShape"));
        compare(shapes.length, 1, "The box and pointer are painted by one shape item");
        const shape = shapes[0], paths = Array.from(shape.data).filter(item => item.fillColor !== undefined && item.strokeColor !== undefined);
        compare(paths.length, 1, "The callout has exactly one filled and stroked outline, without a triangle seam");
        compare(shape.preferredRendererType, Shape.CurveRenderer, "The single callout outline uses Qt's smooth curve renderer");
        compare(paths[0].strokeWidth, 1, "The callout uses the agreed one-pixel border");
        compare(paths[0].fillColor.a, 1, "The callout background colour is fully opaque");
        compare(shape.opacity, 1, "The single shape does not make its opaque background translucent");
        return {
            shape: shape,
            path: paths[0]
        };
    }
    function paintedPointer(expectAbsent = false) {
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            return panel.opened && !panel.settling && panel.shownStep === panel.step && panel.opacity === 1;
        }, cardLimit, "The original callout finishes fading and settling before its actual outline is measured");
        // The app bar lies above the window's content: the whole window is the scene a pointer to it is painted in.
        const surface = outline().shape, scene = Ui.windowRoot(app), bounds = Geometry.rect(scene, app.contentItem);
        const placed = bodyBox(), body = Object.assign({}, placed, {x: placed.x - bounds.x, y: placed.y - bounds.y});
        // The path's pointer extends beyond the Shape item's body rectangle.
        // Capture scene pixels, then census the actual Qt path bounds including its stroke.
        const pathBounds = surface.boundingRect;
        const pathBox = Geometry.rect(surface, scene);
        const pathRect = surface.mapToItem(scene, pathBounds.x, pathBounds.y, pathBounds.width, pathBounds.height);
        const ink = surface.mapToItem(scene, pathBounds.x - 2, pathBounds.y - 2, pathBounds.width + 4, pathBounds.height + 4);
        app.update();
        verify(waitForRendering(scene), "The single callout outline is rendered before silhouette measurement");
        const painted = sceneCapture.grab(test, scene);
        let baseline;
        try {
            hideForPicture(surface);
            app.update();
            verify(waitForRendering(scene), "The pointer observer captures the actual underlying scene");
            baseline = sceneCapture.grab(test, scene);
        } finally {
            hidden.when = false;
        }
        const sx = painted.width / scene.width, sy = painted.height / scene.height;
        const margin = expectAbsent ? 2 : 0;
        const bodyLeft = expectAbsent ? Math.ceil((body.x - margin) * sx) : Math.floor(body.x * sx);
        const bodyTop = expectAbsent ? Math.ceil((body.y - margin) * sy) : Math.floor(body.y * sy);
        const bodyRight = Math.ceil((body.x + body.width + margin) * sx);
        const bodyBottom = Math.ceil((body.y + body.height + margin) * sy);
        // A fractional body edge can paint one pixel of antialiased stroke
        // outside its rectangle. Count the full silhouette only on sides
        // where the actual Shape path extends beyond that ordinary stroke.
        const extendsLeft = pathRect.x < pathBox.x - 2;
        const extendsRight = pathRect.x + pathRect.width > pathBox.x + pathBox.width + 2;
        const extendsTop = pathRect.y < pathBox.y - 2;
        const extendsBottom = pathRect.y + pathRect.height > pathBox.y + pathBox.height + 2;
        let left = painted.width, right = -1, top = painted.height, bottom = -1;
        for (let y = Math.max(0, Math.floor(ink.y * sy)); y < Math.min(painted.height, Math.ceil((ink.y + ink.height) * sy)); ++y) {
            for (let x = Math.max(0, Math.floor(ink.x * sx)); x < Math.min(painted.width, Math.ceil((ink.x + ink.width) * sx)); ++x) {
                // Skip the exact body texel interval once per row, instead of
                // allocating/intersecting a rectangle for every interior pixel.
                if (y >= bodyTop && y < bodyBottom && x >= bodyLeft && x < bodyRight) {
                    x = bodyRight - 1;
                    continue;
                }
                if (!expectAbsent && !((x < bodyLeft && extendsLeft) || (x >= bodyRight && extendsRight)
                    || (y < bodyTop && extendsTop) || (y >= bodyBottom && extendsBottom)))
                    continue;
                if (painted.pixel(x, y) === baseline.pixel(x, y))
                    continue;
                left = Math.min(left, x);
                right = Math.max(right, x);
                top = Math.min(top, y);
                bottom = Math.max(bottom, y);
            }
        }
        if (expectAbsent) {
            verify(right < left && bottom < top, "A whole-page instruction paints no pointer toward empty space");
            return null;
        }
        verify(right > left && bottom > top, "The one outline paints a real pointer outside its box: " + JSON.stringify({
            side: panel.side, missing: panel.targetMissing, control: panel.placedTargetRect, card: placed}));
        const box = {
            x: bounds.x + left / sx,
            y: bounds.y + top / sy,
            width: (right - left + 1) / sx,
            height: (bottom - top + 1) / sy
        };
        const a = Geometry.center(box), b = Geometry.center(placed), horizontal = Math.abs(a.x - b.x) / body.width > Math.abs(a.y - b.y) / body.height;
        const positive = horizontal ? a.x > b.x : a.y > b.y;
        function crop(image) {
            return {
                width: right - left + 1,
                height: bottom - top + 1,
                pixel: (x, y) => image.pixel(left + x, top + y)
            };
        }
        // The tip is the middle of the outermost painted row: a pixel of the card's edge can widen the box.
        const outer = horizontal ? (positive ? right : left) : (positive ? bottom : top), along = [];
        for (let at = horizontal ? top : left; at <= (horizontal ? bottom : right); ++at)
            if (horizontal ? painted.pixel(outer, at) !== baseline.pixel(outer, at) : painted.pixel(at, outer) !== baseline.pixel(at, outer))
                along.push(at);
        const middle = (along[0] + along[along.length - 1] + 1) / 2;
        verify(Geometry.pointerTapers(crop(painted), crop(baseline), horizontal, positive), "The single outline's painted pointer tapers toward the control");
        return {
            box: box,
            horizontal: horizontal,
            intersects: target => {
                for (let y = top; y <= bottom; ++y)
                    for (let x = left; x <= right; ++x) {
                        const px = bounds.x + x / sx, py = bounds.y + y / sy;
                        if (px >= target.x && px < target.x + target.width && py >= target.y && py < target.y + target.height && painted.pixel(x, y) !== baseline.pixel(x, y))
                            return true;
                    }
                return false;
            },
            tip: {
                x: horizontal ? (positive ? box.x + box.width : box.x) : bounds.x + middle / sx,
                y: horizontal ? bounds.y + middle / sy : (positive ? box.y + box.height : box.y)
            }
        };
    }
    function test_pointer_faces_and_reaches_the_named_control(data) {
        const step = reach(data.index);
        if (mainAreaStep(step)) {
            pageAreaCallout(step);
            return;
        }
        const pointer = paintedPointer();
        const control = Geometry.rect(target(step.target), app.contentItem);
        calloutAnchor(step.target, control, pointer);
        const targetBox = calloutReference(step, control);
        verify(Geometry.distance(pointer.box, bodyBox()) <= 3, "The actual pointer joins the callout boundary");
        verifyPointerTarget(step, pointer, targetBox);
    }
    function test_callout_is_one_opaque_curve_outline() {
        reach(1);
        paintedPointer();
        verify(!Array.from(Probe.objectsNamed(app, "tutorial.pointer")).some(item => OnboardingProbe.inheritsType(item, "QQuickShape") && item !== outline().shape), "No separately painted triangle remains under the single outline");
    }
    function plainCalloutIcon(button, state) {
        // The icon belongs to contentItem. Only its background subtree is chrome.
        const pointed = ["hovered", "pressed"].includes(state);
        let tinted = 0;
        for (const item of Render.descendants(button.background)) {
            let opacity = 1;
            for (let parent = item; parent; parent = parent.parent)
                opacity *= parent.opacity;
            if (!Ui.rendered(item) || opacity <= 0)
                continue;
            // ADR-0120 point 3: only the pointer, a press or the keyboard focus tints a button.
            if (pointed && item.color !== undefined && item.color.a > 0) {
                ++tinted;
                compare(item.color, Qt.color("#F6DEB8"), "Callout navigation has the light theme's amber tint in its " + state + " state");
            } else
                verify(item.color === undefined || item.color.a === 0, "Callout navigation has no background fill in its " + state + " state");
            verify(item.border === undefined || item.border.width === 0 || item.border.color.a === 0, "Callout navigation has no painted border in its " + state + " state");
            verify(item.fillColor === undefined || item.fillColor.a === 0, "Callout navigation has no shape fill in its " + state + " state");
            verify(item.strokeColor === undefined || item.strokeWidth === 0 || item.strokeColor.a === 0, "Callout navigation has no shape outline in its " + state + " state");
            verify(item.source === undefined || String(item.source) === "", "Callout navigation does not substitute an image for its forbidden background");
        }
        compare(tinted, pointed ? 1 : 0, "The pointer and a press each tint the button: " + state);
    }
    // The tooltips of Stop, Back and Next, on a card and on the status bar's strip.
    function actionTip(action) {
        if (action === "stop")
            return panel.atEnd ? "Finish the tutorial (Esc)" : "Stop the tutorial (Esc)";
        return action === "back" ? "Previous step (Left arrow)" : "Next step (Right arrow)";
    }
    function handler(button, type) {
        const matches = Array.from(button.data).filter(item => OnboardingProbe.inheritsType(item, type));
        compare(matches.length, 1, "The icon button has one input handler of this type: " + type);
        return matches[0];
    }
    function test_navigation_uses_icon_buttons_with_tooltips() {
        start("interface");
        const symbols = { back: "ed:back", next: "ed:continue", stop: "ed:close" };
        for (const action of ["back", "next", "stop"]) {
            const button = one(panel, "tutorial." + action);
            verify(button.visible && !Render.texts(button).some(label => /[a-z]/i.test(label.text)), "Tour actions are visible icon buttons without text labels: " + action);
            compare(button.keyIcon, symbols[action], "Tour navigation paints its close or directional chevron icon: " + action);
            compare(button.Accessible.name, action[0].toUpperCase() + action.slice(1), "Every tour icon names its exact action");
            compare(button.ToolTip.text, actionTip(action), "Every tour icon has its exact action tooltip");
            compare(button.Accessible.role, button.clickable ? Accessible.Button : Accessible.NoRole, "Tour icons are buttons to a screen reader while they can act");
            plainCalloutIcon(button, button.clickable ? "normal" : "disabled");
            if (button.clickable) {
                mouseMove(button, button.width / 2, button.height / 2, 0);
                settleTour();
                verify(handler(button, "QQuickHoverHandler").hovered, "The no-background witness reaches the icon's actual hovered state");
                plainCalloutIcon(button, "hovered");
                mousePress(button, button.width / 2, button.height / 2, Qt.LeftButton, Qt.NoModifier, 0);
                try {
                    settleTour();
                    verify(handler(button, "QQuickTapHandler").pressed, "The no-border witness reaches the icon's actual pressed state");
                    plainCalloutIcon(button, "pressed");
                } finally {
                    // Release outside the control so this style witness cannot navigate.
                    mouseMove(app.contentItem, 1, 1, 0);
                    mouseRelease(app.contentItem, 1, 1, Qt.LeftButton, Qt.NoModifier, 0);
                }
            }
            mouseMove(app.contentItem, 1, 1, 0);
            settleTour();
        }
        const back = Geometry.rect(one(panel, "tutorial.back"), panel.contentItem), forward = Geometry.rect(one(panel, "tutorial.next"), panel.contentItem), stop = Geometry.rect(one(panel, "tutorial.stop"), panel.contentItem);
        verify(stop.x < back.x && back.x < forward.x && Math.abs(stop.y - forward.y) <= 1, "Stop, Back and Next share one bottom row in that order");
        const stopGap = back.x - stop.x - stop.width, nextGap = forward.x - back.x - back.width;
        verify(stopGap >= 0 && nextGap >= 0, "The callout navigation buttons do not overlap");
        fuzzyCompare(stopGap, nextGap, 1, "The callout uses equal Stop/Back and Back/Next gaps");
        verify(Math.abs(forward.x + forward.width - panel.contentItem.width) <= 1, "The callout's navigation group is aligned at the bottom right");
        const total = tourSteps().length;
        next(2, total);
        press(one(panel, "tutorial.back"), "Back");
        progress(1, total);
        press(one(panel, "tutorial.stop"), "Stop");
        tryCompare(panel, "visible", false, 2000, "The Stop icon actually ends the tour");
    }
    function test_arrow_keys_navigate_and_escape_stops() {
        start("interface");
        const total = tourSteps().length;
        keyClick(Qt.Key_Right, Qt.NoModifier, 0);
        progress(2, total);
        waitForCard();
        keyClick(Qt.Key_Left, Qt.NoModifier, 0);
        progress(1, total);
        waitForCard();
        keyClick(Qt.Key_Escape, Qt.NoModifier, 0);
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            return !panel.visible;
        }, cardLimit, "Escape stops the tour through actual keyboard input");
        verify(!Session.hasProjectSetAside, "Escape also releases the tour's temporary-project ownership");
    }
    function test_progress_is_at_the_step_title_right() {
        start("lesson-2.1");
        const steps = scripts().find(entry => entry.id === "lesson-2.1").steps;
        next(2, steps.length);
        const title = one(panel, "tutorial.title"), progressLabel = one(panel, "tutorial.progress");
        compare(title.text, steps[1].title, "The callout paints the current step's own title");
        const a = Geometry.rect(title, panel.contentItem), b = Geometry.rect(progressLabel, panel.contentItem);
        verify(Math.abs(Geometry.center(a).y - Geometry.center(b).y) <= 1 && b.x >= a.x + a.width, "Step N of M shares the title row to its right");
        const available = progressLabel.width - (progressLabel.leftPadding || 0) - (progressLabel.rightPadding || 0);
        const inset = progressLabel.horizontalAlignment === Text.AlignRight ? available - progressLabel.contentWidth : progressLabel.horizontalAlignment === Text.AlignHCenter ? (available - progressLabel.contentWidth) / 2 : 0;
        const textRight = progressLabel.mapToItem(panel.contentItem, (progressLabel.leftPadding || 0) + inset + progressLabel.contentWidth, 0).x;
        verify(Math.abs(textRight - panel.contentItem.width) <= 1, "Progress text ends at the title row's trailing edge regardless of the label's anchoring strategy");
    }
    function test_invisible_target_has_an_explained_panel_fallback() {
        endLesson();
        reach(0);
        const item = target(tourSteps()[0].target);
        const name = item.objectName;
        try {
            item.objectName = "missing-tutorial-target-witness";
            compare(requiredTargetItems(name).length, 0, "The scene has no control matching the authored target");
            panel.show();
            // ADR-0064 suppresses a card when there is no target, group or via control.
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                return !panel.settling && panel.opacity === 0 && !panel.outlineBox?.visible &&
                       !Array.from(Probe.objectsNamed(app, "tutorial.pointer")).some(item => Ui.rendered(item));
            }, cardLimit, "A missing app-bar target leaves no visible card or stale outline");
        } finally {
            item.objectName = name;
        }
        panel.show();
        settleCard();
        verify(panel.opacity === 1 && panel.outlineBox?.visible,
               "The same step resumes its visible frame and card when its target returns");
    }
    function test_elapsed_time_never_advances_the_tour_data() {
        return targetRows();
    }
    function test_elapsed_time_never_advances_the_tour(data) {
        reach(data.index);
        const total = tourSteps().length;
        OnboardingProbe.startClock();
        clockTicks = 0;
        sentinel.start();
        try {
            OnboardingProbe.advanceClock(60000);
            verify(clockTicks > 0, "The injected clock actually fires QML timers during the no-auto-advance witness");
            progress(data.index + 1, total);
        } finally {
            sentinel.stop();
        }
        if (data.index + 1 < total) {
            next(data.index + 2, total);
            geometryIndex = data.index + 1;
        }
    }
    function test_tour_visits_every_workflow_page_data() {
        return [1, 2, 3, 4].map(part => ({tag: `part-${part}`, part: part}));
    }
    function test_tour_visits_every_workflow_page(data) {
        reach(0);
        const steps = tourSteps(), total = steps.length;
        for (const page of Object.keys(workflowPages))
            verify(steps.some(step => step.page === page), "The Interface tour visits every workflow page instead of describing all of them from Home: " + page);
        // One part goes from the fit to the correlations, which only a fit gives.
        const fit = steps.findIndex(step => step.check === "fit-done"), after = steps.findIndex(step => step.target === "correlations.grid") + 1;
        verify(fit > 0 && after > fit, "The tour fits before it shows the correlations");
        const borders = [0, Math.ceil(fit / 2), fit, after, total - 1], from = borders[data.part - 1], to = borders[data.part];
        selectAuthoredStep(from);
        panel.show();
        settleTour();
        finishPages();
        for (let index = from; index <= to; ++index) {
            progress(index + 1, total);
            compare(app.appBarCentralTabs.currentIndex, workflowPages[steps[index].page], "Each step of the tour is shown on its own page: " + (index + 1));
            if (index < to)
                next(index + 2, total);
        }
    }
    function noStateHint() {
        const text = Ui.text(panel.contentItem);
        verify(!/You should see/i.test(text), "Callouts never display the former proactive expected-state line");
        verify(!/Not yet:/i.test(text), "Next performs an action instead of ever displaying an unmet-state hint");
    }
    function test_tour_omits_expected_state_lines_data() {
        return targetRows();
    }
    function test_tour_omits_expected_state_lines(data) {
        reach(data.index);
        noStateHint();
    }
    function test_lesson_starts_without_a_state_hint_data() {
        return ["lesson-2.1", "lesson-3.2"].map(id => ({
                    tag: id,
                    tutorial: id
                }));
    }
    function test_lesson_starts_without_a_state_hint(data) {
        start(data.tutorial);
        finishPages();
        noStateHint();
    }
    property int lessonFitStarts: 0
    property bool lessonWalking: false
    property bool lessonOpenedFileDialog: false
    Connections {
        target: Session.project ? Session.project.fit : null
        function onRunningChanged() {
            if (test.lessonWalking && Session.project.fit.running)
                ++test.lessonFitStarts;
        }
    }
    Timer {
        interval: 1
        repeat: true
        running: test.lessonWalking
        onTriggered: {
            if (SettingsProof.projectFileDialogs(test.app, true).length || Probe.objectsWithProperty(test.app, "selectedFile").some(item => item.visible))
                test.lessonOpenedFileDialog = true;
        }
    }
    function test_tour_preserves_the_set_aside_project_data() {
        // The tour is walked in parts, each around a saved project of its own. A part starts where the one before ended:
        // all but the last end with Stop, the last finishes the tour. The Analysis page is slow to open: fewer steps there.
        const ends = [1, 6, 11, 16, 21, 24, 26, 29, 32, 34, 37, tourSteps().length], rows = [{tag: "stop", from: 1, to: 1}];
        for (let part = 1; part < ends.length; ++part)
            rows.push({tag: String(part), from: ends[part - 1], to: ends[part]});
        return rows;
    }
    function test_tour_preserves_the_set_aside_project(data) {
        // Accident: inspecting the interface while a saved project has unsaved work.
        verify(Session.openProject(SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"))), "The tour accident starts with a saved user project");
        tryCompare(Session.project, "calculating", false, 5000, "The user project is ready before the tour accident");
        Session.project.description = "unsaved work before inspecting the interface";
        OnboardingProbe.rememberProject(Session.project);
        const path = Session.project.path, location = Session.projectLocation, needsSaveAs = Session.needsSaveAs;
        const folder = Session.projectDirectoryUrl(path);
        const bytes = JSON.stringify(SettingsProof.projectFolderBytes(folder));
        AppState.open(AppState.Page.Home);
        start("interface");
        verify(!OnboardingProbe.isRemembered(Session.project), "The Interface tour opens its own temporary project, never the user's project");
        verify(OnboardingProbe.rememberedAlive(), "Entering the tour keeps the user's actual project alive");
        verify(Session.project.path !== path, "The tour's LBCO example has its own backing directory");
        compare(Session.project.currentStructure.name, "lbco", "The Interface tour opens the LBCO example so workflow pages are available");
        verify(Probe.rows(Session.project.experiments).length > 0, "The tour's LBCO example includes an experiment");
        const steps = tourSteps();
        if (data.to === steps.length || steps.slice(data.from - 1, data.to).some(step => step.target === "mainArea.tab.correlations")) {
            // Correlations opens only after a fit, and a user finishes the tour after its fit.
            const fit = steps.findIndex(step => step.target === "statusBar.fit.button");
            selectAuthoredStep(fit);
            panel.show();
            settleTour();
            next(fit + 2, steps.length);
            next(fit + 3, steps.length);
        }
        if (data.from > 1) {
            selectAuthoredStep(data.from - 1);
            panel.show();
            settleTour();
        }
        progress(data.from, steps.length);
        for (let number = data.from + 1; number <= data.to; ++number)
            next(number, steps.length);
        if (data.to === steps.length)
            press(one(panel, "tutorial.discard"), "Finish the Interface tour and return to the user project");
        else
            press(one(panel, "tutorial.stop"), "Stop inspecting the interface");
        tryCompare(panel, "visible", false, 2000, "Stop and Finish both end the Interface tour");
        verify(OnboardingProbe.isRemembered(Session.project), "Stop and Finish restore the exact user's set-aside object");
        compare(Session.project.description, "unsaved work before inspecting the interface", "The user's unsaved edits survive the whole Interface tour");
        verify(Session.project.modified, "The tour never saves the user's unsaved changes");
        compare(Session.project.path, path, "The tour never moves the user's backing directory");
        compare(Session.projectLocation, location, "The tour preserves the user's original save destination");
        compare(Session.needsSaveAs, needsSaveAs, "The tour preserves Save versus Save as behavior");
        compare(JSON.stringify(SettingsProof.projectFolderBytes(folder)), bytes, "The tour never changes any bytes in the user's project directory");
    }
    // ADR-0064: a group on Main or Extra is named on its tab's card in Getting around, and a group on another tab has a
    // step of its own in Sidebar in depth.
    function tourOfTab(tab) {
        return ["sideBar.tab.basic", "sideBar.tab.extras"].includes(tab) ? "interface" : "tour-sidebar";
    }
    function explainsGroup(step, page, tab, group) {
        if (step.page !== page)
            return false;
        if (tourOfTab(tab) === "tour-sidebar")
            return step.target === group.objectName;
        // "Main holds Structures, Space group and Cell." names them; "Structures (1)" counts what the group lists.
        const held = /^\w+ holds (.+?)\.(?:\s|$)/.exec(step.text);
        return step.target === tab && held !== null
            // The parameter table carries no title of its own.
            && held[1].split(/, | and /).includes(group.title.replace(/ \(\d+\)$/, "") || "Parameters");
    }
    function test_every_page_tab_and_group_has_an_anchored_tour_step_data() {
        const rows = [];
        for (const page of ["project", "structure", "experiment", "analysis", "report"])
            for (const kind of ["appbar", "main", "sidebar", "groups"])
                // The two tours share the sidebar's tabs and groups, and each walks its own in a row.
                for (const tour of ["sidebar", "groups"].includes(kind) ? ["interface", "tour-sidebar"] : ["interface"])
                    rows.push({
                        tag: page + "-" + kind + (tour === "interface" ? "" : "-in-depth"),
                        page: page,
                        kind: kind,
                        tour: tour
                    });
        return rows;
    }
    function test_every_page_tab_and_group_has_an_anchored_tour_step(data) {
        // Independent census: discover the actual UI before opening the tour.
        // The script is only the candidate being checked against that census.
        // App-bar tabs exist before a project; the tour must supply its own
        // example to enable and open them. Inner-page census needs the model.
        if (data.kind !== "appbar")
            verify(Examples.bundled(test, Session, "pd-neut-cwl_lbco-hrpt"), "The tab census uses the real bundled LBCO example");
        if (data.kind !== "appbar")
            Examples.waitForOpen(test, Session, "pd-neut-cwl_lbco-hrpt");
        finishPages();
        const pageIndex = {
            project: AppState.Page.Project,
            structure: AppState.Page.Structure,
            experiment: AppState.Page.Experiment,
            analysis: AppState.Page.Analysis,
            report: AppState.Page.Report
        }[data.page];
        AppState.open(pageIndex);
        verify(waitForPolish(app), "The independent workflow census follows page layout");
        const page = Ui.page(app), names = [], groupTabs = {};
        if (data.kind === "appbar") {
            names.push("appBar.tab." + data.page);
        } else if (data.kind === "main") {
            for (const tab of Render.descendants(page))
                if ((tab.objectName.startsWith("mainArea.tab.") || tab.objectName.startsWith("mainArea." + data.page + ".tab.")) && tab.visible && (tab.enabled || /^(Stacked|Map)$/.test(tab.text)))
                    names.push(tab.objectName);
            verify(names.length > 0, "Every non-Home workflow page exposes main-view tabs to explain");
        } else {
            const tabs = Render.descendants(page).filter(item =>
                item.objectName.startsWith("sideBar.tab.") && item.visible && item.enabled);
            for (const tab of tabs) {
                if (data.kind === "sidebar") {
                    names.push(tab.objectName);
                } else {
                    Ui.click(test, Probe, app, tab.objectName);
                    finishPages();
                    for (const group of Render.descendants(page))
                        if (group.objectName.startsWith("group.") && Ui.inPane(Ui.target(group)) && !names.includes(group.objectName)) {
                            names.push(group.objectName);
                            groupTabs[group.objectName] = {tab: tab.objectName, group: {objectName: group.objectName, title: group.title}};
                        }
                }
            }
        }
        verify(names.length > 0, "The real page contributes a nonempty tab or key-group census: " + data.page + " " + data.kind);
        const defaultViews = {structure: ["mainArea.tab.structure", "structure.view.plot"],
            experiment: ["mainArea.tab.pattern", "chart.view.main"]};
        const defaultView = data.kind === "main" ? defaultViews[data.page] : null;
        const shared = ["sidebar", "groups"].includes(data.kind);
        for (const id of [data.tour]) {
            const steps = tourSteps(id);
            const expected = shared ? names.filter(name => tourOfTab(groupTabs[name]?.tab ?? name) === id) : names;
            const indices = expected.map(name => {
                const found = steps.findIndex(step => {
                    // Getting around introduces Project by taking the learner there from Home.
                    if (name === "appBar.tab.project" && id === "interface")
                        return step.page === "home" && step.target === "home.start" && step.check === "page:project";
                    if (defaultView && name === defaultView[0] && step.target === defaultView[1])
                        return step.page === data.page;
                    if (data.kind === "groups")
                        return explainsGroup(step, data.page, groupTabs[name].tab, groupTabs[name].group);
                    // A step on a group explains the tab it opens for it.
                    if (data.kind === "sidebar" && step.page === data.page && "sideBar.tab." + step.tab === name)
                        return true;
                    return step.target === name && (step.page === data.page || step.check === "page:" + data.page);
                });
                verify(found >= 0, "Every applicable page tab and key group has its own written step: " + data.page + " " + name);
                return {index: found, name};
            }).sort((a, b) => a.index - b.index);
            if (!indices.length)
                continue;
            AppState.open(AppState.Page.Home);
            start(id);
            let current = 0;
            const fit = data.page === "analysis" ? steps.findIndex(step => step.target === "statusBar.fit.button") : -1;
            for (const {index, name} of indices) {
                // Each step is reached by Next from the step before it. Of the steps further back only the fit counts:
                // it makes the results that the Analysis tabs after it show. Other tests walk the whole tour.
                if (current < fit && fit + 1 < index) {
                    enterTourStep(fit);
                    next(fit + 2, steps.length);
                    next(fit + 3, steps.length);
                    current = fit + 2;
                }
                if (index - current > 1) {
                    enterTourStep(index - 1);
                    current = index - 1;
                }
                while (current < index) {
                    next(current + 2, steps.length);
                    ++current;
                }
                finishPages();
                settleCard();
                const step = steps[index], item = target(step.target);
                const pageAction = step.check === "page:" + data.page;
                if (!pageAction)
                    compare(app.appBarCentralTabs.currentIndex, pageIndex, "The tour is on the page owning the described control");
                if (data.page === "experiment" && step.target === "group.background_estimate") {
                    const earlier = steps.slice(0, index).filter(card =>
                        card.page === "experiment" && card.target.startsWith("sideBar.tab."));
                    // The first card on a tab's groups names the tab it opens, unless a card on the tab itself came before.
                    verify(/^On the \*\*Tools\*\* tab: /.test(step.text) || earlier[earlier.length - 1]?.target === "sideBar.tab.tools",
                        "Sidebar in depth introduces Experiment Tools with Background estimate or before it");
                    verify(one(Ui.page(app), "sideBar.tab.tools").checked,
                        "The Background estimate step visibly selects Experiment Tools");
                }
                if (data.kind === "sidebar" && step.target !== name)
                    verify(one(Ui.page(app), name).checked, "The step on a group opens the tab it explains: " + name);
                if (step.target.includes(".tab.") && item.enabled && !pageAction && !step.check)
                    verify(item.checked, "The tour opens the tab it explains: " + step.target);
                // A step on a group frames the whole open group, so its card stands beside that and not its header alone.
                const anchor = step.target.startsWith("group.") ? item : Ui.target(item);
                verify(Ui.rendered(Ui.target(item)), "The described tab or group header is visible beside its callout");
                if (defaultView && name === defaultView[0] && step.target === defaultView[1]) {
                    verify(target(name).checked, "The whole-view explanation shows its actual default tab");
                    let view = item;
                    while (view && !view.pane)
                        view = view.parent;
                    verify(view !== null && Ui.rendered(view.pane), "The default chart belongs to a visible main-view pane");
                    const pane = Geometry.rect(view.pane, app.contentItem), frame = targetFrame();
                    for (const edge of ["left", "right", "top", "bottom"])
                        fuzzyCompare(frame[edge], pane[edge], 4, "The default view is framed to its pane edge: " + edge);
                    verify(Geometry.distance(bodyBox(), frame) <= 2 * one(panel, "tutorial.text").font.pixelSize,
                        "The whole-view callout stays beside its pane frame");
                } else {
                    verify(Geometry.distance(Geometry.rect(panel.background, app.contentItem), Geometry.rect(anchor, app.contentItem)) <= 2 * one(panel, "tutorial.text").font.pixelSize, "Every tab and key-group callout is beside its own visible control");
                }
                if (mainAreaStep(step))
                    pageAreaCallout(step);
                else
                    paintedPointer();
                if (pageAction) {
                    next(current + 2, steps.length);
                    ++current;
                    compare(app.appBarCentralTabs.currentIndex, pageIndex, "The visible app-bar action advances to its destination page");
                }
            }
            panel.stop();
        }
    }
    readonly property int authoredStep: panel ? panel.step - panel.firstStep : -1
    function selectAuthoredStep(index) {
        panel.step = panel.firstStep + index;
    }
    function scripts() {
        const entries = JSON.parse(OnboardingProbe.sourceText("app/tutorials/manifest.json")).tutorials;
        for (const entry of entries) {
            if (entry.tour) {
                const pages = JSON.parse(OnboardingProbe.sourceText("app/tutorials/" + entry.tour)).pages;
                entry.steps = pages.reduce((steps, page) => steps.concat(page.steps.map(card => Object.assign({
                            page: page.page
                        }, card))), entry.steps ?? []);
            }
            // A step is on the main view's tab that the last main-tab step since its page opened chose (ADR-0064).
            let page = "", mainTab = "";
            for (const step of entry.steps ?? []) {
                if (step.page !== page)
                    mainTab = "";
                page = step.page;
                if (step.target.startsWith("mainArea.tab."))
                    mainTab = step.target;
                else if (step.mainTab)
                    mainTab = step.mainTab;
                else if (mainTab)
                    step.mainTab = mainTab;
            }
        }
        return entries;
    }
    function lessonRows(fieldsOnly = false) {
        const rows = [];
        for (const tutorial of scripts().filter(entry => fieldsOnly || entry.id.startsWith("lesson-"))) {
            tutorial.steps.forEach((step, index) => {
                if (!step.target || /^(appBar|workflow|mainArea|statusBar|group|sideBar)\./.test(step.target) || /freeHeader$/.test(step.target))
                    return;
                if (fieldsOnly && /\.(create|append|estimate|clearFilters|apply)$/.test(step.target))
                    return;
                rows.push({
                    tag: tutorial.id + "-" + (index + 1),
                    tutorial: tutorial.id,
                    index: index
                });
            });
        }
        return rows;
    }
    function prepareLessonProject(id, unmeasured = false) {
        if (Session.project === null) {
            AppState.open(AppState.Page.Project);
            createLessonProject("placement_" + Qt.md5(id).slice(0, 12));
        }
        if (Probe.rows(Session.project.structures).length === 0)
            verify(Session.project.loadStructure(Probe.repoUrl("tests/fixtures/onboarding/simulation-structure.edi")), "Placement setup supplies the independently authored LBCO structure");
        if (Probe.rows(Session.project.experiments).length === 0) {
            verify(Session.project.createExperiment(), "Placement setup supplies a real experiment");
            if (!unmeasured && ["lesson-3.2", "lesson-3.3", "lesson-3.5", "pd-neut-cwl_lbco-hrpt"].includes(id)) {
                const project = Session.project;
                verify(project.loadDataInto(project.currentExperiment, Probe.repoUrl("tests/fixtures/background_estimate/meas-lbco-hrpt.xye")), "Fitting placement setup loads the independently vendored measured input");
                tryVerify(() => !project.loadingData || project.dataLoadQuestion.active, 5000,
                    "The placement input is read before accepting its load options");
                if (project.dataLoadQuestion.active)
                    verify(project.applyDataLoadDefaults(), "Placement setup confirms the measured input's proposed options");
                tryCompare(project, "loadingData", false, 5000, "Placement setup waits for the measured input to be applied");
                verify(!project.currentExperiment.calculationOnly, "Fitting placement uses a measured experiment");
            } else {
                Session.project.currentExperiment.setRange(10, 80, 0.25);
            }
        }
    }
    function verifyLamnProject() {
        const project = Session.project;
        verify(project !== null, "Lesson 3.16 opens a project");
        compare(project.experiments.count, 1, "The shipped 3T2 project contains one experiment");
        const experiment = project.currentExperiment;
        compare(Probe.rows(experiment.linkedStructures).map(row => row.structureId), ["LaMnO3"],
            "The measured experiment links the LaMnO3 phase used by the lesson");
        verify(!experiment.calculationOnly && Probe.rows(experiment.pattern).some(row => Number.isFinite(row.intensityMeas)),
            "The shipped project supplies measured intensities");
    }
    // The example a step stands on: the one its lesson opened last before it. A step on the Analysis page of a lesson
    // that opens none takes the lesson's own project. Any other step needs no more than the usual placement project.
    function stepExample(id, steps, index) {
        const opened = steps.slice(0, index).map(step => step.check || "").join(";").split(";")
            .filter(check => check.startsWith("example:"));
        if (opened.length > 0)
            return opened[opened.length - 1].slice("example:".length);
        // The fit and the table of the measured points need the lesson's data.
        return steps[index].page === "analysis" || steps[index].target === "data.list" ? placementFixtures().placementCases[id] ?? "" : "";
    }
    // The agreement table and the numbers of the fit results exist only after a fit, so these steps open a saved one.
    function needsFittedResults(step) {
        return /^fit\.results\.(agreement|value\.\d+)$/.test(step.target);
    }
    function placementFixtures() {
        return JSON.parse(SettingsProof.text(Qt.resolvedUrl("../../fixtures/tutorial_cases"), "app-tutorials.json"));
    }
    function seedFittedScan(location, caseId, resultKey, inputs) {
        if (inputs) {
            // These lessons link whole collections. Placement needs only the committed files for one real point.
            const source = ExampleRoots.fixedUrl(caseId + "/scan");
            for (const member of inputs.members) {
                const text = SettingsProof.text(source, member);
                verify(text.length > 0 && SettingsProof.write(location, inputs.directory + "/" + member, text),
                    "The local placement scan retains the actual measured file " + member);
            }
            const original = SettingsProof.text(location, inputs.document);
            const local = original.replace(/^_data_source\.(collection_id|digest|bytes|file_count) .+\n/gm, "");
            verify(local !== original && SettingsProof.write(location, inputs.document, local),
                "The isolated scan reads the local files of its fitted point without fetching the full collection");
        }
        const keyColumn = inputs?.banks ? "point" : "file_path";
        verify(SettingsProof.write(location, "analysis/results.csv",
            keyColumn + ",fit_result.reduced_chi_square,fit_result.success,fit_result.iterations\n" + resultKey + ",4.8,True,4\n"),
            "The isolated scan has a saved result keyed to its actual dataset");
        if (inputs?.banks) {
            compare(inputs.banks.length, inputs.members.length, "The fitted point has one measured file per bank");
            const rows = inputs.banks.map((bank, index) =>
                [resultKey, bank, inputs.directory + "/" + inputs.members[index], "", "", "nan", 0].join(","));
            verify(SettingsProof.write(location, "analysis/results_experiments.csv",
                "point,experiment,file_path,file_size,file_modified,fit_result.chi_square,fit_result.n_data_points\n"
                + rows.join("\n") + "\n"), "The fitted joint point has a saved row for every real bank");
        }
    }
    function preparePlacementTutorial(id, example = "", scanned = false, unmeasured = false, fittedResults = false) {
        endLesson();
        const entry = scripts().find(tutorial => tutorial.id === id);
        const first = !placementHomeEntered;
        if (first) {
            AppState.open(AppState.Page.Home);
            start(id);
            placementHomeEntered = true;
            // Its Stop puts the user's project back; no lesson starts while that one is still set aside.
            endLesson();
            verify(!Session.hasProjectSetAside, "Stop puts the user's project back before the isolated step begins");
        }
        const fixture = placementFixtures(), models = fixture.placementCases;
        const measuredPlacement = id === "lesson-3.2" ? "pd-neut-cwl_lbco-hrpt"
            : id === "lesson-4.1" ? "sc-neut-cwl_tb2ti2o7-heidi" : "";
        const linkedData = id === "lesson-3.12" ? models[id] : "";
        // A powder experiment refuses a single-crystal file: its load starts from the example the lesson opened.
        const caseId = unmeasured ? (example.startsWith("sc-") ? example : "") : measuredPlacement || example || linkedData || (id === "lesson-3.16" ? models[id] : "");
        if (id === "lesson-3.16")
            verify(caseId, "The independent roster declares the 3T2 placement project for lesson 3.16");
        if (caseId || fittedResults) {
            const path = fittedResults ? Probe.repoUrl("tests/fixtures/fit_tables/five")
                : ExampleRoots.fixedUrl(caseId + "/project");
            const location = SettingsProof.copyProject(path);
            if (scanned)
                seedFittedScan(location, caseId, fixture.fittedDatasets[id], fixture.fittedScanInputs[id]);
            verify(Session.openProject(location), "Semantic field placement uses the independently declared lesson project and its actual parameter identities");
            finishPages();
            if (id === "lesson-4.1")
                Session.project.currentExperiment.excludedRegions.append();
            if (id === "lesson-3.16")
                verifyLamnProject();
        } else {
            prepareLessonProject(id, unmeasured);
        }
        // The isolated census already has its project. Enter the authored steps
        // after the Home introduction, without replacing that project.
        verify(OnboardingProbe.bundledTutorialManifest() === OnboardingProbe.sourceText("app/tutorials/manifest.json"), "Isolated placement contexts use the complete current compiled tutorial source");
        panel.begin(entry, false);
        // Opening the declared project closes transient popups; restore this
        // original tutorial popup before configuring its isolated field context.
        panel.open();
        OnboardingProbe.advanceClock(1000);
        tryCompare(panel, "opened", true, 2000, "The original tutorial callout reopens after loading the independent placement project");
        placementTutorial = fittedResults ? "" : id;
        placementExample = example;
        placementScanned = scanned;
        placementUnmeasured = unmeasured;
    }
    function placementDialogCheck(step) {
        if (step.target === "datasets.replaceData.ok" && step.check === "web-dialog:address")
            return /^web-asked:address$/;
        const checks = {
            onlineLoad: /^web-dialog:(data|experiment|structure)$/,
            webAddress: /^web-asked:address$/,
            createProject: /^creating$/,
            "structures.createDialog": /^shown:structures\.createDialog\.type$/,
            "experiments.createDialog": /^shown:experiments\.createDialog\.type$/
        };
        return checks[/^[^.]+(?:\.createDialog)?/.exec(step.target)?.[0]] ?? null;
    }
    function placementMenuOpener(steps, index) {
        const step = steps[index];
        return steps.slice(0, index).reverse().find(card =>
            card.page === step.page && (card.check || "").split(";").includes("menu:" + step.target));
    }
    function placementDialogPrefix(steps, index) {
        const step = steps[index], check = placementDialogCheck(step);
        if (!check)
            return -1;
        let first = index - 1;
        while (first >= 0 && (steps[first].page !== step.page || !check.test(steps[first].check || "")))
            --first;
        verify(first >= 0, "The dialog control follows its own authored opening action: " + step.target);
        const menu = first > 0 && (steps[first - 1].check || "").split(";").includes("menu:" + steps[first].target);
        return first - Number(menu);
    }
    function assistantPlacement(steps, data) {
        const step = steps[data.index], earlier = steps.slice(0, data.index);
        const toggle = earlier.findIndex(card => card.target === "assistant.toggle");
        verify(toggle >= 0, "The assistant control follows the authored action opening its pane");
        verify(ApplicationInfo.assistantAvailable, "The account table uses the test's locally available provider");
        AppState.open(workflowPages[step.page]);
        finishPages();
        selectAuthoredStep(toggle);
        panel.show();
        settleCard();
        walkRequiredTutorial(data, toggle, null, toggle);
        if (data.index === toggle + 1)
            return;

        walkRequiredTutorial(data, toggle + 1, null, toggle + 1);
        if (/^assistant\.connection\.(provider|accept)$/.test(step.target)) {
            const add = requiredTargetItems("assistant.addAccount");
            compare(add.length, 1, "The visible account table exposes its own Add account action");
            press(add[0], "Open the real provider dialog without signing in");
        } else if (earlier.some(card => card.target === "assistant.closeAccounts")) {
            const close = requiredTargetItems("assistant.closeAccounts");
            compare(close.length, 1, "The worked example can close the real account table without signing in");
            press(close[0], "Close the account table before the connected or offline explanation");
        }
        selectAuthoredStep(data.index);
        panel.show();
        settleCard();
    }
    // A window the row before opened would take this row's first click.
    function closeDialogs() {
        // A question about an entry hangs on the window's overlay, out of reach of the probe. It is answered with Cancel.
        const asked = AppState.openDialogs.filter(dialog => dialog && dialog.visible && dialog.objectName === "entry.question");
        for (const dialog of [...asked, ...Probe.visibleDialogs(app).filter(dialog => !asked.includes(dialog))]) {
            if (asked.includes(dialog))
                dialog.reject();
            else
                dialog.close();
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                return !dialog.visible;
            }, 2000, "The window of an earlier card closes: " + dialog.objectName);
        }
    }
    function isolateLessonStep(data, selectStep = true, exampleOverride = "") {
        // Placement and predecessor checks isolate a script step in the real host.
        // Sequential user navigation has its own gate; this does not pretend to replay it.
        closeDialogs();
        const steps = scripts().find(entry => entry.id === data.tutorial).steps;
        const step = steps[data.index];
        if (data.tutorial === "tour-preferences" && step.target.startsWith("preferences.")) {
            endLesson();
            AppState.open(AppState.Page.Home);
            finishPages();
            start(data.tutorial);
            walkRequiredTutorial(data, data.index - 1);
            compare(authoredStep, data.index, "Actual Next input reaches the requested Preferences control");
            settleCard();
            return steps;
        }
        if (step.target.startsWith("createProject.")) {
            endLesson();
            AppState.open(AppState.Page.Home);
            finishPages();
            openLessonNameDialog(data.tutorial);
            if (authoredStep < data.index)
                walkRequiredTutorial(data, data.index - 1, null, authoredStep);
            compare(authoredStep, data.index, "The Home entry reaches the requested field of the real Create project dialog");
            settleCard();
            return steps;
        }
        const prefix = placementDialogPrefix(steps, data.index);
        const opener = prefix >= 0 ? steps[prefix] : placementMenuOpener(steps, data.index);
        // The card before the Load button stands on the same empty row.
        // So do the cards of the load options, until the data are in the row.
        const download = step.target.startsWith("dataLoad.") ? steps.slice(0, data.index).reverse().find(card => /^experiments\.loadData\./.test(card.target)) : null;
        const loadRow = [opener ?? step, download, steps[data.index + 1]].map(card => /^experiments\.loadData\.(\d+)$/.exec(card?.target ?? "")).find(row => row) ?? null;
        const unmeasured = loadRow !== null;
        const example = exampleOverride || (step.target === "entry.question.ok" ? "pd-neut-cwl_lbco-hrpt" : stepExample(data.tutorial, steps, data.index));
        const scanned = step.target.startsWith("evolution.") && data.tutorial in placementFixtures().fittedDatasets;
        const fittedResults = needsFittedResults(step);
        if (fittedResults || !placementRow() || placementTutorial !== data.tutorial || placementExample !== example ||
                placementScanned !== scanned || placementUnmeasured !== unmeasured ||
                Session.project === null || step.target === "entry.question.ok")
            preparePlacementTutorial(data.tutorial, example, scanned, unmeasured, fittedResults);
        if (unmeasured) {
            // The authored Load button lives in the empty dataset cell of this experiment row.
            const project = Session.project, row = Number(loadRow[1]);
            for (let count = project.experiments.count; count <= row; ++count)
                verify(project.createExperiment(), "The real project supplies each experiment preceding the authored load row");
            project.selectExperimentGroup(row);
            verify(project.currentExperiment.calculationOnly, "The dataset cell is empty before the authored Load action");
        }
        const shown = steps.slice(0, data.index).filter(card => (card.check || "").startsWith("shown-experiment:")).pop();
        if (shown && Session.project.currentExperiment.name !== shown.check.slice("shown-experiment:".length)) {
            // The learner has clicked this experiment's row before, and the card on it has gone on.
            Session.project.selectExperimentGroup(Number(shown.target.split(".").pop()));
            tryCompare(Session.project.currentExperiment, "name", shown.check.slice("shown-experiment:".length), 2000,
                "The isolated step shows the experiment the learner chose before it");
            settleTour();
        }
        for (const card of steps.slice(0, data.index).filter(card => (card.check || "").startsWith("reflection-excluded:"))) {
            // The learner has left this reflection out with its Fit cell; its group is there only since.
            const [h, k, l] = card.check.slice("reflection-excluded:".length).split(" ").map(Number);
            if (!Session.project.currentExperiment.reflectionExcluded(h, k, l))
                Session.project.currentExperiment.toggleExcludedReflection(h, k, l);
        }
        if (data.tutorial === "lesson-3.16") {
            // Recreate the model state the learner reaches before this card.
            const experiment = Session.project.currentExperiment;
            const earlierChecks = steps.slice(0, data.index).map(card => card.check || "").reverse();
            const strainChoice = earlierChecks.find(check => check.startsWith("pick:microstructure.strain_model.0="));
            const strain = strainChoice?.endsWith("=Isotropic") ? "isotropic" : "stephens";
            const size = earlierChecks.includes("pick:microstructure.size_model.0=Crystallite shape") ? "shape" : "isotropic";
            if (experiment.strainModel !== strain)
                compare(experiment.selectMicrostructure("LaMnO3", "strain_model", strain), "",
                    "The isolated target uses the lesson's strain model on the linked phase");
            if (experiment.sizeModel !== size)
                compare(experiment.selectMicrostructure("LaMnO3", "size_model", size), "",
                    "The isolated target uses the lesson's size model on the linked phase");
            if (step.target.startsWith("examples.open."))
                Session.examples.searchText = step.target.slice("examples.open.".length);
        }
        const pageIndex = workflowPages[step.page];
        if (data.tutorial === "lesson-3.16" && panel.settling && panel.current?.page !== step.page) {
            // Let the preceding card's queued page change run before this row
            // selects its own workflow page.
            OnboardingProbe.advanceClock(1000);
            OnboardingProbe.incubate(app);
        }
        if (step.target.startsWith("assistant.") && !step.target.startsWith("assistant.toggle")
                && steps.slice(0, data.index).some(card => card.target === "assistant.toggle")) {
            assistantPlacement(steps, data);
        } else if (prefix >= 0) {
            closeDialogs();
            selectAuthoredStep(prefix);
            panel.show();
            settleCard();
            walkRequiredTutorial(data, data.index - 1, null, prefix);
            compare(authoredStep, data.index, "The real preceding actions land on the requested dialog control");
        } else if (selectStep) {
            // Replace the initial card's queued page change with the one being measured.
            jumpToStep(data.index);
        } else if (app.appBarCentralTabs.currentIndex !== pageIndex) {
            // The first card still opens its own page while it arrives.
            waitForCard();
            AppState.open(pageIndex);
        }
        finishPages();
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            // The card the row before left can still go on by itself, and opens its own page as it does.
            if (!selectStep && !AppState.cardMoving && !panel.settling && app.appBarCentralTabs.currentIndex !== pageIndex)
                AppState.open(pageIndex);
            return app.appBarCentralTabs.currentIndex === pageIndex;
        }, 2000, "The isolated census starts with the authored workflow page selected");
        if (scanned) {
            tryVerify(() => Session.project.evolution.fitted, 5000,
                "The isolated Evolution card has the scan result from its earlier fit");
            let tab = null;
            tryVerify(() => (tab = Ui.find(Ui.windowRoot(app), "mainArea.tab.evolution", true)) !== null,
                2000, "The scan offers its actual Evolution tab on Analysis");
            if (!tab.checked)
                press(tab, "The isolated card starts after the learner opens Evolution");
            tryCompare(tab, "checked", true, 2000, "The isolated card shows the actual Evolution view");
        }
        if (/^constraint\./.test(step.target))
            placementTutorial = ""; // The next isolated card starts without the unfinished row, which the app would ask about.
        if (selectStep) {
            settleStepCard(step);
            settleTour();
            verify(waitForPolish(app), "The isolated script step and its actual workflow page finish layout");
        }
        return steps;
    }
    function openCensusGroup(name) {
        let group = null;
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            group = Ui.find(Ui.page(app), name, true);
            return group !== null;
        }, 2000, "The selected workflow pane exposes the census group: " + name);
        if (group.collapsed) {
            group.collapsed = false;
            settleTour(group);
        }
        Ui.scrollIntoView(Ui.target(group));
    }
    function prepareConstraintDraft(step) {
        const project = Session.project;
        const aliases = project.analysis.aliases;
        const constraints = project.analysis.constraints;
        const [verb, id, expression] = step.check.split(":");
        compare(verb, "constraint", "The confirmation card describes one constraint");
        // The saved LBCO example already has the two aliases the lesson teaches.
        compare(Probe.rows(aliases).map(row => [row.id, row.parameter]),
                [["biso_La", "lbco.atom_site.La.adp_iso"], ["biso_Ba", "lbco.atom_site.Ba.adp_iso"]],
                "The fixture holds the pairs taught by the preceding cards");
        compare(Probe.rows(constraints).map(row => row.expression), [expression], "The fixture has the saved constraint");
        compare(constraints.remove(0), "", "Rewind the example to before the constraint was applied");
        const barium = project.parameterNamed("lbco.atom_site.Ba.adp_iso");
        verify(barium !== null, "The fixture has the Ba displacement parameter the constraint will set");
        barium.free = true;
        const row = constraints.addRow();
        verify(row >= 0, "The Constraints group makes a real suggested row");
        constraints.enter(row, "id", id);
        compare(Probe.rows(constraints)[row].expression, expression, "The draft carries the expression taught by the preceding card");
        return row;
    }
    function prepareConstraintQuestion(step) {
        Ui.selectSidebarTab(test, Ui.page(app), "extras");
        openCensusGroup("group.constraint");
        const constraints = Session.project.analysis.constraints;
        const row = prepareConstraintDraft(step);
        constraints.leaveRow(row);
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            return constraints.askingRow() === row && requiredTargetItems(step.target).length === 1;
        }, 5000, "The real draft opens its own visible confirmation button");
        placementTutorial = ""; // The next isolated card starts without these aliases or the pending row.
        return requiredTargetItems(step.target)[0];
    }
    function discoverStepControl(step, findFolded = false) {
        if (step.target === "entry.question.ok")
            return {item: prepareConstraintQuestion(step), tab: ""};
        if (step.target.startsWith("assistant.")) {
            if (["assistant.files.add", "assistant.send"].includes(step.target) && !Session.assistant.connected) {
                verify(panel.current.target === step.target && panel.opened && !panel.outlineBox?.visible,
                    "The worked example shows the disconnected explanation without pointing to a control that requires an account");
                return {item: null, tab: ""};
            }
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return requiredTargetItems(step.target).length === 1;
            }, 5000, "The assistant path exposes the named real control: " + step.target);
            return {item: requiredTargetItems(step.target)[0], tab: ""};
        }
        if (placementDialogCheck(step) || step.target.startsWith("preferences.")) {
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return requiredTargetItems(step.target).length === 1;
            }, 5000, "The authored dialog path exposes one rendered target: " + step.target);
            return {item: requiredTargetItems(step.target)[0], tab: ""};
        }
        if (/^experiments\.loadData\.\d+$/.test(step.target)) {
            const group = one(Ui.page(app), "group.experiments");
            if (group.collapsed)
                openCensusGroup(group.objectName);
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return requiredTargetItems(step.target).length === 1;
            }, 5000, "The current experiment table renders exactly one empty dataset Load button: " + step.target);
            return {item: requiredTargetItems(step.target)[0], tab: "sideBar.tab.basic"};
        }
        const steps = panel.tutorial && scripts().find(entry => entry.id === panel.tutorial.id).steps;
        const stepIndex = steps ? steps.findIndex(card => card.target === step.target && card.page === step.page) : -1;
        const opener = stepIndex >= 0 ? placementMenuOpener(steps, step.target === panel.current?.target ? authoredStep : stepIndex) : undefined;
        if (opener) {
            // The entry of a menu the step before opens; the row before may have left it open.
            if (requiredTargetItems(step.target).length === 0) {
                // A table cell can be wider than the button in it; the learner presses the button.
                const cell = discoverStepControl(opener).item;
                const button = [cell, ...Render.descendants(cell)].find(item => item instanceof Templates.AbstractButton && Ui.rendered(item));
                verify(button, "The step before shows the button that opens the menu: " + opener.target);
                app.update();
                verify(waitForRendering(button), "The menu opener reaches the rendered table row before input: " + opener.target);
                press(button, "The learner opens the menu of " + step.target);
            }
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return requiredTargetItems(step.target).length === 1;
            }, 2000, "The opened menu holds the step's entry: " + step.target);
            return {item: requiredTargetItems(step.target)[0], tab: ""};
        }
        if (step.target.startsWith("parameters.freeHeader.")) {
            openCensusGroup("group.parameters");
            const header = Ui.find(Ui.page(app), "parameters.freeHeader", true);
            verify(header !== null && header.menu !== null, "The menu-action census uses the original Parameters header and its owned menu");
            const items = Render.descendants(header.menu.contentItem).filter(item => item.objectName === step.target);
            compare(items.length, 1, "The actual owned menu contains exactly the authored action; it is not an input field or a collapsible group");
            return {item: items[0], tab: ""};
        }
        if (step.target.startsWith("dataLoad.")) {
            const singleCrystal = panel.tutorial.id === "lesson-4.1";
            const fixture = singleCrystal
                ? "tests/fixtures/single_crystal/mixed.hkl"
                : "tests/fixtures/plain_data/cwl/three_columns/pattern.xye";
            const project = Session.project;
            const measured = !project.currentExperiment.calculationOnly;
            compare(project.loadDataInto(project.currentExperiment, Probe.repoUrl(fixture)), !measured,
                "A load starts at once only when it replaces no measured data (ADR-0149)");
            if (measured) {
                tryVerify(() => {
                    OnboardingProbe.advanceClock(100);
                    OnboardingProbe.incubate(app);
                    return requiredTargetItems("datasets.replaceData.ok").length === 1;
                }, 5000, "The app asks before a load replaces measured data");
                press(requiredTargetItems("datasets.replaceData.ok")[0], "Agree to replace the measured data");
            }
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return requiredTargetItems(step.target).length === 1;
            }, 5000, "The real load options dialog exposes exactly one authored control: " + step.target);
            return {item: requiredTargetItems(step.target)[0], tab: ""};
        }
        const fittedResults = needsFittedResults(step);
        if (step.target === "fit.results.ok" || step.target === "fit.results.list" || fittedResults) {
            // Placement uses the actual dialog and the project's results model.
            // The complete replay starts each fit and checks its numerical result.
            const dialogs = Array.from(Probe.objectsNamed(app, "fit.results"));
            compare(dialogs.length, 1, "The placement census uses the original fit results dialog");
            dialogs[0].open();
            OnboardingProbe.advanceClock(1000);
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return requiredTargetItems(step.target).length === 1;
            }, 2000, "The actual results dialog exposes the authored control before the census: " + step.target);
            const item = requiredTargetItems(step.target)[0];
            if (step.target === "fit.results.list")
                compare(item.sourceModel, Session.project.fit.results, "The isolated results table uses the live project's fit results model");
            if (step.target === "fit.results.agreement") {
                compare(item.sourceModel, Session.project.fit.results.agreement, "The agreement table uses the actual saved fit");
                compare(item.count, 6, "The saved NCAF fit exposes the overall row and all five bank rows");
            }
            return {item: item, tab: ""};
        }
        if (step.target.startsWith("singleCrystal.reflections.fitUse:")) {
            const extras = one(Ui.page(app), "sideBar.tab.extras");
            if (!extras.checked)
                Ui.click(test, Probe, app, extras.objectName, false, () => { OnboardingProbe.advanceClock(1000); OnboardingProbe.incubate(app); });
            openCensusGroup("group.refln");
            let cells = [];
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                cells = requiredTargetItems(step.target);
                return cells.length === 1;
            }, 2000, "The reflection's Miller indices identify one rendered fit-use cell");
            return {item: cells[0], tab: ""};
        }
        if (step.target.includes("@")) {
            let cells = [];
            const [base, wanted] = step.target.split("@");
            const parameter = base.startsWith("parameters.") ? Probe.rows(Session.project.parameters)
                .find(row => requiredPathEnds(row.path, wanted))?.parameter : null;
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                cells = requiredTargetItems(step.target);
                if (cells.length === 0 && parameter) {
                    // This isolated step may start with the row outside the virtualized viewport.
                    const table = Ui.find(Ui.page(app), "parameters.list", true);
                    const row = table?.sourceModel?.rowOf(parameter) ?? -1;
                    if (row >= 0)
                        table.revealRow(row);
                }
                return cells.length === 1;
            }, 2000, "The field census resolves exactly one declared semantic cell after the actual table reveal and delegate incubation");
            return {item: cells[0], tab: ""};
        }
        // A sidebar tab chosen for the step starts to slide a moment later, so one still look is not the end.
        let still = 0;
        tryVerify(() => {
            if (still < 5) {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                still = Ui.moving(app.contentItem) ? 0 : still + 1;
            }
            return still >= 5;
        }, 2000, "The script page finishes entering the viewport before target discovery");
        if (step.target === "assistant.toggle") {
            const item = Ui.find(app.appBar, step.target);
            verify(item !== null, "The real app bar contains the Assistant button named by the lesson");
            return {item, tab: ""};
        }
        if (step.target === "evolution.view") {
            const matches = requiredTargetItems(step.target);
            compare(matches.length, 1, "The fitted scan exposes exactly one real Evolution chart");
            return {item: matches[0], tab: ""};
        }
        const page = Ui.page(app);
        const outside = /^(appBar|workflow|mainArea|statusBar|home)\./.test(step.target);
        if (outside) {
            const item = Ui.find(Ui.windowRoot(app), step.target, true);
            verify(item !== null, "The page or global target exists before field discovery: " + step.target);
            return {
                item: item,
                tab: ""
            };
        }
        const suffixes = step.tab ? [step.tab] : ["basic", "extras", "text", "tools", "settings"];
        for (const suffix of suffixes) {
            const tab = one(page, "sideBar.tab." + suffix);
            if (!tab.enabled)
                continue;
            // Census setup only. Placement assertions never use this to claim reveal.
            if (!tab.checked) {
                if (panel.tutorial.id === "lesson-3.16") {
                    tab.click();
                    tryVerify(() => {
                        OnboardingProbe.advanceClock(100);
                        OnboardingProbe.incubate(page);
                        return tab.checked && !Ui.moving(page);
                    }, 2000, "The isolated card starts with its authored sidebar tab visible");
                } else {
                    Ui.click(test, Probe, app, tab.objectName, false, () => { OnboardingProbe.advanceClock(1000); OnboardingProbe.incubate(app); });
                }
            }
            if (findFolded) {
                const controls = Render.descendants(page.displayedSidebarItem).filter(item => item.objectName === step.target);
                if (controls.length > 0) {
                    compare(controls.length, 1, "The active sidebar has one instance of the linked phase's strain selector");
                    return {item: controls[0], tab: tab.objectName};
                }
            }
            verify(waitForPolish(app), "The target census instantiates the selected tab's real controls");
            if (panel.tutorial.id === "lesson-3.16" && suffix === "basic" && step.target.startsWith("examples."))
                openCensusGroup("group.examples");
            const adpRow = /^atomSiteAdp\.type\.(\d+)$/.exec(step.target);
            if (adpRow)
                openCensusGroup("group.atom_site_aniso");
            const backgroundRow = /^background\.position\.(\d+)$/.exec(step.target);
            const listName = adpRow ? "atomSiteAdps.list" : backgroundRow ? "background.list" : "";
            const list = listName ? Ui.find(page, listName, true) : null;
            const candidate = list ?? Ui.find(page, step.target, true);
            if (candidate) {
                const groups = [];
                for (let parent = candidate.parent; parent; parent = parent.parent)
                    if (parent.objectName.startsWith("group.") && parent.collapsible)
                        groups.unshift(parent);
                for (const group of groups)
                    if (group.collapsed)
                        openCensusGroup(group.objectName);
                if (list) {
                    const row = Number((adpRow ?? backgroundRow)[1]);
                    verify(list.revealRow(row), "The authored row is revealed in the real " + listName + " table: " + step.target);
                    OnboardingProbe.incubate(app);
                }
                const found = list ? Ui.find(list, step.target, true) : candidate;
                verify(found !== null, "Revealing the authored row creates its original control: " + step.target);
                Ui.scrollIntoView(found);
                verify(waitForPolish(app), "The discovered control finishes expansion and scrolling before input");
                return {
                    item: found,
                    tab: tab.objectName
                };
            }
        }
        const matches = Render.descendants(Ui.windowRoot(app)).filter(item => item.objectName === step.target && Ui.rendered(item));
        verify(matches.length > 0, "Every written lesson target resolves in its actual project: " + step.target);
        return {
            item: matches[0],
            tab: ""
        };
    }
    function sidebarFieldGroup(item) {
        for (let group = item?.parent; group; group = group.parent)
            if (group.objectName.startsWith("group."))
                return group.collapsible && group.sideBarColumn ? group : null;
        return null;
    }
    function test_field_has_an_explicit_group_and_tab_predecessor_data() {
        return lessonRows();
    }
    // Checks that grow with the lessons are played row by row in the system tests; short_walks.json names the
    // rows that the app tests play. test_every_row_of_a_split_check_is_played_once (test_tutorial_navigation.py) reads the rows told here.
    function test_rows_split_between_two_tiers_exist_data() {
        return ["test_field_has_an_explicit_group_and_tab_predecessor", "test_field_pointer_aims_at_the_input_center",
            "test_status_strip_stays_fixed_and_drives_the_same_tutorial"].map(name => ({
                    tag: name.replace("test_", ""),
                    name: name
                }));
    }
    function test_rows_split_between_two_tiers_exist(data) {
        const tags = test[data.name + "_data"]().map(row => row.tag);
        verify(tags.length > 0, "A check that is split between the tiers has rows: " + data.name);
        compare(new Set(tags).size, tags.length, "Each row has a name of its own: " + data.name);
        const fixture = SettingsProof.text(Qt.resolvedUrl("../../fixtures/tutorial_cases"), "short_walks.json");
        const absent = JSON.parse(fixture)[data.name].filter(tag => !tags.includes(tag));
        compare(absent.join(), "", "The app tests name only rows that the check has: " + data.name);
        console.info("TUTORIAL_ROWS " + JSON.stringify({name: data.name, tags: tags}));
    }
    function registeredSidebarFields(lesson) {
        const fixture = SettingsProof.text(Qt.resolvedUrl("../../fixtures/tutorial_cases"),
            "authored_group_fields.json");
        return JSON.parse(fixture)[lesson] ?? [];
    }
    function textInk(item) {
        const spareWidth = Math.max(0, item.width - item.leftPadding - item.rightPadding - item.contentWidth);
        const alignment = item.effectiveHorizontalAlignment;
        const x = item.leftPadding + (alignment === Text.AlignRight ? spareWidth :
            alignment === Text.AlignHCenter ? spareWidth / 2 : 0);
        const spareHeight = Math.max(0, item.height - item.topPadding - item.bottomPadding - item.contentHeight);
        const y = item.topPadding + (item.verticalAlignment === Text.AlignBottom ? spareHeight :
            item.verticalAlignment === Text.AlignVCenter ? spareHeight / 2 : 0);
        return item.mapToItem(app.contentItem, x, y, item.contentWidth, item.contentHeight);
    }
    function iconOnlyButton(item) {
        return item instanceof Templates.AbstractButton && item.fontIcon && !item.text
            && !(item.background instanceof Rectangle);
    }
    function sidebarDrawnParts(item) {
        if (item instanceof TypeTagsCell) {
            const chips = Render.descendants(item).filter(child => child instanceof TagChip && Ui.rendered(child));
            const labels = item.shownTags.map(tag => tag.label);
            verify(labels.length > 0, "The experiment type cell has a chip to draw: " + item.objectName);
            compare(chips.map(chip => chip.label), labels,
                "The experiment type cell draws every shown chip in order: " + item.objectName);
            const parts = [];
            for (const chip of chips) {
                const label = Render.texts(chip).find(text => text.text === chip.label);
                verify(chip.label !== "" && label !== undefined,
                    "The experiment type chip draws its label: " + item.objectName + " / " + chip.label);
                parts.push({item: chip, box: Geometry.rect(chip, app.contentItem)},
                    {item: label, box: textInk(label)});
            }
            if (item.editable) {
                const glyph = Style.Fonts.icon("fa-solid:caret-down").text;
                const carets = Array.from(chips[0].parent.children).filter(child =>
                    child instanceof Text && glyph !== "" && child.text === glyph && Ui.rendered(child));
                compare(carets.length, 1, "The editable experiment type cell draws its caret: " + item.objectName);
                parts.push({item: carets[0], box: textInk(carets[0])});
            }
            return parts;
        }
        if (iconOnlyButton(item)) {
            const icons = Render.texts(item);
            verify(icons.length === 1, "The remove button draws one icon in its table row: " + item.objectName);
            return [{item: icons[0], box: textInk(icons[0])}];
        }
        const inputs = inputFields(item, true);
        let surface = item;
        let title = null;
        let requiresTitle = ["peak_profile.function", "magneticSpaceGroup.nameBns", "parentSpaceGroup.name"]
            .includes(item.objectName);
        if (Ui.rendered(item.tutorialFrame))
            surface = item.tutorialFrame;
        else if ((item instanceof Templates.CheckBox || item instanceof Templates.Switch)
                && Ui.rendered(item.indicator)) {
            surface = item.indicator;
            title = item.text ? item.contentItem : null;
        } else if (inputs.length === 1) {
            const input = inputs[0];
            surface = input.background;
            const caption = input.shortPrettyName || input.title || "";
            requiresTitle = requiresTitle || caption !== "";
            if (input.topInset > 0)
                title = Array.from(input.children).find(child => child instanceof Text
                    && child.text !== "" && (!caption || child.text === caption)
                    && child.y < input.topInset) ?? null;
        } else if (Ui.rendered(item.background) && item.backgroundAtRest !== false)
            surface = item.background;
        title = title ?? item.tutorialCaption;
        if (requiresTitle)
            verify(title && typeof title.text === "string" && title.text !== "" && Ui.rendered(title),
                "The titled field draws its label: " + item.objectName);
        const parts = [{item: surface, box: Geometry.rect(surface, app.contentItem)}];
        if (title)
            parts.push({item: title, box: textInk(title)});
        return parts;
    }
    function sidebarFieldBounds(item, label) {
        const parts = sidebarDrawnParts(item);
        for (const part of parts) {
            const box = part.box;
            verify(Ui.rendered(part.item) && box.width > 0 && box.height > 0,
                "The control's drawn part is visible: " + label);
            for (let parent = part.item.parent; parent; parent = parent.parent) {
                if (!parent.clip && parent !== app.contentItem)
                    continue;
                const clip = Geometry.rect(parent, app.contentItem);
                const top = clip.top + (parent.coveredAbove ?? 0);
                const bottom = clip.bottom - (parent.coveredBelow ?? 0);
                verify(box.left >= clip.left - 0.5 && box.right <= clip.right + 0.5
                    && box.top >= top - 0.5 && box.bottom <= bottom + 0.5,
                    "No viewport cuts off the drawn control: " + JSON.stringify({label, box, clip, top, bottom}));
            }
        }
        const footprints = parts.map(part => part.box);
        // An icon-only table control keeps its row height; only painted content sets its horizontal extent.
        const row = item instanceof TypeTagsCell || iconOnlyButton(item)
            ? Geometry.rect(item, app.contentItem) : null;
        return {
            left: Math.min(...footprints.map(box => box.left)),
            right: Math.max(...footprints.map(box => box.right)),
            top: row ? row.top : Math.min(...footprints.map(box => box.top)),
            bottom: row ? row.bottom : Math.max(...footprints.map(box => box.bottom))
        };
    }
    function sidebarArrivalTab(step, group, route) {
        const prefix = "sideBar.content.";
        let pane = group;
        while (pane && !pane.objectName.startsWith(prefix))
            pane = pane.parent;
        const tab = pane ? pane.objectName.slice(prefix.length) : "";
        const label = route + " into " + group.objectName + " / " + step.target;
        if (step.tab)
            compare(tab, step.tab, "Arrival exposes the field in its authored sidebar tab: " + label);
        if (tab)
            verify(selectedContext().includes("sideBar.tab." + tab),
                "Arrival selects the tab that actually contains the field: " + label);
        return tab;
    }
    function expectSidebarArrival(step, group, route) {
        const label = route + " into " + group + " / " + step.target;
        let item = null;
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            const fields = requiredTargetItems(step.target, false).filter(field =>
                sidebarFieldGroup(field)?.objectName === group);
            item = fields.length === 1 ? fields[0] : null;
            return item && !sidebarFieldGroup(item).collapsed;
        }, 5000, "Arrival opens the owning sidebar group and exposes its one rendered field: " + label);
        settleCard();
        try {
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return panel.outlineBox?.visible;
            }, 5000, "The frame comes back with the card: " + label);
        } finally {
            if (!panel.outlineBox?.visible)
                console.info("FRAME_STATE " + route + " " + cardState());
        }
        const field = sidebarFieldBounds(item, label), frame = targetFrame();
        verify(Ui.exposed(item) && Ui.rendered(panel.outlineBox)
            && field.right > field.left && field.bottom > field.top,
            "The field and its frame are both exposed in the window: " + label);
        const clearance = [field.left - frame.left, frame.right - field.right,
            field.top - frame.top, frame.bottom - field.bottom];
        const padding = 7; // ADR-0120 clearance, border and scene rounding.
        verify(clearance.every(edge => edge >= -0.5 && edge <= padding),
            "The frame encloses all four sides of the rendered field: "
            + JSON.stringify({label, field, frame}));
        const owner = sidebarFieldGroup(item);
        sidebarArrivalTab(step, owner, route);
        return owner;
    }
    function chooseFolder(step) {
        // The system's folder window is not in reach here: the folder it would give is opened as the window opens it.
        if (!(step.check || "").startsWith("opened-local:"))
            return;
        const name = step.check.slice("opened-local:".length);
        let folder = OnboardingProbe.preparedProject(name);
        if (String(folder) === "") {
            // A run without the published folders opens the lesson's example, saved under the same name.
            folder = SettingsProof.childUrl(SettingsProof.emptyDirectory(), name);
            verify(Session.saveProjectAs(folder, false, true), "The lesson's example is saved under the folder's name: " + Session.lastError);
        }
        verify(Session.openProject(folder), "The saved project the lesson starts from opens");
    }
    function checkSidebarArrival(step, index, group, direction, navigate) {
        group.collapsed = true;
        verify(group.collapsed, "The owning group starts closed before " + direction + ": " + group.objectName);
        navigate();
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            return authoredStep === index;
        }, 5000, direction + " reaches the named authored step");
        return expectSidebarArrival(step, group.objectName, direction);
    }
    // ADR-0064: the card of a control that is not on the page is not drawn.
    function cardRests() {
        OnboardingProbe.advanceClock(100);
        OnboardingProbe.incubate(app);
        return !panel.settling && panel.shownStep === panel.step && (panel.opacity === 1 || panel.targetAbsent);
    }
    // The window of a load can close with the case before, after its card was placed once: then it is opened again.
    function loadWindowGone(target) {
        return /^(dataLoad|onlineLoad)\./.test(target) && panel.locate(target, false) === null;
    }
    // The question about a new constraint is asked once its row is filled in, and its card waits for it.
    function settleStepCard(step) {
        if (step.target === "entry.question.ok")
            settleCardOrAbsent();
        else
            settleCard();
    }
    function jumpToStep(index, reopens = true) {
        const lesson = panel.tutorial.id, steps = scripts().find(entry => entry.id === lesson).steps, step = steps[index];
        if (step.target === "createProject.name" && Session.project !== null) {
            // The learner has no project open here. With one, Next takes the step before for done.
            endLesson();
            AppState.open(AppState.Page.Home);
            finishPages();
            openLessonNameDialog(lesson);
            settleCard();
            return;
        }
        selectAuthoredStep(index);
        panel.show();
        tryVerify(cardRests, cardLimit, "The step is shown, or its control is not there yet");
        if (panel.targetAbsent && panel.current.target.startsWith("fit.results.")) {
            // The dialog of the saved fit, opened as the placement of its steps opens it.
            discoverStepControl(panel.current);
        } else if (panel.targetAbsent && step.target === "entry.question.ok") {
            // The app asks once the new row's id is typed, which an earlier card does.
            discoverStepControl(panel.current);
        } else if (panel.targetAbsent && step.target.startsWith("dataLoad.") && steps.slice(0, index).some(card => card.target === "webAddress.ok")) {
            // The lesson downloads its data here. The options of a local file are the same window.
            discoverStepControl(panel.current);
        } else if ((panel.targetAbsent || reopens && loadWindowGone(panel.current.target)) && index > 0) {
            // Only the step before opens this control, a menu's entry or a dialog: reached as the user reaches it.
            jumpToStep(index - 1);
            press(one(panel, "tutorial.next"), "Next opens the control of the following card", false, false);
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return authoredStep === index;
            }, 60000, "Next goes on to the card of the opened control");
        }
        settleStepCard(step);
    }
    function checkSidebarReturnRoutes(step, index, group, observe = () => {}) {
        if (index + panel.firstStep + 1 < panel.steps.length) {
            jumpToStep(index + 1);
            const reached = checkSidebarArrival(step, index, group, "Back", () => {
                press(one(panel, "tutorial.back"), "Back to the sidebar field", false, false);
                // Leaving a new row can ask about it, once the step has changed.
                tryVerify(() => {
                    OnboardingProbe.advanceClock(100);
                    OnboardingProbe.incubate(app);
                    return authoredStep === index && !panel.settling;
                }, cardLimit, "Back reaches the card before");
                // ADR-0064: the window the following card opened may still cover this control. The learner closes it.
                if (!Probe.visibleDialogs(app).some(dialog => dialog.contentItem && Render.descendants(dialog.contentItem).includes(requiredTargetItems(step.target)[0])))
                    closeDialogs();
            });
            observe("Back", reached);
        }
        // Go elsewhere first, so even a jump from the last card is a step change. A load made before this step is not
        // made again: its window has closed, and over data in the row the app would ask to replace them.
        jumpToStep(index > 0 ? index - 1 : index + 1, false);
        const reached = checkSidebarArrival(step, index, group, "jump", () => jumpToStep(index));
        observe("jump", reached);
    }
    function checkSidebarOpeningCard(authored, index, group) {
        const opening = authored.slice(0, index).findIndex(card =>
            card.page === authored[index].page && card.target === group.objectName
            && (card.check || "").split(";").includes("open:" + group.objectName));
        if (opening < 0)
            return;
        group.collapsed = true;
        jumpToStep(opening);
        verify(group.collapsed && Ui.exposed(group.titleArea),
            "The written opening card leaves the group closed and exposes its header");
        const header = Geometry.rect(group.titleArea, app.contentItem);
        verify(Geometry.distance(bodyBox(), header) <= 2 * one(panel, "tutorial.text").font.pixelSize,
            "The opening card points beside its own visible header");
        Ui.click(test, Probe, app, group.objectName, false, () => {
            OnboardingProbe.advanceClock(1000);
            OnboardingProbe.incubate(app);
        });
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            return !group.collapsed && authoredStep > opening;
        }, 2000, "The learner's actual header click opens the group and completes its card");
    }
    function test_field_has_an_explicit_group_and_tab_predecessor(data) {
        const authored = scripts().find(entry => entry.id === data.tutorial).steps;
        const previous = authored[data.index - 1], step = authored[data.index];
        if (data.tutorial.startsWith("lesson-7.") && previous?.target === "examples.search"
                && step.target.startsWith("examples.open.")) {
            endLesson();
            AppState.open(AppState.Page.Home);
            finishPages();
            start(data.tutorial);
            walkRequiredTutorial(data, data.index, (card, item, source, index) => {
                if (index !== data.index)
                    return;
                const group = sidebarFieldGroup(item);
                compare(group?.objectName, "group.examples",
                    "The rendered search result belongs to the Examples group");
                expectSidebarArrival(card, "group.examples", "Next after search");
                checkSidebarReturnRoutes(card, index, group);
            });
            return;
        }
        const lamn = data.tutorial === "lesson-3.16";
        isolateLessonStep(data, !lamn);
        const found = discoverStepControl(step, lamn && step.target === "microstructure.strain_model.0");
        const group = sidebarFieldGroup(found.item);
        if (registeredSidebarFields(data.tutorial).includes(step.target))
            verify(group !== null, "A registered sidebar field retains its foldable owning group: " + step.target);
        if (!group)
            return;
        checkSidebarOpeningCard(authored, data.index, group);
        checkSidebarReturnRoutes(step, data.index, group);
        if (data.index > 0) {
            jumpToStep(data.index - 1);
            checkSidebarArrival(step, data.index, group, "Next", () => {
                press(one(panel, "tutorial.next"), "Next to the sidebar field", false, false);
                chooseFolder(previous);
            });
        }
    }
    function inputFields(control, choices = false) {
        // The app's choice boxes are no Controls ComboBox: their textAt tells them.
        return Render.descendants(control).filter(item =>
            (item instanceof TextInput || item instanceof TextEdit || item instanceof ComboBox || (choices && typeof item.textAt === "function"))
            && item.background && Ui.rendered(item) && Ui.rendered(item.background));
    }
    function centredOn(surface, name) {
        const pointer = paintedPointer(), field = Geometry.rect(surface, app.contentItem);
        const center = Geometry.center(field);
        const offset = pointer.horizontal ? pointer.tip.y - center.y : pointer.tip.x - center.x;
        verify(Math.abs(offset) <= 1, "The single outline's tip aligns with the rendered input centre along the callout edge: " + JSON.stringify({target: name, field: field, tip: pointer.tip}));
        const gap = Geometry.pointDistance(pointer.tip, field);
        verify(gap <= 2 * one(panel, "tutorial.text").font.pixelSize, "The centred pointer reaches the actual input rather than a different row");
        if (!pointer.horizontal)
            verify(Geometry.pointDistance(pointer.tip, targetFrame()) <= 2,
                   "A pointer from above or below reaches the frame around the input surface");
    }
    // A field in a window that an earlier step opened, measured where the whole walk of the lesson brings the learner to it.
    function measureWalkedField(tutorial, step, control, index) {
        const table = tutorial === "lesson-5.5" && step.target === "generated.space_group_symop_magn_centering.list";
        // The choices that make up a new structure's or experiment's type: the card points at the group, not at one box.
        const choices = /\.createDialog\.type$/.test(step.target);
        const anchoredCell = tutorial === "lesson-3.5" && /^(parameters\.[^@]+@|correlations\.)/.test(step.target);
        if (!table && /^(appBar|workflow|mainArea|statusBar|group|sideBar)\.|(\.list|freeHeader)$/.test(step.target))
            return;
        // The atom and parameter tables have rows of their own: here the value typed before still moves their columns.
        if (/^(atomSite|atomSiteAdp)\./.test(step.target)
                || (step.target.startsWith("parameters.") && tutorial !== "lesson-3.5"))
            return;
        const named = /(^onlineLoad\.field\..*|\.(name|nameBns|source|address|radiationProbe))$/.test(step.target);
        let inputs = control === null ? [] : inputFields(control, named);
        if (named)
            tryVerify(() => {
                // Its window may still be appearing.
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                inputs = inputFields(liveTarget(step.target), true);
                return inputs.length === 1;
            }, 5000, "A walked text or choice field shows its input: " + step.target);
        const measureInput = !table && !choices && inputs.length > 0;
        const surface = measureInput ? inputs[0].background : table || choices || anchoredCell ? Ui.target(control) : null;
        if (table || choices || anchoredCell)
            verify(Ui.rendered(surface), "The authored card reaches its rendered table, choices, cell or tool: " + step.target);
        if (surface !== null) {
            let before = "";
            tryVerify(() => {
                OnboardingProbe.advanceClock(1000);
                OnboardingProbe.incubate(app);
                const now = JSON.stringify([Geometry.rect(surface, app.contentItem), bodyBox()]), still = now === before;
                before = now;
                return still && panel.opened && !panel.settling && panel.shownStep === panel.step && panel.opacity === 1;
            }, cardLimit, "The card and field of a walked step are at rest before the pointer is measured");
            if (measureInput) {
                centredOn(surface, step.target);
            } else {
                const targetBox = Geometry.rect(surface, app.contentItem), frame = targetFrame(), pointer = paintedPointer();
                verify(Geometry.overlap(frame, targetBox) > 0, "The visible frame belongs to the named table, cell or tool: " + step.target);
                verify(Geometry.pointDistance(pointer.tip, frame) <= 2, "The painted pointer touches that target frame: " + step.target);
                if (step.target === "correlations.grid")
                    // A step on a whole view frames the area of the view, not the matrix drawn in it.
                    verify(frame.x <= targetBox.x && frame.y <= targetBox.y && frame.x + frame.width >= targetBox.x + targetBox.width
                           && frame.y + frame.height >= targetBox.y + targetBox.height, "The frame of the view holds the whole matrix: " + JSON.stringify({frame, targetBox}));
                else
                    verify(Geometry.pointDistance(pointer.tip, targetBox) <= 2 * one(panel, "tutorial.text").font.pixelSize,
                        "The painted pointer reaches the named rendered control: " + step.target);
            }
        }
        console.info("TUTORIAL_FIELD_POINTER " + JSON.stringify({id: tutorial, step: index + 1, target: step.target,
            field: named ? inputs.length === 1 : measureInput, measured: surface !== null}));
    }
    function test_field_pointer_aims_at_the_input_center_data() {
        return lessonRows(true);
    }
    function test_field_pointer_aims_at_the_input_center(data) {
        // Class: label-wrapper anchoring aims above the actual editable control.
        // The independent scene rectangle excludes the title even when the
        // production locator resolves a titled field wrapper.
        const step = scripts().find(entry => entry.id === data.tutorial).steps[data.index];
        if (/^(appBar|workflow|mainArea|statusBar)\./.test(step.target) || wholeViewStep(step)) {
            pointerMeasured(data, step, "a page or a whole view");
            return;
        }
        if (/\.list$/.test(step.target)) {
            // The card explains the table: its first cell's field is not what the pointer aims at.
            pointerMeasured(data, step, "a table");
            return;
        }
        const backgroundPosition = step.target.startsWith("background.position.");
        // The lesson selects the row before its position card. Prepare that
        // viewport before measuring the card's first placement.
        const steps = isolateLessonStep(data, !backgroundPosition && data.tutorial !== "lesson-3.16");
        const found = discoverStepControl(steps[data.index]);
        const inputs = inputFields(found.item, true);
        if (backgroundPosition)
            compare(inputs.length, 1, "The revealed background position has one rendered editable input");
        if (!inputs.length) {
            // The rule applies to fields and combo boxes, not page descriptions.
            pointerMeasured(data, step, "no input");
            return;
        }
        const input = inputs[0], surface = input.background;
        Ui.scrollIntoView(surface);
        selectAuthoredStep(data.index);
        panel.show();
        if (!backgroundPosition)
            settleTour();
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            return panel.opened && !panel.settling && panel.shownStep === panel.firstStep + data.index && panel.opacity === 1 && Ui.rendered(panel.background);
        }, cardLimit, "The actual selected callout completes its fade and positional settling before pixel measurement");
        // A table's columns and its scrolling may still move the field once the card has settled.
        let still = 0, last = "";
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            const now = JSON.stringify([Geometry.rect(surface, app.contentItem), Geometry.rect(panel.background, app.contentItem)]);
            still = now === last && !Ui.moving(app.contentItem) ? still + 1 : 0;
            last = now;
            return still >= 3;
        }, 5000, "The input and the card stand still before geometry is measured");
        verify(waitForPolish(app), "The pointer and the actual input finish layout before geometry is measured");
        verify(Ui.rendered(surface), "The target input surface is actually visible");
        compare(authoredStep, data.index, "A placement census leaves the explicitly selected authored step unchanged");
        centredOn(surface, step.target);
        pointerMeasured(data, step);
    }
    // Says what a case measured, so that one without an input does not pass unseen.
    function pointerMeasured(data, step, nothing = "") {
        console.info("TUTORIAL_FIELD_POINTER " + JSON.stringify({id: data.tutorial, step: data.index + 1, target: step.target,
            measured: nothing === "", nothing: nothing}));
    }

    function relativeLuminance(c) {
        const linear = value => value <= 0.04045 ? value / 12.92 : Math.pow((value + 0.055) / 1.055, 2.4);
        return 0.2126 * linear(c.r) + 0.7152 * linear(c.g) + 0.0722 * linear(c.b);
    }
    // ADR-0120 point 3. It names the light border and header by their tokens; their values are the app's.
    readonly property var amberColours: ({
        light: {fill: "#FFF2DC", border: "#F0A030", header: "#96661D"},
        dark: {fill: "#5E4522", border: "#E9A23B", header: "#D6B378"}
    })
    function test_callout_uses_amber_data() {
        return ["light", "dark"].map(theme => ({
                    tag: theme,
                    theme: theme
                }));
    }
    function test_callout_uses_amber(data) {
        const saved = Style.Colors.theme;
        try {
            Style.Colors.theme = data.theme === "light" ? Style.Colors.LightTheme : Style.Colors.DarkTheme;
            start("interface");
            settleCard();
            const rendered = outline(), body = rendered.shape;
            app.update();
            verify(waitForRendering(body), "The single callout shape is painted in the selected theme");
            const fill = rendered.path.fillColor, border = rendered.path.strokeColor;
            compare(fill.a, 1, "The callout uses a fully opaque background in both themes");
            const amber = amberColours[data.theme];
            compare(fill, Qt.color(amber.fill), "The callout has the theme's amber background");
            compare(border, Qt.color(amber.border), "The callout has the theme's amber border");
            compare(one(panel, "tutorial.progress").color, Qt.color(amber.header), "The callout's header row has the theme's amber text");
            compare(rendered.path.strokeWidth, 1, "The amber border is one pixel wide");
        } finally {
            Style.Colors.theme = saved;
        }
    }
    function test_callout_text_is_readable_data() {
        const themes = test_callout_uses_amber_data();
        return themes.concat(themes.map(row => ({tag: row.tag + "-footer", theme: row.theme, footer: true})));
    }
    function calloutInk(label) {
        const point = label.mapToItem(app.contentItem, label.width / 2, label.height / 2);
        let background;
        try {
            hideForPicture(label);
            verify(waitForRendering(app.contentItem), "The contrast observer captures the composited background");
            const image = grabImage(app.contentItem), scale = image.width / app.contentItem.width;
            background = image.pixel(Math.floor(point.x * scale), Math.floor(point.y * scale));
        } finally {
            hidden.when = false;
        }
        let effective = label.color.a;
        for (let parent = label; parent; parent = parent.parent)
            effective *= parent.opacity;
        // A button that became active rests one step of 255 before its full colour, which no eye sees: that counts as full.
        if (effective > 1 - 1.5 / 255)
            effective = 1;
        const ink = Qt.rgba(label.color.r * effective + background.r * (1 - effective),
            label.color.g * effective + background.g * (1 - effective),
            label.color.b * effective + background.b * (1 - effective), 1);
        const a = relativeLuminance(ink), b = relativeLuminance(background);
        return {ink: String(ink), background: String(background), ratio: (Math.max(a, b) + 0.05) / (Math.min(a, b) + 0.05)};
    }
    function footerInk() {
        const samples = {};
        for (const action of ["stop", "back", "next"]) {
            const button = one(panel, "tutorial." + action);
            const glyphs = Render.texts(button).filter(item => Ui.rendered(item));
            verify(glyphs.length > 0, "Contrast includes the original rendered glyph of " + action);
            samples[action] = {active: button.clickable, ink: glyphs.map(calloutInk)};
        }
        return samples;
    }
    function faint(labels) {
        return labels.map(label => Object.assign({object: label.objectName, text: label.text}, calloutInk(label))).filter(ink => ink.ratio < 4.5);
    }
    function test_callout_text_is_readable(data) {
        const saved = Style.Colors.theme;
        try {
            Style.Colors.theme = data.theme === "light" ? Style.Colors.LightTheme : Style.Colors.DarkTheme;
            start("interface");
            settleCard();
            app.update();
            verify(waitForRendering(app.contentItem), "The single callout shape is painted in the selected theme");
            if (data.footer) {
                // A button's colour changes over a moment when it becomes active, so the colour is read once it rests.
                const glyphs = action => Render.texts(one(panel, "tutorial." + action)).filter(item => Ui.rendered(item));
                const wrong = actions => [].concat(...actions.map(action => faint(glyphs(action))));
                const rests = actions => {
                    for (let wait = 0; wait < 100 && wrong(actions).length > 0; ++wait)
                        test.wait(50);
                    return wrong(actions);
                };
                const failures = rests(["stop", "next"]), first = footerInk();
                verify(first.stop.active && first.next.active && !first.back.active,
                    "The first step exposes two active actions and a disabled Back glyph");
                next(2, tourSteps().length);
                settleCard();
                failures.push(...rests(["stop", "back", "next"]));
                const second = footerInk();
                verify(second.back.active && second.stop.active && second.next.active,
                    "The second step exposes the same Back glyph as an enabled action");
                compare(first.back.ink.length, second.back.ink.length,
                    "The same glyph parts are compared before and after Back becomes enabled");
                for (let index = 0; index < first.back.ink.length; ++index)
                    verify(first.back.ink[index].ratio > 1 && first.back.ink[index].ratio < second.back.ink[index].ratio,
                        "The disabled Back glyph is visible and visibly quieter than its enabled state");
                compare(JSON.stringify(failures), "[]", "The card's active buttons keep the 4.5:1 contrast");
                return;
            }
            const title = one(panel, "tutorial.title");
            const visible = Render.texts(panel.contentItem).filter(item => Ui.rendered(item));
            verify(visible.includes(title), "The contrast check includes the actual rendered title");
            const footerLabels = new Set();
            for (const action of ["stop", "back", "next"])
                for (const label of Render.texts(one(panel, "tutorial." + action)))
                    footerLabels.add(label);
            const shown = visible.filter(item => !footerLabels.has(item)), header = shown.filter(item => item.parent === title.parent);
            verify(header.length >= 2 && shown.length > header.length, "The card shows its header row and its instruction");
            compare(JSON.stringify(faint(shown)), "[]", "The card's header row and instruction keep the 4.5:1 contrast");
        } finally {
            Style.Colors.theme = saved;
        }
    }
    function test_real_action_advances_without_next_data() {
        return [
            {
                tag: "create-experiment",
                tutorial: "lesson-3.2",
                target: "experiments.create"
            },
            {
                tag: "automatic-background",
                tutorial: "lesson-3.7",
                target: "background_estimate.use_model"
            }
        ];
    }
    function test_real_action_advances_without_next(data) {
        start(data.tutorial);
        const steps = scripts().find(entry => entry.id === data.tutorial).steps;
        const index = steps.findIndex(step => step.target === data.target);
        verify(index >= 0, "The scientific tutorial includes the independently specified action: " + data.target);
        if (data.target === "experiments.create") {
            const accept = steps.findIndex(step => step.target === "createProject.accept");
            verify(accept >= 0 && accept < index, "The creation witness has an explicit independent project setup");
            walkRequiredTutorial(data, accept);
            verify(Session.project.loadStructure(Probe.repoUrl("tests/fixtures/onboarding/simulation-structure.edi")), "The experiment action starts with a real LBCO structure");
            compare(Probe.rows(Session.project.experiments).length, 0, "The Create action starts without an experiment");
        } else {
            verify(Examples.fixture(Session, "pd-neut-cwl_hs-hrpt"), "The background choice uses lesson 3.7's saved measured input");
            Session.project.currentExperiment.backgroundEstimateUseModel = "subtract";
        }
        finishPages();
        // Isolate the action being tested, then use only the real UI input to
        // satisfy it. No Next or controller advancement follows that input.
        selectAuthoredStep(index);
        panel.show();
        settleTour();
        // The step opens its page once the card before it has faded, and counts an action from the moment its card stands.
        settleCard();
        finishPages();
        const found = discoverStepControl(steps[index]);
        Ui.scrollIntoView(found.item);
        if (data.target === "experiments.create") {
            Ui.click(test, Probe, app, data.target);
            tryVerify(() => requiredTargetItems("experiments.createDialog.type").length === 1, 2000,
                      "The Create action shows the experiment type dialog for the next card");
        } else {
            const combo = Render.descendants(found.item).find(item => item.popup !== undefined && typeof item.textAt === "function");
            verify(combo !== undefined, "The action gate operates the real background mode combo box");
            let ignore = -1;
            for (let row = 0; row < combo.count; ++row)
                if (/^ignore$/i.test(combo.textAt(row)))
                    ignore = row;
            verify(ignore >= 0, "The real background combo offers the tutorial's Ignore choice");
            tryVerify(() => {
                Ui.scrollIntoView(combo);
                return Ui.exposed(combo);
            }, 2000, "The actual combo finishes its group expansion and scrolls into view before input");
            Ui.click(test, Probe, app, data.target, false, () => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
            });
            tryCompare(combo.popup, "opened", true, 2000, "The user's input opens the actual background choices");
            keyClick(Qt.Key_Home);
            for (let row = 0; row < ignore; ++row)
                keyClick(Qt.Key_Down);
            keyClick(Qt.Key_Return);
            tryCompare(Session.project.currentExperiment, "backgroundEstimateUseModel", "ignore", 2000, "Selecting the actual Ignore choice changes the tutorial's model");
        }
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            return authoredStep > index;
        }, 2000, "A tutorial action advances when the user's action establishes its expected state, without another Next click");
    }
    function test_explanation_waits_for_next_data() {
        return ["interface", "lesson-2.1", "lesson-3.2"].map(id => ({
                    tag: id,
                    tutorial: id
                }));
    }
    function test_explanation_waits_for_next(data) {
        start(data.tutorial);
        const steps = scripts().find(entry => entry.id === data.tutorial).steps;
        let index = 0;
        if (data.tutorial !== "interface") {
            const target = data.tutorial === "lesson-2.1" ? "linkedStructure.scale.0" : "experiments.createDialog.type";
            const example = data.tutorial === "lesson-2.1" ? "pd-neut-cwl_lbco_simulation" : "pd-neut-cwl_lbco-hrpt";
            index = steps.findIndex(step => step.target === target && !step.check);
            verify(index >= 0, "Each scientific lesson has its independently identified explanation with no action check");
            verify(Examples.fixture(Session, example), "The explanation timing witness uses the original saved scientific model");
            // The type of an experiment is explained in the dialog that the step before it opens.
            const opener = steps[index - 1].check === "shown:" + target ? steps[index - 1] : null;
            selectAuthoredStep(opener ? index - 1 : index);
            panel.show();
            settleCard();
            if (opener) {
                press(one(app, opener.target), "Open the dialog that the card explains");
                tryVerify(() => {
                    OnboardingProbe.advanceClock(100);
                    OnboardingProbe.incubate(app);
                    return authoredStep === index;
                }, 2000, "Opening the dialog brings the card that explains it");
                settleCard();
            }
        }
        OnboardingProbe.startClock();
        clockTicks = 0;
        sentinel.start();
        OnboardingProbe.advanceClock(60000);
        verify(clockTicks > 0, "The explanation timing witness actually advances the injected QML clock");
        progress(index + 1, steps.length);
        sentinel.stop();
        OnboardingProbe.stopClock();
        next(index + 2, steps.length);
    }
    function test_parameter_status_splits_only_measured_projects_data() {
        return [
            {
                tag: "simulation",
                example: "pd-neut-cwl_lbco_simulation",
                measured: false
            },
            {
                tag: "measured",
                example: "pd-neut-cwl_lbco-hrpt",
                measured: true
            }
        ];
    }
    function test_parameter_status_splits_only_measured_projects(data) {
        verify(Examples.bundled(test, Session, data.example), "The status count uses an independent bundled simulation or measured example");
        Examples.waitForOpen(test, Session, data.example);
        AppState.open(AppState.Page.Analysis); // Home's status bar has no count of parameters.
        finishPages();
        settleTour();
        verify(waitForPolish(app), "The status bar publishes its count without waiting for unrelated workflow pages");
        compare(Session.project.fit.measured, data.measured, "The status witness has the intended presence or absence of measured data");
        const status = target("statusBar.parameters");
        const text = status.valueText;
        if (!data.measured) {
            verify(/^\d+$/.test(text), "Without measured data Parameters displays only its count, never the free/fixed split");
            verify(Number(text) > 0, "A populated simulation displays a nonzero parameter count");
            verify(!/free|fixed/i.test(Ui.text(status)), "The rendered simulation status has no hidden free/fixed suffix");
        } else {
            const counts = /^(\d+) in this fit \((\d+) free, (\d+) fixed\)$/.exec(text);
            verify(counts !== null, "With measured data Parameters retains its total, free and fixed counts");
            compare(Number(counts[1]), Number(counts[2]) + Number(counts[3]), "The measured status count equals its free and fixed parts");
            verify(Number(counts[1]) > 0, "The measured example displays a nonempty parameter census");
        }
    }
    // The shared filters (ADR-0031, ADR-0064): a selector for each property of a tutorial or example, then the search.
    readonly property var filterProperties: ["purpose", "fittingMode", "sampleForm", "probe", "beamMode"]
    function filterControls(root, prefix) {
        const selectors = {};
        for (const key of filterProperties)
            selectors[key] = one(root, prefix + ".filter." + key);
        const search = one(root, prefix + ".search"), combos = Object.values(selectors);
        let component = search.parent;
        while (component && !combos.every(combo => Render.descendants(component).includes(combo)))
            component = component.parent;
        verify(component !== null, "Search and every selector belong to one filter-bar component");
        return {
            search: search,
            selectors: selectors,
            component: component
        };
    }
    function openTutorialFilters() {
        AppState.open(AppState.Page.Home);
        finishPages();
        OnboardingProbe.startClock();
        let home;
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            home = Probe.objectsWithProperty(app, "text").find(item => item.text === "Tutorials" && Ui.rendered(item) && typeof item.clicked === "function");
            return home !== undefined;
        }, 2000, "Filters are reached through the actual Home Tutorials link");
        press(home, "Tutorials filters");
        tryCompare(chooser, "opened", true, 2000, "The Tutorials chooser opens before filter input");
        settleTour();
        return filterControls(chooser, "tutorials");
    }
    function chooseFilter(combo, index) {
        mouseClick(combo, combo.width / 2, combo.height / 2, Qt.LeftButton, Qt.NoModifier, 0);
        settleTour();
        tryCompare(combo.popup, "opened", true, 2000, "The actual filter options are visible before selection");
        const label = combo.textAt(index);
        const items = Render.descendants(combo.popup.contentItem).filter(item => item.text === label && typeof item.clicked === "function" && Ui.rendered(item));
        // Bring an off-screen value into the actual popup viewport, not directly
        // into the model's selected property.
        if (!items.length) {
            const lists = Probe.objectsWithProperty(combo.popup, "contentY").filter(item => typeof item.positionViewAtIndex === "function");
            verify(lists.length > 0, "A long filter popup exposes its real scrollable option list");
            lists[0].positionViewAtIndex(index, ListView.Contain);
            verify(waitForPolish(lists[0]), "The desired filter choice scrolls into view");
        }
        const delegates = Render.descendants(combo.popup.contentItem).filter(item => item.text === label && typeof item.clicked === "function" && Ui.rendered(item));
        compare(delegates.length, 1, "Each filter value is painted and selectable, including its count");
        press(delegates[0], "Choose " + label);
        tryCompare(combo.popup, "visible", false, 2000, "Selecting the actual choice closes its popup");
    }
    function tutorialInput() {
        // Manifest titles/descriptions/tags are the filter INPUT, never the
        // implementation's output list, predicate, or computed counts.
        const entries = scripts();
        verify(entries.every(entry => Array.isArray(entry.tags)), "Every tutorial supplies the tags displayed and filtered by its catalogue");
        return entries;
    }
    function filteredIds() {
        const table = one(chooser, "tutorials.list"), ids = [];
        for (let n = 0; n < table.count; ++n) {
            table.positionViewAtIndex(n, ListView.Contain);
            verify(waitForPolish(table), "Filtered tutorial rows are instantiated before their identity is read");
            const row = table.itemAtIndex(n);
            verify(row !== null && row.objectName.startsWith("tutorials.row."), "Every filtered row keeps its tutorial identity");
            ids.push(row.objectName.slice("tutorials.row.".length));
        }
        return ids.sort();
    }
    // The labels a row shows for its tags, from the tags' register.
    function shownTags(entry) {
        const register = JSON.parse(OnboardingProbe.sourceText(ExampleRoots.liveApp("tags.json"))).tags;
        return entry.tags.map(tag => {
            const family = register[tag.slice(0, tag.indexOf(":"))] || {}, value = tag.slice(tag.indexOf(":") + 1);
            return (family[value] || family[value.replace(/[-_]/g, " ")])?.label ?? value;
        });
    }
    function wantedTutorials(entries, query, category = "", value = "") {
        const terms = query.toLowerCase().split(/\s+/).filter(Boolean);
        return entries.filter(entry => {
            const text = [entry.title, entry.description].concat(entry.tags.map(tag => tag.slice(tag.indexOf(":") + 1)), query ? shownTags(entry) : []).join(" ").toLowerCase();
            const values = entry.tags.filter(tag => tag.startsWith(category + ":")).map(tag => tag.slice(category.length + 1));
            return terms.every(term => text.includes(term)) && (!value || (value === "__unknown__" ? !values.length : values.includes(value)));
        }).map(entry => entry.id).sort();
    }
    function liveTarget(name) {
        const candidates = Array.from(Probe.objectsNamed(app, name)).filter(item => Ui.rendered(Ui.target(item)));
        compare(candidates.length, 1, "The written step resolves one currently visible control, including dialog fields");
        return candidates[0];
    }
    function controlInstructionEnabled(step) {
        // Class: an instruction asks for an action after its control is locked.
        if (!/\b(set|choose|keep)\b/i.test(step.text))
            return;
        const control = liveTarget(step.target);
        verify(control.enabled && control.interactionEnabled !== false, "A step asking to set, choose or keep its control shows it enabled: " + step.target);
        const inputs = Render.descendants(control).filter(item => Ui.rendered(item) && (typeof item.selectAll === "function" || typeof item.textAt === "function"));
        for (const input of inputs)
            verify(input.enabled, "Every visible input described by the instruction is enabled when shown");
    }
    function aboveDialog(dialog) {
        // Class: a tutorial callout is occluded by a later-opened modal surface.
        verify(dialog !== null && dialog !== undefined, "The actual tutorial dialog is present");
        // ADR-0120: a modal dialog lies above the card, so the card stands beside what the dialog holds.
        tryVerify(() => {
            settleTour();
            return dialog.visible && dialog.opacity === 1 && panel.visible &&
                panel.opacity > 0.99 && panel.contentItem.opacity > 0.99 &&
                !panel.settling && panel.shownStep === panel.step;
        }, cardLimit, "The dialog and its callout finish appearing before they are compared");
        verify(dialog.contentItem && Ui.rendered(dialog.contentItem), "The actual open dialog exposes its rendered surface for inspection");
        const content = Geometry.rect(dialog.contentItem, app.contentItem);
        compare(Geometry.overlap(bodyBox(), content), 0, "The callout covers nothing the open dialog holds: " + JSON.stringify({card: bodyBox(), content: content}));
        // Compare the composed window with the callout's own subtree. Clear
        // rectangles alone cannot conceal another opaque item covering the callout.
        const root = panel.contentItem.parent;
        app.update();
        verify(waitForRendering(root) && waitForRendering(app.contentItem), "The modal and callout are painted before their actual compositing is inspected");
        const local = grabImage(root), screen = grabImage(app.contentItem), at = Geometry.rect(root, app.contentItem);
        let matched = 0, sampled = 0;
        for (let y = 5; y < root.height - 5; y += 7)
            for (let x = 5; x < root.width - 5; x += 7) {
                const sx = Math.round((at.x + x) * screen.width / app.contentItem.width), sy = Math.round((at.y + y) * screen.height / app.contentItem.height);
                if (sx < 0 || sy < 0 || sx >= screen.width || sy >= screen.height)
                    continue;
                ++sampled;
                if (screen.pixel(sx, sy) === local.pixel(Math.round(x * local.width / root.width), Math.round(y * local.height / root.height)))
                    ++matched;
            }
        verify(sampled > 0 && matched / sampled > 0.9, "The composed window actually shows the callout instead of an occluding dialog");
    }
    function mainAreaStep(step) {
        return /^workflow\.[^.]+\.mainContent$/.test(step.target);
    }
    function pageAreaCallout(step) {
        liveTarget(step.target);
        const body = bodyBox(), window = app.contentItem;
        const centred = {
            x: (window.width - body.width) / 2,
            y: (window.height - body.height) / 2,
            width: body.width,
            height: body.height
        };
        const words = text => " " + String(text).replace(/<[^>]*>/g, " ").replace(/\.(?=\s|$)/g, " ").replace(/[^a-z0-9._-]+/gi, " ").trim().toLowerCase() + " ";
        const prose = words(step.text);
        const named = Render.descendants(Ui.page(app)).filter(item => {
            if (!Ui.rendered(item))
                return false;
            const label = String(item.text || item.title || "").trim();
            return label.length > 1 && !label.includes("\n") && prose.includes(words(label));
        }).map(item => Geometry.rect(Ui.target(item), window));
        verify(body.x >= 0 && body.y >= 0 && body.x + body.width <= window.width && body.y + body.height <= window.height, "A pointerless callout stays inside the application window");
        for (const item of named)
            compare(Geometry.overlap(body, item), 0, "A pointerless callout does not cover a visible item named by its step");
        if (!named.some(item => Geometry.overlap(centred, item) > 0)) {
            fuzzyCompare(body.x + body.width / 2, window.width / 2, 1, "A pointerless callout is centred horizontally in the app window unless it would cover a named item");
            fuzzyCompare(body.y + body.height / 2, window.height / 2, 1, "A pointerless callout is centred vertically in the app window unless it would cover a named item");
        } else {
            const xs = [centred.x, 0, window.width - body.width], ys = [centred.y, 0, window.height - body.height];
            for (const item of named) {
                xs.push(item.x - body.width, item.x + item.width);
                ys.push(item.y - body.height, item.y + item.height);
            }
            let nearest = Infinity;
            for (const x of xs)
                for (const y of ys) {
                    const candidate = {
                        x: x,
                        y: y,
                        width: body.width,
                        height: body.height
                    };
                    if (x >= 0 && y >= 0 && x + body.width <= window.width && y + body.height <= window.height && named.every(item => Geometry.overlap(candidate, item) === 0))
                        nearest = Math.min(nearest, Math.hypot(x - centred.x, y - centred.y));
                }
            verify(Number.isFinite(nearest), "The named-item exception has a free position inside the actual window");
            verify(Math.hypot(body.x - centred.x, body.y - centred.y) <= nearest + 1, "Only a named-item overlap permits moving to the nearest free position");
        }
        paintedPointer(true);
    }
    function openLessonNameDialog(lesson) {
        start(lesson);
        walkRequiredTutorial({tutorial: lesson}, 1);
        const dialog = SettingsProof.creationDialog(app);
        verify(dialog !== null, "The learner opens the actual Create project dialog");
        tryCompare(dialog, "opened", true, 2000, "The name-step witness waits for the real creation dialog");
        const steps = scripts().find(item => item.id === lesson).steps;
        tryVerify(() => {
            settleTour();
            return steps[authoredStep]?.target === "createProject.name";
        }, 2000, "Opening Create advances to the real name-field instruction");
        return dialog;
    }
    function test_manual_project_name_preserves_the_callout_and_context_data() {
        return ["lesson-2.1", "lesson-3.2"].map(lesson => ({
                    tag: lesson,
                    lesson: lesson
                }));
    }
    function test_manual_project_name_preserves_the_callout_and_context(data) {
        // Accident: the learner chooses dew instead of the suggested lbco, then
        // closes the modal that owned the callout's former target.
        const dialog = openLessonNameDialog(data.lesson), field = findChild(dialog, "createProject.name");
        const steps = scripts().find(item => item.id === data.lesson).steps, index = authoredStep;
        verify(/name/i.test(steps[index].text) && /lbco/i.test(steps[index].text), "The name instruction offers lbco while allowing a user-entered name");
        aboveDialog(dialog);
        const pointer = paintedPointer(), box = Geometry.rect(field, app.contentItem), body = bodyBox();
        verify(Geometry.pointDistance(pointer.tip, targetFrame()) <= 2,
               "The visible name-step pointer reaches the outside frame around the actual name field");
        verify(!pointer.intersects(box), "The painted pointer leaves the editable project name unobscured");
        const fields = Render.descendants(dialog.contentItem).filter(item => Ui.rendered(item) && (typeof item.selectAll === "function" || typeof item.textAt === "function"));
        fields.push(dialog.standardButton(Dialog.Ok));
        for (const item of fields)
            compare(Geometry.overlap(body, Geometry.rect(item, app.contentItem)), 0, "The callout never covers a creation field or the actual OK button");
        dialog.projectParentDirectory = String(SettingsProof.emptyDirectory());
        verify(SettingsProof.type(field, "dew"), "The learner enters a valid project name other than lbco");
        press(dialog.standardButton(Dialog.Ok), "Create dew manually");
        tryVerify(() => {
            settleTour();
            return Session.project && Session.project.name === "dew" && authoredStep === index + 2;
        }, 3000, "Manual creation accepts dew and automatically advances beyond the closing name field");
        compare(dialog.visible, false, "The completed creation dialog closes");
        finishPages();
        settleCard();
        const step = steps[index + 2], current = liveTarget(step.target);
        verify(panel.visible && panel.opacity > 0.99, "The next callout remains visibly open after the target dialog closes");
        const sidebar = step.target.startsWith("sideBar.tab.") ? step.target : (String(step.via || "").startsWith("sideBar.tab.") ? step.via : "sideBar.tab.basic");
        verify(Ui.control(Probe, app, sidebar).checked, "The next instruction selects its named sidebar tab instead of retaining Extra");
        if (mainAreaStep(step))
            pageAreaCallout(step);
        else {
            const targetBox = Geometry.rect(Ui.target(current), app.contentItem);
            verify(Geometry.distance(bodyBox(), targetBox) <= 2 * one(panel, "tutorial.text").font.pixelSize, "The next visible callout attaches beside its own live target");
            verify(Geometry.pointDistance(paintedPointer().tip, targetBox) <= 4, "The next callout pointer reaches its live target after modal destruction");
        }
    }
    // The other tests wait far longer than a user should, so this one holds the fade to its normal time, on the app's own
    // clock. The app counts each painted frame for its own time, at most 30 ms, until the fade's 150 ms are full, and so
    // does this test: a slow frame of a busy machine changes nothing, a slower fade does.
    function test_a_card_fades_in_its_normal_time() {
        start("interface");
        settleCard();
        OnboardingProbe.stopClock();
        const frames = [], note = () => frames.push({at: Date.now(), fade: panel.fade}), from = panel.shownStep;
        app.frameSwapped.connect(note);
        try {
            mouseClick(one(panel, "tutorial.next"));
            tryVerify(() => panel.shownStep === from + 1 && frames[frames.length - 1]?.fade === 1 && !AppState.cardMoving, cardLimit, "Next brings the following card, whole in a painted frame");
        } finally {
            app.frameSwapped.disconnect(note);
        }
        const told = JSON.stringify(frames.map(frame => [frame.at - frames[0].at, Number(frame.fade.toFixed(2))]));
        const gone = frames.findIndex(frame => frame.fade === 0), back = frames.findIndex((frame, i) => i > gone && frame.fade > 0);
        const leaves = frames.findIndex(frame => frame.fade < 1), whole = frames.findIndex((frame, i) => i >= back && frame.fade === 1);
        // The window can have no reason to paint before the click, so the first frame seen may already be a fading one.
        verify(leaves >= 0 && gone > leaves && back > gone && whole > back, "The card fades out, is gone and fades in, frame by frame: " + told);
        const slowest = [];
        for (const [name, first, last] of [["out", leaves, gone], ["in", back, whole]]) {
            // The time before the first fading frame is not the fade's.
            const spans = frames.slice(first + 1, last + 1).map((frame, i) => frame.at - frames[first + i].at);
            const counted = spans.reduce((sum, span) => sum + Math.min(span, 30), 0);
            slowest.push(Math.max(...spans));
            console.info("CARD_FADE " + JSON.stringify({name, spans, counted}));
            verify(counted <= 150 + 2 * 30, `The card fades ${name} in the 150 ms of its frames, two frames more at most: ${told}`);
        }
        if (Math.min(...slowest) > 30)
            console.warn(`No fade was seen on a free machine: the longest painted frame took ${Math.max(...slowest)} ms`);
    }
    function observeColdTutorialCard(step, trigger, label) {
        const since = Date.now();
        let first, painted;
        const observe = () => {
            if (painted || !panel.opened || panel.settling || panel.shownStep !== panel.step ||
                panel.current?.target !== step.target || panel.opacity < 0.99 ||
                app.appBarCentralTabs.currentIndex !== workflowPages[step.page])
                return;
            const page = Ui.page(app);
            if (step.page !== "home" && !page?.item)
                return;
            const control = Ui.control(Probe, app, step.target);
            const shape = Render.descendants(panel.background)
                .find(item => OnboardingProbe.inheritsType(item, "QQuickShape"));
            const box = shape?.boundingRect;
            const points = box && (box.x < -2 || box.y < -2 ||
                box.x + box.width > shape.width + 2 || box.y + box.height > shape.height + 2);
            const frame = {
                elapsed: Date.now() - since, built: app.pagesBuilt, wanted: app.pagesWanted,
                pointer: Boolean(control && panel.placedTarget === control && points && panel.side)
            };
            if (!first)
                first = frame;
            if (frame.pointer)
                painted = frame;
        };
        app.frameSwapped.connect(observe);
        try {
            trigger();
            tryVerify(() => {
                OnboardingProbe.advanceClock(150);
                OnboardingProbe.incubate(app);
                app.update();
                return first !== undefined;
            }, cardLimit, "The original window renders the named tutorial card on its own ready page");
            if (!painted) {
                for (const until = Date.now() + cardLimit; !painted && Date.now() < until;) {
                    OnboardingProbe.advanceClock(150);
                    OnboardingProbe.incubate(app);
                    app.update();
                    wait(50);
                }
            }
        } finally {
            app.frameSwapped.disconnect(observe);
        }
        console.info("COLD_TUTORIAL_CARD " + JSON.stringify({label, target: step.target, first, painted: painted ?? null}));
        verify(first.built < first.wanted, "The first presented card is observed while later workflow pages still build");
        verify(first.pointer, "The first presented card paints its pointer to the visible named control");
    }

    function test_cold_create_tutorial_handoff_data() {
        return test_manual_project_name_preserves_the_callout_and_context_data();
    }
    function test_cold_create_tutorial_handoff(data) {
        // The settled test covers selecting the lesson through the Home list.
        // Begin this witness at the authored Create instruction on a cold window.
        const entry = scripts().find(tutorial => tutorial.id === data.lesson);
        const startIndex = entry.steps.findIndex(step => step.target === "createProject.name") - 1;
        verify(startIndex >= 0, "The lesson has the action that opens the real name field");
        OnboardingProbe.startClock();
        panel.begin(entry, false);
        panel.open();
        selectAuthoredStep(startIndex);
        panel.show();
        let create;
        tryVerify(() => {
            OnboardingProbe.advanceClock(150);
            OnboardingProbe.incubate(app);
            create = Ui.control(Probe, app, entry.steps[startIndex].target);
            return create && create.enabled && !panel.settling;
        }, 5000, "The Project card and its own Create control are ready");
        press(create, "Open the Create project dialog from its Project card");
        let dialog;
        tryVerify(() => {
            OnboardingProbe.advanceClock(150);
            OnboardingProbe.incubate(app);
            dialog = SettingsProof.creationDialog(app);
            return dialog?.opened && authoredStep === startIndex + 1 && !panel.settling;
        }, 5000, "Opening the actual Project dialog reaches the authored name instruction");
        const nextStep = entry.steps[authoredStep + 2];
        dialog.projectParentDirectory = String(SettingsProof.emptyDirectory());
        verify(SettingsProof.type(findChild(dialog, "createProject.name"), "dew"), "The learner enters a different valid name in the real dialog");
        const hold = holdLastPage();
        try {
            observeColdTutorialCard(nextStep, () => press(dialog.standardButton(Dialog.Ok), "Create dew manually"), data.lesson);
        } finally {
            releaseLastPage(hold);
        }
        verify(!dialog.visible && Session.project?.name === "dew", "The first actual Create action accepts the name and closes its dialog");
    }

    function test_cold_tour_project_handoff_data() {
        return [{tag: "interface", id: "interface"}, {tag: "tour-sidebar", id: "tour-sidebar"}];
    }
    Component {
        id: pendingReport
        Binding {
            property: "active"
            value: false
        }
    }

    function test_cold_tour_project_handoff(data) {
        const entry = scripts().find(tutorial => tutorial.id === data.id);
        const index = entry.steps.findIndex(step => step.page === "project" && step.target === "appBar.tab.structure");
        verify(index >= 0, "The tour has the Project card that offers the Structure tab");
        // Keep only the last page pending so the earlier tab receives a cold click
        // independently of how quickly a runner can incubate the rest of the workflow.
        const report = app.pageLoaders[app.pageLoaders.length - 1], hold = holdLastPage();
        try {
            OnboardingProbe.startClock();
            observeColdTutorialCard(entry.steps[index], () => {
                verify(Examples.fixture(Session, "pd-neut-cwl_lbco-hrpt"), "The cold handoff uses the tour's real measured LBCO project");
                panel.begin(entry, false);
                panel.open();
                selectAuthoredStep(index);
                panel.show();
            }, data.id);
            let tab;
            tryVerify(() => {
                tab = Ui.control(Probe, app, "appBar.tab.structure");
                if (tab && tab.enabled)
                    return true;
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return false;
            }, 5000, "Structure becomes actionable as soon as its page is ready");
            let readyAtPress;
            const observePress = () => {
                if (tab.pressed)
                    readyAtPress = [app.pagesBuilt, app.pagesWanted];
            };
            tab.pressedChanged.connect(observePress);
            try {
                press(tab, "First offered Structure action");
            } finally {
                tab.pressedChanged.disconnect(observePress);
            }
            console.info("COLD_TUTORIAL_ACTION " + JSON.stringify({id: data.id, readyAtPress}));
            verify(readyAtPress && readyAtPress[0] < readyAtPress[1], "The Structure pointer press reaches its ready tab during page preparation");
            progress(index + 2, entry.steps.length);
            compare(app.appBarCentralTabs.currentIndex, AppState.Page.Structure, "The first offered Structure action actually opens that page");
            verify(report.wanted && !report.active,
                   "Report is still wanted and held while the earlier Structure tab opens");
        } finally {
            releaseLastPage(hold);
        }
    }

    // Keeps the last page from being built, so a card or a click comes while a page is still wanted on any machine.
    function holdLastPage() {
        const report = app.pageLoaders[app.pageLoaders.length - 1], hold = pendingReport.createObject(test, {target: report});
        verify(hold !== null, "The cold witness can hold the production Report loader");
        return hold;
    }
    function releaseLastPage(hold) {
        hold.when = false;
        hold.destroy();
    }
    function test_cold_tour_workflow_pointer() {
        const step = tourSteps("interface")[0];
        compare(step.target, "appBar.workflow", "The first Interface card points at Workflow");
        const hold = holdLastPage();
        try {
            observeColdTutorialCard(step, () => start("interface"), "interface-start");
        } finally {
            releaseLastPage(hold);
        }
    }
    function test_named_parameter_rows_survive_view_changes_data() {
        const rows = [];
        for (const lesson of ["lesson-3.3", "lesson-3.5"])
            for (const mode of ["all-ascending", "all-descending", "filtered-ascending", "filtered-descending"])
                rows.push({
                    tag: lesson + "-" + mode,
                    lesson: lesson,
                    mode: mode
                });
        return rows;
    }
    function test_named_parameter_rows_survive_view_changes(data) {
        // Enumerate parameter mentions from prose against the live parameter
        // inventory, independently of the tutorial's target resolver or row index.
        start(data.lesson);
        verify(Examples.bundled(test, Session, "pd-neut-cwl_lbco-hrpt"), "The sorted-field census works with the actual measured LBCO parameter model");
        Examples.waitForOpen(test, Session, "pd-neut-cwl_lbco-hrpt");
        finishPages();
        const project = Session.project, steps = tourSteps(data.lesson);
        const release = steps.findIndex(step => step.target === "constraint.remove.0");
        if (release >= 0) {
            // Ba's B iso is absent from the editable view until this authored action removes the tie.
            selectAuthoredStep(release);
            panel.show();
            settleCard();
            walkRequiredTutorial({tutorial: data.lesson}, release, null, release);
        }
        let checked = 0;
        for (let index = 0; index < steps.length; ++index) {
            const step = steps[index];
            if (!/^parameters\.(?:free|value|su)@/.test(step.target))
                continue;
            const semantic = step.target.split("@")[1];
            const matches = Probe.rows(project.parameters).filter(row => requiredPathEnds(row.path, semantic));
            compare(matches.length, 1, "The row identity resolves independently in the complete parameter model: " + semantic);
            const wanted = matches[0].parameter;
            selectAuthoredStep(index);
            panel.show();
            progress(index + 1, steps.length);
            let tables;
            tryVerify(() => {
                OnboardingProbe.incubate(app);
                tables = requiredTargetItems("parameters.list");
                return tables.length === 1;
            }, 5000, "The authored Analysis sidebar tab renders one real parameter table before sorting");
            const model = tables[0].sourceModel, table = tables[0];
            model.clearFilters();
            if (data.mode.startsWith("filtered"))
                model.nameFilter = wanted.name;
            verify(OnboardingProbe.sortByRole(model, "path", data.mode.endsWith("descending")), "The named-row census sorts the actual filtered model by parameter path");
            const before = Probe.rows(model).map(row => row.path);
            panel.show();
            settleTour();
            const paths = Probe.rows(model).map(row => row.path);
            const currentRows = paths.filter(path => requiredPathEnds(path, semantic));
            compare(currentRows.length, 1, "The current filtered table contains exactly the same named row: " + semantic + " / " + paths.join("|"));
            const at = paths.indexOf(currentRows[0]);
            compare(paths.join("|"), before.join("|"), "Resolving a named row preserves the user's current filter and sort");
            // The table makes the rows of a new order over several frames.
            let delegate = null;
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                delegate = table.itemAtIndex(at);
                return delegate !== null && Ui.rendered(delegate) && !panel.settling;
            }, 2000, "The tutorial exposes its named row without relying on a fixed index: " + JSON.stringify({step: index + 1, target: steps[index].target, row: at, of: paths.length, wanted: semantic, contentY: table.contentY, height: table.height}));
            verify(panel.outlineBox?.visible, "The resorted view must show a frame for the actual authored row: " + step.target + " / " + data.mode);
            verify(Geometry.pointDistance(paintedPointer().tip, Geometry.rect(delegate, app.contentItem)) <= 4,
                   "Every named-parameter explanation points at that parameter's actual current row");
            ++checked;
        }
        verify(checked > 0, "The numbered lesson contributes a real named parameter to the sorted-row census");
    }
    function test_last_step_choices_name_the_actual_project_data() {
        const rows = [];
        for (const lesson of ["interface", "lesson-2.1", "lesson-3.2"])
            for (const prior of [false, true])
                for (const action of ["keep", "return", "stop"])
                    rows.push({
                        tag: lesson + "-" + prior + "-" + action,
                        lesson: lesson,
                        prior: prior,
                        action: action
                    });
        return rows;
    }
    function test_last_step_choices_name_the_actual_project(data) {
        let original = null, location = "", bytes = "";
        if (data.prior) {
            location = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"));
            verify(Session.openProject(location), "Completion ownership starts with an independently saved user project");
            original = Session.project;
            OnboardingProbe.rememberProject(original);
            original.description = "Unsaved user edit survives a tutorial";
            bytes = SettingsProof.text(location, "project.edi");
        }
        AppState.open(AppState.Page.Home);
        start(data.lesson);
        if (data.lesson !== "interface") {
            Ui.click(test, Probe, app, "home.start");
            settleTour();
            createLessonProject("dew");
            // The last card stands at a control that only a project with a structure and data has.
            prepareLessonProject(data.lesson);
        }
        // An example has no folder until it is saved: its location is a sentence, not a path.
        const destination = Session.needsSaveAs ? "" : Session.projectLocation;
        const tutorial = Session.project, steps = scripts().find(item => item.id === data.lesson).steps;
        verify(tutorial !== null, "Each tutorial owns an actual project at its completion");
        const saved = destination ? SettingsProof.text(destination, "project.edi") : "";
        tutorial.description = "An unsaved tutorial edit";
        selectAuthoredStep(steps.length - 1);
        panel.show();
        settleCard();
        const keep = one(panel, "tutorial.keep"), back = one(panel, "tutorial.back"), leave = one(panel, "tutorial.discard");
        compare(keep.ToolTip.text, "Keep working in this project");
        compare(leave.ToolTip.text, "Close the tutorial and its project");
        const ending = one(panel, "tutorial.end").text;
        verify(ending.includes(data.prior ? "close the tutorial and its project and return to yours" : "close the tutorial and its project without saving"), "The close explanation distinguishes an earlier project from a fresh session");
        verify(ending.includes("keep working in this project, unsaved"), "The keep explanation describes the real unsaved tutorial project");
        const a = Geometry.rect(keep, app.contentItem), b = Geometry.rect(leave, app.contentItem), c = Geometry.rect(back, app.contentItem);
        verify(Math.abs(a.y - b.y) <= 1 && Math.abs(a.y - c.y) <= 1, "The completion icons share the arrows' row");
        verify(b.x + b.width < c.x && c.x + c.width < a.x, "Close, Back and Keep have distinct nonoverlapping input areas");
        const stop = one(app, "statusBar.tutorial.stop");
        press(data.action === "keep" ? keep : data.action === "return" ? leave : stop, "Finish the tutorial with the named choice");
        tryCompare(panel, "visible", false, 2000, "A completion choice or final Stop ends the tutorial");
        if (data.action === "keep") {
            compare(Session.project, tutorial, "Keep working leaves the tutorial's project open");
            compare(tutorial.description, "An unsaved tutorial edit", "Keep does not discard the ongoing tutorial work");
        } else if (data.prior) {
            verify(OnboardingProbe.isRemembered(Session.project), "Return and Stop reopen the exact user's earlier project");
            compare(Session.project.description, "Unsaved user edit survives a tutorial", "Return preserves the user's unsaved changes");
        } else
            compare(Session.project, null, "Closing or stopping without an earlier project leaves no project open");
        if (location)
            compare(SettingsProof.text(location, "project.edi"), bytes, "Tutorial completion never writes the earlier user's project");
        if (destination) {
            const after = SettingsProof.text(destination, "project.edi");
            verify(after === saved || (data.action !== "keep" && after === ""), "Completion never saves unsaved tutorial edits; discarded temporary files may be removed");
        }
    }
    function test_pointer_directions_have_one_size_and_never_enter_the_target() {
        // Class: direction-dependent pointer geometry, especially a long down arrow.
        const steps = tourSteps(), seen = new Set();
        let dimensions = null, separation = null;
        const old = Preferences.sideBarSide;
        try {
            for (const side of ["Left", "Right"]) {
                Preferences.sideBarSide = side;
                endLesson();
                AppState.open(AppState.Page.Home);
                finishPages();
                start("interface");
                walkRequiredTutorial({tutorial: "interface"}, steps.length - 1, (step, control) => {
                    if (mainAreaStep(step))
                        return;
                    if (!step.target) {
                        paintedPointer(true);
                        return;
                    }
                    const box = Geometry.rect(Ui.target(control), app.contentItem), body = bodyBox(), pointer = paintedPointer();
                    const center = Geometry.center(body), direction = Math.abs(pointer.tip.x - center.x) > body.width / 2 ? (pointer.tip.x < center.x ? "left" : "right") : (pointer.tip.y < center.y ? "up" : "down");
                    seen.add(direction);
                    const size = [pointer.box.width, pointer.box.height].sort((a, b) => a - b);
                    if (dimensions === null)
                        dimensions = size;
                    fuzzyCompare(size[0], dimensions[0], 1, "The pointer base is equal in all four directions");
                    fuzzyCompare(size[1], dimensions[1], 1, "The pointer length is equal in all four directions");
                    const frame = targetFrame();
                    verify(!pointer.intersects(box), "No painted pointer pixels enter the target rectangle in any direction");
                    const gap = Geometry.pointDistance(pointer.tip, frame);
                    verify(gap <= 2, "The tip touches the painted frame's edge: " + JSON.stringify({step: step.target, gap: gap}));
                    if (separation === null)
                        separation = gap;
                    fuzzyCompare(gap, separation, 2, "All four pointer directions preserve the same small target gap");
                    if (step.target === "statusBar.fit.button")
                        compare(direction, "down", "The Fit instruction exercises the down-pointing case");
                });
            }
        } finally {
            Preferences.sideBarSide = old;
        }
        compare(Array.from(seen).sort().join(","), "down,left,right,up", "The real layout witness exercises every pointer direction");
    }
    function createLessonProject(name) {
        finishPages();
        // The app takes no click while a card moves, as in a user's hands.
        waitForCard();
        compare(Session.project, null, "A scientific lesson waits for user creation instead of silently creating a project");
        Ui.expandGroup(test, Probe, app, "group.getStarted");
        Ui.click(test, Probe, app, "project.create");
        settleTour();
        const dialog = SettingsProof.creationDialog(app);
        verify(dialog !== null, "The learner opens the real Create project dialog");
        tryCompare(dialog, "opened", true, 2000, "The project name is entered after the real dialog opens");
        dialog.projectParentDirectory = String(SettingsProof.emptyDirectory());
        const field = findChild(dialog, "createProject.name");
        verify(field !== null, "The real creation form owns its original Name editor");
        verify(field.enabled && Ui.exposed(field), "The original dialog Name editor is exposed before pointer input");
        mouseClick(field, field.width / 2, field.height / 2, Qt.LeftButton, Qt.NoModifier);
        tryVerify(() => field.activeFocus, 2000, "Real user input focuses Name before the tutorial actor types");
        verify(SettingsProof.type(field, name), "The learner types the tutorial project's name into the real form");
        press(dialog.standardButton(Dialog.Ok), "Create the learner-named project");
        tryVerify(() => Session.project !== null && Session.project.name === name, 3000, "The actual Create action opens the project the learner named");
    }
    function test_scientific_lessons_begin_with_user_project_creation_data() {
        const rows = [];
        for (const lesson of ["lesson-2.1", "lesson-3.2"])
            for (const ending of ["stop", "last"])
                rows.push({
                    tag: lesson + "-" + ending,
                    lesson: lesson,
                    ending: ending
                });
        return rows;
    }
    function test_scientific_lessons_begin_with_user_project_creation(data) {
        verify(Examples.bundled(test, Session, "pd-neut-cwl_cosio-d20"), "The Project-first accident starts with a user's existing project");
        Examples.waitForOpen(test, Session, "pd-neut-cwl_cosio-d20");
        const original = Session.project, destination = Session.projectLocation;
        original.description = "unsaved before Project-first lesson";
        OnboardingProbe.rememberProject(original);
        AppState.open(AppState.Page.Home);
        start(data.lesson);
        compare(app.appBarCentralTabs.currentIndex, AppState.Page.Home, "Simulation and Fitting both start on Home");
        compare(Session.project, null, "The tutorial puts aside the user's project without creating one itself");
        const steps = scripts().find(entry => entry.id === data.lesson).steps;
        const create = steps.findIndex(step => step.target === "project.create");
        const structure = steps.findIndex(step => step.page === "structure");
        verify(create === 1 && steps[0].target === "home.start" && steps[0].page === "home" && structure > create, "Home Start precedes Project Create, before any Structure step");
        Ui.click(test, Probe, app, "home.start");
        tryVerify(() => {
            // The card goes on in the app's clock, which stands still here unless it is moved.
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            return authoredStep === create;
        }, 2000, "The Start action advances the lesson to project creation");
        createLessonProject("learner_" + Qt.md5(data.lesson).slice(0, 12));
        verify(!OnboardingProbe.isRemembered(Session.project), "User creation makes a separate tutorial project");
        if (data.ending === "last") {
            // Completion ownership is orthogonal to scientific fitting; the
            // recipe actor covers those actions. Enter the real final control,
            // which only a project with a structure and data has.
            prepareLessonProject(data.lesson);
            selectAuthoredStep(steps.length - 1);
            panel.show();
            settleTour();
            settleCard();
            const discard = objects(panel).find(item => item.objectName === "tutorial.discard" && Ui.rendered(item));
            verify(discard !== undefined, "The final step offers its explicit return choice while Next is disabled");
            press(discard, "End the lesson and return to the user's project");
        } else {
            press(one(panel, "tutorial.stop"), "Stop the Project-first lesson");
        }
        tryCompare(panel, "visible", false, 2000, "Stopping or ending closes the scientific lesson");
        verify(OnboardingProbe.isRemembered(Session.project), "Stopping or ending restores the exact user's project");
        compare(Session.projectLocation, destination, "Project-first lessons preserve the user's original save destination");
        compare(Session.project.description, "unsaved before Project-first lesson", "The user's unsaved edits survive both tutorial endings");
    }
    function tutorialStrip() {
        const status = statusItems().filter(item => item.objectName.startsWith("statusBar") && Ui.rendered(item));
        const root = status.find(item => Render.texts(item).some(label => label.text === one(panel, "tutorial.progress").text));
        verify(root !== undefined, "The running tutorial has matching progress in the status bar");
        verify(!Render.texts(root).some(label => label.text === panel.title), "The status strip shows only progress, without the tutorial name");
        const actions = {};
        for (const action of ["stop", "back", "next"]) {
            const expected = action[0].toUpperCase() + action.slice(1);
            const matches = Render.descendants(root).filter(item => typeof item.clicked === "function" && Ui.rendered(item) && item.Accessible.name === expected);
            compare(matches.length, 1, "The tutorial status strip has one real icon action of that name: " + expected);
            compare(matches[0].ToolTip.text, actionTip(action), "Every strip action has its exact tooltip");
            actions[action] = matches[0];
        }
        const stop = Geometry.rect(actions.stop, app.contentItem), back = Geometry.rect(actions.back, app.contentItem), next = Geometry.rect(actions.next, app.contentItem);
        const a = back.x - stop.x - stop.width, b = next.x - back.x - back.width;
        verify(a >= 0 && b >= 0 && Math.abs(stop.y - next.y) <= 1, "The strip uses Stop/Back/Next order in one nonoverlapping row");
        fuzzyCompare(a, b, 1, "The status strip uses equal Stop/Back and Back/Next gaps");
        // On the last step of a tutorial with a project of its own the card closes or keeps that project (ADR-0064).
        const ending = panel.atEnd && panel.offersKeep;
        const popupStop = Geometry.rect(one(panel, ending ? "tutorial.discard" : "tutorial.stop"), app.contentItem), popupBack = Geometry.rect(one(panel, "tutorial.back"), app.contentItem), popupNext = Geometry.rect(one(panel, ending ? "tutorial.keep" : "tutorial.next"), app.contentItem);
        fuzzyCompare(a, popupBack.x - popupStop.x - popupStop.width, 1, "Strip and callout use the same equal navigation gap");
        fuzzyCompare(b, popupNext.x - popupBack.x - popupBack.width, 1, "Strip and callout use the same Back/Next gap");
        const fitItems = statusItems().filter(item => item.objectName.startsWith("statusBar.fit.") && Ui.rendered(item));
        if (Session.project && Session.project.fit.canUndo)
            verify(fitItems.some(item => item.objectName === "statusBar.fit.outcome"), "After a real fit the placement witness includes the visible fit-status items");
        // Without data to fit the button is not shown and takes no room. ADR-0064: the strip is Step n of N, then its actions.
        const fitRight = Math.max(0, ...fitItems.map(item => {
            const box = Geometry.rect(item, app.contentItem);
            return box.x + box.width;
        }));
        verify(stop.x > fitRight, "The tutorial strip follows the complete fit group at the right of the status bar");
        const progressBox = Geometry.rect(Render.texts(root).find(label => label.text === one(panel, "tutorial.progress").text), app.contentItem);
        const separators = Render.descendants(root).filter(item => Ui.rendered(item) && item.width > 0 && item.width <= 2 && item.height >= next.height / 2 && item.color !== undefined && item.color.a > 0);
        verify(separators.some(item => {
            const r = Geometry.rect(item, app.contentItem);
            return r.x > fitRight && r.x + r.width < stop.x;
        }), "A visible vertical separator divides the tutorial strip from Fit");
        verify(separators.some(item => {
            const r = Geometry.rect(item, app.contentItem), gap = progressBox.x - r.x - r.width;
            return gap >= 0 && gap <= 2 * one(panel, "tutorial.text").font.pixelSize;
        }), "The tutorial strip also retains the status bar's usual separator on its left");
        for (const action of Object.keys(actions)) {
            const button = actions[action], circles = Render.descendants(button.background).filter(item => item.color !== undefined && item.color.a > 0 && item.radius >= Math.min(item.width, item.height) / 2);
            verify(circles.length > 0, "Status-strip actions use the app's visible light circular icon background");
        }
        return actions;
    }
    function test_status_strip_stays_fixed_and_drives_the_same_tutorial_data() {
        // Stop ends each row, on the last card in the last row.
        return partRows();
    }
    // Ten steps of the tour a row, and five of a lesson, whose cards take longer to settle (step_windows.py).
    function partRows() {
        const rows = [];
        for (const lesson of ["interface", "lesson-2.1", "lesson-3.2"]) {
            const length = lesson === "interface" ? 10 : 5, count = tourSteps(lesson).length;
            for (let from = 0; from < count; from += length)
                rows.push({
                    tag: lesson + "-" + (from / length + 1),
                    lesson: lesson,
                    from: from,
                    end: Math.min(from + length, count)
                });
        }
        return rows;
    }

    // These steps are chosen without the work before them, so a card can have no control to stand at and is not drawn.
    // The strip is there for it all the same.
    function settleCardOrAbsent() {
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            return !panel.settling && panel.shownStep === panel.step && (panel.opacity === 1 || panel.targetAbsent);
        }, cardLimit, "The strip is measured once the step's card stands or its control is found absent");
    }
    function test_status_strip_stays_fixed_and_drives_the_same_tutorial(data) {
        start(data.lesson);
        const steps = scripts().find(entry => entry.id === data.lesson).steps;
        if (data.lesson !== "interface") {
            Ui.click(test, Probe, app, "home.start");
            settleTour();
            createLessonProject("strip_" + Qt.md5(data.lesson).slice(0, 12));
        }
        const explain = steps.findIndex(step => !step.check);
        verify(explain >= 0 && explain + 1 < steps.length, "Every tutorial supplies an explanation for the strip's actual Next/Back witness");
        selectAuthoredStep(explain);
        panel.show();
        settleCardOrAbsent();
        const buttons = tutorialStrip();
        const positions = ["stop", "back", "next"].map(action => Geometry.rect(buttons[action], app.contentItem));
        press(buttons.next, "Status-bar Next");
        progress(explain + 2, steps.length);
        press(tutorialStrip().back, "Status-bar Back");
        progress(explain + 1, steps.length);
        for (let index = data.from; index < data.end; ++index) {
            selectAuthoredStep(index);
            panel.show();
            settleCardOrAbsent();
            const current = tutorialStrip();
            ["stop", "back", "next"].forEach((action, at) => {
                const box = Geometry.rect(current[action], app.contentItem);
                fuzzyCompare(box.x, positions[at].x, 1, "Status-strip buttons keep their horizontal screen position across all steps");
                fuzzyCompare(box.y, positions[at].y, 1, "Status-strip buttons keep their vertical screen position across all steps");
            });
        }
        const progressText = one(panel, "tutorial.progress").text;
        if (data.end === steps.length)
            compare(tutorialStrip().next.clickable, false, "The status Next stays disabled on the final card");
        press(tutorialStrip().stop, "End from the fixed strip");
        tryCompare(panel, "visible", false, 2000, "The strip's Stop ends the same tutorial as the callout");
        verify(!statusItems().some(item => Ui.rendered(item) && Render.texts(item).some(label => label.text === progressText)), "The tutorial status strip disappears after Stop and after the last step");
    }
    function targetFrame() {
        verify(panel.outlineBox?.visible, "A targeted instruction draws a visible frame");
        compare(panel.outlineBox.border.width, 2, "The target frame has a two-pixel line");
        return Geometry.rect(panel.outlineBox, app.contentItem);
    }
    function test_all_lesson_pointers_keep_one_size_and_touch_the_target_data() {
        return ["interface", "lesson-2.1", "lesson-3.2"].map(lesson => ({
                    tag: lesson,
                    lesson: lesson
                }));
    }
    function test_all_lesson_pointers_keep_one_size_and_touch_the_target(data) {
        start(data.lesson);
        let size = null, gap = null;
        walkRequiredTutorial({tutorial: data.lesson}, panel.stepCount - 1, (step, current) => {
            if (!step.target) {
                verify(!Array.from(Probe.objectsNamed(app, "tutorial.pointer")).some(item => Ui.rendered(item)),
                    "An intentionally unanchored explanation has no painted pointer");
                return;
            }
            verify(current !== null && Ui.rendered(Ui.target(current)), "Every lesson step resolves its actual visible target before pointer measurement");
            settleCard();
            if (mainAreaStep(step)) {
                pageAreaCallout(step);
                return;
            }
            const target = Geometry.rect(Ui.target(current), app.contentItem), body = bodyBox(), pointer = paintedPointer();
            const dims = [pointer.box.width, pointer.box.height].sort((a, b) => a - b);
            if (size === null)
                size = dims;
            fuzzyCompare(dims[0], size[0], 1, "Every step keeps the same pointer thickness regardless of placement side");
            fuzzyCompare(dims[1], size[1], 1, "Every step keeps the same pointer length instead of stretching a wedge: " + JSON.stringify({step: step.target, box: pointer.box, card: body, target: target}));
            const frame = targetFrame();
            verify(Geometry.pointDistance(pointer.tip, frame) <= 2, "The painted tip touches the frame's edge: " + JSON.stringify({step: step.target, tip: pointer.tip, frame: frame}));
            const surfaces = [];
            if (current instanceof Templates.CheckBox || current instanceof Templates.Switch) {
                verify(Ui.rendered(current.indicator), "An anchored check or switch exposes its visible indicator");
                surfaces.push(Geometry.rect(current.indicator, app.contentItem));
                if (current.text) {
                    const label = current.contentItem;
                    verify(Ui.rendered(label) && label.text === current.text && label.contentWidth > 0,
                        "The named choice exposes the painted text belonging to its indicator");
                    const left = current.mirrored ? label.width - label.rightPadding - label.contentWidth : label.leftPadding;
                    surfaces.push(label.mapToItem(app.contentItem, left, (label.height - label.contentHeight) / 2,
                        label.contentWidth, label.contentHeight));
                }
            } else if (current instanceof Templates.ComboBox && current.shortPrettyName) {
                const labels = Render.texts(current).filter(label => label.text === current.shortPrettyName);
                compare(labels.length, 1, "The named selector displays its own title");
                verify(Ui.rendered(current.background), "The named selector displays the box holding its current value");
                surfaces.push(Geometry.rect(current.background, app.contentItem), Geometry.rect(labels[0], app.contentItem));
            }
            for (const surface of surfaces)
                verify(Geometry.overlap(frame, surface) >= surface.width * surface.height - 1,
                    "The frame encloses the control together with its own visible text: " + step.target);
            verify(!(surfaces.length ? surfaces : [target]).some(surface => pointer.intersects(surface)),
                "The pointer never enters a painted part of the target: " + step.target);
            compare(Geometry.overlap(body, target), 0, "A callout never overlaps the target it describes: " + JSON.stringify({step: step.target, card: body, target: target}));
            verify(body.x >= 0 && body.y >= 0 && body.x + body.width <= app.contentItem.width && body.y + body.height <= app.contentItem.height, "The complete callout stays inside the application window");
            const distance = Geometry.distance(body, frame);
            if (gap === null)
                gap = distance;
            verify(distance <= 2 * one(panel, "tutorial.text").font.pixelSize, "The callout uses a small gap beside its target");
            // ADR-0120 lets a tip lie up to 2 px off its edge; the size of the arrow never changes.
            fuzzyCompare(distance, gap, 2, "The nearest callout edge uses one fixed gap across every lesson step");
        });
    }
    function selectedContext(items = Render.descendants(Ui.page(app))) {
        return items.filter(item => item.checked && (/^mainArea\..*\.tab\./.test(item.objectName) || item.objectName.startsWith("sideBar.tab."))).map(item => item.objectName).sort();
    }
    readonly property var workflowPages: ({
        home: AppState.Page.Home,
        project: AppState.Page.Project,
        structure: AppState.Page.Structure,
        experiment: AppState.Page.Experiment,
        analysis: AppState.Page.Analysis,
        report: AppState.Page.Report
    })
    readonly property int cardLimit: 20000
    function settleCard(fast = false) {
        const settled = () => !panel.settling && panel.shownStep === panel.step && panel.opacity === 1;
        if (fast && settled())
            return;
        // The card waits up to six real seconds for its control to stay in place, and then fades in over several
        // painted frames. A busy machine paints few of them, so the limit is far above what a user waits.
        try {
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return settled();
            }, cardLimit, "The card finishes moving to its step before it is measured");
        } finally {
            if (!settled())
                console.info("CARD_STATE", cardState());
        }
    }
    function cardState() {
        const dialogs = Probe.visibleDialogs(app).map(dialog => dialog.objectName || String(dialog));
        return JSON.stringify({target: panel.current?.target, step: panel.step, shownStep: panel.shownStep,
            settling: panel.settling, opacity: panel.opacity, targetAbsent: panel.targetAbsent, covered: panel.covered, dialogs,
            fade: panel.fade, anchored: panel.anchored, starting: panel.starting, hidden: panel.inspectionCardHidden,
            placed: panel.placedTargetRect, card: Qt.rect(panel.x, panel.y, panel.width, panel.height)});
    }
    function proveStepContext(step, currentPageOnly = false) {
        if (!currentPageOnly)
            finishPages();
        settleCard(currentPageOnly);
        compare(app.appBarCentralTabs.currentIndex, workflowPages[step.page], "Each step establishes its own correct workflow page");
        const page = Ui.page(app);
        if (!step.target) {
            verify(!Array.from(Probe.objectsNamed(app, "tutorial.pointer")).some(item => Ui.rendered(item)), "A card without a control has no pointer");
            return selectedContext();
        }
        // A window of the step may still be appearing.
        let current = null;
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            // The fit results are a window over the page.
            current = step.target.startsWith("fit.results.") ? liveTarget(step.target) : Ui.control(Probe, app, step.target);
            return current !== null && Ui.rendered(Ui.target(current));
        }, 5000, "Each step resolves the visible target on the current page and tab, never a hidden copy: " + step.target);
        if (!current.enabled) {
            // ADR-0064: a control disabled by design is named only by a card that says when it becomes enabled.
            verify(/\bgrey\b.*\b(until|after)\b/i.test(step.text), "A disabled control's card says when it becomes enabled: " + step.target);
        } else if (step.target.includes(".tab.") && !step.check && (!step.target.startsWith("appBar.") || step.target === "appBar.tab." + step.page)) {
            // The last card points at the page to go to next.
            verify(current.checked, "A described available tab is selected by its own step");
        }
        const groups = Render.descendants(page).filter(item => item.objectName.startsWith("group.") && Ui.inPane(Ui.target(item)));
        // The Text tab holds the text; a tab with nothing on this page says so itself.
        const content = Render.descendants(page).some(item => /^(text\.view|sideBar\.note\.(waiting|invite))$/.test(item.objectName) && Ui.inPane(item) && Ui.rendered(item));
        if (step.page !== "home")
            verify(groups.length > 0 || content, "Tour context restoration never leaves a workflow sidebar empty");
        if (step.target.startsWith("group.")) {
            compare(current.collapsed, false, "Every group-target step unfolds its group without requiring a per-step flag: " + step.target);
            verify(Render.descendants(current.contentItem).some(item => item !== current.contentItem && Ui.rendered(item)), "An unfolded group exposes actual content in the current sidebar viewport");
        }
        controlInstructionEnabled(step);
        if (mainAreaStep(step)) {
            pageAreaCallout(step);
            return selectedContext();
        }
        // A group's card stands beside its open box, not only its header.
        const control = Geometry.rect(step.target.startsWith("group.") ? current : Ui.target(current), app.contentItem);
        const pointer = paintedPointer();
        const anchor = calloutAnchor(step.target, control, pointer);
        const rect = calloutReference(step, control);
        const gap = Math.max(Geometry.distance(bodyBox(), anchor), Geometry.distance(bodyBox(), rect));
        verify(gap <= 2 * one(panel, "tutorial.text").font.pixelSize, "The callout attaches to the current visible copy instead of floating in a corner: " + JSON.stringify({step: step.target, card: bodyBox(), target: rect}));
        verifyPointerTarget(step, pointer, rect);
        return selectedContext();
    }
    function test_tour_table_lifecycle_emits_no_qml_runtime_errors() {
        // Class: detached delegate lifecycle warnings during table remeasurement.
        verify(OnboardingProbe.startHostLog().length > 0, "The tour warning census installs the actual run log with private storage and an injected clock");
        tourLogOpen = true;
        console.warn("tour-log-warning-control");
        start("interface");
        OnboardingProbe.startClock();
        const steps = tourSteps();
        const fit = steps.findIndex(step => step.target === "statusBar.fit.button" && requiredFitStep(step));
        verify(fit >= 0, "Getting around contains its own real Fit action");
        let measured = 0;
        for (let index = 0; index < steps.length; ++index) {
            if (index)
                next(index + 1, steps.length);
            finishPages();
            for (const table of Render.descendants(Ui.page(app))) {
                if (!Ui.rendered(table) || typeof table.itemAtIndex !== "function" || table.columnWidths === undefined)
                    continue;
                const width = table.width;
                table.width = width + 1;
                OnboardingProbe.advanceClock(200);
                table.width = width;
                OnboardingProbe.advanceClock(200);
                verify(waitForPolish(table), "A real table remeasurement and delegate lifecycle finish under the tour");
                ++measured;
            }
            compare(requiredFitStarts, Number(index > fit),
                "Only the authored Fit action begins a worker during the table lifecycle walk");
        }
        const text = OnboardingProbe.finishHostLog();
        tourLogOpen = false;
        verify(measured > 0 && text.includes("tour-log-warning-control"), "The witness reaches real table remeasurement and proves warnings enter the actual run log");
        verify(!/(TypeError|ReferenceError):/.test(text), "No QML TypeError or ReferenceError reaches the run log during the complete tour and table remeasurement");
    }
    function statusItems() {
        return Array.from(Probe.visualObjectsNamed(Ui.windowRoot(app), "statusBar", true));
    }
    function transitionState() {
        const items = Render.descendants(Ui.page(app)), groups = items.filter(item => item.objectName.startsWith("group.") && Ui.inPane(Ui.target(item)));
        const scrolls = items.filter(item => typeof item.contentY === "number" && Ui.inPane(item));
        const progressLabels = statusItems().filter(item => item.objectName.startsWith("statusBar") && Ui.rendered(item));
        const progress = [];
        for (const root of progressLabels)
            for (const label of Render.texts(root))
                if (/^Step \d+ of \d+$/.test(label.text) && !progress.includes(label.text))
                    progress.push(label.text);
        const at = bodyBox();
        return {
            page: app.appBarCentralTabs.currentIndex,
            tabs: JSON.stringify(selectedContext(items)),
            context: JSON.stringify([app.appBarCentralTabs.currentIndex, selectedContext(items), groups.map(item => [item.objectName, item.height]), scrolls.map(item => [item.objectName, item.contentY])]),
            opacity: panel.visible ? panel.opacity * panel.contentItem.opacity * panel.background.opacity : 0,
            x: at.x,
            y: at.y,
            width: at.width,
            height: at.height,
            bottom: at.y + at.height,
            side: panel.side,
            shownStep: panel.shownStep,
            calloutProgress: one(panel, "tutorial.progress").text,
            outlineVisible: !!panel.outlineBox?.visible && panel.outlineBox.opacity > 0,
            progress: progress
        };
    }
    function test_each_step_fades_out_before_context_and_in_after_settling_data() {
        return tourSteps().map((step, index) => ({tag: `${index + 1}-${step.target}`, index}));
    }
    function test_each_step_fades_out_before_context_and_in_after_settling(data) {
        // ADR-0064 holds the old card in place while it fades, then settles the destination before fading in.
        // Keep the selector while the known-red records still use its name.
        start("interface");
        const steps = tourSteps(), previous = data.index ? data.index - 1 : steps.length - 1;
        if (steps[previous].target.startsWith("fit.results.")) {
            // Its card goes on only after a fit of this project, which the step before starts.
            jumpToStep(previous - 1);
            press(one(panel, "tutorial.next"), "Start the fit whose results the card shows", true, false);
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return panel.shownStep === panel.firstStep + previous && panel.opacity === 1 && !panel.settling;
            }, requiredFitWaitMs(1), "The fit opens its results and their card");
        } else {
            jumpToStep(previous);
        }
        settleTour();
        finishPages();
        // All transition durations are private test inputs, never wall-clock sleeps.
        const animations = Probe.objectsWithProperty(app, "duration").filter(item => OnboardingProbe.inheritsType(item, "QQuickNumberAnimation"));
        verify(animations.length > 0, "The frame gate injects real UI animation durations");
        for (const animation of animations)
            animation.duration = 160;
        const destination = steps[data.index];
        if (destination.target.startsWith("group.")) {
            const groups = objects(app).filter(item => item.objectName === destination.target && typeof item.collapsed === "boolean");
            for (const group of groups)
                group.collapsed = true;
            settleTour();
        }
        beating = true;
        progress(previous + 1, steps.length);
        settleCard();
        const shown = panel.firstStep + data.index, previousStep = steps[previous];
        const fits = requiredFitStep(previousStep);
        if (previousStep.check === "open:mainArea.tab.correlations" && Session.project.correlations.labels.length < 2) {
            // A direct arrival at Correlations otherwise has no fitted matrix to open.
            const fit = Session.project.fit;
            tryVerify(() => Session.project.readyForEdit() && fit.available, 5000,
                      "The Correlations transition has its real fit context");
            fit.start();
            tryVerify(() => !fit.running && fit.outcome === "success", requiredFitWaitMs(1),
                      "An actual preliminary fit supplies the Correlations matrix");
            const result = Probe.visibleDialogs(app).find(dialog => dialog.objectName === "fit.results");
            if (result)
                result.close();
            settleCard();
        }
        const trace = [transitionState()];
        if (data.index)
            press(one(panel, "tutorial.next"), "Start the observed step transition", fits, false);
        else {
            selectAuthoredStep(0);
            panel.show();
        }
        const sample = milliseconds => {
            OnboardingProbe.advanceClock(milliseconds);
            app.update();
            verify(waitForRendering(app.contentItem), "Each transition sample observes an actually rendered frame");
            trace.push(transitionState());
        };
        let settled = 0;
        tryVerify(() => {
            sample(settled ? 100 : 16);
            const frame = trace[trace.length - 1];
            if (frame.shownStep === shown && frame.opacity === 1)
                ++settled;
            else
                settled = 0;
            return settled >= 12;
        }, fits ? requiredFitWaitMs(1) : 15000,
        "The action completes and the destination has twelve stable rendered observations");
        const initial = trace[0], final = trace[trace.length - 1];
        const nextText = "Step " + (data.index + 1) + " of " + steps.length;
        const oldText = "Step " + (previous + 1) + " of " + steps.length;
        compare(initial.opacity, 1, "The trace begins with the old card fully visible");
        compare(initial.shownStep, panel.firstStep + previous, "The trace starts at the real preceding step");
        compare(final.shownStep, shown, "The trace ends at the destination step");
        const blank = trace.findIndex(frame => frame.opacity === 0);
        verify(blank > 0, "The old card completely disappears before the destination is painted");
        // Next first does what the old step asks (ADR-0064): that may open its page, or add the fit's line to its card.
        const opensPage = /^page:(\w+)$/.exec(data.index ? previousStep.check ?? "" : ""), last = trace[blank - 1];
        if (opensPage)
            compare(last.page, workflowPages[opensPage[1]], "The old step's action opens the page it names before the card has gone");
        const full = trace.slice(0, blank).map(frame => frame.opacity).lastIndexOf(1);
        let turned = false;
        const appearing = trace.findIndex((frame, index) => index > blank && frame.opacity > 0);
        verify(appearing > blank, "A rendered blank separates the old and new cards");
        verify(trace.slice(1, blank).some(frame => frame.opacity > 0 && frame.opacity < 1),
               "The old card fades through a visible intermediate frame");
        verify(trace.slice(appearing).some(frame => frame.opacity > 0 && frame.opacity < 1),
               "The new card fades through a visible intermediate frame");
        for (let index = 0; index < trace.length; ++index) {
            const frame = trace[index];
            if (index >= blank && index < appearing) {
                compare(frame.opacity, 0, "No card is painted while its context changes");
                verify(!frame.outlineVisible, "No outline is painted between the cards");
                continue;
            }
            const old = index < blank;
            const card = old ? initial : final, progress = old ? oldText : nextText;
            if (index > 0) {
                const prior = trace[index - 1].opacity;
                verify(old ? frame.opacity <= prior : frame.opacity >= prior,
                       "The old fade never brightens and the new fade never darkens");
            }
            compare(frame.shownStep, card.shownStep, "Only the previous and destination card are painted");
            compare(frame.calloutProgress, progress, "The callout shows the step it is actually painting");
            verify(frame.progress.includes(progress) && !frame.progress.includes(old ? nextText : oldText),
                   "Only the painted step is shown in the status strip while its card is visible");
            // A card that waits for the fit grows by one line, away from the edge it hangs on.
            const edges = old && fits ? ["x", "width", initial.side === "above" ? "bottom" : "y"] : ["x", "y", "width", "height"];
            for (const edge of edges)
                fuzzyCompare(frame[edge], card[edge], 0.5, "The displayed card keeps its settled geometry through the fade: " + edge);
            if (old && fits && index >= full)
                fuzzyCompare(frame.height, trace[full].height, 0.5, "The card that waited for the fit keeps its height while it fades");
            turned = turned || (old && frame.page !== initial.page);
            if (turned && old && opensPage) {
                // The opened page still builds its groups.
                compare(frame.page, last.page, "The opened page stays while the old card is visible");
                compare(frame.tabs, last.tabs, "The tabs of the opened page stay while the old card is visible");
                continue;
            }
            compare(frame.context, card.context, old
                ? "The page, tabs, groups and scrolls retain the old context while its card is visible"
                : "The page, tabs, groups and scrolls are already settled when the new card becomes visible");
        }
        if (!destination.target)
            verify(!panel.outlineBox?.visible, "An untargeted destination never shows the preceding control's outline");
    }
    function test_tour_groups_and_tabs_follow_live_layout_order() {
        // Class: narration order diverges from the live layout after groups move.
        start("tour-sidebar");
        const steps = tourSteps("tour-sidebar");
        let groupContext = "", previousGroup = "";
        const previousTabs = {};
        for (let index = 0; index < steps.length; ++index) {
            if (index)
                next(index + 1, steps.length);
            finishPages();
            const step = steps[index];
            if (!step.target)
                continue;
            const visible = requiredStepItems(step.target);
            compare(visible.length, 1, "The active page or popup exposes the tour's named control: " + step.target);
            const current = visible[0];
            if (step.target.startsWith("group.")) {
                const context = step.page + ":" + selectedContext().filter(name => name.startsWith("sideBar.tab.")).join(",");
                const groups = Render.descendants(Ui.page(app)).filter(item => item.objectName.startsWith("group.") && Ui.inPane(Ui.target(item))).sort((a, b) => Geometry.rect(Ui.target(a), app.contentItem).y - Geometry.rect(Ui.target(b), app.contentItem).y).map(item => item.objectName);
                verify(groups.includes(step.target), "The narrated group belongs to the running app's current sidebar layout");
                if (context === groupContext && previousGroup) {
                    verify(groups.includes(previousGroup), "Consecutive narrated groups remain in the same live sidebar census");
                    verify(groups.indexOf(step.target) > groups.indexOf(previousGroup), "Consecutive group instructions follow the live top-to-bottom order");
                }
                groupContext = context;
                previousGroup = step.target;
            }
            if (step.target.includes(".tab.")) {
                const family = step.target.startsWith("appBar.") ? "appBar" : step.page + ":" + (step.target.startsWith("sideBar.") ? "sideBar" : "mainArea");
                const returnsHome = step.target === "appBar.tab.home" && index === steps.length - 1;
                if (returnsHome)
                    verify(current.enabled && /Home.*Tutorials/.test(step.text),
                        "The final sidebar card names the available Home route to the next tour");
                else if (previousTabs[family] && previousTabs[family] !== current)
                    verify(Geometry.rect(current, app.contentItem).x > Geometry.rect(previousTabs[family], app.contentItem).x, "Consecutive tab instructions follow their actual left-to-right layout order");
                previousTabs[family] = current;
                if (step.target.startsWith("sideBar.")) {
                    groupContext = "";
                    previousGroup = "";
                }
            }
        }
    }
    // A tour is walked in parts of a few steps, each from a start of its own. A part that shows the fit runs it first.
    function tourParts(id) {
        const length = 2, rows = [];
        for (let from = 0; from < tourSteps(id).length; from += length)
            rows.push({tag: id + "-" + (from / length + 1), id: id, from: from, to: Math.min(from + length, tourSteps(id).length) - 1});
        return rows;
    }
    function enterTourPart(data) {
        start(data.id);
        verify(Session.project && Session.project.currentStructure.name === "lbco" && Probe.rows(Session.project.experiments).length > 0, "The walk uses the tour's loaded LBCO project with its experiment");
        const steps = tourSteps(data.id), fit = steps.findIndex(step => step.target === "statusBar.fit.button");
        const fitted = data.from > fit && steps.slice(data.from, data.to + 1).some(step => step.page === "analysis");
        if (fitted) {
            enterTourStep(fit);
            next(fit + 2, steps.length);
            if (data.from > fit + 1)
                next(fit + 3, steps.length);
        }
        // A step after one that asks for a click is entered from there, as Next does.
        const before = data.from > 0 && String(steps[data.from - 1].check).startsWith("open:");
        if (data.from > (fitted ? fit + 2 : 0)) {
            enterTourStep(before ? data.from - 1 : data.from);
            if (before) {
                // Next does the click the step asks for.
                next(data.from + 1, steps.length);
            }
        }
        return steps;
    }
    function enterTourStep(index) {
        selectAuthoredStep(index);
        panel.show();
        settleTour();
        settleCard();
    }
    function test_every_tour_step_restores_context_data() {
        return tourParts("interface").concat(tourParts("tour-sidebar"));
    }
    function test_every_tour_step_restores_context(data) {
        // Class: history-dependent tour context, disabled targets and collapsed groups.
        // Accident: Back or a direct jump enters a group after another tab was open.
        const steps = enterTourPart(data), contexts = {};
        for (let index = data.from; index <= data.to; ++index) {
            if (index > data.from)
                next(index + 1, steps.length);
            contexts[index] = proveStepContext(steps[index]);
        }
        // The results window opens with a fit only: its card is not one to come back to.
        const again = Object.keys(contexts).map(Number).filter(index => steps[index].target !== "fit.results.ok");
        for (const index of again.filter(index => index < data.to).reverse()) {
            if (again.includes(index + 1))
                press(one(panel, "tutorial.back"), "Back through the tour");
            else
                enterTourStep(index);
            progress(index + 1, steps.length);
            compare(JSON.stringify(proveStepContext(steps[index])), JSON.stringify(contexts[index]), "Back reproduces the forward context: " + steps[index].target);
        }
        for (const index of again.filter(index => index % 2).concat(again.filter(index => !(index % 2)))) {
            enterTourStep(index);
            progress(index + 1, steps.length);
            compare(JSON.stringify(proveStepContext(steps[index])), JSON.stringify(contexts[index]), "A direct jump reproduces the forward context: " + steps[index].target);
        }
    }
    // One step of each page and tab, the last a tour has there: the step before the next page is always among them.
    function tourTabs(id) {
        const steps = tourSteps(id), last = {};
        const fit = steps.findIndex(step => step.target === "statusBar.fit.button");
        steps.forEach((step, index) => {
            const before = index ? String(steps[index - 1].check) : "";
            const opened = before.startsWith("open:") ? before.slice(5) : "";
            const tab = opened || step.tab || (/^(sideBar|mainArea)\..*tab\./.test(step.target) && !step.check ? step.target : "");
            // Without a fit there are no correlations, fitted parameters or results to show.
            if (tab && !tab.endsWith(".correlations") && !(index > fit && /^(fit\.|group\.fit_)/.test(step.target)))
                last[step.page + ":" + tab.split(".").pop()] = index;
        });
        return Object.values(last).sort((one, other) => one - other);
    }
    function walkRows(name, rows) {
        const roster = JSON.parse(SettingsProof.text(Qt.resolvedUrl("../../fixtures/tutorial_cases/"), "short_walks.json"));
        compare(rows.map(row => row.tag), roster[name], "The short-walk schedule contains every authored check in order: " + name);
        return rows;
    }
    function test_tour_context_survives_page_and_tab_changes_data() {
        const rows = [];
        for (const id of ["interface", "tour-sidebar"]) {
            const steps = tourSteps(id), tabs = tourTabs(id);
            verify(new Set(tabs.map(index => steps[index].page)).size >= 5, "The walk visits every workflow page of the tour");
            verify(tabs.some(index => index % 2 === 0), "Next also leads from an even step to the next odd one");
            const half = Math.ceil(tabs.length / 2);
            const jumps = [];
            for (let turn = 0; turn < half; ++turn) {
                if (turn + half < tabs.length)
                    jumps.push(tabs[turn + half]);
                jumps.push(tabs[turn]);
            }
            jumps.forEach((index, turn) => rows.push({tag: id + "-jump-" + (index + 1), id, index, from: turn ? jumps[turn - 1] : tabs[tabs.length - 1], way: "jump"}));
            const borders = steps.map((step, index) => index).filter(index => index && index + 1 < steps.length && steps[index + 1].page !== steps[index].page);
            verify(borders.length >= 4, "Back crosses every workflow page border in the tour");
            for (const index of borders)
                rows.push({tag: id + "-page-" + (index + 1), id, index, way: "page"});
            for (let index = 1; index + 2 < steps.length; ++index) {
                const asks = steps[index + 1];
                if (String(asks.check).startsWith("open:") && !asks.target.endsWith(".correlations") && steps[index].target && steps[index].target !== "fit.results.ok" && steps[index].page === asks.page)
                    rows.push({tag: id + "-tab-" + (index + 1), id, index, way: "tab"});
            }
        }
        return walkRows("test_tour_context_survives_page_and_tab_changes", rows);
    }
    function showWalkStep(index) {
        selectAuthoredStep(index);
        panel.show();
        settleCard(true);
    }
    function beginWalkAt(id, index) {
        const entry = scripts().find(tutorial => tutorial.id === id);
        verify(entry, "The isolated walk names a shipped tutorial: " + id);
        const first = entry.steps[index];
        if (first.target.includes(".tab.") && first.check === "open:" + first.target) {
            const page = workflowPages[first.page];
            AppState.open(page);
            tryVerify(() => {
                OnboardingProbe.advanceClock(150);
                OnboardingProbe.incubate(app);
                const tab = Ui.control(Probe, app, first.target);
                return app.appBarCentralTabs.currentIndex === page && Ui.page(app)?.item &&
                    tab && tab.enabled;
            }, 5000, "The preceding card sees its own ready tab before tracking the learner's action");
        }
        panel.begin(entry, false);
        // Select the isolated card before the initial Home reveal can queue another page.
        selectAuthoredStep(index);
        panel.show();
        tryVerify(() => {
            OnboardingProbe.advanceClock(150);
            return panel.opened;
        }, 2000, "The original callout opens on its isolated step");
        settleCard(true);
        compare(authoredStep, index, "The isolated fixture leaves the authored card waiting for the actual input");
        return entry.steps;
    }
    function walkNext(number, total) {
        press(one(panel, "tutorial.next"), "Next at step " + (number - 1), false, false);
        progress(number, total, true);
    }
    function walkContext(step) {
        settleCard(true);
        const name = step.target;
        let control = Ui.control(Probe, app, name);
        for (const until = Date.now() + 5000; name && !control && Date.now() < until;) {
            wait(50);
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            control = Ui.control(Probe, app, name);
        }
        return {page: app.appBarCentralTabs.currentIndex, tabs: selectedContext(), shown: !name || control !== null, folded: name.startsWith("group.") && control !== null && control.collapsed};
    }
    function test_narrow_step_reveals_its_own_side_and_restores_the_choice_data() {
        return [
            {tag: "from-main", fromSide: false, withAssistant: false, lesson: "lesson-2.1", target: "cell.length_a"},
            {tag: "from-sidebar", fromSide: true, withAssistant: false, lesson: "interface", target: "mainArea.tab.pattern"},
            {tag: "with-open-assistant", fromSide: true, withAssistant: true, lesson: "interface", target: "mainArea.tab.pattern"}
        ];
    }

    function test_narrow_step_reveals_its_own_side_and_restores_the_choice(data) {
        OnboardingProbe.startClock();
        verify(Examples.fixture(Session, "pd-neut-cwl_lbco-hrpt"), "The narrow tutorial starts with the authored LBCO project");
        AppState.open(AppState.Page.Structure);
        app.width = 800;
        let main, side;
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            const page = Ui.page(app);
            main = findChild(page, "workflow.structure.mainContent");
            side = findChild(page, "workflow.structure.sidebarHost");
            return app.appBarCentralTabs.currentIndex === AppState.Page.Structure && main && side;
        }, 5000, "The tutorial observes both actual Structure pane hosts after page incubation");
        Ui.waitForWorkflowPage(test, app, () => OnboardingProbe.advanceClock(100));
        const expectSide = showSide => {
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return Ui.exposed(side) === showSide && Ui.exposed(main) === !showSide;
            }, 3000, "Only the expected Structure pane is exposed in the narrow lesson: sidebar=" + showSide);
        };
        if (Ui.exposed(main) !== Ui.exposed(side) && Ui.exposed(side) !== data.fromSide)
            Ui.click(test, Probe, app, "appBar.button.sideBar");
        expectSide(data.fromSide);
        const savedNarrow = Preferences.sideBarInstead, savedWide = Preferences.sideBarBeside;
        const robot = Ui.find(Ui.windowRoot(app), "assistant.toggle");
        const entry = scripts().find(tutorial => tutorial.id === data.lesson);
        verify(entry, "The relevant tutorial is a shipped authored lesson");
        const index = entry.steps.findIndex(step => step.page === "structure" && step.target === data.target);
        verify(index >= 0, "The shipped lesson declares the control on the opposite pane");
        panel.begin(entry, false);
        selectAuthoredStep(index);
        panel.show();
        settleCard(true);
        compare(authoredStep, index, "The actual tutorial presents the selected authored step");
        expectSide(!data.fromSide);
        const host = data.fromSide ? main : side;
        tryVerify(() => {
            const control = Ui.find(host, data.target);
            return control && Ui.exposed(control) && panel.visible;
        }, 4000, "The visible tutorial card has its actual target exposed on the newly revealed pane");
        if (data.withAssistant) {
            if (!ApplicationInfo.assistantAvailable)
                skip("The desktop assistant runtime is required for the authored step conflict");
            app.width = 1200;
            Ui.waitForWorkflowPage(test, app, () => OnboardingProbe.advanceClock(100));
            verify(robot && robot.enabled, "The real assistant can be opened beside the running lesson");
            const point = Ui.clickPoint(robot);
            mouseClick(robot, point.x, point.y);
            tryVerify(() => app.assistantPanelShown && Ui.exposed(app.assistantPanel.contentItem),
                      3000, "Opening the robot exposes its actual panel while the chart step is active");
            app.width = 800;
            expectSide(false);
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                return app.assistantPanelShown && !app.assistantPanelVisible;
            }, 3000, "The chart step wins after crossing the width, with chat still open");
            compare(Preferences.sideBarInstead, savedNarrow, "The tutorial never writes the narrow choice");
            compare(Preferences.sideBarBeside, savedWide, "The tutorial never writes the wide choice");
        }
        panel.stop();
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            return panel.tutorial === null;
        }, 3000, "The actual tutorial ends");
        if (data.withAssistant) {
            tryVerify(() => app.assistantPanelVisible, 3000, "Ending the lesson returns to the still-open chat");
            const point = Ui.clickPoint(robot);
            mouseClick(robot, point.x, point.y);
            tryVerify(() => !app.assistantPanelShown, 3000, "Closing chat restores the user's own choice");
        }
        expectSide(data.fromSide);
    }

    function test_tour_context_survives_page_and_tab_changes(data) {
        // Compare one real forward transition with the same destination reached through Back or a jump.
        OnboardingProbe.startClock();
        const index = data.index;
        // The groups of a fit's results are on the page only after a fit.
        const fitted = [data.from, index - 1].some(at => /^group\.fit_/.test(tourSteps(data.id)[at]?.target ?? ""));
        verify(fitted ? Session.openProject(SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/fit_tables/five")))
                      : Examples.fixture(Session, "pd-neut-cwl_lbco-hrpt"), "The context comparison uses a measured project, fitted where its card asks for results");
        finishPages();
        const steps = beginWalkAt(data.id, index - 1), target = steps[index];
        walkNext(index + 1, steps.length);
        const forward = walkContext(target);
        verify(forward.page === workflowPages[target.page] && forward.shown && !forward.folded, "Next opens the step on its own page with its control in view: " + target.target);
        if (data.way === "jump") {
            showWalkStep(data.from);
            showWalkStep(index);
        } else if (data.way === "page") {
            showWalkStep(index + 1);
            press(one(panel, "tutorial.back"), "Back over the page border", false, false);
        } else {
            walkNext(index + 2, steps.length);
            walkNext(index + 3, steps.length);
            press(one(panel, "tutorial.back"), "Back to the step that asks for the tab", false, false);
            progress(index + 2, steps.length, true);
            press(one(panel, "tutorial.back"), "Back to the step before it", false, false);
        }
        progress(index + 1, steps.length, true);
        compare(walkContext(target), forward, "Back and jumps across pages and tabs open what Next opens: " + target.target);
    }
    function test_each_step_scrolls_only_to_the_nearest_visible_edge_data() {
        // Sidebar in depth holds the steps inside the sidebar's scrolled groups.
        const steps = tourSteps("tour-sidebar"), rows = [];
        for (const page of ["project", "structure", "experiment", "analysis"]) {
            const at = steps.map((step, index) => index).filter(index => steps[index].page === page && steps[index].target.startsWith("group."));
            for (const index of at)
                rows.push({tag: page + "-" + (index + 1), page, index, tall: steps[index].target === "group.fit_result"});
        }
        return walkRows("test_each_step_scrolls_only_to_the_nearest_visible_edge", rows);
    }
    function test_each_step_scrolls_only_to_the_nearest_visible_edge(data) {
        // Class: over-scrolling or selecting a hidden duplicate during context setup.
        // In the smallest window the fit results are taller than the sidebar; no other group of the tour is.
        app.height = app.minimumHeight;
        OnboardingProbe.startClock();
        verify(Examples.fixture(Session, "pd-neut-cwl_lbco-hrpt"), "The scroll witness uses the tour's measured LBCO project");
        let measured = 0;
        const index = data.index;
        if (data.page === "analysis") {
            const project = Session.project, fit = project.fit;
            AppState.open(AppState.Page.Analysis);
            tryVerify(() => project.readyForEdit() && fit.available, 5000, "The tour's measured LBCO fit is ready");
            fit.start();
            tryVerify(() => !fit.running && fit.outcome === "success", 15000, "A fresh LBCO fit supplies the real Analysis results groups");
            const results = Probe.visibleDialogs(app).find(dialog => dialog.objectName === "fit.results");
            if (results)
                results.close();
        }
        const steps = beginWalkAt("tour-sidebar", index);
        progress(index + 1, steps.length, true);
        proveStepContext(steps[index], true);
        const named = Ui.control(Probe, app, steps[index].target), control = Ui.target(named);
        verify(named && !named.collapsed && Ui.rendered(control), "The current group is open with its original visible header");
        // A step on a group shows the whole open group, not only its title.
        const box = steps[index].target.startsWith("group.") ? named : control;
        for (let viewport = control.parent; viewport; viewport = viewport.parent) {
            if (typeof viewport.contentY !== "number" || viewport.contentHeight <= viewport.height)
                continue;
            for (const offset of [0, viewport.height / 2, -viewport.height / 2]) {
                const origin = viewport.originY || 0;
                viewport.contentY = Math.max(origin, Math.min(origin + viewport.contentHeight - viewport.height, viewport.contentY + offset));
                verify(waitForPolish(app), "The independent scroll accident settles before context is restored");
                const before = viewport.contentY, rect = Geometry.rect(box, viewport);
                // A group taller than the sidebar stands at its top.
                const shown = Math.min(rect.height, viewport.height);
                const delta = rect.y < 0 ? rect.y : Math.max(0, rect.y + shown - viewport.height);
                panel.show();
                settleCard(true);
                verify(waitForPolish(app), "The step's own reveal finishes before its scroll distance is measured");
                fuzzyCompare(viewport.contentY - before, delta, 1, "A visible target does not scroll; an off-screen target moves only to its nearest viewport edge");
                ++measured;
                verify(Ui.control(Probe, app, steps[index].target) === control || Ui.target(Ui.control(Probe, app, steps[index].target)) === control, "Restoring the step still targets the same visible copy");
            }
        }
        verify(!data.tall || measured > 0, "A sidebar taller than the window is scrolled away and back");
    }
    function test_every_live_sidebar_group_has_a_tour_step() {
        // Class: hand-maintained tour inventories omit new or less-used groups.
        verify(Examples.bundled(test, Session, "pd-neut-cwl_lbco-hrpt"), "The group census loads the independent bundled LBCO project");
        Examples.waitForOpen(test, Session, "pd-neut-cwl_lbco-hrpt");
        finishPages();
        const pages = ["home", "project", "structure", "experiment", "analysis", "report"];
        const seen = [], missing = [];
        for (let pageIndex = 0; pageIndex < pages.length; ++pageIndex) {
            AppState.open(pageIndex);
            finishPages();
            const page = Ui.page(app), tabs = Render.descendants(page).filter(item => item.objectName.startsWith("sideBar.tab.") && item.enabled);
            for (const tab of tabs) {
                Ui.click(test, Probe, app, tab.objectName);
                finishPages();
                const groups = Render.descendants(page).filter(item => item.objectName.startsWith("group.") && Ui.inPane(Ui.target(item)));
                for (const group of groups) {
                    const key = pages[pageIndex] + ":" + tab.objectName + ":" + group.objectName;
                    seen.push(key);
                    if (!tourSteps(tourOfTab(tab.objectName)).some(step => explainsGroup(step, pages[pageIndex], tab.objectName, group)))
                        missing.push(key + " " + group.title);
                }
            }
        }
        compare(missing.join(", "), "", "Every group in the live page/tab census is explained by its tour, under the title it shows");
        verify(seen.some(key => key.startsWith("experiment:sideBar.tab.extras:") && /peak/.test(key)), "The live census includes the Experiment Extra Peak group containing peak cutoff");
    }
    function test_analysis_order_and_every_filter_control_are_explained() {
        verify(Examples.bundled(test, Session, "pd-neut-cwl_lbco-hrpt"), "The Analysis census loads actual LBCO parameter controls");
        Examples.waitForOpen(test, Session, "pd-neut-cwl_lbco-hrpt");
        AppState.open(AppState.Page.Analysis);
        finishPages();
        Ui.click(test, Probe, app, "sideBar.tab.basic");
        Ui.expandGroup(test, Probe, app, "group.parameters");
        const name = Ui.control(Probe, app, "parameters.nameFilter"), clear = Ui.control(Probe, app, "parameters.clearFilters");
        verify(name !== null && clear !== null, "The live parameters filter bar exposes search and clear controls");
        // The pickers stand in a row above the name filter: the bar holds both rows.
        const bar = one(Ui.page(app), "parameters.filters");
        verify(Render.descendants(bar).includes(name) && Render.descendants(bar).includes(clear), "The live filter controls share the parameters filter bar");
        const controls = Render.descendants(bar).filter(item => item.objectName && Ui.rendered(item) && (item === name || item === clear || typeof item.textAt === "function"));
        const steps = tourSteps().filter(step => step.page === "analysis");
        const analysisWalk = ["statusBar.fit.button", "fit.results.ok", "mainArea.tab.structure",
            "mainArea.tab.pattern", "mainArea.tab.measCalc", "mainArea.tab.correlations"];
        let previous = -1;
        for (const name of analysisWalk) {
            const at = steps.findIndex(step => step.target === name);
            verify(at > previous, "Getting around teaches this actual Analysis control in workflow order: " + name);
            previous = at;
        }
        const learningCards = scripts().filter(entry => entry.id.startsWith("lesson-"))
            .map(entry => entry.steps).reduce((all, part) => all.concat(part), []).filter(step => step.page === "analysis");
        verify(controls.length > 2, "The independent filter census includes category choices, not only search and clear");
        for (const control of controls)
            verify(learningCards.some(card => card.target === control.objectName), "Every live parameter filter control has its own numbered lesson step: " + control.objectName);
        const correlations = steps.slice(previous + 1).find(step => step.target === "correlations.grid");
        verify(correlations && /fitted parameters depend on each other/i.test(correlations.text),
            "The post-fit matrix explanation identifies the fitted parameter dependencies");
    }
    function test_tour_next_runs_fit_before_results_pattern_and_correlations() {
        // Accident: a learner follows Next and arrives at an empty matrix.
        start("interface");
        finishPages();
        const steps = tourSteps(), fit = steps.findIndex(step => step.target === "statusBar.fit.button");
        const pattern = steps.findIndex(step => step.page === "analysis" && step.target === "mainArea.tab.pattern");
        const correlations = steps.findIndex(step => step.page === "analysis" && step.target === "mainArea.tab.correlations");
        verify(fit >= 0 && steps[fit + 1]?.target === "fit.results.ok" && fit + 1 < pattern && pattern < correlations,
            "Getting around teaches Fit, the results acknowledgement, Pattern and Correlations in that order");
        selectAuthoredStep(fit);
        panel.show();
        settleTour();
        settleCard();
        compare(tourFitStarted, false, "Entering the Fit explanation waits for an actual user action");
        press(one(panel, "tutorial.next"), "Next runs the described fit");
        tryVerify(() => tourFitStarted, 15000, "Next on the Fit step actually starts the real LBCO fit");
        tryVerify(() => {
            OnboardingProbe.advanceClock(16);
            return !Session.project.fit.running && authoredStep === fit + 1;
        }, 15000, "The fit completes before the results explanation is shown");
        const results = Probe.visibleDialogs(app).filter(item => item.objectName === "fit.results");
        compare(results.length, 1, "The next callout explains the actual fit results window");
        aboveDialog(results[0]);
        compare(steps[pattern + 1]?.target, "chart.view.main", "The Pattern action leads to its actual chart explanation");
        compare(steps[correlations + 1]?.target, "correlations.grid", "The Correlations action leads to its actual matrix explanation");
        for (let index = fit + 2; index <= correlations + 1; ++index) {
            next(index + 1, steps.length);
            if (index === pattern || index === correlations)
                verify(!liveTarget(steps[index].target).checked, "The named tab is still a learner action when its instruction first appears");
            if (index === pattern + 1) {
                tryCompare(results[0], "visible", false, 2000, "Next closes the results before the Pattern view is inspected");
                verify(liveTarget("mainArea.tab.pattern").checked, "Next on the Pattern action selects the actual fitted-pattern view");
                liveTarget("chart.view.main");
            }
        }
        verify(liveTarget("mainArea.tab.correlations").checked, "Next on the Correlations action selects its real matrix view");
        verify(Session.project.correlations.labels.length > 1, "A completed tour fit supplies a nonempty correlations matrix");
        const chart = liveTarget("correlations"), cells = findChild(chart, "correlations.cells");
        verify(cells !== null && cells.count > 0, "The Correlations step creates actual matrix cell delegates");
        let painted = 0;
        for (let index = 0; index < cells.count; ++index)
            if (cells.itemAt(index) && Ui.rendered(cells.itemAt(index)) && Number.isFinite(cells.itemAt(index).value))
                ++painted;
        verify(painted > 0, "The Correlations step visibly paints finite matrix values");
    }
    function test_last_step_keeps_next_visible_and_disabled_data() {
        return ["interface", "lesson-2.1", "lesson-3.2"].map(lesson => ({
                    tag: lesson,
                    lesson: lesson
                }));
    }
    function test_last_step_keeps_next_visible_and_disabled(data) {
        start(data.lesson);
        if (data.lesson !== "interface")
            prepareLessonProject(data.lesson);
        const steps = scripts().find(entry => entry.id === data.lesson).steps;
        selectAuthoredStep(steps.length - 1);
        panel.show();
        settleTour();
        settleCard();
        const button = one(app, "statusBar.tutorial.next");
        verify(Ui.rendered(button), "Status Next stays visible on every tutorial's last step");
        compare(button.clickable, false, "Status Next cannot pass the final card");
        verify(Ui.rendered(one(panel, "tutorial.keep")) && Ui.rendered(one(panel, "tutorial.discard")),
            "The last callout shows the real Keep and Close actions in place of Next");
    }
    function test_rightmost_strip_does_not_move_when_fit_status_appears() {
        start("interface");
        finishPages();
        const steps = tourSteps(), at = steps.findIndex(step => step.target === "statusBar.fit.button");
        verify(at >= 0, "The strip-position witness reaches the real Fit control");
        selectAuthoredStep(at);
        panel.show();
        settleTour();
        const strip = one(app, "statusBar.tutorial"), fit = one(app, "statusBar.fit.button");
        const stripBox = Geometry.rect(strip, app.contentItem), fitBox = Geometry.rect(fit, app.contentItem);
        verify(stripBox.x > fitBox.x + fitBox.width, "The tutorial strip is after Fit at the rightmost status-bar position");
        const others = statusItems().filter(item => item.objectName.startsWith("statusBar.") && Ui.rendered(item) && !Render.descendants(strip).includes(item));
        verify(others.every(item => {
            const box = Geometry.rect(item, app.contentItem);
            return box.x <= stripBox.x || box.width > stripBox.width;
        }), "No other status-bar control group follows the tutorial strip");
        const separators = Render.descendants(strip).filter(item => Ui.rendered(item) && item.width > 0 && item.width <= 2 && item.height >= fit.height / 2 && item.color !== undefined && item.color.a > 0);
        verify(separators.some(item => Geometry.rect(item, app.contentItem).x > fitBox.x + fitBox.width), "A visible separator divides Fit from the rightmost tutorial strip");
        const actions = ["stop", "back", "next"].map(action => one(app, "statusBar.tutorial." + action));
        const before = actions.map(button => Geometry.rect(button, app.contentItem));
        verify(!Session.project.fit.canUndo, "The position witness starts before a fit adds its status");
        press(fit, "Run a real fit while the tutorial strip is visible");
        tryVerify(() => tourFitStarted, 15000, "The fit-position witness starts the actual fit worker");
        tryCompare(Session.project.fit, "running", false, 15000, "The actual fit completes before comparing strip positions");
        settleTour();
        verify(Ui.rendered(one(app, "statusBar.fit.outcome")), "The completed fit adds its visible status items for the position comparison");
        actions.forEach((button, index) => {
            const after = Geometry.rect(button, app.contentItem);
            fuzzyCompare(after.x, before[index].x, 0.01, "Fit status appearing never changes a tutorial button's horizontal screen position");
            fuzzyCompare(after.y, before[index].y, 0.01, "Fit status appearing never changes a tutorial button's vertical screen position");
        });
    }
    function test_project_name_next_preserves_input_then_targets_ok_data() {
        const rows = [];
        for (const lesson of ["lesson-2.1", "lesson-3.2"])
            for (const typed of ["", "dew"])
                rows.push({
                    tag: lesson + "-" + (typed || "empty"),
                    lesson: lesson,
                    typed: typed
                });
        return rows;
    }
    function test_project_name_next_preserves_input_then_targets_ok(data) {
        const dialog = openLessonNameDialog(data.lesson), field = findChild(dialog, "createProject.name");
        verify(field !== null, "The name action exposes the actual Create project input");
        dialog.projectParentDirectory = String(SettingsProof.emptyDirectory());
        verify(SettingsProof.type(field, data.typed), "The independent input witness leaves Name empty or types dew");
        const placeholders = {
            "createProject.title": "Optional: the title shown at the top of the report",
            "createProject.authors": "Optional, separated by ;  shown under the title in the report",
            "createProject.description": "Optional: a few lines shown in the report under the authors"
        };
        for (const [name, text] of Object.entries(placeholders))
            compare(one(dialog, name).placeholderText, text, "Each real optional editor has the exact recorded placeholder: " + name);
        const index = authoredStep, steps = scripts().find(entry => entry.id === data.lesson).steps;
        press(one(panel, "tutorial.next"), "Next fills an empty Name or preserves the learner's name");
        progress(index + 2, steps.length);
        const defaultName = data.lesson === "lesson-2.1" ? "lbco" : "lbco_hrpt";
        compare(field.text, data.typed || defaultName, "Next fills the lesson's suggested name only when empty; typed names survive");
        verify(dialog.visible && Ui.rendered(field), "The entered name remains visibly in the open dialog during the OK instruction");
        compare(liveTarget(steps[index + 1].target), dialog.standardButton(Dialog.Ok), "The distinct step immediately after Name targets the actual OK button");
        press(one(panel, "tutorial.next"), "Next on OK creates the named project");
        tryVerify(() => Session.project !== null && !dialog.visible, 3000, "The OK action closes its dialog and creates the actual project");
        compare(Session.project.name, data.typed || defaultName, "The created project retains the name shown before OK");
    }
    function assertOneLineHeading(title, heading, context) {
        verify(heading.length > 0, "ADR-0064 requires an authored step heading: " + context);
        compare(title.text, heading, "The real callout shows the complete authored heading: " + context);
        compare(title.lineCount, 1, "The heading occupies one line of the card: " + context);
        chevronMetrics.font = title.font;
        verify(!title.truncated && chevronMetrics.advanceWidth(heading) <= title.width + 0.5,
            "The complete heading fits the space left by the grip and progress: " + context);
    }
    Component {
        id: headingCard
        TutorialPanel {}
    }
    function checkCatalogueHeadingLayout(entries) {
        // Use the normal-width card without replaying each step's scientific actions.
        const card = createTemporaryObject(headingCard, app.contentItem);
        verify(card !== null, "ADR-0064 headings use the production tutorial card");
        card.open();
        const title = one(card, "tutorial.title");
        let checked = 0;
        try {
            for (const entry of entries) {
                card.tutorial = entry;
                for (let index = 0; index < entry.steps.length; ++index) {
                    card.shownStep = index;
                    const heading = String(entry.steps[index].title ?? "").trim();
                    assertOneLineHeading(title, heading, entry.id + " step " + (index + 1));
                    ++checked;
                }
            }
        } finally {
            card.tutorial = null;
            card.close();
        }
        console.log("Tutorial headings measured in the normal-width card: " + checked);
    }
    function test_each_step_shows_its_short_heading_and_tutorial_identity_data() {
        return partRows();
    }
    function test_each_step_shows_its_short_heading_and_tutorial_identity(data) {
        const entries = scripts(), entry = entries.find(item => item.id === data.lesson), steps = entry.steps;
        if (data.lesson === "interface" && data.from === 0) {
            const handBuilt = JSON.parse(OnboardingProbe.sourceText("app/tutorials/lbco-simulation-by-hand.json"));
            checkCatalogueHeadingLayout(entries.concat({
                id: "lbco-simulation-by-hand",
                steps: handBuilt.steps
            }));
        }
        let named = false;
        start(data.lesson, () => {
            compare(one(panel, "tutorial.title").text, entry.title, "The shared introduction names this tutorial in its heading");
            verify(Ui.rendered(one(panel, "tutorial.title")), "The learner sees the title before Start");
            named = true;
        });
        verify(named, "The real Home entry shows the introduction before the numbered steps");
        const status = one(app, "statusBar.tutorial.progress");
        const tips = SettingsProof.tooltipObjects(status).filter(tip => SettingsProof.tooltipOwnedBy(tip, status));
        verify(tips.some(tip => tip.text === entry.title), "The actual tooltip owned by the progress label names the current tutorial");
        for (let index = data.from; index < data.end; ++index) {
            const heading = String(steps[index].title ?? "").trim();
            selectAuthoredStep(index);
            panel.show();
            progress(index + 1, steps.length);
            const progressLabel = one(panel, "tutorial.progress");
            const title = one(panel, "tutorial.title");
            assertOneLineHeading(title, heading, data.lesson + " step " + (index + 1));
            verify(Ui.rendered(title) && Ui.rendered(progressLabel), "Both parts of the callout title row are rendered");
            const titleBox = Geometry.rect(title, app.contentItem), progressBox = Geometry.rect(progressLabel, app.contentItem);
            const overlap = Math.min(titleBox.y + titleBox.height, progressBox.y + progressBox.height) - Math.max(titleBox.y, progressBox.y);
            verify(overlap >= Math.min(titleBox.height, progressBox.height) / 2 && titleBox.x + titleBox.width <= progressBox.x + 1, "The heading and progress share a row without covering each other");
        }
    }
    function test_back_never_replays_an_already_satisfied_action_data() {
        // Ten steps a row, and five once the way there is long: a whole lesson and back again is several minutes.
        // The card of lesson 3.2, step 32, is slow: going back to it is a row of its own.
        const rows = [];
        for (const tutorial of ["lesson-2.1", "lesson-3.2"]) {
            const count = scripts().find(entry => entry.id === tutorial).steps.length;
            for (let from = 0, part = 1; from < count; ++part) {
                const slow = tutorial === "lesson-3.2" ? {30: 2, 32: 1}[from] : undefined;
                const until = from + (slow ?? (from < 20 ? 10 : 5)), next = count - until < 2 ? count : until;
                rows.push({tag: `${tutorial}-${part}`, tutorial: tutorial, from: from, to: next - 1});
                from = next;
            }
        }
        return walkRows("test_back_never_replays_an_already_satisfied_action", rows);
    }
    function test_back_never_replays_an_already_satisfied_action(data) {
        // Class: arrival-triggered action replay sends Back immediately forward.
        start(data.tutorial);
        const steps = scripts().find(entry => entry.id === data.tutorial).steps;
        walkRequiredTutorial(data, data.to === steps.length - 1 ? data.to : data.to - 1);
        compare(authoredStep, data.to, "The user has done every action up to the step Back starts from");
        for (let index = data.to; index >= Math.max(data.from, 1); --index) {
            press(one(panel, "tutorial.back"), "Back with earlier action states already satisfied");
            progress(index, steps.length);
            finishPages();
            // Almost three seconds of the app's clock.
            for (let frame = 0; frame < 20; ++frame) {
                OnboardingProbe.advanceClock(144);
                compare(authoredStep, index - 1, "Back stays on the previous step after layout and state notifications; arrival must not replay a satisfied action");
            }
            verify(waitForPolish(app), "The app settles at the previous step after Back");
            compare(authoredStep, index - 1, "The previous step remains selected after the app settles");
        }
    }
    function test_a_settled_card_stands_still_data() {
        // The control of this step leaves the card two places, and each of them once led to the other.
        return [{tag: "lesson-3.2-32", tutorial: "lesson-3.2", index: 31, target: "background.position.1"}];
    }
    function test_a_settled_card_stands_still(data) {
        const steps = isolateLessonStep(data, false);
        compare(steps[data.index].target, data.target, "The step is about the added background point");
        discoverStepControl(steps[data.index]);
        selectAuthoredStep(data.index);
        panel.show();
        settleTour();
        settleCard();
        const look = () => {
            // The card looks for its control four times a second of the app's clock.
            OnboardingProbe.advanceClock(250);
            OnboardingProbe.incubate(app);
            verify(waitForPolish(app), "The app finishes its layout after the card's look");
        };
        // Its first looks may still find it a better place.
        look();
        look();
        verify(!panel.targetMissing && panel.placedTarget?.objectName === data.target &&
            panel.placedTargetRect.width > 0 && panel.placedTargetRect.height > 0,
            "The card points to the laid-out background position before its moves are counted");
        // It can jump there and back within one look, so its moves are counted.
        const moves = [];
        const note = () => {
            moves.push(panel.placedWidth);
        };
        panel.placedWidthChanged.connect(note);
        panel.placedOriginChanged.connect(note);
        for (let count = 0; count < 4; ++count)
            look();
        panel.placedWidthChanged.disconnect(note);
        panel.placedOriginChanged.disconnect(note);
        compare(moves.join(" "), "", "A card that has settled stands still");
        compare(authoredStep, data.index, "The card stays on its step");
    }
    function test_callout_vertical_margins_measure_visible_ink_data() {
        return ["light", "dark"].map(theme => ({
                    tag: theme,
                    theme: theme
                }));
    }
    function test_callout_vertical_margins_measure_visible_ink(data) {
        const saved = Style.Colors.theme;
        try {
            Style.Colors.theme = data.theme === "light" ? Style.Colors.LightTheme : Style.Colors.DarkTheme;
            start("lesson-2.1");
            next(2, scripts().find(entry => entry.id === "lesson-2.1").steps.length);
            app.update();
            verify(waitForRendering(app.contentItem), "The callout paints its title and icons before measuring visible margins");
            const title = one(panel, "tutorial.title");
            verify(Ui.rendered(title), "The callout heading is visible before measuring its ink");
            chevronMetrics.font = title.font;
            const titleInk = chevronMetrics.tightBoundingRect(title.text);
            verify(titleInk.height > 0, "The actual title font supplies nonempty text-ink bounds");
            const top = title.mapToItem(app.contentItem, 0, title.baselineOffset + titleInk.y).y;
            let bottom = -Infinity;
            for (const name of ["tutorial.stop", "tutorial.back", "tutorial.next"]) {
                const labels = Render.texts(one(panel, name));
                const glyphs = labels.filter(item => !labels.some(other => other !== item && Render.descendants(item).includes(other)));
                compare(glyphs.length, 1, "Each navigation button supplies one actual icon glyph for bottom-padding measurement");
                const glyph = glyphs[0];
                verify(Ui.rendered(glyph), "Each navigation icon is visibly painted before measuring its bottom edge");
                chevronMetrics.font = glyph.font;
                const ink = chevronMetrics.tightBoundingRect(glyph.text);
                verify(ink.height > 0, "Navigation glyph ink bounds exclude the taller button hit area");
                bottom = Math.max(bottom, glyph.mapToItem(app.contentItem, 0, glyph.baselineOffset + ink.y + ink.height).y);
            }
            const box = bodyBox();
            const topGap = top - box.y, bottomGap = box.y + box.height - bottom;
            verify(topGap >= 0 && bottomGap >= 0, "Title and lowest glyph stay inside the callout body, excluding its pointer");
            verify(Math.abs(topGap - bottomGap) <= 1, "The title-ink top gap equals the lowest icon-ink bottom gap within one pixel: top=" + topGap + ", bottom=" + bottomGap);
        } finally {
            Style.Colors.theme = saved;
        }
    }
    function test_step_text_uses_unfolded_group_colour_data() {
        const rows = [];
        for (const theme of ["light", "dark"])
            for (const place of ["callout", "status"])
                rows.push({
                    tag: theme + "-" + place,
                    theme: theme,
                    place: place
                });
        return rows;
    }
    function test_step_text_uses_unfolded_group_colour(data) {
        const saved = Style.Colors.theme;
        try {
            Style.Colors.theme = data.theme === "light" ? Style.Colors.LightTheme : Style.Colors.DarkTheme;
            start("lesson-2.1");
            next(2, scripts().find(entry => entry.id === "lesson-2.1").steps.length);
            finishPages();
            app.update();
            verify(waitForRendering(app.contentItem), "Theme bindings and the unfolded group render before colour comparison");
            const groups = Render.descendants(Ui.page(app)).filter(item => item.objectName.startsWith("group.") && item.collapsed === false && item.title && item.titleArea && Ui.rendered(item.titleArea));
            verify(groups.length > 0, "The actual current sidebar supplies a visible unfolded group as the accent reference");
            const group = groups[0];
            const names = Render.texts(group.titleArea).filter(item => item.text === group.title && Ui.rendered(item));
            compare(names.length, 1, "The unfolded group's name is measured from its actual painted label");
            const progressLabel = one(panel, "tutorial.progress");
            const labels = data.place === "callout" ? [progressLabel] : Render.texts(one(app, "statusBar.tutorial")).filter(item => item.text === progressLabel.text && /^Step \d+ of \d+$/.test(item.text));
            compare(labels.length, 1, "Each tutorial surface paints one Step N of M label");
            verify(Ui.rendered(labels[0]) && labels[0].color !== undefined, "The measured tutorial step label is actually visible and painted");
            // ADR-0120: the card's header row is amber. The status bar keeps the accent.
            compare(labels[0].color, data.place === "callout" ? Qt.color(amberColours[data.theme].header) : names[0].color, "Step N of M has its surface's colour in " + data.theme + " theme on the " + data.place);
        } finally {
            Style.Colors.theme = saved;
        }
    }
    function test_navigation_chevron_ink_is_centred_data() {
        return ["callout", "status"].map(place => ({
                    tag: place,
                    place: place
                }));
    }
    function test_navigation_chevron_ink_is_centred(data) {
        // The shared icon component needs no expensive measured example.
        start("lesson-2.1");
        next(2, scripts().find(entry => entry.id === "lesson-2.1").steps.length);
        const prefix = data.place === "status" ? "statusBar.tutorial." : "tutorial.";
        const buttons = {
            back: one(app, prefix + "back"),
            next: one(app, prefix + "next")
        };
        mouseMove(app.contentItem, 1, 1, 0);
        settleTour();
        for (const name of ["back", "next"]) {
            const button = buttons[name], labels = Render.texts(button);
            const glyphs = labels.filter(item => !labels.some(other => other !== item && Render.descendants(item).includes(other)));
            compare(glyphs.length, 1, "Each icon-only navigation button paints exactly one chevron label");
            const content = glyphs[0];
            verify(Ui.rendered(content), "The actual chevron glyph remains visible in its button");
            chevronMetrics.font = content.font;
            // Tight glyph bounds include the asymmetric bearings that an
            // advance-width or text-box centre misses. These are measured from
            // the rendered label's real font, independently of button padding.
            const ink = chevronMetrics.tightBoundingRect(content.text);
            const advance = chevronMetrics.advanceWidth(content.text);
            verify(ink.width > 0 && advance > 0, "The chevron's real font yields nonempty visible-ink metrics");
            const available = content.width - (content.leftPadding || 0) - (content.rightPadding || 0);
            const alignment = content.horizontalAlignment;
            const inset = alignment === Text.AlignHCenter ? (available - advance) / 2 : alignment === Text.AlignRight ? available - advance : 0;
            const origin = content.mapToItem(button, (content.leftPadding || 0) + inset, 0);
            const centre = origin.x + ink.x + ink.width / 2;
            verify(Math.abs(centre - button.width / 2) <= 1, "The chevron's visible ink is horizontally centred within one scene pixel: " + data.place + ":" + name);
        }
    }
    function test_project_text_apply_is_explained_exactly_once() {
        // Keep the selector while the aggregate known-red entries use it. Sidebar in depth
        // teaches the save-icon action once on each page's Text tab.
        const steps = tourSteps("tour-sidebar");
        for (const page of ["project", "structure", "experiment", "analysis", "report"]) {
            const cards = steps.filter(step => step.page === page && step.target === "sideBar.tab.text");
            compare(cards.length, 1, "Sidebar in depth introduces Text once on " + page);
            verify(/edit.*apply.*save button beside Show/i.test(cards[0].text),
                "Each Text introduction tells the learner where to apply the edit: " + page);
        }
        const at = steps.findIndex(step => step.page === "project" && step.target === "sideBar.tab.text");
        start("tour-sidebar");
        for (let index = 1; index <= at; ++index)
            next(index + 1, steps.length);
        const tab = target("sideBar.tab.text"), apply = target("text.apply"), show = target("text.show");
        verify(tab.checked, "The Project Text instruction visibly opens its own tab");
        const tabBox = Geometry.rect(tab, app.contentItem), applyBox = Geometry.rect(apply, app.contentItem);
        const showBox = Geometry.rect(show, app.contentItem);
        verify(applyBox.left >= showBox.right && Geometry.distance(applyBox, showBox) <= 2 * one(panel, "tutorial.text").font.pixelSize,
            "The real Apply control is placed beside Show as the tour describes");
        verify(Geometry.distance(bodyBox(), tabBox) <= 2 * one(panel, "tutorial.text").font.pixelSize,
            "The Text instruction stays beside the actual Project Text tab");
    }
    function test_disabled_tabs_have_exact_text_and_enabled_tabs_are_specific() {
        start("interface");
        const steps = tourSteps(), enabled = [];
        let tabs = 0;
        for (let index = 0; index < steps.length; ++index) {
            if (index)
                next(index + 1, steps.length);
            finishPages();
            const step = steps[index];
            if (!step.target.includes(".tab."))
                continue;
            ++tabs;
            const tab = target(step.target), text = one(panel, "tutorial.text").text;
            if (!tab.enabled && /^(Stacked|Map)$/.test(tab.text)) {
                verify(/scan/i.test(text) && /patterns|temperatures/i.test(text), "A designed-disabled scan tab explains when it becomes available");
            } else if (!tab.enabled) {
                compare(text, tab.text + ": not used on this page yet.", "A disabled tab's callout contains only its exact availability explanation");
            } else {
                const duplicate = enabled.find(previous => previous.step.page !== step.page && previous.text === text);
                const following = steps[index + 1];
                if (duplicate) {
                    const action = step.text.replace(/\*\*/g, "").trim();
                    verify(step.target === duplicate.step.target && action === "Click " + tab.text + " in the main view.",
                        "An enabled tab may repeat only the action naming the same main-view tab");
                    verify(following?.page === step.page && following.target && duplicate.following?.target === following.target
                        && following.text !== duplicate.following.text,
                        "Each repeated tab action immediately leads to its own page-specific view explanation");
                }
                enabled.push({step, following, text});
            }
        }
        verify(tabs > 0 && enabled.length > 0, "The wording census reaches actual tabs in the tour's loaded project");
    }
    function test_tutorial_filters_reuse_examples_component() {
        AppState.open(AppState.Page.Project);
        finishPages();
        Ui.expandGroup(test, Probe, app, "group.examples");
        const reference = filterControls(Ui.control(Probe, app, "group.examples"), "examples");
        const type = Geometry.buttonComponent(reference.component);
        verify(!["Row", "GroupRow", "RowLayout", "Item"].includes(type), "The filters share a dedicated component rather than coincidentally sharing a generic layout");
        const actual = openTutorialFilters();
        compare(Geometry.buttonComponent(actual.component), type, "Examples and Tutorials instantiate the same unchanged filter-bar component");
    }
    function test_tutorial_search_filters_text_tags_and_counts() {
        const controls = openTutorialFilters(), entries = tutorialInput();
        const queries = Array.from(new Set(entries.map(entry => entry.title).concat([].concat(...entries.map(entry => entry.tags.map(tag => tag.slice(tag.indexOf(":") + 1)))), ["no-such-tutorial-unique-query", ""])));
        mouseClick(controls.search, controls.search.width / 2, controls.search.height / 2, Qt.LeftButton, Qt.NoModifier, 0);
        for (const query of queries) {
            // An empty key press changes nothing: the user clears the field with Backspace.
            if (query === "") {
                controls.search.selectAll();
                SettingsProof.key(controls.search, Qt.Key_Backspace);
                compare(controls.search.text, "", "Backspace clears the real filter text field");
            } else
                verify(SettingsProof.type(controls.search, query), "Search is entered through the real filter text field");
            const expected = wantedTutorials(entries, query);
            tryCompare(one(chooser, "tutorials.list"), "count", expected.length, 2000, "Search updates the visible row count from tutorial text and tags");
            compare(JSON.stringify(filteredIds()), JSON.stringify(expected), "Search shows precisely the independent text/tag matches");
            for (const key of filterProperties) {
                const all = controls.selectors[key].textAt(0).match(/(\d+)\D*$/);
                verify(all !== null && Number(all[1]) === expected.length, "The all-values choice displays the current search count: " + key);
            }
        }
    }
    function test_tutorial_every_category_value_filters_rows_and_counts() {
        const controls = openTutorialFilters(), entries = tutorialInput();
        const categories = Array.from(new Set([].concat(...entries.map(entry => entry.tags.map(tag => tag.slice(0, tag.indexOf(":")))))));
        verify(categories.length > 0, "The tutorial corpus exercises at least one real tag category");
        for (const key of filterProperties) {
            const selector = controls.selectors[key], values = selector.model.map(option => option.value);
            verify(values.length > 1, "Every selector offers its values: " + key);
            for (let option = 0; option < values.length; ++option) {
                const value = values[option], expected = wantedTutorials(entries, "", key, value);
                const count = selector.textAt(option).match(/(\d+)\D*$/);
                verify(count !== null && Number(count[1]) === expected.length, "Every value's count equals independent tag membership: " + key + ":" + value);
                chooseFilter(selector, option);
                tryCompare(one(chooser, "tutorials.list"), "count", expected.length, 2000, "A selected value narrows the actual tutorial table to the matching count");
                compare(JSON.stringify(filteredIds()), JSON.stringify(expected), "Every value shows exactly the tutorials with its tag, without losing their row identities");
            }
            chooseFilter(selector, 0);
        }
        verify(filterProperties.every(key => categories.includes(key)), "Every property with a selector is used by a tutorial's tags");
    }
    function test_tutorial_rows_reuse_examples_and_table_actions_data() {
        const rows = [];
        for (const id of ["interface", "lesson-2.1", "lesson-3.2"])
            for (const fraction of [0.05, 0.5, 0.95])
                rows.push({
                    tag: id + "-" + fraction,
                    tutorial: id,
                    fraction: fraction
                });
        return rows;
    }
    function test_tutorial_rows_reuse_examples_and_table_actions(data) {
        const recent = RecentProjects.settings.recent.slice();
        OnboardingProbe.startClock();
        beating = true; // The groups open and the rows show by timers.
        try {
            RecentProjects.settings.recent = ["/missing/tutorial-row-style-reference"];
            RecentProjects.refresh();
            AppState.open(AppState.Page.Project);
            finishPages();
            Ui.expandGroup(test, Probe, app, "group.recentProjects");
            Ui.expandGroup(test, Probe, app, "group.examples");
            const examples = Ui.control(Probe, app, "examples.list");
            verify(examples !== null && examples.count > 0, "The tutorial row reference is the populated real Examples table");
            examples.positionViewAtBeginning();
            verify(waitForPolish(examples), "The independent Examples row finishes its actual table layout");
            const reference = examples.itemAtIndex(0);
            verify(reference !== null, "The independent Examples row is instantiated");
            const rowType = Geometry.buttonComponent(reference);
            hoverTreatment(reference);
            const chips = tagChips(reference);
            verify(chips.length > 0, "The Examples reference includes its actual coloured tag chips");
            const chip = chips[0];
            AppState.open(AppState.Page.Home);
            let links = [];
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                links = Probe.objectsWithProperty(app, "text").filter(item => item.text === "Tutorials" && Ui.rendered(item) && typeof item.clicked === "function");
                return links.length === 1;
            }, 2000, "The row-style test waits for the actual Home Tutorials link to enter the viewport");
            press(links[0], "Home Tutorials");
            tryCompare(chooser, "opened", true, 2000, "The Tutorials table is shown before its row is inspected");
            const row = tutorialRow(data.tutorial);
            compare(Geometry.buttonComponent(row), rowType, "Every tutorial uses the same row component as the real Examples table");
            // A transparent full-row input handler is the row action, not a
            // separate play button. Judge the painted affordance and rectangle.
            const plays = objects(row).filter(item => /play/.test(String(item.fontIcon || "")) || (item.objectName.startsWith("tutorials.open.") && (item.width < row.width - 1 || item.height < row.height - 1)));
            compare(plays.length, 0, "The Tutorials popup contains no separate play buttons");
            showTutorialRow(row);
            hoverTreatment(row);
            const tutorial = scripts().find(entry => entry.id === data.tutorial), ordinal = scripts().findIndex(entry => entry.id === data.tutorial) + 1;
            const labels = Render.texts(row);
            // A lesson's title carries its number: a running number beside it read as a second one.
            verify(!labels.some(item => item.text === String(ordinal)), "A tutorial row has no running number beside its title");
            verify(labels.some(item => item.text === tutorial.title), "The tutorial row paints its title");
            const description = labels.find(item => item.text === tutorial.description);
            verify(description !== undefined && description.lineCount === 1 && description.wrapMode === Text.NoWrap, "The tutorial row paints a single-line description like Examples");
            const badges = tagChips(row);
            verify(badges.length > 0, "Every tutorial row contains visible coloured tag chips");
            for (const badge of badges) {
                compare(badge.radius, chip.radius, "Tutorial chips use the Examples chip shape");
                compare(badge.color.a, 1, "A chip is opaque, so its text keeps its contrast on a highlighted row");
                compare(badge.border.width, chip.border.width, "Tutorial chips have the Examples chip border");
                fuzzyCompare(badge.border.color.a, chip.border.color.a, 1 / 255, "Tutorial chips have the Examples soft border");
            }
            clickTutorialRow(row, data.fraction);
            tryCompare(panel, "opened", true, 2000, "Clicking the start, middle or trailing space of a row starts its tutorial");
            compare(panel.tutorial.id, data.tutorial, "Each row starts its own tutorial, not another row's script");
        } finally {
            RecentProjects.settings.recent = recent;
            RecentProjects.refresh();
        }
    }
    function test_required_dialog_lists_every_case_and_the_interface_tour() {
        const expected = JSON.parse(OnboardingProbe.sourceText("tests/fixtures/tutorial_cases/app-tutorials.json"));
        const available = expected.required.filter(id => ApplicationInfo.assistantBuilt || !id.startsWith("lesson-7."));
        const links = Probe.objectsWithProperty(app, "text").filter(item => item.visible && item.text === "Tutorials" && typeof item.clicked === "function");
        compare(links.length, 1, "The inventory uses the current Home Tutorials entry");
        OnboardingProbe.startClock();
        press(links[0], "Home Tutorials inventory");
        tryCompare(chooser, "opened", true, 2000, "The inventory observes the real Tutorials dialog");
        const rows = Probe.rows(chooser.catalogue);
        const ids = rows.map(row => row.exampleId);
        console.info("TUTORIAL_DIALOG_INVENTORY " + JSON.stringify(ids));
        compare(ids.length, new Set(ids).size, "The live dialog has no duplicate built-in tutorial identity");
        for (const id of available)
            compare(ids.filter(value => value === id).length, 1, "The live Tutorials dialog lists exactly one built-in tutorial for " + id);
        verify(ids.every(id => available.includes(id)), "The dialog contains only the approved tours and available numbered lessons");
        const table = one(chooser, "tutorials.list");
        compare(table.count, ids.length, "The visible Tutorials table and its actual model have the same unfiltered inventory");
        for (let index = 0; index < rows.length; ++index) {
            table.positionViewAtIndex(index, ListView.Contain);
            verify(waitForPolish(table), "Each required tutorial row finishes actual delegate layout");
            const row = table.itemAtIndex(index);
            verify(row !== null && row.objectName === "tutorials.row." + ids[index], "Each declared tutorial has a real startable dialog row");
        }
    }
    function test_required_tutorial_replays_to_its_last_step_data() {
        const roster = JSON.parse(OnboardingProbe.sourceText("tests/fixtures/tutorial_cases/app-tutorials.json"));
        // All of them take several minutes: tests/system/py/test_required_tutorial_replays.py walks each in its own host.
        const walked = OnboardingProbe.everyWalk() ? roster.required.filter(id => !id.startsWith("lesson-7.")) : ["tour-preferences"];
        return walked.map(id => ({
                    tag: id,
                    tutorial: id
                }));
    }
    function requiredPath(path) {
        return String(path).replace(/\[/g, ".").replace(/\]/g, "").replace(/["']/g, "");
    }
    function requiredPathEnds(path, suffix) {
        const canonical = requiredPath(path);
        return canonical === suffix || canonical.endsWith("." + suffix);
    }
    // The step's control, or its copy in More chart options when the toolbar is too narrow for it.
    function requiredStepItems(target) {
        const items = requiredTargetItems(target);
        return items.length || !target.startsWith("chart.toolbar.") ? items : requiredTargetItems(target + ".overflow");
    }
    function requiredTargetItems(spec, revealRow = true) {
        const reflectionPrefix = "singleCrystal.reflections.fitUse:";
        if (spec.startsWith(reflectionPrefix)) {
            const table = Ui.find(Ui.page(app), "singleCrystal.reflections", true);
            const model = table?.sourceModel;
            const indices = spec.slice(reflectionPrefix.length);
            for (let row = 0; model && row < model.rowCount(); ++row) {
                if (["h", "k", "l"].map(role => model.text(row, role)).join(" ") !== indices)
                    continue;
                const cell = Ui.find(table, "singleCrystal.reflections.fitUse." + row, true);
                if (cell && Ui.rendered(cell))
                    return [cell];
                if (revealRow)
                    table.revealRow(row);
                break;
            }
            return [];
        }
        // Inspect visual controls, including the original open Popup roots, rather
        // than materializing every QObject in the application/model ownership tree.
        const parameterCell = /^parameters\.(name|value|su|free|shared)@/.test(spec);
        const name = parameterCell ? "parameters.row." : spec.startsWith("correlations.cell@") ? "correlations" : spec.split("@")[0];
        const scene = Array.from(Probe.visualObjectsNamed(Ui.windowRoot(app), name, parameterCell));
        const seen = new Set(scene);
        for (const popup of Array.from(Probe.visiblePopups(app))) {
            for (const item of Array.from(Probe.visualObjectsNamed(popup.contentItem, name, parameterCell))) {
                if (!seen.has(item)) {
                    seen.add(item);
                    scene.push(item);
                }
            }
        }
        if (!spec.includes("@"))
            return scene.filter(item => item.objectName === spec && Ui.rendered(item));
        const parts = spec.split("@");
        if (parts.length !== 2 || !parts[1])
            return [];
        const [base, wanted] = parts;
        if (parameterCell) {
            const rows = scene.filter(item => item.objectName.startsWith("parameters.row.") && typeof item.path === "string" && requiredPathEnds(item.path, wanted) && Ui.rendered(item));
            let cells = [];
            for (const row of rows)
                cells = cells.concat(Render.descendants(row).filter(item => item.objectName.startsWith(base + ".") && /^\d+$/.test(item.objectName.slice(base.length + 1)) && Ui.rendered(item)));
            return cells;
        }
        if (base === "correlations.cell") {
            const pair = wanted.split("|");
            const charts = scene.filter(item => item.objectName === "correlations" && Ui.rendered(item));
            if (pair.length !== 2 || charts.length !== 1)
                return [];
            const chart = charts[0], labels = Array.from(chart.labels);
            const first = labels.findIndex(label => requiredPathEnds(label, pair[0]));
            const second = labels.findIndex(label => requiredPathEnds(label, pair[1]));
            if (first < 0 || second < 0)
                return [];
            const name = "correlations.cell." + Math.max(first, second) + "." + Math.min(first, second);
            return Render.descendants(chart).filter(item => item.objectName === name && Number.isFinite(item.value) && Ui.rendered(item));
        }
        return [];
    }
    function requiredAsyncState(check) {
        const project = Session.project;
        if (project === null)
            return false;
        if (check.startsWith("example:"))
            return !Session.openingExample && project.name === check.slice("example:".length);
        if (check.startsWith("load-options:data:"))
            return requiredTargetItems("dataLoad.options.ok").length === 1;
        const match = /^(?:download|web-row):(structure|experiment|data):([^=]+)=(.+)$/.exec(check);
        if (match === null)
            return false;
        if (match[1] !== "data") {
            const rows = Probe.rows(match[1] === "structure" ? project.structures : project.experiments);
            return rows.some(row => row.name === match[3]);
        }
        const experiment = project.currentExperiment;
        return experiment !== null && [experiment.pattern, experiment.singleCrystalReflections].some(model => Probe.rows(model).some(row => Number.isFinite(row.intensityMeas)));
    }

    function test_required_clock_remains_monotonic_within_the_original_window() {
        OnboardingProbe.startClock();
        const before = OnboardingProbe.clockElapsed();
        OnboardingProbe.advanceClock(137);
        compare(OnboardingProbe.clockElapsed(), before + 137, "The actual injected driver advances by the requested nonzero interval");
        OnboardingProbe.startClock();
        compare(OnboardingProbe.clockElapsed(), before + 137, "Starting the same window's clock again cannot move original animations backwards");
        OnboardingProbe.advanceClock(19);
        compare(OnboardingProbe.clockElapsed(), before + 156, "Repeated readiness setup preserves one monotonic animation timeline");
        console.info('TUTORIAL_CLOCK_CONTROL ' + JSON.stringify({delta: 156, monotonic: true}));
    }

    function test_required_menu_observer_tracks_actual_popup_visibility() {
        prepareLessonProject("pd-neut-cwl_lbco-hrpt");
        AppState.open(AppState.Page.Analysis);
        finishPages();
        Ui.expandGroup(test, Probe, app, "group.parameters");
        compare(requiredTargetItems("parameters.freeHeader.fixed").length, 0, "A closed owned menu never impersonates a rendered tutorial action");
        const header = Ui.control(Probe, app, "parameters.freeHeader");
        const menu = header.menu;
        const areas = Array.from(Probe.objectsWithProperty(header, "cursorShape")).filter(item => OnboardingProbe.inheritsType(item, "QQuickMouseArea") && item.parent === header.parent.parent && item.enabled && Ui.rendered(item));
        compare(areas.length, 1, "The declared header owns one original enabled input receiver despite visual reparenting");
        const receiver = areas[0];
        let observed = false;
        let facts = {};
        const painter = Qt.createQmlObject('import QtQuick; Timer { interval: 16; repeat: true }', app);
        const guard = Qt.createQmlObject('import QtQuick; Timer { interval: 2000; repeat: false }', app);
        function inspect() {
            OnboardingProbe.advanceClock(16);
            if (!menu.opened)
                return;
            const named = Render.descendants(menu.contentItem).filter(item => item.objectName === "parameters.freeHeader.fixed");
            const items = named.filter(item => Ui.rendered(item));
            facts = {opened: menu.opened, visible: menu.visible, named: named.length, painted: items.length,
                bounds: named.map(item => ({visible:item.visible, width:item.width, height:item.height}))};
            if (items.length !== 1)
                return;
            facts.scoped = requiredTargetItems("parameters.freeHeader.fixed").length;
            observed = facts.scoped === 1;
            painter.stop();
            SettingsProof.key(menu.contentItem, Qt.Key_Escape);
        }
        painter.triggered.connect(inspect);
        guard.triggered.connect(() => SettingsProof.key(menu.contentItem, Qt.Key_Escape));
        painter.start();
        guard.start();
        try {
            verify(header.interactionEnabled && Ui.exposed(receiver), "The original Free header input owner is enabled and exposed");
            verify(waitForPolish(receiver), "The original Free header has finished layout before input");
            clicked.target = receiver;
            clicked.clear();
            const point = Ui.clickPoint(receiver);
            mouseClick(receiver, point.x, point.y, Qt.LeftButton, Qt.NoModifier);
            compare(clicked.count, 1, "One genuine click reaches the original reparented header input receiver");
            tryVerify(() => {
                inspect();
                return observed;
            }, 2000, "The actual open Free header menu exposes its original Fixed action: " + JSON.stringify(facts));
            tryVerify(() => requiredTargetItems("parameters.freeHeader.fixed").length === 0, 2000, "The observer retires the original menu action after genuine Escape input");
            console.info('TUTORIAL_MENU_OBSERVER_CONTROL ' + JSON.stringify({closed: 0, opened: facts.scoped, closed_after: requiredTargetItems("parameters.freeHeader.fixed").length}));
        } finally {
            painter.stop();
            painter.destroy();
            guard.stop();
            guard.destroy();
        }
    }

    // Before: the Text columns format action. After: the common local-files source.
    function test_required_data_menu_observer_tracks_the_unmeasured_experiment() {
        prepareLessonProject("pd-neut-cwl_lbco_simulation");
        verify(!Session.project.fit.measured, "The local-files witness starts before any measured observations exist");
        AppState.open(AppState.Page.Experiment);
        finishPages();
        Ui.expandGroup(test, Probe, app, "group.experiments");
        compare(requiredTargetItems("experiments.load.dataFiles").length, 0, "The closed measured-data menu contributes no visible local-files action");
        const row = Session.project.currentExperimentGroup;
        press(Ui.control(Probe, app, "experiments.loadData." + row), "The experiment row's measured-data menu");
        tryVerify(() => requiredTargetItems("experiments.load.dataFiles").length === 1, 2000, "The actual open menu offers the local-files action before measured data exists");
        const action = requiredTargetItems("experiments.load.dataFiles")[0];
        const menus = Array.from(Probe.visiblePopups(app)).filter(menu => Render.descendants(menu.contentItem).includes(action));
        compare(menus.length, 1, "The offered local-files action belongs to one actual original popup");
        SettingsProof.key(menus[0].contentItem, Qt.Key_Escape);
        settleTour();
        tryVerify(() => requiredTargetItems("experiments.load.dataFiles").length === 0, 2000, "Genuine Escape retires the actual Text columns menu action");
        console.info('TUTORIAL_DATA_MENU_CONTROL ' + JSON.stringify({closed: 0, opened: 1, closed_after: 0}));
    }
    function requiredFitStep(step) {
        return ["fitted", "fit-done"].includes(step.check);
    }
    function requiredFitWaitMs(datasets) {
        return Math.max(60000, datasets * 5000);
    }
    function test_required_fit_guard_tracks_dataset_work() {
        verify(requiredFitStep({check: "fitted"}), "The native walker retains its original explicit fit-completion grammar");
        verify(requiredFitStep({check: "fit-done"}), "The native walker observes the current explicit fit-completion grammar");
        verify(!requiredFitStep({check: "results-closed"}), "Acknowledging fit results cannot impersonate a newly executed fit");
        compare(requiredFitWaitMs(1), 60000, "One dataset retains the existing bounded fit-completion floor");
        compare(requiredFitWaitMs(12), 60000, "Twelve datasets meet the existing completion floor");
        compare(requiredFitWaitMs(13), 65000, "Further datasets each add the unchanged system-tier five-second work allowance");
        compare(requiredFitWaitMs(73), 365000, "The 73-pattern scan has a finite work-derived completion guard");
    }
    function scanCompletedBeforeStop(step) {
        const fit = Session.project?.fit;
        return panel.waitStep === step && fit?.scanMode && !fit.running && !fit.waitingForData &&
            fit.outcome === "success" && AppState.fitResultsOpen;
    }
    function restartAndStopScan() {
        const fit = Session.project.fit;
        const waitForUi = predicate => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            return predicate();
        };
        press(liveTarget("fit.results.ok"), "Close the completed scan results", false, false);
        tryVerify(() => waitForUi(() => !AppState.fitResultsOpen && fit.canReset), 5000,
            "The completed tutorial scan offers Reset fits after results close");
        press(liveTarget("statusBar.fit.reset"), "Reset the tutorial scan", false, false);
        const question = () => Probe.visibleDialogs(app).find(dialog => dialog.objectName === "statusBar.fit.resetDialog");
        tryVerify(() => waitForUi(() => question()?.opened), 5000, "Reset asks before clearing the tutorial results");
        press(Ui.dialogButton(question(), "statusBar.fit.resetDialog.ok"), "Confirm clearing the tutorial scan results", false, false);
        tryVerify(() => waitForUi(() => fit.scanFitted === 0 && !question() && fit.available), 15000,
            "Reset makes a fresh scan available at the same tutorial card");
        const button = liveTarget("statusBar.fit.button");
        press(button, "Fit the reset tutorial scan", false, false);
        tryVerify(() => waitForUi(() => fit.running && button.operation === "stopFit"), 15000,
            "The restarted scan offers Stop while the fit runs");
        press(button, "Stop the restarted tutorial scan", false, false);
    }
    function walkRequiredTutorial(data, last, inspect = null, from = 0) {
        const first = panel.firstStep;
        const steps = panel.steps.slice(first);
        const asyncPrefix = data.operation !== undefined;
        let recipeStage = 0, recipeFileSeen = false, recipeAppliedEstimates = 0;
        const recipeTargets = [];
        function observeRecipeMenu() {
            if (data.recipe && Session.project && Session.project.currentExperiment)
                recipeFileSeen = recipeFileSeen || requiredTargetItems("experiments.load.dataFiles").length === 1;
        }
        verify(steps.length > 1, "Every required tutorial has a nonempty written journey");
        const authored = scripts().find(entry => entry.id === data.tutorial);
        verify(authored !== undefined && authored.steps.length === steps.length, "The running bundled tutorial has every currently authored step");
        const bundled = OnboardingProbe.bundledTutorialManifest();
        verify(bundled.length > 0, "The actual test host exposes its compiled tutorial resource without a substitute");
        compare(bundled, OnboardingProbe.sourceText("app/tutorials/manifest.json"), "Native recipe observations require the complete current authored manifest bytes in the compiled host");
        for (let index = from; index <= last && index < steps.length; ++index) {
            const liveIndex = first + index;
            progress(index + 1, steps.length, asyncPrefix);
            if (!asyncPrefix)
                finishPages();
            const step = steps[index];
            const fitStartsBefore = requiredFitStarts;
            const scanFit = requiredFitStep(step) && Session.project && Session.project.scan && Session.project.fit.scanMode;
            const fitDatasets = requiredFitStep(step) && Session.project ? (Session.project.scan && !scanFit ? 1 : Session.project.experiments.count) : 0;
            verify(typeof step.target === "string", "Every authored card declares its target field");
            if (data.tutorial === "lesson-3.16" && step.target === "examples.search") {
                const group = one(Ui.page(app), "group.examples");
                if (group.collapsed)
                    Ui.click(test, Probe, app, group.objectName, false, () => OnboardingProbe.advanceClock(1000));
                settleTour(group);
                verify(!group.collapsed, "The original Examples group opens before typing");
                const search = Ui.find(group, step.target, true);
                verify(search !== null, "The opened Examples group owns the search field");
                Ui.scrollIntoView(search);
            }
            if (step.target) {
                tryVerify(() => {
                    OnboardingProbe.advanceClock(16);
                    OnboardingProbe.incubate(app);
                    return requiredStepItems(step.target).length === 1;
                }, 15000, "The actual step names exactly one rendered current GUI element: " + data.tutorial + " / " + step.target);
            }
            if (inspect !== null)
                inspect(step, step.target ? requiredStepItems(step.target)[0] : null, authored.steps[index], index);
            console.info("TUTORIAL_REPLAY_STEP " + JSON.stringify({id: data.tutorial, step: index + 1, total: steps.length, target: step.target}));
            if (data.recipe) {
                observeRecipeMenu();
                recipeTargets.push(step.target);
                if (requiredFitStep(step))
                    recordRecipeBoundary(data.tutorial, ++recipeStage, recipeTargets, recipeFileSeen, recipeAppliedEstimates);
            }
            if (index + 1 === steps.length)
                break;
            if (step.target === "createProject.name") {
                const dialog = SettingsProof.creationDialog(app);
                verify(dialog !== null && dialog.visible, "The tutorial creates its project in the isolated test folder");
                dialog.projectParentDirectory = String(SettingsProof.emptyDirectory());
            }
            if (data.recipe && step.target === "background.estimate") {
                recipeBackgroundReset.target = Session.project.currentExperiment.background;
                recipeBackgroundInserted.target = Session.project.currentExperiment.background;
                recipeBackgroundReset.clear();
                recipeBackgroundInserted.clear();
            }
            const tabAction = step.target.startsWith("sideBar.tab.")
                && (step.check || "").split(";").includes("open:" + step.target);
            if (tabAction) {
                compare(panel.step, liveIndex, "A tab teaching card waits for the learner's own click: " + step.target);
                const tab = requiredStepItems(step.target)[0];
                press(tab, "Open the sidebar tab the card teaches: " + step.target, false, false);
                tryVerify(() => {
                    OnboardingProbe.advanceClock(100);
                    return tab.checked;
                }, 2000, "The learner's click selects the sidebar tab named by the card: " + step.target);
            } else if (panel.step === liveIndex)
                press(one(panel, "tutorial.next"), "Replay the written step " + (index + 1), requiredFitStep(step), !asyncPrefix);
            chooseFolder(step);
            if (requiredFitStep(step)) {
                verify(Number.isInteger(fitDatasets) && fitDatasets > 0, "A fit-completion guard has a positive actual dataset count");
                const fitWaitMs = requiredFitWaitMs(fitDatasets);
                console.info("TUTORIAL_FIT_WAIT " + JSON.stringify({id: data.tutorial, step: index + 1, datasets: fitDatasets, milliseconds: fitWaitMs}));
                tryVerify(() => {
                    OnboardingProbe.advanceClock(16);
                    OnboardingProbe.incubate(app);
                    return panel.step > liveIndex || (requiredFitStarts > fitStartsBefore && Session.project && !Session.project.fit.running && Session.project.fit.outcome !== "");
                }, fitWaitMs, "The tutorial's newly started fit finishes within its work-derived guard before results are acknowledged");
                if (panel.step === liveIndex) {
                    compare(Session.project.fit.outcome, "success", "The acknowledged fit actually succeeded");
                    if (Preferences.showFitResults) {
                        tryVerify(() => Probe.visibleDialogs(app).some(dialog => dialog.objectName === "fit.results" && dialog.visible), 15000, "The completed fit shows its actual results before acknowledgement");
                        press(one(panel, "tutorial.next"), "Next reads and closes the completed fit results", false, !asyncPrefix);
                    }
                }
            }
            if (data.tutorial === "lesson-6.7" && step.check === "fit-stopped") {
                tryVerify(() => {
                    OnboardingProbe.advanceClock(16);
                    OnboardingProbe.incubate(app);
                    return panel.step > liveIndex || scanCompletedBeforeStop(liveIndex);
                }, 60000, "The panel advances after the declared action completes, including asynchronous loads");
                if (panel.step === liveIndex) {
                    restartAndStopScan();
                    tryVerify(() => {
                        OnboardingProbe.advanceClock(16);
                        OnboardingProbe.incubate(app);
                        return Session.project.fit.outcome === "stopped" && panel.step > liveIndex;
                    }, 20000, "A real Stop advances the recovered scan to its stopped results");
                    console.info("TUTORIAL_SCAN_STOP_RECOVERED " + data.tutorial);
                }
                compare(panel.step, liveIndex + 1, "The panel reaches the next written step without skipping its target");
            } else {
                Walk.waitForAdvance(test, OnboardingProbe, app, panel, liveIndex, asyncPrefix ? 150 : 16, 60000);
            }

            if (data.recipe && step.target === "background.estimate") {
                verify(recipeBackgroundReset.count + recipeBackgroundInserted.count > 0, "Each taught Estimate replaces actual background rows before the lesson advances");
                ++recipeAppliedEstimates;
                recipeBackgroundReset.target = null;
                recipeBackgroundInserted.target = null;
            }
            if (/^(example|download|web-row|load-options):/.test(step.check || "")) {
                verify(requiredAsyncState(step.check), "The async step opens the measured-data options or installs its declared project, block or measurements");
                console.info("TUTORIAL_ASYNC_COMPLETE " + JSON.stringify({id: data.tutorial, check: step.check, from: index, to: panel.step - first, state: true}));
            }
            if (requiredFitStep(step)) {
                verify(requiredFitStarts > fitStartsBefore && Session.project.fit.outcome === "success", "The fit stage completes a fresh successful fit rather than reusing an earlier result");
                console.info("TUTORIAL_FIT_COMPLETE " + JSON.stringify({id: data.tutorial, check: step.check, from: index, to: panel.step - first, state: true}));
            }
            // A lesson that shows a running fit stops it in a later step of its own.
            if (Session.project && !leftRunning(steps, index)) {
                tryCompare(Session.project.fit, "running", false, 15000, "The written fit completes in the actual worker");
                tryCompare(Session.project, "calculating", false, 15000, "The written calculation completes before the next target census");
            }
        }
    }
    // Whether the steps up to `index` started a fit that no step has stopped or waited for yet.
    function leftRunning(steps, index) {
        const checks = steps.slice(0, index + 1).map(step => step.check || "").filter(text => /^fit-(running|stopped|done)/.test(text));
        return checks.length > 0 && checks[checks.length - 1].startsWith("fit-running");
    }
    function recipeText(text) {
        return text.split(/\n(?=loop_\s*\n)/).filter(part => !/^loop_\s*\n_(data|refln)\./.test(part)).join("\n");
    }
    function recordRecipeBoundary(id, stage, targets, fileSeen, appliedEstimates) {
        const project = Session.project;
        const rows = Probe.rows(project.parameters), values = {};
        function recipePath(row) {
            const path = requiredPath(row.path);
            const plural = row.blockKind === "structure" ? "structures" : "experiments";
            const count = row.blockKind === "structure" ? project.structures.count : project.experiments.count;
            const prefix = plural + "." + row.blockName + ".";
            return count === 1 && path.startsWith(prefix) ? row.blockKind + "." + path.slice(prefix.length) : path;
        }
        for (const row of rows) {
            const unique = row.blockName + "." + row.category + (row.rowLabel ? "." + row.rowLabel : "") + "." + row.name;
            values[unique] = row.value;
            values[recipePath(row)] = row.value;
        }
        const experiments = [];
        for (const row of Probe.rows(project.experiments)) {
            const model = row.experiment;
            experiments.push({text: recipeText(model.text.text), n_points: model.backgroundEstimatePoints,
                use_model: model.backgroundEstimateUseModel, estimate_points: model.estimatePoints, estimate_note: model.estimateNote});
        }
        const structures = [];
        for (const row of Probe.rows(project.structures))
            structures.push({text: recipeText(row.structure.text.text)});
        console.info("TUTORIAL_RECIPE_BOUNDARY " + JSON.stringify({id: id, stage: stage,
            free: rows.filter(row => row.free).map(row => recipePath(row)), values: values,
            analysis: project.analysis.text.text, structures: structures, experiments: experiments,
            targets: targets, fileAlternativeSeen: fileSeen, applied_estimates: appliedEstimates}));
        if (id !== "observer-control") {
            const recipes = JSON.parse(OnboardingProbe.sourceText("tests/fixtures/tutorial_recipe/recipes.json"));
            const expected = recipes[id].boundaries[stage - 1];
            verify(expected !== undefined, "Every actual fit boundary has one independently declared docs stage");
            compare(JSON.stringify(rows.filter(row => row.free).map(row => recipePath(row)).sort()), JSON.stringify(expected.free), "The actual pre-fit free set equals the docs recipe before any fit starts");
            compare(project.analysis.aliases.count, Object.keys(expected.aliases).length, "Every declared initial or staged alias exists before fitting");
            compare(project.analysis.constraints.count, Object.keys(expected.constraints).length, "Every declared initial or staged relation exists before fitting");
            for (const key of Object.keys(expected.values))
                verify(typeof values[key] === "number" && Math.abs(values[key] - expected.values[key]) <= 1e-9, "Every declared parameter reset is present before fitting: " + key);
            if (Object.keys(expected.regions).length)
                compare(project.currentExperiment.excludedRegions.count, Object.keys(expected.regions).length, "Every declared excluded region exists before fitting");
            if (Object.keys(expected.estimate).length) {
                compare(project.currentExperiment.backgroundEstimatePoints, expected.estimate.n_points, "Background estimation keeps the declared point setting before fitting");
                const points = Probe.rows(project.currentExperiment.background);
                compare(points.length, expected.estimate.n_points, "The applied estimate replaces the model with the requested number of points");
                compare(JSON.stringify(points.map(row => row.id)), JSON.stringify(points.map((_row, index) => String(index + 1))), "Estimated background points carry the ordinal identities required by ADR-0040");
                verify(points.every((row, index) => Number.isFinite(row.position) && Number.isFinite(row.intensity.value) && (!index || points[index - 1].position < row.position)), "The applied estimated model has finite intensities and strictly increasing coordinates");
                compare(appliedEstimates, expected.estimate_calls, "Every taught estimate has a witnessed actual model replacement before fitting");
                compare(targets.filter(target => target === "background.estimate").length, expected.estimate_calls, "Every initial or residual background estimate has its own taught action");
            }
            if (expected.file_required)
                verify(fileSeen, "The measured-data local-files alternative is visibly taught before fitting");
        }
    }
    function test_required_recipe_observer_positive_control() {
        prepareLessonProject("pd-neut-cwl_lbco_simulation");
        recordRecipeBoundary("observer-control", 0, [], false, 0);
    }
    // ADR-0064: a step shows its own sidebar tab, else the one the last step on its page left open, Main at first.
    function authoredTab(steps, index) {
        const prefix = "sideBar.tab.", own = steps[index];
        if (own.target.startsWith(prefix))
            return own.tab || "";
        for (const step of steps.slice(0, index + 1).reverse().filter(step => step.page === own.page)) {
            if (step.target.startsWith(prefix))
                return step.target.slice(prefix.length);
            if (step.tab)
                return step.tab;
        }
        return "basic";
    }
    function test_next_opens_the_steps_tabs_after_the_user_left_them_data() {
        return [{tag: "lesson-3.9", tutorial: "lesson-3.9"}];
    }
    function test_next_opens_the_steps_tabs_after_the_user_left_them(data) {
        // Class: a card points at a control on a tab the user has left.
        const fixture = JSON.parse(OnboardingProbe.sourceText("tests/fixtures/tutorial_cases/app-tutorials.json"));
        const example = fixture.placementCases[data.tutorial];
        verify(example, "The handoff test has the lesson's measured example in the independent roster");
        const reads = step => step && step.page === "analysis" && step.target.startsWith("parameters.") && !step.check;
        const index = scripts().find(entry => entry.id === data.tutorial).steps.findIndex((step, at, all) => reads(step) && reads(all[at + 1]));
        verify(index >= 0, "The lesson has two cards in a row that only read a cell of the parameter table; choose another lesson for this check");
        data = {tutorial: data.tutorial, index: index};
        const steps = isolateLessonStep(data, true, example), following = steps[index + 1];
        verify(!Session.project.currentExperiment.calculationOnly, "The Meas vs calc tab needs the lesson's measured experiment");
        settleCard();
        const main = "mainArea.tab.pattern", side = "sideBar.tab." + authoredTab(steps, data.index + 1);
        verify(side !== "sideBar.tab.extras", "The sidebar has another tab to go to");
        for (const name of ["mainArea.tab.measCalc", "sideBar.tab.extras"]) {
            Ui.click(test, Probe, app, name, false, () => OnboardingProbe.advanceClock(1000));
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                return liveTarget(name).checked;
            }, 2000, "The user opens another tab: " + name);
        }
        compare(authoredStep, data.index, "Leaving the tabs does not leave the step");
        next(data.index + 2, steps.length);
        settleCard();
        for (const name of [main, side])
            verify(liveTarget(name).checked, "Next opens the step's own tab again: " + name);
        const items = requiredStepItems(following.target);
        verify(items.length === 1 && Ui.rendered(items[0]), "The control the card points at is on screen");
    }
    // The Text tab with an edit typed and not applied, on a step of a lesson.
    function openWalkEditor() {
        const tab = Ui.control(Probe, app, "sideBar.tab.text");
        verify(tab, "The selected workflow page exposes its own Text tab");
        press(tab, "Open the current page's Text tab", false, false);
        let editor;
        tryVerify(() => {
            editor = Ui.control(Probe, app, "text.view");
            if (tab.checked && editor && Ui.exposed(editor))
                return true;
            OnboardingProbe.advanceClock(150);
            OnboardingProbe.incubate(app);
            return false;
        }, 5000, "The selected Text pane exposes its real editor");
        return editor;
    }
    function typeWithoutApplying(data, shortWalk = false) {
        let steps, editor;
        if (shortWalk) {
            OnboardingProbe.startClock();
            verify(Session.createProject("text_edit", "", String(SettingsProof.emptyDirectory())), "The text edit uses a fresh writable project");
            verify(Session.project.loadStructure(Probe.repoUrl("tests/fixtures/onboarding/simulation-structure.edi")),
                "The edit starts from the independent LBCO cell used by the lesson");
            steps = beginWalkAt(data.tutorial, data.index);
            editor = openWalkEditor();
        } else {
            steps = isolateLessonStep(data);
            settleCard();
            Ui.click(test, Probe, app, "sideBar.tab.text", false, () => OnboardingProbe.advanceClock(1000));
            editor = liveTarget("text.view");
        }
        const written = editor.text;
        const at = data.length ? /_cell\.length_a\s+[\d.]+/.exec(written) : {index: 0, 0: ""};
        verify(!editor.readOnly && at !== null, "The step's page shows a text the user can edit");
        editor.forceActiveFocus();
        editor.cursorPosition = at.index + at[0].length;
        keyClick(data.length ? Qt.Key_1 : Qt.Key_NumberSign);
        verify(editor.text !== written && editor.text.length === written.length + 1, "One typed character changes the text");
        return {steps: steps, editor: editor, text: editor.text};
    }
    function leaveQuestion() {
        return Probe.visibleDialogs(app).find(dialog => dialog.objectName === "text.discard") ?? null;
    }
    function test_next_keeps_a_text_edit_beside_a_main_view_step_data() {
        // The second names a sidebar tab, and its control is outside the sidebar all the same.
        return [
            {tag: "lesson-3.6-17", tutorial: "lesson-3.6", index: 16, target: "chart.view.main"},
            {tag: "lesson-2.4-9", tutorial: "lesson-2.4", index: 8, target: "appBar.button.undo", tab: "basic"}
        ];
    }
    function test_next_keeps_a_text_edit_beside_a_main_view_step(data) {
        // Class: going on in a lesson asks about, or drops, an edit the next step does not touch.
        const edit = typeWithoutApplying(data);
        const following = edit.steps[data.index + 1];
        compare([following.target, following.tab], [data.target, data.tab], "The next step is about a control outside the sidebar");
        next(data.index + 2, edit.steps.length);
        settleCard();
        compare(leaveQuestion(), null, "Next to a step outside the sidebar asks nothing about the edit");
        verify(liveTarget("sideBar.tab.text").checked, "The Text tab stays open");
        compare(liveTarget("text.view").text, edit.text, "The edit is kept as it was typed");
    }
    function test_next_asks_before_it_leaves_a_text_edit_data() {
        const rows = ["cancel", "apply-mouse", "apply-keyboard", "discard-mouse", "discard-keyboard"].map(answer => ({
                    tag: answer,
                    answer: answer,
                    tutorial: "lesson-2.3",
                    index: 4,
                    length: true
                }));
        return walkRows("test_next_asks_before_it_leaves_a_text_edit", rows);
    }
    function test_next_asks_before_it_leaves_a_text_edit(data) {
        // ADR-0017: Apply applies the edit and leaves, Don't apply drops it and leaves, Cancel returns to it.
        const edit = typeWithoutApplying(data, true), length = () => Session.project.currentStructure.cell.lengthA.value;
        const before = length(), written = text => Number(/_cell\.length_a\s+([\d.]+)/.exec(text)[1]), typed = written(edit.text);
        verify(typed !== before, "The typed digit gives another cell length");
        press(one(panel, "tutorial.next"), "Next while the cell text has an unapplied edit", false, false);
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            return leaveQuestion()?.opened === true;
        }, 5000, "Next to a step on another sidebar tab asks before it leaves the edit");
        const dialog = leaveQuestion(), [answer, by] = data.answer.split("-");
        compare(dialog.title, "Discard changes?", "The question says what is at stake");
        const button = dialog.standardButton({cancel: Dialog.Cancel, apply: Dialog.Apply, discard: Dialog.Discard}[answer]);
        if (by === "keyboard") {
            button.forceActiveFocus(Qt.TabFocusReason);
            keyClick(Qt.Key_Space);
        } else {
            mouseClick(button);
        }
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            return leaveQuestion() === null;
        }, 5000, "The answer closes the question");
        progress(data.index + 2, edit.steps.length, true);
        verify(panel.opened && authoredStep === data.index + 1, "The lesson goes on at its step");
        if (answer === "cancel") {
            verify(liveTarget("sideBar.tab.text").checked, "Cancel returns to the text");
            compare(liveTarget("text.view").text, edit.text, "Cancel keeps the edit");
            compare(length(), before, "Cancel applies nothing");
            return;
        }
        verify(liveTarget("sideBar.tab.basic").checked, "The answer goes on to the step's own tab");
        tryVerify(() => length() === (answer === "apply" ? typed : before), 5000, answer === "apply" ? "Apply puts the edit into the model" : "Don't apply leaves the model as it was");
        compare(written(openWalkEditor().text), answer === "apply" ? typed : before, "The text shows the edit only when it was applied");
    }
    function inspectLamnStep(caseId, step, item, authored, tabs) {
        compare(step.target, authored.target, "The App replays the authored target for lesson 3.16");
        compare(step.tab || "", tabs, "The App shows each step of lesson 3.16 on its authored sidebar tab");
        // Home has no sidebar tabs.
        if (step.tab && step.page !== "home") {
            const tab = one(Ui.page(app), "sideBar.tab." + step.tab);
            verify(tab.checked, "Lesson 3.16 reaches the stated sidebar tab for " + step.target);
        }
        if (step.target.startsWith("microstructure.") || step.target.startsWith("microstructure_shape.")) {
            let group = item.parent;
            while (group && !group.objectName.startsWith("group."))
                group = group.parent;
            compare(group?.objectName, "group.peak_profile", "The phase control belongs to the Peak profile opened by the lesson");
            verify(!group.collapsed, "The phase control is visible in the open Peak profile");
        }
        if (step.target === "examples.search" || step.target === "examples.open." + caseId) {
            const before = panel.step;
            if (step.target === "examples.search") {
                Ui.click(test, Probe, app, step.target);
                verify(item.activeFocus, "The original Examples search receives keyboard input");
                keyClick(Qt.Key_A, Qt.ControlModifier);
                for (const character of caseId)
                    keyClick(character, Qt.NoModifier, 0);
            } else {
                compare(Session.examples.searchText, caseId, "The Project page search selects the independently declared 3T2 example");
                compare(Probe.rows(Session.examples).map(row => row.exampleId), [caseId],
                    "The real catalogue search narrows to the exact shipped project");
                Ui.click(test, Probe, app, step.target);
            }
            tryVerify(() => {
                OnboardingProbe.advanceClock(16);
                OnboardingProbe.incubate(app);
                return panel.step === before + 1;
            }, 15000, "The real user input advances the written Examples step: " + step.target);
        }
        if (step.target === "appBar.tab.experiment" && step.page === "project") {
            compare(Session.project?.name, caseId, "Opening the search result installs the declared project");
            verifyLamnProject();
            verify(panel.steps.some(card => card.page === "experiment" && card.tab === "basic"
                && card.target === "group.peak_profile" && card.check === "open:group.peak_profile"),
                "The written lesson opens Basic Peak profile before teaching its phase controls");
        }
        if (step.check === "fit-done") {
            const strain = "microstructure.LaMnO3.strain_lorentz";
            const size = "microstructure.LaMnO3.size_lorentz";
            const stephens = "microstructure_strain_coefficient.LaMnO3.S040";
            const shape = [1, 2, 3].map(index => "microstructure_shape.LaMnO3.length_" + index);
            const expected = [[size, strain], [size, stephens], [stephens, ...shape]][requiredFitStarts];
            verify(expected !== undefined, "Lesson 3.16 has three distinct fits");
            const parameters = Probe.rows(Session.project.parameters);
            const free = parameters.filter(row => row.free).map(row => requiredPath(row.path))
                .filter(path => /\.experiment\.microstructure(?:_shape|_strain_coefficient)?\.LaMnO3\./.test("." + path));
            compare(free.length, expected.length, "Each fit has the taught set of free LaMnO3 sample terms");
            for (const suffix of expected)
                verify(free.some(path => requiredPathEnds(path, "experiment." + suffix)), "The upcoming fit frees " + suffix);
            if (requiredFitStarts === 2) {
                for (const [index, length] of shape.entries()) {
                    const row = parameters.find(row => requiredPathEnds(row.path, "experiment." + length));
                    compare(row.parameter.value, [50, 80, 120][index], "The shape fit starts with the authored length on " + length);
                }
            }
        }
        if (step.target === "fit.results.list") {
            const expected = [2.54, 2.48, 2.34][requiredFitStarts - 1];
            const goodness = Probe.rows(item.sourceModel).find(row => row.icon === "ruler");
            verify(goodness !== undefined, "The live fit result table has a goodness-of-fit row");
            verify(Math.abs(Number(goodness.value) - expected) <= 0.01,
                "The fresh result agrees with the reduced chi-square stated in lesson 3.16: " + goodness.value);
        }
        if (step.target === "experiment.show.reflectionSizes")
            compare(item.checked, false, "Sizes and strain are initially hidden in this replay");
        if (step.target === "reflections.list") {
            compare(item.sourceModel, Session.project.currentExperiment.reflections,
                "The Info table displays reflections from the fitted 3T2 experiment");
            verify(item.showSizes && item.sized, "The Settings action exposes the size and strain columns");
            const rows = Probe.rows(item.sourceModel);
            verify(rows.some(row => row.sizeLvol > 0 && row.sizeLarea > 0 && Number.isFinite(row.strain)),
                "A calculated reflection carries both crystallite sizes and its apparent strain");
        }
    }
    function followAuthoredSidebar(data, inspect) {
        const arrivalPaths = registeredSidebarFields(data.tutorial);
        let before, project;
        // The step changes before its reveal. Read the actual groups the learner left open
        // on each page and tab, including the default-open group and any remembered state.
        const snapshot = () => {
            before = new Map(Render.descendants(app.contentItem)
                .filter(item => item.objectName.startsWith("group.") && item.collapsible && item.sideBarColumn)
                .map(item => [item, item.collapsed]));
            project = Session.project;
        };
        snapshot();
        panel.stepChanged.connect(snapshot);
        try {
            walkRequiredTutorial(data, panel.steps.length - 1, (step, item, authored, index) => {
                const group = sidebarFieldGroup(item);
                const registered = arrivalPaths.includes(step.target);
                if (registered)
                    verify(group !== null, "The authored walk reaches the registered field in its foldable group: " + step.target);
                if (group) {
                    const state = project === Session.project ? before.get(group) : undefined;
                    const record = (route, reached) => {
                        const tab = sidebarArrivalTab(authored, reached, route);
                        console.info("TUTORIAL_SIDEBAR_ARRIVAL "
                            + JSON.stringify({id: data.tutorial, step: index + 1, route, group: reached.objectName,
                                collapsedBefore: route === "Next" ? state ?? null : true,
                                open: !reached.collapsed, tab}));
                    };
                    if (registered)
                        expectSidebarArrival(step, group.objectName, "authored Next");
                    record("Next", group);
                    if (registered)
                        checkSidebarReturnRoutes(step, index, group, record);
                }
                inspect(step, item, authored, index);
            });
        } finally {
            panel.stepChanged.disconnect(snapshot);
        }
    }
    Component {
        id: readAheadAction
        Button {
            objectName: "test.readAhead.action"
            x: 190
            y: 190
            text: "Show the result"
            checkable: true
            Label {
                objectName: "test.readAhead.result"
                anchors.top: parent.bottom
                text: "The result is ready"
                visible: parent.checked
            }
        }
    }
    function tutorialStatus(number, total) {
        const status = one(app, "statusBar.tutorial.progress");
        const wanted = "Step " + number + " of " + total;
        tryVerify(() => {
            OnboardingProbe.advanceClock(16);
            app.update();
            verify(waitForRendering(app.contentItem), "The tutorial observation samples a drawn frame");
            return Ui.rendered(status) && status.text === wanted;
        }, 5000, "The visible tutorial status reaches " + wanted + "; observed " + status.text);
        return status;
    }
    function readAheadStays(number) {
        const status = tutorialStatus(number, 4);
        for (let frame = 0; frame < 24; ++frame) {
            OnboardingProbe.advanceClock(16);
            app.update();
            verify(waitForRendering(app.contentItem), "An idle tutorial frame is drawn while the completed action still holds");
            compare(status.text, "Step " + number + " of 4", "A held check, Back, or the end of the lesson never jumps a card");
        }
    }
    function test_reading_step_observes_only_a_new_following_action_data() {
        return [
            {tag: "new-action"},
            {tag: "already-held"},
            {tag: "back-and-last"}
        ];
    }
    function test_reading_step_observes_only_a_new_following_action(data) {
        OnboardingProbe.startClock();
        beating = true;
        const action = createTemporaryObject(readAheadAction, app.contentItem);
        verify(action && action.visible, "The four-step tutorial has a real clickable action in the window");
        if (data.tag === "already-held")
            press(action, "Do the next action before the tutorial appears", false, false);
        const step = (text, target = "", check = "") => ({page: "home", target, check, text});
        const result = () => Ui.rendered(one(action, "test.readAhead.result"));
        panel.begin({id: "fixture-read-ahead", title: "Read ahead", steps: [
            step("Read this note before the action."),
            step("Show the result.", action.objectName, "shown:test.readAhead.result"),
            step("Read the result."),
            step("This is the end.")
        ]}, false);
        tutorialStatus(1, 4);
        function navigate(name, why) {
            tryVerify(() => {
                OnboardingProbe.advanceClock(16);
                return !panel.settling && panel.opacity > 0.99;
            }, cardLimit, "The current card is fully drawn before clicking " + name);
            press(one(panel, "tutorial." + name), why, false, false);
        }
        if (data.tag === "already-held") {
            verify(result(), "The following step's check already held when the reading card appeared");
            readAheadStays(1);
        } else if (data.tag === "new-action") {
            verify(!result(), "The following action is still outstanding when the reading card appears");
            press(action, "Do the following action without pressing Next", false, false);
            verify(result(), "The real click fulfils the following step's check");
            tutorialStatus(3, 4);
        } else {
            navigate("next", "Read on to the action");
            tutorialStatus(2, 4);
            press(action, "Complete the visible action step", false, false);
            tutorialStatus(3, 4);
            navigate("back", "Back to the completed step");
            readAheadStays(2);
            navigate("back", "Back to the reading card");
            readAheadStays(1);
            for (let number = 2; number <= 4; ++number) {
                navigate("next", "Read on to step " + number);
                tutorialStatus(number, 4);
            }
            press(action, "Use the same application control on the last card", false, false);
            readAheadStays(4);
            verify(panel.atEnd, "The final card retains its completion controls");
        }
    }
    function test_lesson_5_2_analyse_from_reading_step() {
        start("lesson-5.2");
        walkRequiredTutorial({tutorial: "lesson-5.2"}, 22);
        beating = true;
        const first = panel.firstStep, total = panel.steps.length - first;
        tutorialStatus(24, total);
        compare(panel.current.target, "chart.kVector.0", "Lesson 5.2 step 24 reads the ranked vectors");
        verify(!panel.current.check, "The reading step does not itself ask for an action");
        compare(panel.steps[first + 24].check, "shown:magnetic.toolbar", "The following authored step asks for symmetry analysis");
        const analyse = "chart.kVectorPopup.analyse";
        tryVerify(() => requiredStepItems(analyse).length === 1, 5000, "The real ranked-vectors popup exposes Analyse at step 24");
        compare(requiredStepItems("magnetic.toolbar").length, 0, "Symmetry analysis is closed before the actual click");
        press(requiredStepItems(analyse)[0], "Click Analyse on the ranked vectors", false, false);
        tryVerify(() => requiredStepItems("magnetic.toolbar").length === 1, 5000, "Analyse opens the real magnetic symmetry dialog");
        tutorialStatus(26, total);
        compare(panel.current.target, "magnetic.node.15.card", "The lesson reads the candidate groups after Analyse");
    }
    Component {
        id: coveringDialog
        // Every dialog of the app is one of these, and it tells the tutorial that it is open.
        AppDialog {
            objectName: "test.unexpectedDialog"
            title: "Another window"
            standardButtons: Dialog.Close
            modal: true
            width: 270
            height: 170
        }
    }
    function test_unexpected_dialog_hides_only_the_card_until_closed() {
        OnboardingProbe.startClock();
        beating = true;
        const action = createTemporaryObject(readAheadAction, app.contentItem);
        verify(action && action.visible, "The tutorial's real target is available before another window opens");
        panel.begin({id: "fixture-covered-card", title: "Covered control", steps: [
            {page: "home", target: action.objectName, text: "Read about the control."},
            {page: "home", target: "", text: "Keep reading."}
        ]}, false);
        const status = tutorialStatus(1, 2);
        const cardOpacity = () => panel.visible ? panel.opacity * panel.contentItem.opacity * panel.background.opacity : 0;
        function waitForCard(shown) {
            tryVerify(() => {
                OnboardingProbe.advanceClock(16);
                app.update();
                verify(waitForRendering(app.contentItem), "The covering window and card are observed in the drawn scene");
                compare(status.text, "Step 1 of 2", "The visible status strip retains the tutorial's step while the card is covered");
                verify(Ui.rendered(status), "The status strip stays on screen while the tutorial card is hidden");
                return shown ? cardOpacity() > 0.99 : cardOpacity() < 0.001;
            }, cardLimit, shown ? "The card is fully drawn when its control is uncovered" : "A window covering the control makes the tutorial card disappear");
        }
        waitForCard(true);
        const overlay = app.contentItem.Overlay.overlay;
        verify(overlay !== null, "The covering window belongs to the actual application's overlay");
        const at = action.mapToItem(overlay, action.width / 2, action.height / 2);
        const dialog = createTemporaryObject(coveringDialog, overlay);
        verify(dialog !== null, "An unrelated modal dialog can open while the tutorial is running");
        dialog.x = at.x - dialog.width / 2;
        dialog.y = at.y - dialog.height / 2;
        dialog.open();
        tryVerify(() => {
            OnboardingProbe.advanceClock(16);
            return dialog.opened;
        }, 5000, "The unrelated window is open over the step's control");
        const point = action.mapToItem(dialog.contentItem, action.width / 2, action.height / 2);
        verify(dialog.contentItem.contains(point), "The unrelated window actually covers the step's control");
        waitForCard(false);
        press(dialog.standardButton(Dialog.Close), "Close the unrelated window", false, false);
        tryVerify(() => {
            OnboardingProbe.advanceClock(16);
            return !dialog.visible;
        }, 5000, "The closing action removes the window that covered the control");
        waitForCard(true);
    }
    function transitionCard(step) {
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            app.update();
            return panel.opened && panel.shownStep === step && !panel.settling && panel.opacity > 0.99;
        }, cardLimit, "The requested card is fully drawn at step index " + step);
        transitionFrame();
    }
    function transitionLesson(steps, lesson = null, temporary = false) {
        OnboardingProbe.startClock();
        beating = true;
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            return !panel.visible && panel.tutorial === null;
        }, 3000, "The previous tutorial has fully closed before the next case");
        panel.begin(Object.assign({id: "fixture-card-transition", title: "Card transition"},
            lesson || {}, {steps}), temporary);
        transitionCard(panel.firstStep);
    }
    function transitionFrame() {
        OnboardingProbe.advanceClock(16);
        app.update();
        verify(waitForRendering(app.contentItem), "The transition observation samples a drawn frame");
    }
    function clickTransitionControl(root, name) {
        const button = one(root, name);
        const point = Ui.clickPoint(button);
        if (!button.clickable || !point)
            return false;
        mouseClick(button, point.x, point.y, Qt.LeftButton, Qt.NoModifier, 0);
        return true;
    }
    function test_keep_waits_until_its_own_warning_is_visible() {
        const lesson = scripts().find(entry => entry.id === "lesson-1.1");
        verify(lesson && lesson.completion.includes("keep"), "Lesson 1.1 offers Keep on its last authored card");
        verify(Session.createProject("unsaved-work", ""), "Open the project the lesson will set aside");
        const original = Session.project;
        tryVerify(() => original.readyForEdit(), 5000, "The user's own project is ready for an edit");
        original.description = "Unsaved before the tutorial";
        verify(Session.createProjectAside("tutorial-copy", ""), "Start a separate tutorial project: " + Session.lastError);
        transitionLesson(lesson.steps.slice(-2), lesson, true);
        compare(one(panel, "tutorial.title").text, "Check the restored preference",
            "The previous authored card is still on screen when the learner presses Next");
        const outgoing = panel.shownStep;
        verify(clickTransitionControl(panel, "tutorial.next"), "Press Next on the real outgoing card");
        verify(panel.shownStep === outgoing && panel.opacity > 0,
            "The test attempts Keep while the prior card is still drawn");
        const keep = Array.from(Probe.objectsNamed(panel, "tutorial.keep"))[0];
        if (keep && keep.clickable && Ui.exposed(keep))
            clickTransitionControl(panel, "tutorial.keep");
        verify(Session.hasProjectSetAside, "Keep cannot discard the user's project before its own warning is shown");
        transitionCard(outgoing + 1);
        verify(one(panel, "tutorial.keep").clickable, "The readable ending offers its own Keep action");
        clickTransitionControl(app, "statusBar.tutorial.stop");
        tryVerify(() => !panel.opened, 3000, "Stop closes the tutorial at its ending");
        compare(Session.project, original, "Stopping restores the exact set-aside project");
        compare(Session.project.description, "Unsaved before the tutorial",
            "Stopping preserves the original project's unsaved edit");
    }
    function test_transition_navigation_keeps_the_seen_step_data() {
        return ["card-next", "card-back", "strip-next", "strip-back", "right", "left",
            "strip-stop", "card-stop", "escape"]
            .map(tag => ({tag}));
    }
    function test_transition_navigation_keeps_the_seen_step(data) {
        transitionLesson([0, 1, 2].map(n => ({page: "home", target: "home.start",
            title: "Card " + n, text: "Read this card."})));
        const from = panel.shownStep;
        verify(clickTransitionControl(panel, "tutorial.next"), "Press Next on the first card before the second input");
        verify(panel.shownStep === from && panel.opacity > 0,
            "The second input arrives while the first card is still visible");
        const status = one(app, "statusBar.tutorial.progress");
        compare(status.text, "Step 1 of 3", "The strip continues to name the outgoing card during fade-out");
        if (data.tag === "right" || data.tag === "left")
            keyClick(data.tag === "right" ? Qt.Key_Right : Qt.Key_Left, Qt.NoModifier, 0);
        else if (data.tag === "escape")
            keyClick(Qt.Key_Escape, Qt.NoModifier, 0);
        else {
            const [where, action] = data.tag.split("-");
            clickTransitionControl(where === "card" ? panel : app,
                (where === "card" ? "tutorial." : "statusBar.tutorial.") + action);
        }
        if (data.tag.endsWith("-stop") || data.tag === "escape") {
            tryVerify(() => !panel.opened, 3000, "Stop remains available while the outgoing card fades");
            return;
        }
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            app.update();
            return status.text === "Step 2 of 3";
        }, 5000, "An input addressed to the outgoing first card cannot skip or go back from the middle card");
        compare(status.text, "Step 2 of 3",
            "Input on the outgoing first card cannot skip the middle card or go back from it");
    }
    Component {
        id: lateTransitionChoice
        ComboBox {
            objectName: "test.lateChoice"
            x: 70
            y: 145
            model: ["Editable", "Everything"]
            currentIndex: 1
        }
    }
    function test_a_late_choice_is_not_a_learner_action() {
        verify(!Ui.find(app.contentItem, "test.lateChoice"), "There is no choice control when the step starts");
        transitionLesson([
            {page: "home", target: "home.about", text: "Read first."},
            {page: "home", target: "test.lateChoice", check: "pick:test.lateChoice=Everything",
                text: "Choose Everything."},
            {page: "home", target: "home.about", text: "Read the result."}
        ]);
        const from = panel.shownStep;
        const choice = createTemporaryObject(lateTransitionChoice, app.contentItem);
        verify(choice && Ui.rendered(choice) && choice.currentText === "Everything",
            "The delayed selector appears with an already-selected value before any user input");
        tryVerify(() => panel.locate(choice.objectName, false) === choice, 1500,
            "The actual tutorial resolves the newly created choice control");
        const tick = clockTicks;
        OnboardingProbe.stopClock();
        sentinel.start();
        tryVerify(() => {
            verify(panel.shownStep === from && panel.step === from,
                "Late setup cannot count as a newly made choice");
            return clockTicks >= tick + 8;
        }, 4500, "Several tutorial observation cycles see the delayed choice");
        sentinel.stop();
    }
    function test_about_opened_immediately_after_next_hides_the_card() {
        const action = createTemporaryObject(lateTransitionChoice, app.contentItem);
        verify(action && Ui.rendered(action) && action.currentText === "Everything",
            "The first step can change an actual choice under the unrelated dialog");
        transitionLesson([
            {page: "home", target: action.objectName, check: "pick:test.lateChoice=Editable",
                text: "Choose Editable."},
            {page: "home", target: action.objectName, check: "pick:test.lateChoice=Everything",
                text: "Choose Everything again."}
        ]);
        const from = panel.shownStep;
        const about = findChild(app, "about");
        verify(about && !about.visible, "The real About window starts closed");
        verify(clickTransitionControl(panel, "tutorial.next"), "Press Next immediately before the unrelated dialog");
        compare(action.currentText, "Editable", "Next itself completed the preceding choice action");
        about.open();
        const at = action.mapToItem(app.contentItem.Overlay.overlay, action.width / 2, action.height / 2);
        about.x = at.x - about.width / 2;
        about.y = at.y - about.height / 2;
        tryVerify(() => {
            OnboardingProbe.advanceClock(60);
            app.update();
            return about.visible;
        }, 2000, "The unrelated About window is open");
        const point = action.mapToItem(about.contentItem, action.width / 2, action.height / 2);
        verify(about.contentItem.contains(point), "About is physically over the next card's target");
        tryVerify(() => {
            transitionFrame();
            return panel.shownStep === from + 1 && !panel.settling && !panel.fadingIn &&
                panel.opacity < 0.001;
        }, cardLimit, "An unrelated About dialog opened immediately after Next hides the card");
        about.close();
        transitionCard(from + 1);
    }
    function test_a_fit_started_before_the_reading_card_does_not_pass_it() {
        const lesson = scripts().find(entry => entry.id === "lesson-3.15");
        const offset = lesson.steps.findIndex(step => step.title === "Fit the standard alone");
        verify(offset >= 0, "Lesson 3.15 puts the reading card after the Single experiment choice");
        verify(Examples.fixture(Session, "pd-xray-cwl_ceo2-round-robin"),
            "The calibration starts from the measured ceria example");
        const project = Session.project;
        project.analysis.fittingMode = "single";
        const showResults = Preferences.showFitResults;
        Preferences.showFitResults = false;
        const steps = lesson.steps.slice(offset, offset + 4);
        compare(steps[2].check, "fit-done", "The following authored card needs its own completed fit");
        transitionLesson(steps, lesson);
        tryVerify(() => project.readyForEdit() && project.fit.available, 5000,
            "The measured ceria standard is ready for its real fit");
        const from = panel.shownStep;
        const previous = requiredFitStarts;
        project.fit.start();
        verify(project.fit.running && requiredFitStarts === previous + 1,
            "The fit really starts while the earlier card is current");
        panel.forward();
        tryVerify(() => {
            OnboardingProbe.advanceClock(60);
            OnboardingProbe.incubate(app);
            return !project.fit.running && project.fit.outcome !== "";
        }, 20000, "The earlier fit has an observed result");
        const stayedOnReading = () => {
            OnboardingProbe.advanceClock(60);
            OnboardingProbe.incubate(app);
            app.update();
            verify(panel.shownStep <= from + 1 && panel.step <= from + 1,
                "The earlier run's completion cannot fulfil the next card's Fit instruction");
            return panel.shownStep === from + 1;
        };
        try {
            tryVerify(stayedOnReading, 8000, "The reading instruction is drawn after the earlier result");
            const tick = clockTicks;
            OnboardingProbe.stopClock();
            sentinel.start();
            tryVerify(() => {
                verify(panel.shownStep === from + 1 && panel.step === from + 1,
                    "The running tutorial cannot credit the earlier fit to the later card");
                return clockTicks >= tick + 8;
            }, 4500,
                "The reading instruction stays current while the tutorial observes the earlier result");
        } finally {
            sentinel.stop();
            Preferences.showFitResults = showResults;
        }
    }
    Component {
        id: transitionToolbar
        ToolbarLines {
            x: 60
            y: 120
            width: 65
            ChartToolButton { objectName: "test.transition.name"; fontIcon: "font" }
            ChartToolButton { objectName: "test.transition.layout"; fontIcon: "th" }
            ChartToolButton { objectName: "test.transition.export"; fontIcon: "camera" }
        }
    }
    Component {
        id: transitionEntry
        EntryRow {
            id: row
            width: 170
            height: 36
            x: 80
            y: 170
            index: 0
            entries: null
            waiting: false
            refused: false
            property int departures: 0
            function leave() {
                ++departures;
                draft.focus = false;
            }
            fields: [draft]
            TextCell {
                id: draft
                objectName: "test.transition.draft"
                width: 160
                entryRow: row
                value: "draft"
            }
        }
    }
    function test_outgoing_context_survives_every_visible_fade_frame_data() {
        return ["arrow", "toolbar", "menu", "entry", "experiment"].map(tag => ({tag}));
    }
    function test_outgoing_context_survives_every_visible_fade_frame(data) {
        const first = {page: "home", target: "home.about", text: "Read this control."};
        const second = {page: "home", target: "home.start", text: "Read the next control."};
        let measure, prepare = () => {};
        if (data.tag === "toolbar") {
            const bar = createTemporaryObject(transitionToolbar, app.contentItem);
            verify(bar !== null, "A real narrow chart toolbar is available");
            if ("sharesSelectorRow" in bar)
                bar.sharesSelectorRow = false;
            tryVerify(() => bar.overflow.length > 0, 2000, "The narrow toolbar really overflows");
            first.target = bar.overflow[0].objectName;
            measure = () => objects(bar).some(item => item.objectName.endsWith(".more.popup") && item.opened);
        } else if (data.tag === "menu") {
            verify(Examples.fixture(Session, "pd-neut-cwl_lbco-hrpt"), "Open a measured project for the real Free menu");
            Object.assign(first, {page: "analysis", tab: "basic", target: "parameters.freeHeader"});
            second.page = "analysis";
            let menu;
            prepare = () => {
                const header = panel.locate(first.target);
                verify(header && header.menu, "The actual Free column provides its menu");
                menu = header.menu;
                menu.open();
                tryVerify(() => {
                    OnboardingProbe.advanceClock(60);
                    return menu.opened;
                }, 2000, "The actual Free menu is open on the outgoing step");
            };
            measure = () => menu.opened;
        } else if (data.tag === "entry") {
            const row = createTemporaryObject(transitionEntry, app.contentItem);
            verify(row !== null, "The outgoing card has a real EntryRow and TextCell");
            first.target = row.fields[0].objectName;
            prepare = () => {
                row.fields[0].forceActiveFocus();
                verify(row.fields[0].activeFocus, "The draft cell owns focus before the step changes");
            };
            measure = () => row.departures === 0;
        } else if (data.tag === "experiment") {
            verify(Examples.fixture(Session, "pd-xray-cwl_ceo2-round-robin"),
                "Open the calibration project with two actual experiments");
            const project = Session.project;
            compare(project.experiments.count, 2, "The calibration fixture has a standard and a sample");
            const original = project.experiments.text(0, "name");
            const next = project.experiments.text(1, "name");
            const fit = name => ({page: "analysis", target: "statusBar.fit.button", check: "fit-done",
                expectFree: ["experiments[" + name + "].scale"], text: "Run the indicated fit."});
            transitionLesson([fit(original), second, fit(next)]);
            const from = panel.shownStep;
            compare(project.currentExperiment.name, original, "The outgoing fit points at the standard");
            // Navigate back into the fixture's result boundary without starting a fit.
            panel.step = from + 1;
            panel.show();
            compare(panel.shownStep, from, "The earlier card is still displayed as the next stage is prepared");
            verify(panel.opacity > 0, "The earlier card still has visible ink");
            compare(project.currentExperiment.name, original,
                "The next fit stage cannot select the sample before the old card has faded");
            transitionCard(from + 1);
            compare(project.currentExperiment.name, next, "The sample is selected once the next stage is visible");
            return;
        } else {
            measure = () => Ui.rendered(one(panel, "tutorial.pointer"));
        }
        transitionLesson([first, second]);
        prepare();
        tryVerify(measure, 2000, "The actual outgoing " + data.tag + " is present before Next");
        const from = panel.shownStep;
        panel.forward();
        for (let frame = 0; frame < 20 && panel.shownStep === from && panel.opacity > 0.001; ++frame) {
            verify(measure(), "The outgoing " + data.tag + " is preserved in every still-visible fade frame");
            transitionFrame();
        }
        transitionCard(from + 1);
    }
    function test_required_tutorial_replays_to_its_last_step(data) {
        start(data.tutorial);
        if (data.tutorial === "lesson-3.16") {
            const caseId = JSON.parse(OnboardingProbe.sourceText("tests/fixtures/tutorial_cases/app-tutorials.json")).placementCases[data.tutorial];
            verify(caseId, "The independent roster declares the project for the real lesson replay");
            const saved = Preferences.experimentReflectionSizes;
            try {
                Preferences.experimentReflectionSizes = false;
                const steps = scripts().find(entry => entry.id === data.tutorial).steps;
                followAuthoredSidebar(data,
                    (step, item, authored, index) => inspectLamnStep(caseId, step, item, authored, authoredTab(steps, index)));
                compare(requiredFitStarts, 3, "The completed lesson starts each of its three fits");
                compare(panel.steps[panel.step].target, "reflections.list", "The lesson finishes at the fitted project's reflection table");
            } finally {
                Preferences.experimentReflectionSizes = saved;
            }
        } else {
            followAuthoredSidebar(data, (step, item, authored, index) => measureWalkedField(data.tutorial, step, item, index));
        }
        compare(panel.step, panel.steps.length - 1, "Every required tutorial reaches its actual last written step");
        verify(panel.atEnd, "The real tutorial controller exposes its completion choices");
        if (data.tutorial === "lesson-2.1") {
            const project = Session.project, experiment = project.currentExperiment;
            tryVerify(() => !project.calculating, 15000, "The manually constructed simulation finishes calculating before its state is observed");
            const pattern = Probe.rows(experiment.pattern);
            console.info("TUTORIAL_SIMULATION_MODEL " + JSON.stringify({id: data.tutorial,
                structure: project.currentStructure.text.text,
                measured: pattern.filter(row => Number.isFinite(row.intensityMeas)).length,
                links: Probe.rows(experiment.linkedStructures).map(row => row.structureId),
                positiveCalculated: pattern.some(row => Number.isFinite(row.intensityCalc) && row.intensityCalc > 0)}));
        }
        console.info("TUTORIAL_REPLAY_END " + JSON.stringify({id: data.tutorial, steps: panel.steps.length - panel.firstStep, atEnd: panel.atEnd}));
    }
    function prepareAsyncResult(kind, step) {
        const page = workflowPages[step.page];
        AppState.open(page);
        let dialog;
        tryVerify(() => {
            OnboardingProbe.advanceClock(150);
            OnboardingProbe.incubate(app);
            const current = Ui.page(app);
            dialog = current?.item && findChild(current.item, "onlineLoad");
            return app.appBarCentralTabs.currentIndex === page && dialog && Session.project.readyForEdit();
        }, 5000, "The selected page owns a ready database chooser for the short walk");
        const experiment = kind === "data" ? Session.project.currentExperiment : null;
        dialog.openFor(kind, experiment);
        dialog.search.sourceId = "easydiffraction";
        compare(dialog.search.sourceName, "EasyDiffraction Database", "The production chooser uses the authored source");
        const [, id] = /^web-row:[^:]+:([^=]+)=.+$/.exec(step.check);
        dialog.values = {id};
        dialog.runSearch();
        tryVerify(() => {
            OnboardingProbe.advanceClock(150);
            return dialog.opened && !dialog.search.busy && dialog.search.results.count === 1;
        }, 10000, "The production chooser finds exactly one result without opening it");
    }
    function test_required_async_next_waits_for_the_real_state_data() {
        return walkRows("test_required_async_next_waits_for_the_real_state", [
            {tag: "example", operation: "example", tutorial: "lesson-1.1"},
            {tag: "structure", operation: "structure", tutorial: "lesson-3.2"},
            {tag: "data", operation: "data", tutorial: "lesson-3.1"},
            {tag: "fit", operation: "fit", tutorial: "lesson-3.3"}
        ]);
    }
    function test_required_async_next_waits_for_the_real_state(data) {
        const entry = scripts().find(tutorial => tutorial.id === data.tutorial);
        const prefix = data.operation === "example" ? "example:" : "web-row:" + data.operation + ":";
        const steps = entry.steps;
        const index = steps.findIndex(step => data.operation === "fit" ? requiredFitStep(step) : (step.check || "").startsWith(prefix));
        verify(index >= 0 && index + 1 < steps.length, "The numbered lesson teaches its asynchronous action before the final card");
        // The separate whole-lesson replays still check every preceding card.
        // Seed the state immediately before the action without satisfying its predicate.
        let from = 0;
        if (data.operation === "example") {
            start(data.tutorial);
        } else {
            OnboardingProbe.startClock();
            if (data.operation === "structure") {
                verify(Session.createProject("lbco_hrpt", "", String(SettingsProof.emptyDirectory())),
                    "Structure import starts from a fresh project without the requested structure");
                from = index;
            } else if (data.operation === "data") {
                verify(Examples.fixture(Session, "pd-neut-cwl_lbco_simulation"), "Data import starts from the lesson's simulation");
                const project = Session.project;
                verify(project.createExperiment(), "The data action has a fresh experiment to receive observations");
                project.selectExperimentGroup(1);
                project.currentExperiment.name = "hrpt_measured";
                verify(project.currentExperiment.calculationOnly, "The second experiment has no measurements before Next");
                from = index - 1;
                verify((steps[from].check || "").startsWith("load-options:data:"),
                    "The data row still starts one real step before the measured-data options");
            } else {
                verify(Examples.fixture(Session, "pd-neut-cwl_lbco-hrpt"), "Fit starts from the lesson's measured example");
                const project = Session.project;
                tryVerify(() => project.readyForEdit(), 5000, "The measured fixture finishes preparing before free flags are set");
                const parameters = Probe.rows(project.parameters), freed = steps.slice(0, index)
                    .filter(step => (step.check || "").startsWith("tick:")).map(step => step.check.slice(5));
                const selected = parameters.filter(row => freed.some(path => requiredPathEnds(row.path, path))).map(row => row.parameter);
                compare(selected.length, freed.length, "The fit fixture resolves every parameter the lesson has freed");
                verify(project.setParametersFree(parameters.filter(row => row.parameter.free).map(row => row.parameter), false),
                    "The fit fixture starts from the lesson's all-fixed baseline");
                verify(project.setParametersFree(selected, true), "The recorded free choices define the next real fit");
                from = index;
            }
            verify(from >= 0 && from <= index, "The short walk starts at its declared action boundary");
            if (data.operation === "structure" || data.operation === "data")
                prepareAsyncResult(data.operation, steps[index]);
            beginWalkAt(data.tutorial, from);
        }
        if (data.operation !== "fit")
            verify(!requiredAsyncState(steps[index].check), "The declared file or example is absent before the actual Next");
        walkRequiredTutorial(data, index, null, from);
        compare(panel.step - panel.firstStep, index + 1, "The async prefix reaches the following instruction through actual Next");
    }
    function test_required_replay_keeps_receipts_after_many_messages() {
        for (let index = 0; index < 2001; ++index)
            console.info("TUTORIAL_LOG_CONTINUITY " + index);
        console.info("TUTORIAL_LOG_CONTINUITY_END");
    }
    function test_required_symbolic_parameter_target_is_a_real_named_cell() {
        verify(Examples.fixture(Session, "pd-neut-cwl_lbco_simulation"), "Semantic target controls use independent saved LBCO parameters");
        AppState.open(AppState.Page.Analysis);
        finishPages();
        Ui.expandGroup(test, Probe, app, "group.parameters");
        const table = liveTarget("parameters.list"), rows = Probe.rows(table.sourceModel);
        const index = rows.findIndex(row => requiredPathEnds(row.path, "cell.length_a"));
        verify(index >= 0, "The semantic target control has the independently named cell parameter");
        table.positionViewAtIndex(index, ListView.Contain);
        verify(waitForPolish(table), "The semantic target control renders the actual parameter row");
        const spec = "parameters.name@cell.length_a", found = requiredTargetItems(spec);
        compare(found.length, 1, "A declared cell@path target resolves one real rendered parameter cell");
        compare(discoverStepControl({target: spec}).item, found[0], "The earlier field-census gate uses the same declared semantic contract");
        compare(requiredTargetItems("parameters.name@cell.no_such_parameter").length, 0, "A missing parameter suffix cannot satisfy the semantic target gate");
        compare(requiredTargetItems("missing.name@cell.length_a").length, 0, "A missing semantic cell kind cannot satisfy the target gate");
        const original = found[0].objectName;
        try {
            found[0].objectName = original + ".renamed";
            compare(requiredTargetItems(spec).length, 0, "Renaming the real cell makes its semantic target fail");
        } finally {
            found[0].objectName = original;
        }
    }
    function test_required_target_census_refuses_missing_and_renamed_elements() {
        start("interface");
        finishPages();
        const current = panel.steps[panel.step].target;
        const targets = Render.descendants(Ui.windowRoot(app));
        verify(targets.some(item => item.objectName === current && Ui.rendered(item)), "The control census first reaches a real tutorial target");
        for (const spelling of [current + ".renamed", "missing.tutorial.element"])
            compare(targets.filter(item => item.objectName === spelling && Ui.rendered(item)).length, 0, "A missing or renamed element cannot satisfy the current-target gate");
    }
    function test_task_filters_have_five_equal_selectors_and_square_reset_data() {
        return [
            {
                tag: "examples",
                list: "examples"
            },
            {
                tag: "tutorials",
                list: "tutorials"
            }
        ];
    }
    function test_task_filters_have_five_equal_selectors_and_square_reset(data) {
        let root;
        if (data.list === "examples") {
            AppState.open(AppState.Page.Project);
            finishPages();
            Ui.expandGroup(test, Probe, app, "group.examples");
            root = Ui.control(Probe, app, "group.examples");
        } else {
            AppState.open(AppState.Page.Home);
            finishPages();
            let home;
            tryVerify(() => {
                home = Probe.objectsWithProperty(app, "text").find(item => item.text === "Tutorials" && Ui.rendered(item) && typeof item.clicked === "function");
                return home !== undefined;
            }, 2000, "The tutorial filters are reached through Home");
            press(home, "Tutorial filters");
            tryCompare(chooser, "opened", true, 2000, "The chooser is open before its layout is measured");
            root = chooser;
        }
        // Lessons name no fit method, so only Examples has that filter (ADR-0031).
        const facets = ["purpose", ...(data.list === "examples" ? ["calculation"] : []), "fittingMode", "sampleForm", "probe", "beamMode"];
        const named = objects(root).filter(item => item.objectName.startsWith(data.list + ".filter.") && Ui.rendered(item));
        compare(named.length, facets.length, "Examples shows six selectors and Tutorials five");
        const selectors = facets.map(facet => {
            const found = named.filter(item => item.objectName === data.list + ".filter." + facet);
            compare(found.length, 1, "Every declared facet has one current visible selector: " + facet);
            return found[0];
        });
        const search = one(root, data.list + ".search"), reset = one(root, data.list + ".clearFilters");
        for (const item of selectors.concat([search, reset]))
            verify(Math.abs(item.height - selectors[0].height) <= 1, "Every shared filter control has the same height");
        for (const selector of selectors)
            verify(Math.abs(selector.width - selectors[0].width) <= 1, "The selectors have equal widths");
        verify(Math.abs(reset.width - reset.height) <= 1, "Reset is a square at the common control height");
        const rectangles = selectors.map(item => Geometry.rect(item, app.contentItem));
        const searchAt = Geometry.rect(search, app.contentItem), resetAt = Geometry.rect(reset, app.contentItem);
        // After an even number of selectors the search has the last line to itself.
        const line = Geometry.rect(selectors[1], app.contentItem), slot = facets.length % 2 ? line.width : line.x + line.width - rectangles[0].x;
        verify(Math.abs(resetAt.x + resetAt.width - searchAt.x - slot) <= 1, "Search and reset together fill the place the selectors leave");
        rectangles.push(searchAt);
        for (let index = 0; index < rectangles.length; ++index) {
            verify(Math.abs(rectangles[index].x - rectangles[index % 2].x) <= 1, "The filter has two aligned columns");
            verify(Math.abs(rectangles[index].y - rectangles[index - index % 2].y) <= 1, "Each pair of filter slots lies on the same line");
        }
    }
    Component {
        id: calloutMarkdownReference
        Text { textFormat: Text.MarkdownText; wrapMode: Text.Wrap }
    }
    function calloutRenderingErrors(title, body, reference, step) {
        const problems = [];
        if (/\*\*|`/.test(title.text))
            problems.push("literal title markers");
        if ((step.text.match(/\*\*/g) || []).length % 2 || (step.text.match(/`/g) || []).length % 2)
            problems.push("unpaired body markers");
        reference.font = body.font;
        reference.width = body.width;
        // Qt lays out the first Markdown of a new Text two pixels higher than the same text set again, and a card may
        // show either.
        const sizes = [];
        for (let layout = 0; layout < 2; ++layout) {
            reference.text = "";
            reference.text = step.text;
            sizes.push(Qt.size(reference.contentWidth, reference.contentHeight));
        }
        if (body.textFormat !== Text.MarkdownText && body.textFormat !== Text.RichText)
            problems.push("body renderer does not interpret emphasis");
        if (!sizes.some(size => Math.abs(body.contentWidth - size.width) <= 1 && Math.abs(body.contentHeight - size.height) <= 1))
            problems.push("rendered body differs from independent Qt Markdown emphasis");
        return problems;
    }
    function showCalloutSpecimen(step) {
        // Rendering alone is under test: the scientific walk has separate input-driven gates.
        panel.tutorial = {id: "render-specimen", title: "Rendering", completion: [], steps: [
            {title: step.title, text: step.text, target: "appBar.workflow", page: "home"}
        ]};
        panel.step = 0;
        panel.shownStep = 0;
        if (!panel.opened)
            panel.open();
        panel.anchored = true;
        panel.settling = false;
        OnboardingProbe.startClock();
        settleTour();
        verify(Ui.rendered(one(panel, "tutorial.text")), "The actual callout body is visible before its emphasis is measured");
        verify(waitForPolish(panel.contentItem), "The real callout lays out each authored text before measurement");
    }
    function test_required_callout_manifest_markup_data() {
        return scripts().map(tutorial => ({tag: tutorial.id, tutorial: tutorial}));
    }
    function test_required_callout_manifest_markup(data) {
        const reference = calloutMarkdownReference.createObject(app.contentItem, {visible: false});
        const problems = [];
        try {
            const entries = [{title: data.tutorial.title, text: data.tutorial.description || ""}].concat(data.tutorial.steps);
            for (let index = 0; index < entries.length; ++index) {
                showCalloutSpecimen(entries[index]);
                const errors = calloutRenderingErrors(one(panel, "tutorial.title"), one(panel, "tutorial.text"), reference, entries[index]);
                if (errors.length)
                    problems.push({step: index, errors: errors});
            }
            console.info("TUTORIAL_MARKUP_RESULT " + JSON.stringify({id: data.tutorial.id, checked: entries.length, errors: problems}));
            verify(problems.length === 0, "Every authored tutorial title and callout renders emphasis without literal Markdown markers: " + data.tutorial.id);
        } finally {
            reference.destroy();
        }
    }
    function test_required_callout_emphasis_is_rendered() {
        const step = {title: "A **bold** `title`", text: "Before **bold words** and `code words` after."};
        showCalloutSpecimen(step);
        const reference = calloutMarkdownReference.createObject(app.contentItem, {visible: false});
        try {
            const errors = calloutRenderingErrors(one(panel, "tutorial.title"), one(panel, "tutorial.text"), reference, step);
            console.info("TUTORIAL_MARKUP_RESULT " + JSON.stringify({id: "emphasis", checked: 1, errors: errors}));
            verify(errors.length === 0, "Actual callout emphasis has the independently rendered bold/code metrics and no literal title markers");
        } finally {
            reference.destroy();
        }
    }
    function test_required_callout_rendering_observer_controls() {
        const step = {title: "A bold title", text: "Before **bold words** and `code words` after."};
        showCalloutSpecimen(step);
        const title = one(panel, "tutorial.title"), body = one(panel, "tutorial.text");
        const reference = calloutMarkdownReference.createObject(app.contentItem, {visible: false});
        try {
            // A separate positive specimen qualifies the observer; authored-content tests never set these.
            title.text = step.title;
            body.text = step.text;
            body.textFormat = Text.MarkdownText;
            verify(waitForPolish(body), "The positive emphasis specimen finishes layout");
            compare(calloutRenderingErrors(title, body, reference, step).length, 0, "A real Markdown-rendered callout satisfies the independent reference");
            const emphasisWidth = body.contentWidth;
            body.textFormat = Text.PlainText;
            verify(waitForPolish(body), "The literal-marker escape finishes layout");
            verify(calloutRenderingErrors(title, body, reference, step).length > 0, "A literal-marker renderer is detected");
            body.text = "Before bold words and code words after.";
            verify(waitForPolish(body), "The strip-only escape finishes layout");
            verify(Math.abs(emphasisWidth - body.contentWidth) > 1, "The chosen nontrivial bold/code specimen distinguishes emphasis from stripped plain text");
            verify(calloutRenderingErrors(title, body, reference, step).length > 0, "Removing markers without rendering emphasis is detected");
            body.text = step.text;
            body.textFormat = Text.MarkdownText;
            title.text = "A **raw** `title`";
            verify(calloutRenderingErrors(title, body, reference, step).includes("literal title markers"), "Literal markers in titles cannot escape through a plain heading");
            console.info("TUTORIAL_MARKUP_RESULT " + JSON.stringify({id: "observer-controls", checked: 4, errors: []}));
        } finally {
            reference.destroy();
        }
    }

    function test_required_chooser_reaches_rows_by_scrolling_data() {
        const entries = scripts();
        return [{tag: "first", index: 0}, {tag: "half-row", index: 6}, {tag: "last", index: entries.length - 1}]
            .map(item => ({tag: item.tag, tutorial: entries[item.index].id, index: item.index}));
    }
    function test_required_chooser_reaches_rows_by_scrolling(data) {
        if (data.tag === "first")
            console.info("TUTORIAL_BUNDLED_INPUT " + JSON.stringify(ApplicationInfo.tutorials()));
        start(data.tutorial);
        compare(panel.tutorial.id, data.tutorial, "The actual row click starts exactly the requested tutorial");
        if (data.index >= 6)
            verify(lastTutorialRowScroll !== null && lastTutorialRowScroll.wheels > 0 && lastTutorialRowScroll.before !== lastTutorialRowScroll.after,
                "Rows below the six-and-a-half-row viewport are reached through actual wheel input");
        console.info("TUTORIAL_ROW_SCROLL " + JSON.stringify({tag: data.tag, id: data.tutorial, scroll: lastTutorialRowScroll}));
    }

    function test_next_opens_and_accepts_the_lesson_constraint_once() {
        const tutorial = "lesson-3.5";
        const folder = SettingsProof.copyProject(Probe.repoUrl("docs/user/cli/pd-neut-cwl_lbco-hrpt/project"));
        verify(Session.openProject(folder), "The LBCO example opens with the two taught aliases");
        const constraints = Session.project.analysis.constraints;
        const row = prepareConstraintDraft({check: "constraint:biso_Ba:biso_Ba = biso_La"});
        OnboardingProbe.startClock();
        const steps = beginWalkAt(tutorial, 28);
        compare(panel.current.target, "constraint.expression.0", "Lesson 3.5 waits on the equation before the confirmation");
        compare(constraints.askingRow(), -1, "The equation has not opened a question");
        verify(!Session.project.analysis.text.text.includes("_constraint.id"), "The waiting row has not added a constraint");

        next(30, steps.length);
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            return constraints.askingRow() === row && requiredTargetItems("entry.question.ok").length === 1;
        }, 3000, "Next alone opens the constraint question on lesson 3.5 step 30");
        verify(!Session.project.analysis.text.text.includes("_constraint.id"), "The question still waits for acceptance");

        next(31, steps.length);
        const saved = () => Session.project.analysis.text.text;
        tryVerify(() => /^biso_Ba "biso_Ba = biso_La"$/m.test(saved()), 3000, "The next click applies the taught constraint");
        compare((saved().match(/^biso_Ba "biso_Ba = biso_La"$/gm) || []).length, 1, "The project records exactly one copy of the taught constraint");
        compare(constraints.count, 1, "The learner has exactly one constraint row");
        compare(constraints.askingRow(), -1, "Acceptance closes the constraint question");
    }

    function beginMagneticListStep() {
        app.width = 1024;
        app.height = 700;
        const folder = SettingsProof.copyProject(Probe.repoUrl("docs/user/cli/pd-neut-cwl_cosio-d20/project"));
        verify(Session.openProject(folder), "The Co₂SiO₄ example opens with its nuclear structure");
        AppState.open(AppState.Page.Structure);
        finishPages();
        OnboardingProbe.startClock();
        const tools = one(Ui.page(app), "sideBar.tab.tools");
        if (!tools.checked)
            press(tools, "Open the Structure Tools tab");
        openCensusGroup("group.magnetic_analysis");
        press(liveTarget("spaceGroup.magneticAnalysis"), "Open Co₂SiO₄ magnetic analysis");
        let listButton = null;
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            listButton = requiredTargetItems("magnetic.listView")[0];
            return listButton !== undefined && listButton.enabled;
        }, 3000, "The magnetic graph is ready to switch to its list");
        const steps = beginWalkAt("lesson-5.3", 24);
        compare(panel.current.target, "magnetic.listView", "Lesson 5.3 starts this transition on the list button");
        return steps.length;
    }

    function test_next_reveals_the_named_magnetic_row_before_the_card_settles() {
        const total = beginMagneticListStep();
        let visibleAtPublication = false;
        const observe = () => {
            if (panel.shownStep !== panel.firstStep + 25)
                return;
            const table = requiredTargetItems("magnetic.list")[0];
            verify(table && table.count === 8 && table.contentHeight > table.height, "The narrow window shows a scrollable eight-row table");
            const row = table.itemAtIndex(7);
            if (!row || !Ui.rendered(row) || table.contentY <= table.originY)
                return;
            const rect = row.mapToItem(table, 0, 0, row.width, row.height);
            visibleAtPublication = rect.y >= -1 && rect.y + rect.height <= table.height + 1;
        };
        panel.shownStepChanged.connect(observe);
        try {
            next(26, total);
        } finally {
            panel.shownStepChanged.disconnect(observe);
        }
        compare(panel.current.target, "magnetic.listRow.7", "Lesson 5.3 names the eighth magnetic subgroup");
        verify(visibleAtPublication, "The entire eighth row is already within the viewport when the card is published");
    }

    function test_a_settled_card_leaves_the_magnetic_table_where_the_user_scrolls() {
        const total = beginMagneticListStep();
        next(26, total);
        settleCard();
        const table = requiredTargetItems("magnetic.list")[0];
        verify(table && table.contentY > table.originY, "At the settled card the magnetic table is scrolled down to row eight");
        {
            const row = table.itemAtIndex(7);
            verify(row && Ui.rendered(row), "The eighth row is exposed before the learner scrolls away");
            const point = Ui.clickPoint(row);
            verify(point !== null, "The eighth row receives a real wheel event");
            mouseWheel(row, point.x, point.y, 0, 1200, Qt.NoButton, Qt.NoModifier, 0);
        }
        const atTop = () => Math.abs(table.contentY - table.originY) <= 1;
        tryVerify(() => {
            OnboardingProbe.advanceClock(16);
            OnboardingProbe.incubate(app);
            return atTop() && table.itemAtIndex(7) === null;
        }, 2000, "The learner can scroll to the first rows and the offscreen eighth row is released");

        clockTicks = 0;
        sentinel.start();
        try {
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return clockTicks >= 10;
            }, 2000, "The live settled card sees a full second of timer ticks after the row is released");
            verify(atTop() && table.itemAtIndex(7) === null, "The settled card leaves the learner at the top after its timer runs");
            compare(panel.shownStep - panel.firstStep + 1, 26, "Scrolling leaves the same tutorial card open");
        } finally {
            sentinel.stop();
        }
    }

    function test_next_advances_after_each_stated_state_data() {
        return ["interface"].map(id => ({
                    tag: id,
                    tutorial: id
                }));
    }
    function test_next_advances_after_each_stated_state(data) {
        if (data.tutorial === "interface") {
            verify(Session.openProject(SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"))), "A populated user project makes every Interface tour state available");
            AppState.open(AppState.Page.Home);
        }
        start(data.tutorial);
        const steps = tourSteps(data.tutorial);
        // The shared walker follows real Next input, including a fit that must finish before the next card.
        walkRequiredTutorial(data, steps.length - 1, () => noStateHint());
        verify(panel.atEnd, "Actual Next input reaches the last card of the tour");
    }

    function calloutAnchor(name, control, pointer = null) {
        // These two tour targets name the whole chart, including its toolbar.
        // Other targets keep their existing distance to the named control.
        const toolbars = {"measCalc.points": "measCalc.toolbar", "correlations.grid": "correlations.toolbar"};
        const toolbar = toolbars[name];
        if (!toolbar)
            return control;

        // The outline fades in with its card, so a picture taken at once can show none of it.
        settleCard();
        const surface = panel.outlineBox;
        verify(Ui.rendered(surface) && surface.opacity > 0, "The whole-chart step has a visible outline: " + name);
        const scene = Ui.windowRoot(app);
        const bounds = Geometry.rect(surface, scene);
        const pane = Geometry.rect(target("mainArea.viewPane"), app.contentItem);
        app.update();
        verify(waitForRendering(scene), "The chart outline is painted before capture: " + name);
        const painted = sceneCapture.grab(test, scene);
        let baseline;
        try {
            hideForPicture(surface);
            app.update();
            verify(waitForRendering(scene), "The same chart is painted without the outline for comparison: " + name);
            baseline = sceneCapture.grab(test, scene);
        } finally {
            hidden.when = false;
        }
        compare(baseline.size, painted.size, "Both outline captures cover the same scene grid");

        // Read a cross-section through each pair of straight edges. Convert
        // from scene coordinates to image indices just once.
        const sx = painted.width / scene.width, sy = painted.height / scene.height;
        const left = Math.max(0, Math.floor(bounds.left * sx)), right = Math.min(painted.width, Math.ceil(bounds.right * sx));
        const top = Math.max(0, Math.floor(bounds.top * sy)), bottom = Math.min(painted.height, Math.ceil(bounds.bottom * sy));
        const cx = Math.floor((left + right) / 2), cy = Math.floor((top + bottom) / 2);
        const horizontal = outlinePixels(painted, baseline, true, left, right, cy);
        const vertical = outlinePixels(painted, baseline, false, top, bottom, cx);
        verify(horizontal[0] < cx && horizontal[1] >= cx && vertical[0] < cy && vertical[1] >= cy,
            "The rendered chart outline has two painted sides in both directions: " + name);
        const frame = scene.mapToItem(app.contentItem, horizontal[0] / sx, vertical[0] / sy,
            (horizontal[1] - horizontal[0] + 1) / sx, (vertical[1] - vertical[0] + 1) / sy);

        for (const [edge, pixel] of [["left", 1 / sx], ["right", 1 / sx], ["top", 1 / sy], ["bottom", 1 / sy]])
            fuzzyCompare(frame[edge], pane[edge], pixel, "The painted outline meets the visible main-view pane's " + edge + " edge: " + name);
        const card = bodyBox();
        for (const part of [control, Geometry.rect(target(toolbar), app.contentItem)]) {
            verify(frame.left <= part.left + 1 / sx && frame.right >= part.right - 1 / sx &&
                frame.top <= part.top + 1 / sy && frame.bottom >= part.bottom - 1 / sy,
                "The painted outline encloses the named chart and its toolbar: " + JSON.stringify({name, frame, part}));
            compare(Geometry.overlap(card, part), 0, "The chart callout leaves the named chart and its toolbar clear: " + name);
        }
        if (pointer)
            verifyChartTip(pointer, frame, card);
        return frame;
    }
    function verifyChartTip(pointer, frame, card) {
        const tip = pointer.tip, from = Geometry.center(card);
        const horizontal = pointer.horizontal;
        const fromRight = from.x >= frame.right, fromBelow = from.y >= frame.bottom;
        verify(horizontal ? fromRight || from.x <= frame.left : fromBelow || from.y <= frame.top,
            "The painted pointer approaches the chart from the card's side of the frame");
        const facing = horizontal
            ? Qt.rect(fromRight ? frame.right : frame.left, frame.top, 0, frame.height)
            : Qt.rect(frame.left, fromBelow ? frame.bottom : frame.top, frame.width, 0);
        // The painted silhouette can differ by one pixel at either edge.
        verify(Geometry.pointDistance(tip, facing) <= 2, "The painted tip ends at the frame edge facing the card: " +
            JSON.stringify({tip, facing, card}));
    }
    function outlinePixels(painted, baseline, horizontal, start, end, center) {
        let first = end, last = -1;
        for (let at = start; at < end; ++at) {
            const x = horizontal ? at : center, y = horizontal ? center : at;
            if (painted.pixel(x, y) === baseline.pixel(x, y))
                continue;
            first = Math.min(first, at);
            last = at;
        }
        return [first, last];
    }
    TutorialSceneCapture {
        id: sceneCapture
    }
}
