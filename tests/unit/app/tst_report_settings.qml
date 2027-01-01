// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "TooltipSettings.js" as TooltipSettings
import "ApprovedPalette.js" as Approved
import QtQuick.Window
import QtCore
import QtTest
import "ExampleProjects.js" as Examples
import edi.app
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as Globals
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import EdiAcceptance 1.0

Item {
    id: surface
    // Room for a page's main view beside its sidebar; a smaller window shows one of them (ADR-0103).
    width: 1440
    height: 900
    FontMetrics {
        id: fontMeasure
    }
    Component {
        id: mainFactory
        Main {}
    }
    Component {
        id: dialogFactory
        AppPreferencesDialog {}
    }
    Component {
        id: projectFactory
        ProjectPage {}
    }
    Component {
        id: structureFactory
        StructurePage {}
    }
    Component {
        id: experimentFactory
        ExperimentPage {}
    }
    Component {
        id: analysisFactory
        AnalysisPage {}
    }
    Component {
        id: reportFactory
        ReportPage {}
    }
    TestCase {
        id: test
        name: "ReportSettings"
        when: windowShown
        readonly property url location: Globals.Vars.settingsFile
        function initTestCase() {
            surface.Window.window.width = surface.width;
            surface.Window.window.height = surface.height;
        }
        function init() {
            AppSizes.appWidth = surface.width;
        }
        function cleanup() {
            SettingsProof.endAnimationClock();
            Preferences.dialogShown = false;
            Session.closeProject();
        }
        function test_preferences_share_columns_without_truncating_any_item_data() {
            return [
                {
                    tag: "light",
                    dark: false
                },
                {
                    tag: "dark",
                    dark: true
                }
            ];
        }
        function test_preferences_share_columns_without_truncating_any_item(data) {
            const oldTheme = EaStyle.Colors.theme;
            EaStyle.Colors.theme = data.dark ? EaStyle.Colors.DarkTheme : EaStyle.Colors.LightTheme;
            const dialog = createTemporaryObject(dialogFactory, surface);
            verify(dialog !== null, "The layout gate creates the actual Preferences dialog");
            Preferences.dialogShown = true;
            tryCompare(dialog, "opened", true, 2000, "The real Preferences dialog opens before measuring its tabs");
            verify(SettingsProof.beginAnimationClock(), "The public Qt animation clock settles each actual Preferences slide before geometric measurements");
            const tabs = ["Appearance", "Interface", "Projects", "Performance", "Updates", "Advanced"];
            const labels = [["Theme", "Icon style", "Intro animation", "Magnetic moment arrows", "When a legend click hides a curve", "Saved image background", "Palette", "Map colours"], ["Show tooltips for", "Tooltip delay (ms)", "When a fit ends", "Enjoying EasyDiffraction? prompt", "Survey invitation", "Sidebar side", "Sidebar groups open at once", "Text tab shows"], ["Uncertainty digits", "Report chart libraries", "Loading measured data"], ["Cores for fitting", "Scan view drawing", "Detected graphics"], ["New version notice", "Status"], ["Message level", "Diagnostics", "Stored in"]];
            const failures = [], labelWidths = [], boxWidths = [], gaps = [], columns = new Set();
            function at(item) {
                return item.mapToItem(dialog.contentItem, 0, 0);
            }
            function inside(item) {
                const point = at(item);
                return item.visible && point.x >= 0 && point.y >= 0 && point.x + item.width <= dialog.contentItem.width + 0.5 && point.y + item.height <= dialog.contentItem.height + 0.5;
            }
            for (let t = 0; t < tabs.length; ++t) {
                const buttons = Render.descendants(dialog.contentItem).filter(item => item.text === tabs[t] && typeof item.checked === "boolean" && typeof item.clicked === "function");
                compare(buttons.length, 1, "The actual Preferences tab button is found uniquely by its visible title " + tabs[t]);
                mouseClick(buttons[0], buttons[0].width / 2, buttons[0].height / 2);
                tryCompare(buttons[0], "checked", true, 2000, "Pointer input opens the Preferences " + tabs[t] + " tab");
                wait(0);
                verify(SettingsProof.stepAnimationClock(2000), "The actual Preferences tab slide completes on the controlled Qt clock");
                wait(0);
                verify(SettingsProof.stepAnimationClock(2000), "The public Qt clock also settles slides queued after the click event");
                wait(0);
                verify(waitForPolish(dialog.contentItem), "The settled Preferences tab geometry is polished before observing widths and text tops");
                const fields = () => Render.texts(dialog.contentItem).filter(item => labels[t].includes(item.text) && inside(item));
                tryVerify(() => fields().length === labels[t].length, 2500, "The " + tabs[t] + " tab shows each of its fields once, wholly inside the dialog; actual " + JSON.stringify(fields().map(item => item.text)));
                for (const label of fields()) {
                    // A field is one column: its label, then its control.
                    const control = label.parent.children[1];
                    const lowerEdge = at(label).y + label.height, name = tabs[t] + " " + label.text;
                    if (label.truncated)
                        failures.push(name + " is cut");
                    if (Math.abs(at(label).x - at(control).x) > 0.5)
                        failures.push(name + " label x=" + at(label).x + " control x=" + at(control).x);
                    if (!inside(control) || control.height <= 0)
                        failures.push(name + " has no whole control under it");
                    labelWidths.push(label.width);
                    gaps.push(at(control).y - lowerEdge);
                    columns.add(Math.round(at(label).x));
                }
                for (const combo of Render.descendants(dialog.contentItem).filter(item => inside(item) && typeof item.textAt === "function" && item.popup && typeof item.count === "number")) {
                    const textItem = combo.contentItemLabel || combo.contentItem;
                    fontMeasure.font = textItem.font;
                    let needed = 0;
                    for (let i = 0; i < combo.count; ++i)
                        needed = Math.max(needed, fontMeasure.advanceWidth(combo.textAt(i)));
                    const available = textItem.width - (textItem.leftPadding || 0) - (textItem.rightPadding || 0);
                    if (available + 0.5 < needed)
                        failures.push(tabs[t] + " " + combo.objectName + " longest item needs " + needed + " text pixels, has " + available + "; control=" + combo.width + "; arrow=" + combo.indicator.width);
                    boxWidths.push(combo.width);
                }
            }
            function same(values, name) {
                if (values.length === 0 || Math.max(...values) - Math.min(...values) > 1)
                    failures.push(name + " actual=" + JSON.stringify(values));
            }
            same(labelWidths, "One label width across every tab");
            same(boxWidths, "Every combo box shares one width");
            same([labelWidths[0], boxWidths[0]], "A label is as wide as its box");
            same(gaps, "One distance from a label to its control on every tab");
            if (columns.size !== 2)
                failures.push("The fields stand in two columns, the same on every tab; actual " + JSON.stringify([...columns]));
            SettingsProof.endAnimationClock();
            EaStyle.Colors.theme = oldTheme;
            compare(failures.length, 0, "Preferences keeps one layout on every tab, two columns of fields with the label above its control, and shows every longest item beside its arrow; actual " + failures.join("; "));
        }
        function test_store_uses_the_named_ini_inside_an_isolated_root() {
            compare(SettingsProof.fileName(location), "EasyDiffraction.ini", "The one desktop app store has the declared application name and INI format");
            compare(SettingsProof.parentName(location), "EasyDiffraction", "The desktop store lies in the EasyDiffraction folder of the user scope (ADR-0091)");
            verify(SettingsProof.temporary(location), "The actual GUI test continues to use its own fresh configuration directory");
        }
        function test_preferences_projects_holds_only_new_defaults() {
            const dialog = createTemporaryObject(dialogFactory, surface);
            verify(dialog !== null, "The real Preferences dialog exists for the new Projects tab");
            Preferences.dialogShown = true;
            tryCompare(dialog, "opened", true, 2000, "The actual Preferences popup opens before its named tabs are inspected");
            const appearance = findChild(dialog, "preferences.tab.appearance");
            const projects = findChild(dialog, "preferences.tab.projects");
            verify(appearance !== null && projects !== null, "Preferences exposes preferences.tab.appearance and preferences.tab.projects; actual " + JSON.stringify({
                appearance: appearance !== null,
                projects: projects !== null
            }));
            mouseClick(projects, projects.width / 2, projects.height / 2);
            verify(waitForPolish(dialog.contentItem), "The actual Projects page completes its layout");
            function visibleTexts() {
                return Render.texts(dialog.contentItem).filter(item => {
                    const at = item.mapToItem(dialog.contentItem, 0, 0);
                    return at.x >= 0 && at.y >= 0 && at.x + item.width <= dialog.contentItem.width + 0.5 && at.y + item.height <= dialog.contentItem.height + 0.5;
                }).map(item => item.text.replace(/:$/, ""));
            }
            tryVerify(() => visibleTexts().includes("Uncertainty digits") && visibleTexts().includes("Report chart libraries"), 2000, "The opened preferences.tab.projects finishes sliding its two default labels into view; initial visible text " + JSON.stringify(visibleTexts()));
            const performance = findChild(dialog, "preferences.tab.performance");
            verify(performance !== null, "Preferences has a Performance tab for machine-local run counts");
            mouseClick(performance, performance.width / 2, performance.height / 2);
            verify(SettingsProof.beginAnimationClock(), "The Qt clock controls the Performance slide");
            wait(0);
            verify(SettingsProof.stepAnimationClock(2000), "Performance finishes sliding before input");
            wait(0);
            verify(SettingsProof.stepAnimationClock(2000), "Queued Performance layout settles");
            SettingsProof.endAnimationClock();
            surface.Window.window.update();
            const cores = findChild(dialog, "preferences.engineThreads");
            verify(cores && visibleTexts().includes("Cores for fitting"),
                   "Performance exposes the single Cores for fitting setting");
            verify(findChild(dialog, "preferences.scanWorkers") === null,
                   "Performance has no separate scan-worker selection");
            const oldCores = Preferences.engineThreads;
            if (ApplicationInfo.engineThreadsSelectable) {
                const count = Math.min(2, ApplicationInfo.engineThreadsMaximum);
                choose(cores, count);
                compare(Preferences.engineThreads, count,
                        "Choosing a positive count stores the exact core budget");
                choose(cores, 0);
                const resolved = /^Auto · ([1-9]\d*)$/.exec(cores.displayText);
                verify(resolved && Number(resolved[1]) <= ApplicationInfo.engineThreadsMaximum,
                       "The automatic setting displays Auto and a core count this computer has; actual " + cores.displayText);
                compare(Preferences.engineThreads, 0,
                        "Choosing Auto persists automatic core selection");
            } else {
                verify(!cores.enabled && cores.displayText === "1",
                       "A single-threaded backend exposes its fixed one-core budget");
            }
            Preferences.engineThreads = oldCores;
            mouseClick(projects, projects.width / 2, projects.height / 2);
            tryVerify(() => visibleTexts().includes("Uncertainty digits"), 2000,
                      "Returning to Projects restores its own defaults");
            const texts = visibleTexts();
            verify(!texts.includes("Colour scheme"), "The opened preferences.tab.projects keeps Colour scheme on Appearance; visible text " + JSON.stringify(texts));
        }
        function test_scheme_and_library_defaults_persist_without_changing_an_open_project() {
            verify(Examples.fixture(Session, "pd-neut-cwl_cosio-d20"), "A real project supplies the modified-state control");

            const modified = Session.project.modified;
            verify(typeof Approved.getScheme(Preferences) === "string" && typeof Preferences.newReportLibraries === "string", "Preferences exposes the shared figure palette and the declared library default");
            Approved.setScheme(Preferences, "colourBlindSafe");
            Preferences.newReportLibraries = "embedded";
            tryVerify(() => SettingsProof.value(location, "Appearance", "colourScheme") === "colourBlindSafe" && SettingsProof.value(location, "Projects", "newReportLibraries") === "embedded", 2000, "Changing the actual Preferences properties writes the palette token to their declared store groups");
            const restored = SettingsProof.restart(Approved.freshSchemeCode());
            verify(!restored.error, "A fresh configured QML engine reloads the actual Preferences singleton");
            compare(restored.scheme, "colourBlindSafe", "A fresh engine restores the colour scheme from Appearance");
            compare(restored.libraries, "embedded", "A fresh engine restores the new-report libraries default from Projects");
            compare(Session.project.modified, modified, "Changing application defaults never modifies the open project");
        }
        function test_legacy_settings_carry_over_once_and_preserve_new_values() {
            const old = SettingsProof.legacy(location);
            verify(old !== location, "The migration fixture distinguishes the retained old file from the named new store");
            for (const key of Object.keys(Preferences).filter(key => /^tooltips?(?:level|last.*level)$/i.test(key)))
                SettingsProof.erase(location, "Edi.Preferences", key);
            SettingsProof.erase(location, "Edi.Preferences", "toolTips");
            SettingsProof.seed(old, "Edi.Preferences", "toolTips", false);
            const code = 'import QtQuick; import edi.app; QtObject { property var toolTips: { const k = Object.keys(Preferences).find(k => /^tooltips?level$/i.test(k)); return Preferences[k]; } }';
            const first = SettingsProof.restart(code);
            verify(!first.error, "The migration runs through a fresh production engine setup");
            compare(first.toolTips, "Off", "The first engine carries an absent tooltip key from the old settings.ini");
            compare(SettingsProof.value(old, "Edi.Preferences", "toolTips"), false, "Migration leaves the old settings file and value intact");
            TooltipSettings.setLevel(Preferences, "Off");
            TooltipSettings.setLevel(Preferences, "All");
            const second = SettingsProof.restart(code);
            verify(!second.error, "The second engine start reuses the production store");
            compare(second.toolTips, "All", "A second start never overwrites a new-store key with the old value");
        }
        function test_fitting_cores_migrate_once_from_the_larger_setting() {
            const group = "develop";
            const snapshot = ["engineThreads", "scanWorkers", "coresMigrated"].map(key =>
                [key, SettingsProof.value(location, group, key)]);
            const code = 'import QtQuick; import edi.app; QtObject { property int cores: Preferences.engineThreads; property bool migrated: Preferences.coresMigrated }';
            try {
                for (const [threads, workers, expected] of [[2, 5, 5], [6, 3, 6], [0, 5, 0]]) {
                    SettingsProof.seed(location, group, "engineThreads", threads);
                    SettingsProof.seed(location, group, "scanWorkers", workers);
                    SettingsProof.erase(location, group, "coresMigrated");
                    const first = SettingsProof.restart(code);
                    verify(!first.error && first.migrated, "A fresh Preferences singleton migrates legacy fitting settings");
                    compare(first.cores, expected, "The larger saved count wins and Auto remains all cores");
                    SettingsProof.seed(location, group, "engineThreads", 1);
                    const reopened = SettingsProof.restart(code);
                    verify(!reopened.error && reopened.migrated, "The migration marker persists across a restart");
                    compare(reopened.cores, 1, "A later core choice survives a restart with a higher legacy worker count");
                }
            } finally {
                for (const [key, value] of snapshot)
                    if (value === undefined || value === null)
                        SettingsProof.erase(location, group, key);
                    else
                        SettingsProof.seed(location, group, key, value);
            }
        }
        function test_window_geometry_restores_and_relocates_an_offscreen_position() {
            const screen = SettingsProof.screen();
            const x = screen.x + 60, y = screen.y + 40;
            const width = Math.min(1100, screen.width - 80);
            const height = Math.min(700, screen.height - 60);
            const keys = ["x", "y", "width", "height", "state"];
            const saved = keys.map(key => SettingsProof.value(location, "Window", key));
            function restoredFrom(left, span) {
                const values = [left, y, span, height, "windowed"];
                keys.forEach((key, index) => SettingsProof.seed(location, "Window", key, values[index]));
                const window = createTemporaryObject(mainFactory, null);
                verify(window, "A fresh production Main loads its actual stored window geometry");
                const actual = [window.x, window.y, window.width, window.height];
                window.destroy();
                return actual;
            }
            try {
                compare(restoredFrom(x, width), [x, y, width, height],
                        "Restart retains the exact position and size of a window that fits the screen");
                const [movedX, movedY, movedWidth, movedHeight] = restoredFrom(screen.x + 1000000, width);
                compare([movedWidth, movedHeight], [width, height],
                        "Relocating an offscreen window preserves its size when it fits");
                verify(movedX >= screen.x && movedX + width <= screen.x + screen.width &&
                       movedY >= screen.y && movedY + height <= screen.y + screen.height,
                       "The relocated window fits on the primary screen");
                const [fittedX, fittedY, fittedWidth, fittedHeight] = restoredFrom(x, screen.width + 300);
                compare([fittedWidth, fittedHeight], [screen.width, height],
                        "An oversized saved window fits the available width and keeps its fitting height");
                verify(fittedX >= screen.x && fittedX < screen.x + screen.width &&
                       fittedY >= screen.y && fittedY < screen.y + screen.height,
                       "The fitted window opens on the available screen");
                const explicitWidth = width + 30;
                const explicitHeight = height + 30;
                const testWindow = Ui.createTestWindow(mainFactory, explicitWidth, explicitHeight);
                verify(testWindow !== null, "The shared test setup opens a real application window");
                try {
                    compare([testWindow.width, testWindow.height], [explicitWidth, explicitHeight], "The test window uses its declared size despite a different saved size");
                } finally {
                    testWindow.destroy();
                }
            } finally {
                keys.forEach((key, index) => {
                    if (saved[index] === undefined || saved[index] === null)
                        SettingsProof.erase(location, "Window", key);
                    else
                        SettingsProof.seed(location, "Window", key, saved[index]);
                });
            }
        }
        function test_each_workflow_page_exposes_a_settings_tab_data() {
            return ["project", "structure", "experiment", "analysis", "report"].map(name => ({
                        tag: name,
                        page: name
                    }));
        }
        function test_each_workflow_page_exposes_a_settings_tab(data) {
            const factories = {
                project: projectFactory,
                structure: structureFactory,
                experiment: experimentFactory,
                analysis: analysisFactory,
                report: reportFactory
            };
            const source = Probe.repoUrl("tests/fixtures/e04_t1/xray-project");
            verify(Session.openProject(SettingsProof.copyProject(source)), "The measured project enables the real page settings: " + Session.lastError);
            const page = createTemporaryObject(factories[data.page], surface, {
                width: 1200,
                height: 800,
                current: true
            });
            verify(page !== null && waitForPolish(page), "The actual workflow page lays out before checking its fifth sidebar tab");
            const pane = Ui.selectSidebarTab(test, page, "settings");
            if (data.page === "report") {
                const invite = Ui.find(pane, "sideBar.note.invite");
                verify(invite && /href=["']idea["']/.test(invite.text),
                       "Report Settings opens its invitation with the link to share an idea");
                return;
            }
            const groups = Ui.groupNames(pane);
            if (data.page === "structure") {
                // Polyhedra stands there while the view draws them (the owner, 2026-12-11).
                const button = Render.descendants(page).find(item => item.objectName === "structure.toolbar.polyhedra");
                compare(groups, ["appearance"], "Structure Settings holds Appearance alone while no polyhedra are drawn");
                verify(button, "The structure view's toolbar has its polyhedra button");
                button.clicked();
                tryVerify(() => JSON.stringify(Ui.groupNames(pane)) === JSON.stringify(["appearance", "polyhedra"]), 2000,
                          "Structure Settings contains both view groups in order once polyhedra are drawn");
            } else if (data.page === "project")
                compare(groups, ["save_data"], "Project Settings still contains its Data on save control");
            else if (data.page === "analysis")
                verify(groups.includes("shownParameters"), "Analysis offers its parameter view settings");
            else
                verify(groups.includes("performance"), "Experiment offers its performance setting");
        }
        function choose(control, index) {
            verify(control !== undefined && control.enabled, "The real page setting is enabled before actual pointer input");
            tryVerify(() => {
                const at = control.mapToItem(surface, 0, 0);
                return at.x >= 0 && at.y >= 0 && at.x + control.width <= surface.width && at.y + control.height <= surface.height;
            }, 2000, "The actual " + control.objectName + " finishes sliding inside the test window before pointer input; geometry=" + JSON.stringify(control.mapToItem(surface, 0, 0)) + " size=" + control.width + "," + control.height);
            verify(waitForRendering(control), "The actual " + control.objectName + " is rendered before opening its popup");
            mouseClick(control, control.width / 2, control.height / 2);
            tryVerify(() => control.popup.opened, 1000, "Pointer input opens " + control.objectName + ".popup; initial opened " + control.popup.opened + "; control centre " + JSON.stringify(control.mapToItem(surface, control.width / 2, control.height / 2)));
            const list = control.popup.contentItem;
            list.positionViewAtIndex(index, ListView.Contain);
            list.forceLayout();
            const entry = list.itemAtIndex(index);
            verify(entry !== null, "The selected setting token has a real popup delegate");
            mouseClick(entry, entry.width / 2, entry.height / 2);
            tryCompare(control, "currentIndex", index, 1000, "Actual pointer input selects the declared setting token");
            tryCompare(control.popup, "visible", false, 2000,
                       "The setting popup finishes closing before input to another control");
        }
        function test_analysis_log_axis_and_scan_updates_are_page_settings_without_model_edits() {
            verify(Examples.fixture(Session, "pd-neut-cwl_cosio-d20_scan-3f"), "The declared scan opens for Analysis view settings");
            const original = Session.project.analysis.text.text;
            const modified = Session.project.modified;
            Preferences.scanPatternUpdates = 0;
            const page = createTemporaryObject(analysisFactory, surface, {
                width: surface.width,
                height: 800,
                current: true
            });
            verify(page !== null && waitForPolish(page), "The actual Analysis page lays out its view controls");
            // The chart is the visible home of the Analysis y-axis display choice.
            const y = shown(shown(page, "chart"), "chart.toolbar.yscale");
            choose(y, 2);
            const tab = findChild(page, "sideBar.tab.settings");
            verify(tab !== null, "The actual Analysis page retains Settings for its scan redraw policy");
            mouseClick(tab, tab.width / 2, tab.height / 2);
            tryCompare(tab, "checked", true, 1000, "The populated Analysis Settings tab opens through pointer input");
            verify(findChild(page, "settings.chart.yScale") === null, "Analysis Settings no longer duplicates the y-axis selector kept on the chart");
            tryVerify(() => SettingsProof.value(location, "PatternChart", "yScale") === "log", 2000, "The chart y-axis selector index 2 reads log at QSettings PatternChart/yScale in " + SettingsProof.localPath(location) + "; initial read " + JSON.stringify(SettingsProof.settingFacts(location, "PatternChart", "yScale")));
            tryVerify(() => SettingsProof.value(location, "Analysis", "scanPatternUpdates") === 0, 2000, "Preferences.scanPatternUpdates=0 reads zero at QSettings Analysis/scanPatternUpdates in " + SettingsProof.localPath(location) + "; initial read " + JSON.stringify(SettingsProof.settingFacts(location, "Analysis", "scanPatternUpdates")));
            const dialog = createTemporaryObject(dialogFactory, surface);
            for (const factory of [null, experimentFactory]) {
                const currentPage = factory ? createTemporaryObject(factory, surface,
                    {width: surface.width, height: 800, current: true}) : page;
                verify(currentPage !== null, "The real workflow page supplies its Settings link");
                const settings = findChild(currentPage, "sideBar.tab.settings");
                mouseClick(settings, settings.width / 2, settings.height / 2);
                tryCompare(settings, "checked", true, 2000, "Settings opens through its actual tab");
                verify(SettingsProof.beginAnimationClock(), "The Qt clock controls the Settings slide");
                wait(0);
                verify(SettingsProof.stepAnimationClock(2000), "Settings finishes sliding before link input");
                wait(0);
                verify(SettingsProof.stepAnimationClock(2000), "Queued Settings layout settles");
                const group = findChild(currentPage, "group.performance");
                verify(group !== null, "Analysis and Experiment Settings show Performance");
                group.collapsed = false;
                wait(0);
                verify(SettingsProof.stepAnimationClock(2000), "The expanded Performance group settles");
                const line = findChild(group, "performance.line");
                verify(line && /^Cores for fitting: (Auto · )?[1-9]\d*$/.test(line.text),
                       "The run count is a read-only line; actual " + (line && line.text));
                verify(!Render.descendants(group).some(item => item.editable === true),
                       "Page Settings never duplicates the editable machine preference");
                SettingsProof.endAnimationClock();
                surface.Window.window.update();
                verify(waitForRendering(line), "The Performance line is rendered before pointer input");
                const link = findChild(group, "performance.preferences");
                verify(link && link.visible && link.text === "Preferences", "A Preferences link stands beside the run count");
                mouseClick(link, link.width / 2, link.height / 2);
                tryCompare(dialog, "opened", true, 2000, "The actual Settings link opens Preferences");
                tryCompare(findChild(dialog, "preferences.tab.performance"), "checked", true, 2000,
                           "The Settings link selects Performance directly");
                Preferences.dialogShown = false;
                tryCompare(dialog, "opened", false, 2000, "Preferences closes before the next page link");
            }
            compare(Session.project.analysis.text.text, original, "Changing page settings leaves the analysis model text unchanged");
            compare(Session.project.modified, modified, "Changing y scale and scan redraw policy never modifies the project");
            const restored = SettingsProof.restart('import QtQuick; import QtCore; import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as Globals; QtObject { property Settings settings: Settings { location: Globals.Vars.settingsFile; category: "PatternChart"; property string yScale: "linear" }; property string axis: settings.yScale }');
            verify(!restored.error, "A fresh configured engine reads the saved page group");
            compare(restored.axis, "log", "A fresh engine reads QSettings PatternChart/yScale after selecting the chart y-axis index 2; actual token " + restored.axis);
        }
        // A page also holds the single-crystal charts, hidden for powder data, under the same names.
        function shown(root, name) {
            let found;
            tryVerify(() => {
                found = Render.descendants(root).find(item => item.objectName === name && item.visible);
                return found !== undefined;
            }, 5000, "The page shows its " + name);
            return found;
        }
        function patternPage(name) {
            verify(Examples.fixture(Session, "pd-neut-cwl_cosio-d20_scan-3f"), "A real pattern project supplies both chart and Settings controls");
            const factory = name === "analysis" ? analysisFactory : experimentFactory;
            const page = createTemporaryObject(factory, surface, {
                width: surface.width,
                height: 800,
                current: true
            });
            verify(page !== null && waitForPolish(page), "The actual pattern page finishes its layout before chart-only setting checks");
            return page;
        }
        function patternPages() {
            return ["analysis", "experiment"].map(page => ({
                        tag: page,
                        page: page
                    }));
        }
        function normalizedChoice(text) {
            return String(text).toLowerCase().replace(/^[xy]\s*:\s*/, "").replace(/^(show|hide|toggle|enable|disable)\s+/, "").trim();
        }
        function choices(item) {
            const result = [];
            if (typeof item.count === "number" && typeof item.textAt === "function" && typeof item.currentIndex === "number") {
                for (let index = 0; index < item.count; ++index)
                    result.push(normalizedChoice(item.textAt(index)));
            } else if (typeof item.checked === "boolean" && typeof item.clicked === "function") {
                const title = item.toolTip || item.text || (item.ToolTip ? item.ToolTip.text : "");
                if (title)
                    result.push(normalizedChoice(title));
            }
            return result.filter(Boolean);
        }
        function displayControls(root) {
            return Render.descendants(root).filter(item => item.visible && item.width > 0 && item.height > 0 && choices(item).length > 0);
        }
        function chartChoices(page) {
            const chart = shown(page, "chart");
            const controls = displayControls(chart);
            verify(controls.length >= 2, "The chart supplies its own live display-choice inventory before checking Settings");
            const result = [];
            for (const item of controls)
                for (const choice of choices(item))
                    result.push(choice);
            return result;
        }
        function openSettings(page) {
            const tab = findChild(page, "sideBar.tab.settings");
            verify(tab !== null, "Both pattern pages expose their Settings tab even when it is empty");
            if (!tab.enabled)
                return {
                    tab: tab,
                    root: null,
                    controls: []
                };
            mouseClick(tab, tab.width / 2, tab.height / 2);
            tryCompare(tab, "checked", true, 1000, "A populated pattern Settings tab opens through real pointer input");
            const loader = Render.descendants(page).find(item => item.sourceComponent !== undefined && item.sourceComponent === page.settingsItem);
            verify(loader !== undefined && loader.item !== null, "The active Settings tab exposes its actual loaded content");
            const root = loader.item;
            for (const group of Render.descendants(root).filter(item => typeof item.collapsed === "boolean" && item.titleArea)) {
                if (group.collapsed)
                    mouseClick(group.titleArea, group.titleArea.width / 2, group.titleArea.height / 2);
            }
            verify(waitForPolish(root), "Every remaining Settings group expands before inspecting its actual choices");
            return {
                tab: tab,
                root: root,
                controls: displayControls(root)
            };
        }
        function test_settings_omit_y_axis_data() {
            return patternPages();
        }
        function test_settings_omit_y_axis(data) {
            const page = patternPage(data.page);
            shown(page, "chart.toolbar.yscale");
            const setting = openSettings(page);
            verify(!setting.controls.some(item => {
                const offered = choices(item);
                return offered.includes("linear") && offered.includes("square root") && offered.includes("log");
            }), "Neither pattern Settings tab offers the y-axis display types already offered by its chart");
        }
        function test_chart_display_choices_have_one_home_data() {
            return patternPages();
        }
        function test_chart_display_choices_have_one_home(data) {
            const page = patternPage(data.page), offered = chartChoices(page);
            const setting = openSettings(page), duplicates = [];
            for (const item of setting.controls)
                for (const choice of choices(item))
                    if (offered.includes(choice))
                        duplicates.push(item.objectName + ": " + choice);
            compare(duplicates, [], "No display choice discovered from the live chart is offered again in either Settings tab");
        }
        function test_empty_pattern_settings_tabs_are_disabled_data() {
            return patternPages();
        }
        function test_empty_pattern_settings_tabs_are_disabled(data) {
            const page = patternPage(data.page), offered = chartChoices(page), setting = openSettings(page);
            const remaining = setting.controls.filter(item => !choices(item).some(choice => offered.includes(choice)));
            compare(setting.tab.enabled, remaining.length > 0, "A Settings tab left without its own content after chart choices are removed stays disabled under ADR-0031");
            if (!setting.tab.enabled) {
                const checked = setting.tab.checked;
                mouseClick(setting.tab, setting.tab.width / 2, setting.tab.height / 2);
                compare(setting.tab.checked, checked, "An empty disabled Settings tab cannot be activated with pointer input");
            }
            if (setting.root)
                for (const group of Render.descendants(setting.root).filter(item => typeof item.collapsed === "boolean" && item.titleArea))
                    verify(displayControls(group).length > 0, "Removing chart display choices leaves no empty Settings group behind");
        }
        function test_chart_y_choice_persists_across_restart_data() {
            return patternPages();
        }
        function test_chart_y_choice_persists_across_restart(data) {
            if (data.page === "analysis")
                Preferences.analysisYScale = "linear";
            else
                Preferences.experimentYScale = "linear";
            const page = patternPage(data.page), y = shown(page, "chart.toolbar.yscale");
            verify(y.enabled, "Each chart keeps its actionable y-axis selector after Settings duplication is removed");
            const original = Session.project.analysis.text.text, modified = Session.project.modified;
            const code = 'import QtQuick; import edi.app; QtObject { property PatternChart chart: PatternChart { settingsPage: "pattern"; width: 900; height: 500; function choice(root) { if (root.objectName === "chart.toolbar.yscale") return root.currentIndex; for (const child of root.children || []) { const found = choice(child); if (found !== undefined) return found; } return undefined; } } property var selected: chart.choice(chart) }';
            for (const index of [2, 1]) {
                choose(y, index);
                const group = "PatternChart";
                const token = index === 2 ? "log" : "sqrt";
                tryVerify(() => SettingsProof.value(location, group, "yScale") === token, 2000, "The actual chart selection reaches the shared chart store before restarting its engine");
                const restarted = SettingsProof.restart(code);
                verify(!restarted.error, "A new production engine reconstructs the chart from the persisted app choice");
                compare(restarted.selected, index, "The chart's selected y-axis type survives a restart for each pattern page");
            }
            compare(Session.project.analysis.text.text, original, "Chart display choices stay outside the saved analysis model");
            compare(Session.project.modified, modified, "Selecting the chart's y scale never modifies project data");
        }
        function test_report_library_preference_seeds_only_created_projects() {
            verify(typeof Preferences.newReportLibraries === "string", "The Projects preference exposes the new-report libraries token");
            Preferences.newReportLibraries = "embedded";
            // A page lays out its sidebar only while it is the shown page (ADR-0102).
            const page = createTemporaryObject(projectFactory, surface, {
                width: 1200,
                height: 800,
                current: true
            });
            verify(page !== null && waitForPolish(page), "The real Project page lays out its creation workflow");
            const started = findChild(page, "group.getStarted");
            verify(started !== null, "The production Project page exposes Project");
            if (started.collapsed)
                mouseClick(started.titleArea, started.titleArea.width / 2, started.titleArea.height / 2);
            let create = null;
            tryVerify(() => {
                create = findChild(started, "project.create");
                return create !== null && Ui.exposed(create);
            }, 2000, "The open Project group materializes its real Create button");
            mouseClick(create, create.width / 2, create.height / 2);
            const dialog = SettingsProof.creationDialog(page);
            verify(dialog !== null, "project.create opens the real dialog with projectName and projectParentDirectory");
            tryCompare(dialog, "opened", true, 2000, "The real Create project dialog opens before its fields are filled");
            dialog.projectParentDirectory = String(SettingsProof.emptyDirectory());
            dialog.projectName = "created_report";
            dialog.projectDescription = "Independent new-project default witness";
            const name = findChild(dialog, "createProject.name");
            verify(name !== null, "Create project exposes createProject.name; actual " + name);
            mouseClick(name, name.width / 2, name.height / 2);
            keyClick(Qt.Key_Return);
            tryVerify(() => Session.project !== null && Session.project.name === "created_report", 2000, "Return in createProject.name reaches the Project creation handler; actual project " + Session.project + "; lastError " + Session.lastError);
            compare(Session.project.report.embedLibraries, true, "After Return in the actual Create project dialog, ReportViewModel.embedLibraries reads true with Preferences.newReportLibraries=embedded; actual " + Session.project.report.embedLibraries);
            const url = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "saved-project");
            verify(Session.saveAs(url), "The created project's seeded report option is saved for an independent reopen");
            verify(/_report\.html_offline\s+true/.test(SettingsProof.text(url, "reports/report.edi")), "After Session.saveAs, reports/report.edi contains _report.html_offline true; actual text " + JSON.stringify(SettingsProof.text(url, "reports/report.edi")));
            Session.closeProject();
            // A newly created blank project has no loadable structure or experiment yet.
            // Add independent inputs without altering its report record or metadata.
            for (const relative of ["structures/phase.edi", "experiments/bank.edi", "analysis/analysis.edi"])
                verify(SettingsProof.write(url, relative, SettingsProof.repoText("tests/fixtures/loop_parameter_ids/line-segment/" + relative)), "The newly created project's reopen witness adds the independent " + relative + " without changing reports/report.edi");
            Preferences.newReportLibraries = "online";
            verify(Session.openProject(url), "The newly created project reopens under a different preference; lastError " + Session.lastError);
            compare(Session.project.report.embedLibraries, true, "A project's explicit embedded option wins over the new-project preference");
            Session.closeProject();
            Preferences.newReportLibraries = "embedded";
            const existing = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"));
            verify(Session.openProject(existing), "An existing project without html_offline opens under the Embedded preference");
            compare(Session.project.report.embedLibraries, false, "Opening a project with no html_offline reads false independently of Preferences");
            verify(Session.save(), "An unchanged existing project can be saved without adding a default");
            const reportRecord = SettingsProof.fileObservation(existing, "reports/report.edi");
            verify(!reportRecord.error, "The optional saved report record is observed without a read failure");
            verify(reportRecord.exists === false || !/_report\.html_offline/.test(reportRecord.text), "A save never introduces an absent html_offline item");
            Session.project.report.embedLibraries = true;
            compare(Session.project.modified, true, "Changing Embed is an undoable project edit rather than a transient report session option");
            compare(Preferences.newReportLibraries, "embedded", "A report edit leaves the new-project preference unchanged");
            Session.project.undo();
            compare(Session.project.report.embedLibraries, false, "Undo restores the prior project-owned Embed option");
        }
        function test_new_project_rule_migrates_to_projects_without_changing_an_existing_rule() {
            SettingsProof.erase(location, "Projects", "newProjectSuRule");
            SettingsProof.seed(SettingsProof.legacy(location), "Edi.Preferences", "newProjectSuRule", "iucr_99");
            const restored = SettingsProof.restart('import QtQuick; import edi.app; QtObject { property string rule: Preferences.newProjectSuRule }');
            verify(!restored.error, "A fresh production Preferences singleton carries the old new-project rule");
            compare(restored.rule, "iucr_99", "The old two-digit default carries to Projects without silently resetting it");
            compare(SettingsProof.value(location, "Projects", "newProjectSuRule"), "iucr_99", "The migrated default belongs to Projects in the new store");
            verify(Examples.fixture(Session, "pd-neut-cwl_cosio-d20"), "An existing project's own uncertainty rule supplies the independence control");

            const rule = Session.project.suRule;
            const modified = Session.project.modified;
            Preferences.newProjectSuRule = "iucr_99";
            compare(Session.project.suRule, rule, "An existing project's uncertainty rule remains its own after changing the new-project default");
            compare(Session.project.modified, modified, "A new-project preference never modifies an existing project");
        }
        function scanFixture() {
            const url = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/scan_template/project"));
            verify(String(url) !== "", "Selection tests use an owned temporary copy of the independent three-file scan");
            let text = SettingsProof.text(url, "analysis/analysis.edi");
            text += "\n_sequential_fit.template_file all594687.dat\n";
            verify(SettingsProof.write(url, "analysis/analysis.edi", text), "The selection fixture declares an explicit unchanged template dataset");
            return url;
        }
        function selectedFile() {
            return Probe.rows(Session.project.experiments)[Session.project.currentExperimentIndex].file;
        }
        function test_scan_selection_restores_by_filename_data() {
            return [
                {
                    tag: "same-order",
                    reverse: false
                },
                {
                    tag: "reordered",
                    reverse: true
                }
            ];
        }
        function test_scan_selection_restores_by_filename(data) {
            const url = scanFixture();
            verify(Session.openProject(url), "The independent scan opens by its owned absolute project path");
            Session.project.currentExperimentIndex = 2;
            tryCompare(Session.project, "calculating", false, 10000, "The selected third dataset finishes its lazy projection");
            compare(selectedFile(), "all594842.dat", "The selected witness is the third dataset's stable file identity");
            const template = Probe.rows(Session.project.experiments)[Session.project.templateIndex].file;
            Session.closeProject();
            if (data.reverse) {
                const text = SettingsProof.text(url, "analysis/analysis.edi").replace("_sequential_fit.reverse false", "_sequential_fit.reverse true");
                verify(SettingsProof.write(url, "analysis/analysis.edi", text), "The reorder escape changes the listing without changing dataset identities");
            }
            verify(Session.openProject(url), "The same project path reopens after selection and optional reordering");
            tryCompare(Session.project, "calculating", false, 10000, "Restored selection finishes its real dataset projection");
            compare(selectedFile(), "all594842.dat", "A scan selection restores by file name even when the saved row index points at another dataset");
            compare(Probe.rows(Session.project.experiments)[Session.project.templateIndex].file, template, "Restoring a selected dataset never replaces the scan template");
            compare(Session.project.modified, false, "Restoring a view leaves the reopened project unmodified");
        }
        function test_missing_stored_dataset_falls_back_to_the_template_without_a_message() {
            const url = scanFixture();
            verify(Session.openProject(url), "The missing-file selection fixture opens its real scan catalogue");
            Session.project.currentExperimentIndex = 2;
            tryCompare(Session.project, "calculating", false, 10000, "The stored missing-file witness was a real selected dataset");
            compare(selectedFile(), "all594842.dat", "The missing-file witness starts from the file that will be removed");
            const warnings = Session.loadWarnings.count;
            Session.closeProject();
            verify(SettingsProof.remove(url, "experiments/d20_scan/all594842.dat"), "The escape removes only the owned selected data file");
            verify(Session.openProject(url), "The scan reopens with a missing last-selected file");
            tryCompare(Session.project, "calculating", false, 10000, "The template fallback completes its real projection");
            compare(selectedFile(), "all594687.dat", "A missing stored dataset falls back to the unchanged explicitly declared template");
            compare(Session.project.currentExperimentIndex, Session.project.templateIndex, "The fallback is the template dataset rather than an arbitrary stale row");
            compare(Session.loadWarnings.count, warnings, "A missing stored view selection adds no message to the project's existing diagnostics");
            compare(Session.project.modified, false, "The fallback changes the view without modifying the model");
        }
        function test_recent_project_order_and_last_path_live_in_the_projects_store() {
            const urls = [];
            const earlier = RecentProjects.paths().length;
            const copies = [0, 1, 2, 3].map(() => SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/scan_template/project")));
            verify(copies.every(url => String(url) !== ""), "Each recent-project witness is its own copy");
            // A project in the temporary folder is never a recent one, and the copies lie there.
            verify(Session.openProject(copies[3]), "A project in the temporary folder opens");
            compare(RecentProjects.paths().length, earlier, "A project in the temporary folder is no recent project");
            // A start of the app drops temporary projects from the list, so the folder stays moved until that is read.
            verify(SettingsProof.setTemporaryFolder(SettingsProof.emptyDirectory()), "The temporary folder moves away from the copies");
            try {
                for (const url of copies.slice(0, 3)) {
                    verify(Session.openProject(url), "Each recent-project witness opens a different owned absolute path");
                    urls.push(SettingsProof.localPath(url));
                }
                const wanted = urls.slice().reverse();
                let recentFacts = SettingsProof.settingFacts(location, "Projects", "recent");
                tryVerify(() => {
                    recentFacts = SettingsProof.settingFacts(location, "Projects", "recent");
                    return JSON.stringify(Array.from(recentFacts.list).slice(0, 3)) === JSON.stringify(wanted);
                }, 2000, "After Session.openProject returns for C, QSettings Projects/recent contains C B A in " + SettingsProof.localPath(location) + "; initial typed read " + JSON.stringify(recentFacts) + "; wanted " + JSON.stringify(wanted));
                compare(SettingsProof.value(location, "Projects", "last"), urls[2], "After opening C, QSettings Projects/last in " + SettingsProof.localPath(location) + " records its absolute path; actual " + JSON.stringify(SettingsProof.settingFacts(location, "Projects", "last")));
                const restored = SettingsProof.restart('import QtQuick; import edi.app; QtObject { property var paths: RecentProjects.paths() }');
                verify(!restored.error && restored.paths, "A fresh production RecentProjects singleton reloads the history store");
                compare(JSON.stringify(restored.paths.slice(0, 3)), JSON.stringify(wanted), "A fresh engine reads RecentProjects.paths() from Projects/recent; actual " + JSON.stringify(restored.paths) + "; wanted " + JSON.stringify(wanted));
            } finally {
                verify(SettingsProof.setTemporaryFolder(""), "The temporary folder is back in its first place");
            }
        }
        function test_desktop_preferences_exposes_the_store_path_and_reset_actions() {
            const dialog = createTemporaryObject(dialogFactory, surface);
            verify(dialog !== null, "The Preferences store controls belong to the actual dialog");
            Preferences.dialogShown = true;
            tryCompare(dialog, "opened", true, 2000, "Desktop Preferences opens before its store controls are inspected");
            const advanced = findChild(dialog, "preferences.tab.advanced");
            verify(advanced !== null, "The store controls are reached through preferences.tab.advanced; actual " + advanced);
            mouseClick(advanced, advanced.width / 2, advanced.height / 2);
            const path = findChild(dialog, "preferences.settingsPath");
            verify(path !== null, "Advanced exposes the named preferences.settingsPath label; actual " + path);
            compare(path.text, SettingsProof.localPath(location), "preferences.settingsPath.text shows the decoded local app-store path; actual " + JSON.stringify(path.text) + "; wanted " + SettingsProof.localPath(location));
            const folder = findChild(dialog, "preferences.openSettingsFolder");
            const reset = findChild(dialog, "preferences.resetSettings");
            verify(folder !== null && reset !== null, "Advanced exposes preferences.openSettingsFolder and preferences.resetSettings; actual " + JSON.stringify({
                folder: folder !== null,
                reset: reset !== null
            }));
            compare(folder.text, "Open folder", "preferences.openSettingsFolder names its store action; actual " + folder.text);
            compare(reset.text, "Reset to defaults", "preferences.resetSettings names its store action; actual " + reset.text);
        }
    }
}
