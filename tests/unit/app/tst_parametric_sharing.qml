import QtQuick
import QtQuick.Controls
import QtTest
import EasyApplication.Gui.Style as Style
import "NativeTurn.js" as Turn
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import edi.app
import EdiAcceptance 1.0
import PatternPolishAcceptance 1.0
import ReportAcceptance 1.0
import TooltipAcceptance 1.0
import OnboardingAcceptance 1.0

TestCase {
    id: test
    property string gateTurnSelector: ""
    name: "ParametricSharing"
    when: windowShown
    property var window
    property var table
    property bool showConstraints
    property int oldTheme
    property int oldFade
    property real oldAppWidth
    Component {
        id: host
        ApplicationWindow {
            width: 1000
            height: 800
            visible: true
        }
    }
    Component {
        id: group
        ParametersGroup {
            width: 900
            tableViewportHeight: 600
        }
    }
    Component {
        id: peaks
        PeakGroup {}
    }
    function init() {
        gateTurnSelector = Turn.begin(test, Probe);
        showConstraints = Preferences.analysisShowByConstraint;
        oldTheme = Style.Colors.theme;
        // Before: a colour faded for the same second that its check waits, and a late last step failed it.
        // After: a colour changes at once, and the checks ask for the colour a value has in the end.
        oldFade = Style.Times.themeChange;
        Style.Times.themeChange = 0;
        oldAppWidth = AppSizes.appWidth;
        window = host.createObject(null);
        verify(window !== null, "The sharing controls need their real Qt window");
        const source = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/parametric_series/project"));
        verify(Session.openProject(source), "The sharing actor loads its handwritten joint project");
        table = group.createObject(window.contentItem, {
            project: Session.project
        });
        verify(table !== null, "The actor instantiates the production Parameters table");
    }
    function cleanup() {
        if (table)
            table.destroy();
        table = null;
        Preferences.analysisShowByConstraint = showConstraints;
        Style.Colors.theme = oldTheme;
        Style.Times.themeChange = oldFade;
        AppSizes.appWidth = oldAppWidth;
        Session.closeProject();
        if (window)
            window.destroy();
        window = null;
        Probe.releaseScratchProjects();
        Turn.end(gateTurnSelector);
    }
    function members() {
        const rows = Probe.rows(Session.project.parameters);
        const result = ["zeta", "alpha", "third"].map(bank => rows.find(row => row.parameter.blockName === bank && row.parameter.uid === "instrument_profile.broad_gauss_w"));
        verify(result.every(row => row !== undefined), "All three independent experiments expose the same eligible profile parameter");
        return result.map(row => row.parameter);
    }
    function rowIndex(bank, uid, label = "") {
        const list = findChild(table, "parameters.list");
        list.sourceModel.nameFilter = uid.split(".").pop();
        const index = Probe.rows(list.sourceModel).findIndex(row =>
            row.parameter.blockName === bank && row.parameter.uid === uid &&
            (label === "" || row.parameter.rowLabel === label));
        verify(index >= 0, "The Analysis table contains the authored parameter " + bank + "." + uid);
        list.positionViewAtIndex(index, ListView.Contain);
        verify(waitForPolish(list), "The target Analysis row is laid out before interaction");
        return index;
    }
    function waitUntil(condition, timeout) {
        const deadline = Date.now() + timeout;
        while (!condition() && Date.now() < deadline)
            wait(20);
        return condition();
    }
    function shownGroup() {
        const visibleRows = findChild(table, "parameters.list").sourceModel;
        return Probe.rows(visibleRows).filter(row => row.parameter.uid === "instrument_profile.broad_gauss_w")
            .map(row => row.parameter.blockName).sort();
    }
    function badgeFindings(value, ink, sharedMark, surface) {
        verify(value && value.visible && value.text.length > 0, surface + " renders the parameter value");
        tryCompare(value, "color", ink, 1000, surface + " settles to exactly the required value ink");
        // ADR-0116 decision 8 assigns the chain link to sharing and the head and shoulders to a user constraint.
        const shared = Style.Fonts.icon("ed:value-shared");
        const constrained = Style.Fonts.icon("ed:value-user-constraint");
        const expected = sharedMark ? shared : constrained;
        const motifFamily = Style.Fonts.icon("ed:assistant").family;
        if (!shared.text || !constrained.text || shared.text === constrained.text
            || shared.family !== motifFamily || constrained.family !== motifFamily)
            return [surface + " needs distinct chain-link and user-constraint glyphs in the motif font"];
        const marks = [];
        for (const item of Render.texts(value))
            for (const character of item.text.match(/[\uE000-\uF8FF]/g) || [])
                marks.push([item.font.family, character]);
        return marks.length === 1 && marks[0][0] === expected.family && marks[0][1] === expected.text
            ? [] : [surface + " must render exactly the " + (sharedMark ? "chain link" : "head and shoulders") + " motif mark"];
    }
    function checkboxInk(box, description) {
        const indicator = box?.indicator;
        tryVerify(() => indicator && Ui.rendered(indicator) && box.checked && box.enabled
                        && indicator.border.width >= indicator.width / 2 - 0.01,
                  2000, description + " renders a settled, enabled and filled check indicator");
        verify(waitForRendering(indicator), description + " paints its settled indicator");
        // Sample inside the filled square, above the antialiased check glyph.
        return String(PatternProof.pixel(window, indicator, indicator.width / 4, indicator.height / 5));
    }

    // A popup is blended over the page, which rounds a channel by at most one step of 255.
    function samePixel(one, other) {
        const channels = text => [1, 3, 5].map(at => parseInt(text.slice(at, at + 2), 16));
        const wanted = channels(other);
        return one.length === 7 && other.length === 7 && channels(one).every((value, at) => Math.abs(value - wanted[at]) <= 1);
    }

    function tableCheckboxColours(index, ink) {
        const colours = {};
        for (const [part, expected] of [["shared", ink], ["free", Style.Colors.green]]) {
            const box = findChild(table, "parameters." + part + "." + index);
            verify(box && box.indicator, "The wide Analysis table exposes the real " + part + " indicator");
            tryCompare(box.indicator.border, "color", expected, 2000,
                       "The Analysis " + part + " indicator uses its approved palette colour");
            colours[part] = {colour: String(expected), pixel: checkboxInk(box, "Analysis " + part)};
            compare(colours[part].pixel, colours[part].colour,
                    "The visible Analysis " + part + " indicator actually paints its approved fill");
        }
        return colours;
    }

    function popupChecks(cell, popup, editor, colours) {
        const labels = Render.texts(popup.contentItem);
        const sharedTitle = labels.find(item => item.text === "Shared");
        const freeTitle = labels.find(item => item.text === "Free");
        verify(Ui.rendered(sharedTitle) && Ui.rendered(freeTitle),
               "The two checkbox titles are both visible in the real popup");
        const sharedEdge = sharedTitle.mapToItem(popup.contentItem,
            sharedTitle.leftPadding + sharedTitle.contentWidth, 0).x;
        const freeStart = freeTitle.mapToItem(popup.contentItem, freeTitle.leftPadding, 0).x;
        verify(freeStart - sharedEdge >= 1, "The drawn Shared and Free titles have a gap between them");
        for (const part of ["shared", "free"]) {
            const box = Ui.parameterPopupItem(test, cell, popup, part);
            verify(box && box.indicator, "The popup exposes the same parameter's " + part + " control");
            tryVerify(() => String(box.indicator.border.color) === colours[part].colour,
                      2000, "The popup " + part + " fill settles to the actual table colour");
            const popupPixel = checkboxInk(box, "Popup " + part);
            verify(samePixel(popupPixel, colours[part].pixel),
                   "The popup " + part + " paints the same fill pixel as the visible Analysis indicator: "
                   + popupPixel + " and " + colours[part].pixel);
            const frame = box.parent;
            fuzzyCompare(frame.width, frame.height, 1, "The popup " + part + " frame is square");
            fuzzyCompare(frame.height, editor.height, 1, "The popup " + part + " frame matches the input field height");
            const mark = box.indicator.mapToItem(frame, 0, 0, box.indicator.width, box.indicator.height);
            const gaps = [mark.x, mark.y, frame.width - mark.x - mark.width, frame.height - mark.y - mark.height];
            verify(gaps.every(gap => gap >= 0) && Math.max(...gaps) - Math.min(...gaps) <= 1,
                   "The checked indicator has equal space on all four sides of its frame");
        }
    }

    function checkValueSurfaces(bank, uid, sharedMark, themes) {
        const index = rowIndex(bank, uid);
        const cell = findChild(table, "parameters.value." + index);
        verify(cell !== null, "The Analysis table materializes the parameter value");
        const experiments = Probe.rows(Session.project.experiments);
        const experiment = experiments.find(row => row.name === bank || row.blockName === bank);
        verify(experiment && experiment.experiment, "The Experiment peak group uses the same project's experiment");
        const peak = createTemporaryObject(peaks, window.contentItem, {
            y: 625,
            experiment: experiment.experiment
        });
        verify(peak !== null, "The production Experiment peak group loads for the selected experiment");
        const field = findChild(peak, "instrument_profile.broad_gauss_w");
        verify(field !== null, "The Experiment peak group materializes the parameter field");
        compare(field.item, cell.item, "Experiment and Analysis render the same parameter");

        const issues = [];
        for (const dark of themes) {
            window.width = 1000;
            AppSizes.appWidth = window.width;
            table.width = 900;
            const theme = dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            const themeInk = () => sharedMark ? AppColors.shared : Style.Colors.textReadOnly;
            verify(SettingsProof.beginAnimationClock(), "The theme transition uses the test animation clock");
            try {
                Style.Colors.theme = theme;
                tryCompare(Style.Colors, "isDarkPalette", dark, 1000, "The selected palette is active");
                verify(SettingsProof.stepAnimationClock(1), "The palette transition starts");
                tryVerify(() => SettingsProof.stepAnimationClock(100) &&
                    [cell, field].every(value => String(value.color) === String(themeInk())), 2000,
                    "Both rendered value inks reach the exact active theme token while the clock is still advancing");
            } finally {
                SettingsProof.endAnimationClock();
            }
            const ink = themeInk();
            if (sharedMark)
                verify(ink.b > ink.g && ink.g > ink.r, "The Shared token is indigo in the active theme");
            const mode = dark ? " in dark mode" : " in light mode";
            const meaning = sharedMark ? /Shared: one value for 3 experiments/ : /Set by a user constraint/;
            for (const [value, surface] of [[cell, "Analysis value cell"], [field, "Experiment value field"]]) {
                issues.push(...badgeFindings(value, ink, sharedMark, surface + mode));
                const point = Ui.clickPoint(value);
                verify(point && TooltipClock.movePointer(value, point.x, point.y),
                       surface + " is exposed to hover" + mode);
                let tooltip;
                tryVerify(() => {
                    tooltip = SettingsProof.tooltipObjects(value).find(tip =>
                        TooltipClock.isTooltip(tip) && meaning.test(tip.text));
                    return tooltip && (tooltip.visible || TooltipClock.arm(tooltip));
                }, 1000, surface + " requests its mark tooltip on hover" + mode);
                if (!tooltip.visible)
                    verify(TooltipClock.advance(tooltip.delay), surface + " processes the normal hover timer" + mode);
                tryCompare(tooltip, "visible", true, 1000,
                           surface + " names its own mark in the displayed tooltip" + mode);
            }
            const kind = sharedMark ? "shared" : "constraint";
            // A narrow table can clip its indicator as the popup remains fully visible.
            const checkboxColours = sharedMark ? tableCheckboxColours(index, ink) : null;
            for (const width of [1000, 360]) {
                window.width = width;
                AppSizes.appWidth = width;
                table.width = Math.min(900, width);
                verify(waitForPolish(table), "Analysis and the parameter popup use the tested viewport width");
                const row = rowIndex(bank, uid);
                const target = findChild(table, "parameters.value." + row);
                const popup = Ui.parameterPopup(test, target);
                const editor = Ui.parameterValue(test, target, popup);
                compare(editor.readOnly, !sharedMark, "Only the shared value is editable inside the marked popup");
                Ui.focusParameter(test, editor);
                Ui.checkPopupValueMark(test, target, popup, editor, kind);
                if (sharedMark)
                    popupChecks(target, popup, editor, checkboxColours);
                const labelTarget = Ui.clickPoint(editor);
                verify(labelTarget && TooltipClock.movePointer(editor, labelTarget.x, labelTarget.y),
                       "The popup's own Value field accepts hover");
                let explanation;
                tryVerify(() => {
                    explanation = SettingsProof.tooltipObjects(editor).find(tip =>
                        TooltipClock.isTooltip(tip) && meaning.test(tip.text));
                    return explanation && (explanation.visible || TooltipClock.arm(explanation));
                }, 1000, "The hovered popup field requests the mark's own explanation");
                if (!explanation.visible)
                    verify(TooltipClock.advance(explanation.delay), "The popup's explanation follows the hover clock");
                tryCompare(explanation, "visible", true, 1000, "Hovering Value shows the mark's words");
                keyClick(Qt.Key_A, Qt.ControlModifier);
                const number = editor.text;
                verify(number !== "" && !/[\uE000-\uF8FF]/.test(number),
                       "The Value editor's editable string excludes the mark");
                compare(editor.selectedText, number, "Selecting all in Value selects only its number");
                keyClick(Qt.Key_C, Qt.ControlModifier);
                tryVerify(() => OnboardingProbe.clipboard() === number, 1000,
                          "Copying Value places just the number on the clipboard");
                if (sharedMark) {
                    const typed = "0.123456789012345";
                    for (const character of typed)
                        keyClick(character === "." ? Qt.Key_Period : Qt.Key_0 + Number(character));
                    compare(editor.text, typed, "Typing replaces the selected number without altering the mark or unit");
                    Ui.checkPopupValueMark(test, target, popup, editor, kind);
                    keyClick(Qt.Key_Escape);
                    tryCompare(popup, "visible", false, 2000, "Escape closes the popup without committing the long draft");
                } else {
                    keyClick(Qt.Key_9);
                    compare(editor.text, number, "A constrained value refuses typed input without dropping its mark");
                    Ui.checkPopupValueMark(test, target, popup, editor, kind);
                    popup.close();
                    tryCompare(popup, "visible", false, 2000, "The read-only popup closes before changing theme");
                }
            }
        }
        return issues;
    }
    function checkSharedValueSurfaces(dark) {
        const parameter = members()[1];
        parameter.shared = true;
        parameter.free = true;
        parameter.value = 0.123456789012345;
        verify(parameter.shared && parameter.free, "The selected experiment owns one checked Shared and Free value");
        const issues = checkValueSurfaces("alpha", "instrument_profile.broad_gauss_w", true, [dark]);
        verify(issues.length === 0, "Shared values show an indigo link glyph after the value\n" + issues.join("\n"));
    }
    function test_shared_value_mark_surfaces_light() {
        checkSharedValueSurfaces(false);
    }
    function test_shared_value_mark_surfaces_dark() {
        checkSharedValueSurfaces(true);
    }
    function test_group_edits_and_undo() {
        let parameters = members();
        parameters.forEach((parameter, index) => {
            parameter.free = false;
            parameter.value = 0.3 + index;
        });
        compare(shownGroup(), ["alpha", "third", "zeta"], "The Analysis table initially includes all distinct copies");
        const uid = "instrument_profile.broad_gauss_w";
        const alpha = rowIndex("alpha", uid);
        const sharedBox = findChild(table, "parameters.shared." + alpha);
        verify(sharedBox && sharedBox.enabled, "The selected member has a usable Shared checkbox");
        const ordinaryValue = findChild(table, "parameters.value." + alpha);
        verify(ordinaryValue && !/[\ue000\ue001\uf0c1\uf52c]/.test(ordinaryValue.text),
            "An ordinary fixed value has neither status badge");
        mouseClick(sharedBox, sharedBox.width / 2, sharedBox.height / 2);
        tryVerify(() => JSON.stringify(shownGroup()) === JSON.stringify(["alpha"]), 2000,
            "Only the clicked member remains on the Analysis page");
        const survivor = rowIndex("alpha", uid);
        // Before: the cell was looked up once, and a table that has just dropped two rows may use it again or drop it.
        // After: each try asks for the cell shown now, and a failure says what it found.
        const shownValue = () => findChild(table, "parameters.value." + survivor);
        const turned = waitUntil(() => String(shownValue()?.color) === String(AppColors.shared), 1000);
        const sharedValue = shownValue();
        verify(sharedValue !== null, "The surviving member has a rendered value cell");
        verify(turned, "The retained fixed value uses the Shared indigo " + AppColors.shared + "; its colour is "
            + sharedValue.color + ", its text '" + sharedValue.text + "', the row is shared: "
            + Probe.rows(findChild(table, "parameters.list").sourceModel)[survivor]?.parameter.shared);
        parameters.forEach(parameter => {
            compare(parameter.shared, true, "Shared includes the unassigned third experiment");
            compare(parameter.free, false, "Checking Shared preserves a fixed group");
            compare(parameter.value, 1.3, "The clicked member supplies the common value");
        });
        Session.project.undo();
        tryVerify(() => shownGroup().length === 3, 2000, "Undo restores the three separate Analysis rows");
        parameters = members();
        parameters.forEach((parameter, index) => {
            compare(parameter.shared, false, "One undo restores every member sharing flag");
            compare(parameter.value, 0.3 + index, "One undo restores the distinct member values");
        });
        parameters[2].shared = true;
        parameters[1].free = true;
        parameters.forEach(parameter => compare(parameter.free, true, "The Free edit updates the whole shared group"));
        const freeValue = findChild(table, "parameters.value." + rowIndex("third", uid));
        verify(freeValue !== null, "Analysis materializes the free shared value");
        compare(freeValue.color, AppColors.shared, "Free leaves a shared value indigo");
        Session.project.undo();
        parameters = members();
        parameters.forEach(parameter => {
            compare(parameter.free, false, "One undo restores the whole group Free flag");
            compare(parameter.shared, true, "Undoing Free retains Shared");
        });
    }
    function test_click_shared_uses_any_free_and_the_clicked_value() {
        const parameters = members();
        parameters.forEach((parameter, index) => {
            parameter.free = index === 0;
            parameter.value = 0.3 + index;
        });
        const row = rowIndex("alpha", "instrument_profile.broad_gauss_w");
        const box = findChild(table, "parameters.shared." + row);
        verify(box && box.enabled, "The fixed middle copy has an actionable Shared checkbox");
        mouseClick(box, box.width / 2, box.height / 2);
        tryVerify(() => parameters.every(parameter => parameter.shared), 2000,
            "Pointer input shares all three eligible copies");
        parameters.forEach(parameter => {
            compare(parameter.free, true, "A free copy makes the newly shared group free");
            compare(parameter.value, 1.3, "The clicked fixed copy still supplies the common value");
        });
        compare(shownGroup(), ["alpha"], "The clicked row remains as the visible group owner");
        Session.project.undo();
        const restored = members();
        compare(restored.map(parameter => parameter.free), [true, false, false],
            "Undo restores each copy's original Free state");
        compare(restored.map(parameter => parameter.value), [0.3, 1.3, 2.3],
            "Undo restores each original value");
    }
    function test_bulk_shared_is_one_undo() {
        const parameters = members();
        verify(Session.project.setParametersShared([parameters[1], parameters[2]], true), "The bulk operation accepts eligible visible members");
        parameters.forEach(parameter => compare(parameter.shared, true, "Bulk sharing includes every member of the selected group"));
        Session.project.undo();
        members().forEach(parameter => compare(parameter.shared, false, "Bulk sharing is one undo step even with duplicate group members"));
    }
    function test_unshareable_rows_explain_why() {
        const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/parametric_series/project"));
        const analysis = SettingsProof.text(root, "analysis/analysis.edi");
        verify(SettingsProof.write(root, "analysis/analysis.edi", analysis +
            '\nloop_\n_alias.id\n_alias.parameter_unique_name\n' +
            'dependent zeta.instrument_profile.broad_gauss_w\nsource alpha.instrument_profile.broad_gauss_w\n' +
            'loop_\n_constraint.id\n_constraint.expression\nwidth_tie "dependent = source * 2"\n'),
            "The private project declares a named constraint on the first member");
        const experiment = SettingsProof.text(root, "experiments/2_third.edi");
        const missing = experiment.replace(/^1 12 2$/m, "9 12 2");
        verify(missing !== experiment && SettingsProof.write(root, "experiments/2_third.edi", missing),
            "The third experiment has no background coefficient with the paired id");
        table.project = null;
        verify(Session.openProject(root), "The app opens the private constraint and incomplete-group witness");
        table.project = Session.project;

        Preferences.analysisShowByConstraint = false;
        verify(!shownGroup().includes("zeta"), "Analysis initially hides the user-dependent copy");
        Preferences.analysisShowByConstraint = true;
        const badgeIssues = checkValueSurfaces("zeta", "instrument_profile.broad_gauss_w", false, [false, true]);
        for (const bank of ["zeta", "alpha", "third"]) {
            const index = rowIndex(bank, "instrument_profile.broad_gauss_w");
            const box = findChild(table, "parameters.shared." + index);
            verify(box && !box.enabled, "A dependent copy disables Shared for the whole group");
            verify(box.ToolTip.text.includes("width_tie"), "The disabled checkbox names the actual user constraint");
        }
        const orphan = rowIndex("zeta", "background.intensity", "1");
        const box = findChild(table, "parameters.shared." + orphan);
        verify(box && !box.enabled, "An incomplete group has a disabled Shared checkbox");
        verify(/not in every experiment/i.test(box.ToolTip.text), "The incomplete group tooltip explains its missing counterpart");
        verify(badgeIssues.length === 0, "Constrained values use read-only ink and show a user-constraint mark\n" + badgeIssues.join("\n"));
    }
    function test_column_follows_fitting_mode() {
        compare(table.sharedShown, true, "Joint mode shows the Shared column");
        const shared = findChild(table, "parameters.sharedHeader");
        const free = findChild(table, "parameters.freeHeader");
        verify(shared && free && shared.visible && free.visible, "The real table lays out both visible headers");
        verify(shared.mapToItem(table, shared.width, 0).x <= free.mapToItem(table, 0, 0).x,
            "Shared is to the left of Free");
        const freeBox = findChild(table, "parameters.free.0");
        const sharedBox = findChild(table, "parameters.shared.0");
        verify(freeBox && sharedBox, "A materialized parameter row exposes both checkboxes");
        compare(String(freeBox.color), String(Style.Colors.green), "The Free checkbox uses the free-value green");
        compare(String(sharedBox.color), String(AppColors.shared), "The Shared checkbox uses its own colour");
        verify(String(sharedBox.color) !== String(freeBox.color), "Shared and Free are visually distinct");
        Session.project.analysis.fittingMode = "independent";
        compare(table.sharedShown, false, "Independent mode hides the Shared column");
        Session.project.analysis.fittingMode = "joint";
        compare(table.sharedShown, true, "Returning to Joint restores the Shared column");
    }
}
