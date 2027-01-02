// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "ApprovedPalette.js" as Approved
import QtQuick.Window
import QtTest
import "ExampleProjects.js" as Examples
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import EasyApplication.Gui.Globals as Globals
import "../../fixtures/scan_views/input.js" as Input

Item {
    id: surface
    width: 1200
    height: 900
    Component {
        id: evolutionFactory
        EvolutionChart {
            width: 1000
            height: 600
        }
    }
    Component {
        id: emptyFactory
        EmptyStateLabel {
            text: "No structures defined"
        }
    }
    Component {
        id: statusFactory
        StatusBar {
            width: 1150
            height: 40
        }
    }
    Component {
        id: stackedFactory
        ScanViewChart {
            mode: "stacked"
            shown: true
            width: 1000
            height: 600
        }
    }
    TestCase {
        name: "ReportChartAmendments"
        when: windowShown
        property int savedPage
        property int savedTheme
        property string savedScheme
        function initTestCase() {
            savedTheme = Style.Colors.theme;
            savedPage = Globals.Vars.appBarCurrentIndex;
            surface.Window.window.width = surface.width;
            surface.Window.window.height = surface.height;
        }
        function init() {
            savedScheme = Preferences.colourScheme;
        }
        function cleanup() {
            Session.closeProject();
            Preferences.colourScheme = savedScheme;
            Style.Colors.theme = savedTheme;
            Globals.Vars.appBarCurrentIndex = savedPage;
        }
        function test_unfitted_evolution_has_every_free_parameter_and_no_axes() {
            verify(Examples.fixture(Session, "pd-neut-cwl_cosio-d20_scan-3f"), "The committed three-file scan opens without fitting");
            compare(Session.project.evolution.parameters.count, 39, "The unfitted cosio evolution selector lists all 39 free parameters");
            compare(Session.project.evolution.count, 0, "No evolution point is fabricated before a dataset is fitted");
            const chart = createTemporaryObject(evolutionFactory, surface, {
                project: Session.project
            });
            const reference = createTemporaryObject(emptyFactory, surface);
            verify(chart !== null && reference !== null && waitForPolish(chart), "The real Evolution chart lays out its unfitted state");
            const message = Render.texts(chart).find(item => item.text === "No fitted results yet");
            verify(message !== undefined, "An unfitted Evolution chart shows the declared empty-state message");
            compare(message.font.family, reference.font.family, "Evolution uses the standard empty-state font");
            compare(message.font.pixelSize, reference.font.pixelSize, "Evolution uses the standard empty-state size");
            compare(message.color, reference.color, "Evolution uses the standard empty-state colour");
            const view = findChild(chart, "evolution.view");
            verify(view !== null && !view.visible, "Evolution draws no axes until a fitted point exists");
        }
        function test_palette_functions_follow_data_for_few_and_many_patterns_data() {
            const rows = [];
            for (const dark of [false, true])
                for (const scheme of Approved.activeSchemes)
                    for (const count of [3, 100])
                        rows.push({
                            tag: scheme + "-" + count + (dark ? "-dark" : "-light"),
                            dark: dark,
                            scheme: scheme,
                            count: count
                        });
            return rows;
        }
        function test_palette_functions_follow_data_for_few_and_many_patterns(data) {
            const dense = data.count === 100;
            if (dense) {
                const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/scan_template/project"));
                Input.dense(SettingsProof, root, false, data.count);
                verify(Session.openProject(root), "The palette gate opens one real scan with a hundred independently named files");
                const names = Probe.rows(Session.project.experiments).map(row => String(row.file).split("/").pop());
                const expectedNames = Array.from({length: data.count}, (_, i) => "row_" + String(i).padStart(3, "0") + ".dat");
                compare(names, expectedNames, "The hundred datasets retain their independent file identities in scan order");
            } else {
                verify(Session.createProject("palette_witness", "Independent empty experiments"), "The palette gate creates a real project without calculated data");
                for (let i = 0; i < data.count; ++i)
                    verify(Session.project.createExperiment(), "Each of the three named experiments gets its own palette position");
                compare(Session.project.experiments.count, data.count, "The three pattern places belong to three actual experiments");
            }
            for (let i = Session.project.structures.count; i < 5; ++i)
                verify(Session.project.createStructure(), "The icon witness creates each actual structure identity before checking its colour");
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            Approved.setScheme(Preferences, data.scheme);
            const palette = Approved.activeColours(SettingsProof, data.scheme, data.dark);
            const structurePositions = dense ? [2, 3, 4, 5, 6] : [2, 3, 4, 6, 7];
            compare(Session.project.structures.count, structurePositions.length, "All five real structure icons reach their independent categorical reference");
            for (let i = 0; i < structurePositions.length; ++i)
                compare(String(AppColors.structure(i)).toLowerCase(), palette[structurePositions[i]], "Structure icons consume their independently assigned positions");

            if (dense) {
                const chart = createTemporaryObject(stackedFactory, surface, {project: Session.project});
                verify(chart !== null, "The dense scan reaches the real Stacked drawing");
                compare(chart.scan.count, data.count, "The Stacked scan model contains every independently identified file");
                const layer = findChild(chart, "scanView.stacked.layer");
                verify(layer !== null, "The dense scan exposes its live Stacked layer");
                tryVerify(Ui.kept(() => layer.drawnDatasetCount > 0 && waitForRendering(chart)), 8000, "The Stacked scan layer has a finished frame with real measured data");
                const expected = Approved.patternColours(SettingsProof, data.scheme, data.count, data.dark, structurePositions);
                const actual = Array.from({length: data.count}, (_, i) => String(layer.colourOf(i)).toLowerCase());
                compare(actual, expected, "The real Stacked layer gives all hundred files the independently computed Oklab shades in file order");
            } else {
                const actual = Array.from({length: data.count}, (_, i) => String(AppColors.experiment(i)).toLowerCase());
                compare(actual, [palette[0], palette[1], palette[5]], "Three experiments take the two reserved positions and the first shared position");
            }
        }

        function test_scan_summary_uses_ui_font_size_and_equal_digit_slots() {
            verify(Examples.fixture(Session, "pd-neut-cwl_cosio-d20_scan-3f"), "A real three-file scan supplies the status-bar summary");
            Globals.Vars.appBarCurrentIndex = 4;
            verify(SettingsProof.publishScanSummary(Session.project), "Hand-declared scan counts reach the actual FitViewModel summary consumer");
            const bar = createTemporaryObject(statusFactory, surface);
            verify(bar !== null && waitForPolish(bar), "The real status bar lays out the completed scan summary");
            // Before: a combined valuePart. After the owner's icon/key/value items,
            // observe the actual counter's DigitText and each of its rendered cells.
            const text = Render.descendants(bar).find(item => item.objectName === "statusBar.fit.value" && item.text === "160");
            verify(text !== undefined && text.visible, "The font gate reaches the drawn scan counter in its actual status item");
            compare(text.font.family, Style.Fonts.fontFamily, "The scan summary uses the application's regular UI font");
            compare(text.font.pixelSize, Style.Sizes.fontPixelSize, "The scan summary has the same font size as the status bar's left items");
            const digits = Render.texts(text).filter(item => /^[0-9]$/.test(item.text));
            verify(digits.length > 1, "The actual summary reaches multiple rendered digit slots");
            for (const digit of digits)
                compare(digit.width, digits[0].width, "Every scan counter digit occupies the same logical width to prevent jitter");
        }
    }
}
