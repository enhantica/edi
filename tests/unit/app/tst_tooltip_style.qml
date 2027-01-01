import "TooltipSettings.js" as TooltipSettings
import "ExampleProjects.js" as FixedExamples
import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import TooltipAcceptance 1.0
import EasyApplication.Gui.Elements as Elements
import EasyApplication.Gui.Components as Components
import EasyApplication.Gui.Globals as Globals
import EasyApplication.Gui.Style as Style
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render

TestCase {
    id: test
    name: "ToolTipStyle"
    when: windowShown
    property var app
    property bool savedAutoCollapse
    property bool savedSidebarAutoCollapse
    property string savedPreference
    Component {
        id: factory
        Main {}
    }
    Component {
        id: windowFactory
        Window {}
    }
    Component {
        id: styled
        Elements.ToolTip {
            text: "Independent style reference"
        }
    }
    Component {
        id: warningStyle
        WarningToolTip {}
    }
    Component {
        id: fontMeasure
        FontMetrics {}
    }
    Component {
        id: lazyLabel
        Components.ListViewLabel {
            width: 16
            height: 24
            text: "An independently authored long table description must render the application's lazy tooltip delegate"
        }
    }
    Component {
        id: anchorFactory
        Item {
            width: 40
            height: 30
            x: 300
            y: 300
        }
    }
    Component {
        id: plain
        ToolTip {
            text: "Qt default counterexample"
            property bool appStyled: true
        }
    }
    function inheritedStyle(tip) {
        if (!(tip instanceof Elements.ToolTip) || !tip.background)
            return false;
        const body = Render.descendants(tip.background);
        return body.some(item => item.rotation === 45 && item.width > 0 && item.height > 0) && body.some(item => item.radius > 0 && item.width > 0 && item.height > 0);
    }
    function objects() {
        return Probe.objectsWithProperty(app, "visible");
    }
    function tips() {
        return SettingsProof.tooltipObjects(app).filter(item => item instanceof T.ToolTip);
    }
    function fast(tip) {
        tip.delay = 0;
        tip.timeout = -1;
        if (typeof tip.enterAnimationDuration === "number")
            tip.enterAnimationDuration = 0;
        if (typeof tip.exitAnimationDuration === "number")
            tip.exitAnimationDuration = 0;
    }
    function click(name) {
        let item;
        tryVerify(() => {
            item = Ui.control(Probe, app, name) || Ui.find(Ui.windowRoot(app), name);
            return item !== null && item.enabled && Ui.clickPoint(item) !== null && !Ui.moving(app.contentItem);
        }, 4000, "The tooltip route exposes its actual settled control: " + name);
        verify(waitForPolish(item), "The tooltip route control finishes its own layout before input");
        const point = Ui.clickPoint(item);
        mouseClick(item, point.x, point.y);
        app.update();
        verify(waitForRendering(app.contentItem), "The tooltip route input reaches an actual rendered frame");
    }
    function init() {
        savedPreference = TooltipSettings.level(Preferences);
        savedAutoCollapse = Globals.Vars.autoCollapseSideBarGroups;
        savedSidebarAutoCollapse = Preferences.autoCollapse;
        Globals.Vars.autoCollapseSideBarGroups = false;
        TooltipSettings.setLevel(Preferences, "All");
    }
    function cleanup() {
        SettingsProof.endAnimationClock();
        if (app) {
            app.close();
            app.destroy();
        }
        app = null;
        Session.closeProject();
        TooltipSettings.setLevel(Preferences, savedPreference);
        Preferences.autoCollapse = savedSidebarAutoCollapse;
        Globals.Vars.autoCollapseSideBarGroups = savedAutoCollapse;
    }
    function test_counterexamples() {
        verify(!isBalanced({
            lines: 2,
            last: "is",
            lastWidth: 10,
            widestWidth: 100
        }), "A short orphan final word fails the balance reference");
        verify(isBalanced({
            lines: 2,
            last: "calibration",
            lastWidth: 25,
            widestWidth: 100
        }), "A long unsplittable final word is not mistaken for a short orphan");
        const good = styled.createObject(test), bad = plain.createObject(test);
        good.parent = test;
        bad.parent = test;
        fast(good);
        fast(bad);
        good.open();
        bad.open();
        tryCompare(good, "opened", true, 2000, "The positive style reference is a real opened tooltip");
        tryCompare(bad, "opened", true, 2000, "The Qt default counterexample is a real opened tooltip");
        verify(inheritedStyle(good), "The app's actual tooltip type and arrow background are accepted");
        verify(!inheritedStyle(bad), "A plain Qt tooltip cannot impersonate the app style with a marker property");
        bad.close();
        good.close();
        bad.destroy();
        good.destroy();
    }
    function textLabel(tip) {
        return Render.descendants(tip.contentItem).find(item => typeof item.lineCount === "number" && item.text === tip.text);
    }
    function widthFacts(tip) {
        const label = textLabel(tip), metrics = fontMeasure.createObject(test, {
            font: tip.font
        });
        verify(label !== undefined, "A rendered tooltip exposes its actual text item for wrapping measurements");
        const scene = tip.contentItem.mapToItem(app.contentItem, 0, 0, tip.contentItem.width, tip.contentItem.height);
        const facts = {
            width: tip.width,
            textWidth: label.width,
            characters: label.width / metrics.averageCharacterWidth,
            lines: label.lineCount,
            wrap: label.wrapMode,
            window: app.width,
            left: scene.x - tip.leftPadding,
            right: scene.x + scene.width + tip.rightPadding
        };
        metrics.destroy();
        return facts;
    }
    function popupRect(tip) {
        return tip.background.mapToItem(app.contentItem, 0, 0, tip.background.width, tip.background.height);
    }
    function sourceRect(source) {
        return source.mapToItem(app.contentItem, 0, 0, source.width, source.height);
    }
    function intersects(a, b) {
        return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
    }
    function placementErrors(tip, source, modal) {
        const popup = popupRect(tip), control = sourceRect(source), issues = [];
        const below = popup.y >= control.y + control.height, above = popup.y + popup.height <= control.y;
        if (intersects(popup, control))
            issues.push("covers its source");
        // Below takes the gap to the control and the margin to the window's edge.
        if (app.height - control.y - control.height >= popup.height + tip.gap + tip.margins) {
            if (!below)
                issues.push("not below despite available room");
        } else if (!above)
            issues.push("does not move above when below has no room");
        if (modal) {
            const choices = Render.descendants(modal.contentItem).filter(item => /^(?:saveAs|open)\.(?:folder|zip|copy)$/.test(item.objectName));
            const others = choices.filter(item => item !== source && item.visible).map(sourceRect);
            const bottom = Math.max(control.y + control.height, ...others.map(rect => rect.y + rect.height));
            if (app.height - bottom >= popup.height + tip.margins * 2 && others.some(rect => intersects(popup, rect)))
                issues.push("covers another dialog choice despite room below the choices");
        }
        return issues;
    }
    function lineFacts(tip) {
        const label = textLabel(tip), lines = SettingsProof.tooltipTextLines(label, label.wrapMode === Text.WordWrap || label.wrapMode === Text.Wrap, label.wrapMode === Text.WrapAnywhere || label.wrapMode === Text.Wrap);
        if (lines.length !== label.lineCount)
            console.log("TOOLTIP_LAYOUT_MISMATCH " + JSON.stringify({
                text: label.text,
                actual: label.lineCount,
                observed: lines,
                width: label.width,
                wrap: label.wrapMode
            }));
        verify(lines.length === label.lineCount, "Public Qt line layout must match the actual rendered tooltip line count before its last line is examined");
        return {
            alignment: label.horizontalAlignment,
            lines: label.lineCount,
            softWrapped: lines.length > label.text.split(/\r\n|[\n\r\u2028\u2029]/).length,
            last: lines.length ? lines[lines.length - 1].text : "",
            lastWidth: lines.length ? lines[lines.length - 1].width : 0,
            widestWidth: Math.max(0, ...lines.map(line => line.width))
        };
    }
    function isBalanced(facts) {
        const words = facts.last.match(/[A-Za-z0-9]+/g) || [];
        // The qualitative record forbids a short orphan word, not a long word
        // such as "calibration". Qualify short words by both length and rendered width.
        return facts.lines <= 1 || words.length !== 1 || words[0].length > 5 || facts.lastWidth >= facts.widestWidth / 3;
    }
    function observeExpandedTooltip(tip, source, fullText, previousHeight, show, clickResult) {
        let lastHeight = -1;
        let settled = false;
        const obstructions = [];
        function frame() {
            if (!tip.visible || !tip.opened || tip.opacity <= 0)
                return;
            const label = textLabel(tip);
            const popup = popupRect(tip), control = sourceRect(source);
            if (!settled) {
                if (!label || !label.visible || label.text !== fullText || label.truncated ||
                        label.lineCount < 2 || popup.height <= previousHeight) {
                    lastHeight = -1;
                    return;
                }
                if (popup.height !== lastHeight) {
                    lastHeight = popup.height;
                    return;
                }
            }
            settled = true;
            if (intersects(popup, control) || popup.y + popup.height > control.y ||
                    popup.x < 0 || popup.y < 0 || popup.x + popup.width > app.width || popup.y + popup.height > app.height)
                obstructions.push({popup, control});
        }
        app.frameSwapped.connect(frame);
        try {
            show();
            tryVerify(() => {
                if (!settled)
                    app.update();
                return settled;
            }, 10000, "The full multiline tooltip settles at the same height over two rendered frames");
            compare(obstructions.length, 0, "The expanded tooltip stays above its control and inside the window: " + JSON.stringify(obstructions));
            if (clickResult)
                clickResult();
            compare(obstructions.length, 0, "Every subsequent rendered frame keeps the tooltip clear of its control: " + JSON.stringify(obstructions));
        } finally {
            app.frameSwapped.disconnect(frame);
        }
    }
    function test_open_tooltip_stays_above_when_text_grows() {
        app = windowFactory.createObject(null, {width: 800, height: 480, visible: true});
        verify(app !== null, "The growing tooltip has a real window boundary");
        const anchor = anchorFactory.createObject(app.contentItem);
        verify(anchor, "The real window contains a tooltip source near its bottom right corner");
        anchor.x = app.width - anchor.width - 3;
        anchor.y = app.height - anchor.height - 3;
        const tip = styled.createObject(anchor, {text: "An initial hint"});
        verify(tip, "The source owns the shared production tooltip");
        tip.parent = anchor;
        fast(tip);
        tip.requested = true;
        tryCompare(tip, "opened", true, 2000, "The short tooltip opens before its text grows");
        verify(waitForRendering(app.contentItem), "The open one-line tooltip is drawn before its content changes");
        compare(textLabel(tip).lineCount, 1, "The initial hint uses one line");
        const first = popupRect(tip);
        verify(first.y + first.height <= sourceRect(anchor).y, "The initial tooltip is above its source at the bottom edge");
        const fullText = "The complete description of this setting wraps onto several lines. It explains how the setting affects the plot and which changes appear once the view updates.";
        observeExpandedTooltip(tip, anchor, fullText, first.height, () => { tip.text = fullText; });
    }
    function test_outdated_fit_tooltip_keeps_result_clickable() {
        app = factory.createObject(null, {width: 1440, height: 900, visible: true});
        verify(app !== null, "The fit tooltip is tested on the real status bar");
        app.requestActivate();
        tryCompare(app, "active", true, 2000, "The app window receives real pointer input");
        app.width = 1440;
        app.height = 900;
        const sizeGuard = findChild(app, "app.tooSmall");
        verify(sizeGuard, "The real workflow exposes its minimum-size cover");
        tryCompare(sizeGuard, "visible", false, 2000, "The app has enough room for the workflow and its status bar");
        const example = FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt");
        verify(Session.openProject(SettingsProof.copyProject(example)), "The fit starts from an isolated measured example: " + Session.lastError);
        Ui.click(test, Probe, app, "appBar.tab.analysis");
        const project = Session.project;
        const fit = project.fit;
        const ready = () => project.readyForEdit() && !project.calculating && !fit.running;
        const fitted = [project.parameterNamed("hrpt.linked_structure.lbco.scale"), project.parameterNamed("lbco.cell.length_a")];
        for (const item of fitted) {
            verify(item && item.fittable, "The fixture provides a fittable scale and cell length");
            tryVerify(ready, 15000, "The project is ready for each Free box edit");
            item.free = true;
            tryVerify(() => ready() && item.free, 15000, "The fit will vary the named parameter");
        }
        verify(fit.available, "A real fit can start with the two editable values free");
        fit.start();
        const automatic = findChild(app, "fit.results");
        verify(automatic, "The completed fit has its ordinary results window");
        tryCompare(automatic, "opened", true, 30000, "A kept fit opens Fit Results");
        automatic.close();
        tryCompare(automatic, "visible", false, 5000, "The automatically opened results window closes before editing");
        for (const item of fitted) {
            tryVerify(ready, 15000, "The calculation finishes before the next fitted value is edited");
            item.value *= 1.01;
        }
        tryVerify(() => ready() && fit.changedSinceFit.length >= 2, 15000, "The previous fit records both edited values as changed");
        const outcome = Ui.control(Probe, app, "statusBar.fit.outcome");
        verify(outcome && outcome.clickable, "The Outdated outcome opens the earlier fit result");
        compare(outcome.valueText, "Outdated", "The real status bar labels the fit Outdated after the edits");
        const expected = "Changed since the fit: " + fit.changedSinceFit.join(", ") + ". Click to see its results";
        const owned = tips().filter(tip => SettingsProof.tooltipOwnedBy(tip, outcome));
        compare(owned.length, 1, "The outcome supplies its own shared tooltip");
        const tip = owned[0];
        compare(tip.text, expected, "The tooltip includes every changed fitted value and the link to Fit Results");
        const dialog = findChild(app, "statusBar.fitResults");
        verify(dialog, "The status bar has its own Fit Results window");
        for (const fraction of [0.5, 0.1]) {
            verify(TooltipClock.movePointer(app.contentItem, 1, 1), "The pointer leaves the result between the two clicks");
            tryCompare(tip, "visible", false, 5000, "The tooltip closes before the next hover");
            observeExpandedTooltip(tip, outcome, expected, 0, () => {
                verify(TooltipClock.movePointer(outcome, outcome.width / 2, outcome.height - 2), "The pointer rests on the real Outdated button");
            }, () => {
                verify(tip.visible && tip.opened, "The full tooltip is open when the pointer click is sent");
                const rect = sourceRect(outcome);
                mouseClick(app.contentItem, rect.x + rect.width / 2, rect.y + rect.height * fraction);
                tryCompare(dialog, "opened", true, 5000, "The click with the tooltip open reaches Fit Results at button height fraction " + fraction);
                verify(dialog.outdated && dialog.results.count > 0, "The click opens the earlier results marked Outdated");
                dialog.close();
                tryCompare(dialog, "visible", false, 5000, "The clicked results window closes before the next hover");
            });
        }
    }
    function test_balanced_placement() {
        app = factory.createObject(null, {
            width: 1280,
            height: 720,
            visible: true
        });
        verify(app !== null, "Tooltip placement uses an actual application window");
        app.requestActivate();
        const anchor = anchorFactory.createObject(app.contentItem), receipts = [];
        for (const component of [styled, warningStyle]) {
            for (const text of ["Write the project there and keep working where it is", "Site Fe2: its Uani tensor has a negative eigenvalue; its Debye-Waller factor grows with the reflection instead of falling. Fix or reset its U values."]) {
                for (const bottom of [false, true]) {
                    anchor.y = bottom ? app.height - anchor.height - 3 : 30;
                    const tip = component.createObject(anchor, {
                        text
                    });
                    tip.parent = anchor;
                    fast(tip);
                    tip.open();
                    tryCompare(tip, "opened", true, 2000, "The tooltip is open at the chosen actual source position");
                    app.update();
                    verify(waitForRendering(app.contentItem), "Tooltip line breaks and placement are measured from a rendered frame");
                    receipts.push({
                        lines: lineFacts(tip),
                        placement: placementErrors(tip, anchor, null),
                        popup: popupRect(tip),
                        source: sourceRect(anchor)
                    });
                    tip.close();
                    tip.destroy();
                }
            }
        }
        console.log("TOOLTIP_BALANCE_PLACEMENT " + JSON.stringify(receipts));
        for (const row of receipts) {
            verify(row.lines.lines > 1, "The balance witnesses actually render several lines");
            compare(row.lines.alignment, Text.AlignLeft, "Wrapped tooltip text aligns left");
            verify(isBalanced(row.lines), "Wrapped text has no single short word alone on its actual last line");
            compare(row.placement.length, 0, "A tooltip is below its control, or above only when below lacks room: " + row.placement.join("; "));
        }
        anchor.y = 30;
        const short = styled.createObject(anchor, {
            text: "A short hint"
        });
        short.parent = anchor;
        fast(short);
        short.open();
        tryCompare(short, "opened", true, 2000, "The one-line prior-art tooltip is actually open");
        const single = lineFacts(short);
        compare(single.lines, 1, "The one-line prior-art tooltip keeps one line");
        compare(single.alignment, Text.AlignHCenter, "One-line tooltips retain the prior app alignment");
        short.close();
        short.destroy();
        const withValueMark = styled.createObject(anchor, {
            text: "Weight fraction\nComputed from other values"
        });
        withValueMark.parent = anchor;
        fast(withValueMark);
        withValueMark.open();
        tryCompare(withValueMark, "opened", true, 2000, "The hint with an authored line break is actually open");
        const two = lineFacts(withValueMark);
        compare(two.lines, 2, "The value mark occupies its own authored line");
        verify(!two.softWrapped, "An authored line break is distinct from a wrapped paragraph");
        compare(two.alignment, Text.AlignHCenter, "Two authored short lines retain the centred hint alignment");
        withValueMark.close();
        withValueMark.destroy();
        anchor.destroy();
    }
    function disabledVisuals(control) {
        return JSON.stringify(Render.descendants(control.indicator).filter(item => item.visible).map(item => ({
                    visible: item.visible,
                    color: typeof item.color !== "undefined" ? String(item.color) : null,
                    border: typeof item.border !== "undefined" ? String(item.border.color) : null
                })));
    }
    function test_disabled_choice_class() {
        app = SettingsProof.tooltipPlatformMain(test, true, false);
        verify(app !== null, "The disabled-choice gate uses actual fallback app QML");
        app.requestActivate();
        tryCompare(app, "active", true, 2000, "The actual disabled controls receive trusted hover and press input");
        const dialog = findChild(app, "saveAs.choice");
        dialog.open();
        tryCompare(dialog, "opened", true, 2000, "The unsupported Folder choice is visible in the actual Save-as dialog");
        const folder = findChild(dialog.contentItem, "saveAs.folder");
        verify(folder && !folder.enabled, "A browser without disk access fully disables the actual Folder choice");
        for (const tip of tips())
            fast(tip);
        for (const checked of [false, true]) {
            folder.checked = checked;
            tryCompare(folder.contentItem, "color", Style.Colors.themeForegroundDisabled, 2000, "The disabled choice label uses the app disabled colour");
            tryCompare(folder.indicator.border, "color", Style.Colors.themeForegroundDisabled, 2000, "The disabled radio indicator uses the same disabled colour whether checked or unchecked");
            const before = disabledVisuals(folder);
            for (const x of [folder.indicator.x + folder.indicator.width / 2, folder.width - 2]) {
                mouseMove(folder, x, folder.height / 2, 0);
                app.update();
                verify(waitForRendering(app.contentItem), "Disabled hover feedback is inspected after an actual rendered frame");
                compare(disabledVisuals(folder), before, "Neither indicator nor label area adds hover feedback to a disabled choice");
                mousePress(folder, x, folder.height / 2);
                app.update();
                verify(waitForRendering(app.contentItem), "Disabled press feedback is inspected while the real pointer is held down");
                compare(disabledVisuals(folder), before, "A disabled choice has no press feedback");
                verify(!folder.down, "A disabled radio cannot enter its pressed state");
                mouseRelease(folder, x, folder.height / 2);
                compare(folder.checked, checked, "Pressing a disabled choice never changes its selected state");
            }
        }
        const shown = tips().filter(tip => tip.visible && /folder/i.test(tip.text));
        verify(shown.length > 0 && shown.every(inheritedStyle), "The disabled Folder explanation is a rendered app-style tooltip");
        verify(shown.some(tip => /Chrome/.test(tip.text) && /Edge/.test(tip.text)), "The actual disabled choice tooltip names why this browser cannot write a folder");
        dialog.close();
    }
    function test_shared_wrap_width() {
        app = factory.createObject(null, {
            width: 1280,
            height: 720,
            visible: true
        });
        verify(app !== null, "Tooltip wrapping is measured in an actual application window");
        app.requestActivate();
        const anchor = anchorFactory.createObject(app.contentItem);
        const longText = "Site Fe2: its anisotropic U tensor is not positive semi-definite because it has a negative eigenvalue; its Debye-Waller factor grows with the reflection instead of falling. Fix or reset its U values before fitting.";
        const facts = [];
        for (const width of [1280, 320]) {
            app.width = width;
            anchor.x = Math.min(300, width / 2);
            for (const component of [styled, warningStyle]) {
                const tip = component.createObject(anchor, {
                    text: longText
                });
                tip.parent = anchor;
                fast(tip);
                tip.open();
                tryCompare(tip, "opened", true, 2000, "The long ordinary or warning tooltip is actually opened");
                app.update();
                verify(waitForRendering(app.contentItem), "Long tooltip width and lines come from a rendered frame");
                const row = widthFacts(tip);
                facts.push(row);
                console.log("TOOLTIP_WRAP " + JSON.stringify(row));
                tip.close();
                tip.destroy();
            }
        }
        for (const row of facts) {
            verify(row.characters <= 50.5 && (row.window < 600 || row.characters >= 39.5), "The common tooltip text limit spans about 40-50 average app-font characters, bounded by its window");
            verify(row.lines > 1 && row.wrap !== Text.NoWrap, "A long tooltip actually wraps onto several rendered lines");
            verify(row.width <= row.window && row.left >= 0 && row.right <= row.window, "A wrapped tooltip stays inside its actual window");
        }
        compare(facts[0].textWidth, facts[1].textWidth, "Ordinary and warning tooltips share one actual maximum text width");
        compare(facts[2].textWidth, facts[3].textWidth, "Ordinary and warning tooltips share their window-constrained maximum width");
        // Below its smallest size the window shows only the notice to make it larger, which takes the
        // pointer until the larger window is drawn.
        app.width = 1280;
        app.update();
        verify(waitForRendering(app.contentItem), "The enlarged window is drawn before the pointer enters its label");
        const label = lazyLabel.createObject(app.contentItem, {
            x: 120,
            y: 120
        });
        verify(label !== null, "The lazy-tooltip control is the pinned app table-label type");
        mouseMove(label, label.width / 2, label.height / 2);
        tryVerify(() => tips().some(tip => tip.visible && tip.text === label.text), 2000, "Truncating and hovering the actual table label instantiates its real tooltip");
        verify(tips().filter(tip => tip.visible && tip.text === label.text).every(inheritedStyle), "A lazily instantiated table tooltip uses the same actual app delegate");
        label.destroy();
        anchor.destroy();
    }
    function test_live_tree_data() {
        const scopes = ["project", "structure", "experiment", "analysis", "report", "preparing", "save-native", "save-web-disk", "save-web-fallback", "web-open", "browser-warning"];
        console.log("TOOLTIP_STYLE_SCOPES " + JSON.stringify(scopes));
        return scopes.map(scope => ({ tag: scope, scope }));
    }
    function test_live_tree(data) {
        const web = data.scope.startsWith("save-web") || data.scope === "web-open" || data.scope === "browser-warning";
        app = web ? SettingsProof.tooltipPlatformMain(test, true, data.scope === "save-web-disk") : factory.createObject(null, {
            width: 1280,
            height: 720,
            visible: true
        });
        verify(app !== null, "The tooltip census uses actual app QML with only capability operands selected");
        app.requestActivate();
        tryCompare(app, "active", true, 2000, "Actual hover input goes to the observed app window");
        if (Ui.control(Probe, app, "home.start"))
            click("home.start");
        if (data.scope === "preparing") {
            const tip = findChild(app, "appBar.preparingToolTip");
            const report = Ui.control(Probe, app, "appBar.tab.report");
            verify(tip && report, "The live tree exposes the real preparing tooltip and its disabled tab");
            fast(tip);
            verify(Session.openProject(SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"))), "Preparing-tooltip coverage starts an actual project opening");
            mouseMove(report, report.width / 2, report.height / 2);
            tryVerify(() => tip.visible, 2000, "Hovering the real preparing tab renders its actual tooltip before loading finishes");
            app.update();
            verify(waitForRendering(app.contentItem), "The preparing tooltip reaches an actual rendered frame");
            verify(tip.visible && inheritedStyle(tip), "Preparing this page uses the actual app tooltip delegate while the tab is still loading");
            compare(placementErrors(tip, report, null).length, 0, "The preparing tooltip sits clear of its real disabled tab");
            console.log("TOOLTIP_STYLE_CENSUS " + JSON.stringify({
                scope: data.scope,
                declared: tips().length,
                sources: 1,
                hovered: 1,
                rendered: 1,
                openedOwned: 0,
                defects: [],
                unreachable: [],
                unrendered: []
            }));
            return;
        }
        verify(Session.openProject(SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"))), "The tooltip census opens an independently authored real project");
        click("appBar.tab.project");
        const page = ["project", "structure", "experiment", "analysis", "report"].includes(data.scope) ? data.scope : "project";
        click("appBar.tab." + page);
        let modal = null;
        if (data.scope.startsWith("save-")) {
            Ui.expandGroup(test, Probe, app, "group.getStarted");
            click("project.saveAs");
            modal = findChild(app, "project.saveAs.menu");
            verify(modal !== null, "The live census includes the actual Save project as menu");
        } else if (data.scope === "web-open") {
            Ui.expandGroup(test, Probe, app, "group.getStarted");
            click("project.load");
            modal = findChild(app, "project.load.menu");
            verify(modal !== null, "The live census includes the actual web Load project menu");
        } else if (data.scope === "browser-warning") {
            modal = (findChild(app, "webStorageWarning") || findChild(app, "browserSaved"));
            verify(modal !== null, "The live census includes the actual browser-storage warning popup");
            modal.open();
        }
        if (modal)
            tryCompare(modal, "opened", true, 2000, "The dialog is actually open before its tooltip sources are walked");
        Globals.Vars.autoCollapseSideBarGroups = false;
        verify(SettingsProof.beginAnimationClock(), "Tooltip inventory controls only the UI transition clock");
        // Open the groups together, then restore Auto-collapse before observing
        // their sources. The enabled preference exposes the real pin controls.
        if (!modal)
            Preferences.autoCollapse = false;
        for (const object of Render.descendants(app.contentItem)) {
            if (!modal && object.visible && typeof object.collapsed === "boolean" && object.collapsible !== false)
                object.collapsed = false;
        }
        app.update();
        verify(waitForRendering(app.contentItem), "Expanded tooltip groups start their actual layout transitions");
        verify(SettingsProof.stepAnimationClock(500), "The pinned group transition duration finishes before inventory");
        app.update();
        verify(waitForRendering(app.contentItem), "Expanded tooltip groups finish drawing before source discovery");
        SettingsProof.endAnimationClock();
        Preferences.autoCollapse = savedSidebarAutoCollapse;
        // Keep table delegates resident while the census scrolls between their
        // controls. This changes only the test's view cache, not any tooltip.
        for (const item of Render.descendants(app.contentItem)) {
            if (typeof item.cacheBuffer === "number" && typeof item.contentHeight === "number")
                item.cacheBuffer = Math.max(item.cacheBuffer, item.contentHeight + app.height);
        }
        app.update();
        verify(waitForRendering(app.contentItem), "The census retains real table delegates before collecting their tooltip sources");
        const declared = tips();
        verify(declared.length > 0, "The actual QML tree contains app tooltip delegates to inspect");
        const defects = [];
        for (const tip of declared) {
            fast(tip);
            if (tip.visible && !inheritedStyle(tip))
                defects.push("rendered initially: " + String(tip));
        }
        const root = modal ? modal.contentItem : app.contentItem;
        const sources = Render.descendants(root).filter(item => item.visible && Ui.inPane(item) && item.width > 0 && item.height > 0 && item.ToolTip && String(item.ToolTip.text) !== "");
        for (const tip of declared) {
            const source = tip.parent;
            if (source && source.visible && Ui.inPane(source) && source.width > 0 && source.height > 0 && typeof source.mapToItem === "function" && tip.text !== "" && !sources.includes(source)) {
                if (!modal || Render.descendants(modal.contentItem).includes(source))
                    sources.push(source);
            }
        }
        let hovered = 0, rendered = 0, openedOwned = 0;
        const unreachable = [];
        const unrendered = [];
        const inactiveDescriptions = [];
        const inventory = sources.map(source => ({
                    item: source,
                    name: source.objectName,
                    type: String(source),
                    text: String(source.ToolTip.text)
                }));
        for (const record of inventory) {
            const source = record.item;
            Ui.scrollIntoView(source);
            app.update();
            verify(waitForRendering(app.contentItem), "A tooltip source reaches its scrolled viewport before hover input");
            const point = Ui.clickPoint(source);
            if (!point) {
                unreachable.push({
                    name: record.name,
                    type: record.type,
                    text: record.text,
                    visible: source.visible,
                    width: source.width,
                    height: source.height,
                    inPane: Ui.inPane(source)
                });
                continue;
            }
            source.ToolTip.delay = 0;
            source.ToolTip.timeout = -1;
            mouseMove(source, point.x, point.y);
            app.update();
            verify(waitForRendering(app.contentItem), "The hovered source and its real tooltip reach a rendered frame");
            ++hovered;
            // A disabled control may not receive hover. Open its already instantiated
            // application delegate directly, as we open the actual dialogs above; never
            // open an attached Qt fallback on behalf of the app.
            const current = tips();
            const owned = current.filter(tip => SettingsProof.tooltipOwnedBy(tip, source) && tip.text !== "");
            for (const tip of owned)
                fast(tip);
            const expected = String(source.ToolTip.text) || (owned.length ? owned[0].text : "");
            let visible = current.filter(tip => tip.visible && (owned.includes(tip) || tip.text === expected));
            // Qt's shared attached popup can live outside the app's QObject tree.
            const attached = source.ToolTip.toolTip;
            if (attached && attached.visible && !visible.includes(attached))
                visible.push(attached);
            if (visible.length === 0 && owned.length === 0) {
                // Attached text alone does not create a tooltip. Record this as
                // metadata without a live delegate, never as rendered coverage.
                inactiveDescriptions.push({
                    name: record.name,
                    text: expected,
                    type: record.type
                });
                continue;
            }
            if (visible.length === 0 && owned.length > 0) {
                for (const tip of owned)
                    tip.open();
                app.update();
                verify(waitForRendering(app.contentItem), "A disabled source's actual app tooltip is rendered before its style is inspected");
                visible = owned.filter(tip => tip.visible);
                if (visible.length > 0)
                    ++openedOwned;
            }
            if (visible.length === 0)
                unrendered.push({
                    name: source.objectName,
                    text: expected,
                    type: String(source)
                });
            for (const tip of visible) {
                ++rendered;
                if (!inheritedStyle(tip))
                    defects.push("rendered: " + String(tip) + " from " + source.objectName + " / " + source.ToolTip.text);
                const label = textLabel(tip);
                if (label) {
                    const lines = lineFacts(tip);
                    // ADR-0116 puts the value mark's wording on its own line.
                    // Soft wrapping still requires left alignment and balanced lines.
                    const wrongAlignment = lines.alignment !== (lines.softWrapped ? Text.AlignLeft : Text.AlignHCenter);
                    if (wrongAlignment || (lines.softWrapped && !isBalanced(lines)))
                        defects.push("alignment/balance: " + String(tip) + " / " + record.name + " / " + tip.text + " / " + JSON.stringify(lines));
                    for (const issue of placementErrors(tip, tip.parent, modal))
                        defects.push("placement: " + issue + " / " + String(tip) + " / " + record.name + " / " + tip.text);
                    const width = widthFacts(tip);
                    if (width.characters > 50.5 || width.width > app.width || width.left < 0 || width.right > app.width)
                        defects.push("width/window: " + String(tip));
                }
                tip.close();
            }
        }
        console.log("TOOLTIP_STYLE_CENSUS " + JSON.stringify({
            scope: data.scope,
            declared: declared.length,
            sources: sources.length,
            hovered,
            rendered,
            openedOwned,
            defects,
            unreachable,
            unrendered,
            inactiveDescriptions
        }));
        compare(defects.length, 0, "Every actually rendered live tooltip uses the app type and arrow background: " + defects.join("; "));
        if (modal)
            modal.close();
    }
}
