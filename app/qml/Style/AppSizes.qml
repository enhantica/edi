// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton

import QtQuick

import EasyApplication.Gui.Style as EaStyle

// edi's own layout values, in one place: each is taken from easydiffractionbeta's QML and expressed in
// the base's font size, so the pages carry no bare numbers. Fonts come only from the base's EaStyle
// tokens, colours from those and AppColors.
QtObject {
    readonly property real unit: EaStyle.Sizes.fontPixelSize
    // The status bar's two spacings, the same for every item on both sides (the owner, 2026-12-11): between an item's
    // icon and its text, and between items, in whole pixels.
    readonly property real statusIconSpacing: Math.round(unit * 0.5)
    readonly property real statusItemSpacing: Math.round(unit * 1.2)
    readonly property real assistantDefaultWidth: unit * 30
    readonly property real assistantMinimumWidth: unit * 23
    readonly property real assistantMaximumWidth: unit * 48
    readonly property real assistantMainMinimumWidth: unit * 40
    // The original composer's Stop circle, shared by the status controls.
    readonly property real assistantIconExtent: EaStyle.Sizes.toolButtonHeight * 0.75
    readonly property real assistantControlBorderWidth: 1 // The existing status eye/Success outline.
    // Borderless working glyphs match the eye circle's inner diameter.
    readonly property real assistantIndicatorExtent: Math.max(0, assistantIconExtent - 2 * assistantControlBorderWidth)

    // The wordmark's mark (Components/Wordmark.qml; its name is 0.4309 of it): easydiffractionbeta's 5 units,
    // the same on Home and in About (WordmarkWithVersion, edi ADR-0017 §1).
    readonly property real homeMarkDiameter: unit * 5

    // The smallest app area every page is made for (ADR-0103 decision 3): the desktop window cannot be made smaller,
    // and the browser's page shows only a request to make it larger below it (Main.qml). In logical pixels.
    readonly property int minimumAppWidth: 360
    readonly property int minimumAppHeight: 600
    // The window's width (Main.qml binds it) and its range, the one width test every layout reads (ADR-0103
    // decision 1): compact below 600, medium to 1024, expanded to 1600, large above; a boundary belongs to the upper.
    property real appWidth: 1280
    // The room between the app bar's buttons and the width of the workflow tabs with their names, set by the window.
    property real appBarRoom: Number.MAX_VALUE
    property real appBarNames: 0
    readonly property string range: appWidth < 600 ? "compact" : appWidth < 1024 ? "medium" : appWidth < 1600 ? "expanded" : "large"
    readonly property bool compact: range === "compact"
    // Where the first button starts under macOS' window buttons, set by the window; -1 without them.
    property real barLeftInset: -1
    // The app bar's gaps between its icons, from the room there is (ADR-0103 decision 2): between two buttons, two pages,
    // a button and a page, and at the window's edges. In a narrow window they shrink evenly from the full ones to the
    // narrow ones, which suit a window of 360 px, then to the least, which leave a button 24 px to press; only then do the
    // page icons shrink, down to the buttons' size.
    readonly property var bar: {
        const button = EaStyle.Sizes.mediumIconPixelSize;
        const page = EaStyle.Sizes.largeIconPixelSize;
        const buttons = compact ? 5 : 8;
        const under = barLeftInset >= 0;
        const between = EaStyle.Sizes.toolButtonHeight - button;
        const pages = Math.round(EaStyle.Sizes.fontPixelSize * 2.8) - page;
        const full = [between, pages, Math.round(EaStyle.Sizes.fontPixelSize * 0.4) + (between + pages) / 2, EaStyle.Sizes.fontPixelSize + between / 2];
        const narrow = [5, 11, 14, 8];
        const least = [Math.max(2, 24 - button), 2, 4, 4];
        const sum = gaps => (buttons - 2 + (under ? 0.5 : 0)) * gaps[0] + 5 * gaps[1] + 2 * gaps[2] + (under ? 1 : 2) * gaps[3];
        const room = appWidth - Math.max(0, barLeftInset) - buttons * button - 6 * page;
        const [from, to] = room >= sum(narrow) ? [narrow, full] : [least, narrow];
        const share = Math.max(0, Math.min(1, (room - sum(from)) / (sum(to) - sum(from))));
        const gaps = from.map((gap, index) => gap + (to[index] - gap) * share);
        return {
            "button": Math.floor(gaps[0]),
            "page": Math.floor(gaps[1]),
            "part": gaps[2],
            "margin": gaps[3],
            "pageIcon": Math.max(button, Math.min(page, page + Math.floor((room - sum(least)) / 6)))
        };
    }
    // Below this width the window shows either the main view or the sidebar (AppState.sideShown): the narrowest window whose main view, beside the sidebar,
    // still holds the widest main-view tab bar (the Analysis page's seven tabs) on one line, so no tabs overlap and no
    // chart gets narrower than its tabs (the owner, 2026-11-21). 800 until the pages report their tab bars.
    property var mainTabsWidths: ({})
    readonly property real mainTabsWidth: Math.max(0, ...Object.values(mainTabsWidths))
    // Each page's widest bar so far with the tabs it has now, `tabs`: the bold name of the selected tab moves it by a
    // fraction of a pixel, which must not move the switch back and forth. Other tabs start anew, so a pattern opened
    // after a scan has the room its own bar needs. Between two projects, without `tabs`, the widest bar stays.
    property var mainTabsListed: ({})
    function noteMainTabs(page: string, width: real, tabs: string) {
        const other = tabs !== "" && (mainTabsListed[page] ?? "") !== tabs;
        if (other)
            mainTabsListed[page] = tabs;
        if (other ? mainTabsWidths[page] === width : (mainTabsWidths[page] ?? 0) >= width)
            return;
        const next = Object.assign({}, mainTabsWidths);
        next[page] = width;
        mainTabsWidths = next;
    }
    // The least heights of a pattern's main pane and of its residual in a low window, where it holds them (the owner,
    // 2026-11-24).
    readonly property real paneMinimum: 120
    readonly property real residualMinimum: 40
    // A plot lower or narrower than this, four lines of text, cannot be read: a tutorial step on it frames its view and asks
    // for a larger window (TutorialPanel.lacksRoom).
    readonly property real readablePlot: EaStyle.Sizes.fontPixelSize * 4
    // A lone control in a sidebar group (a combo box alone on its row): the sidebar's width, at most about 30 em, so a
    // wide window does not stretch a short choice across the whole sidebar (the owner, 2026-11-21).
    readonly property real loneControlWidth: Math.min(EaStyle.Sizes.sideBarContentWidth, Math.round(EaStyle.Sizes.fontPixelSize * 30))
    readonly property int switchWidth: {
        if (!(mainTabsWidth > 0))
            return 800;
        // The main view's own margin on each side, and the sidebar's border.
        const needed = mainTabsWidth + EaStyle.Sizes.fontPixelSize * 2 + EaStyle.Sizes.borderThickness;
        // And the sidebar, half the window there, holds the parameter table's base columns (Name, Value, s.u., Free):
        // the smallest landscape window shows them (ADR-0103 decision 3).
        // The fixed base, as the fixed full width: no project's table moves it, only the tabs its pages show.
        const base = sideBarBaseWidth;
        for (let width = 600; width < 2560; ++width) {
            // Two pixels over the base: its widths are fractional and the steps rounded, so at exactly the base the row
            // could reach a pixel past the table.
            // The widest the sidebar may be there, not the shown page's width: a page of narrow tables keeps the
            // switch where the parameter table puts it.
            if (width - sideBarMaximumFor(width) >= needed && sideBarMaximumFor(width) >= base + 2)
                return width;
        }
        return 2560;
    }
    readonly property bool oneSide: appWidth < switchWidth
    // Auto's full width: one value from the fonts and the parameter table's column model alone, the same on every page
    // and for every project, never moved by a page switch, a project, a fit or a table measuring (the owner,
    // 2026-11-23, "Auto is one fixed width per window size"). It is the parameter table's width before a fit: the row
    // number, a name at its typical budget, Start, Value and s.u. as a fitted value reads, the unit, Change, Min, Max
    // and Free, with the column spacings, the table's padding and the sidebar's insets. A page with narrower tables
    // shows the spare as its tables' rules place it.
    readonly property real sideBarDefaultFull: Math.round(EaStyle.Sizes.fontPixelSize * 52)
    readonly property FontMetrics autoBold: FontMetrics {
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
        font.bold: true
    }
    readonly property FontMetrics autoPlain: FontMetrics {
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.fontPixelSize
    }
    readonly property FontMetrics autoUnits: FontMetrics {
        font.family: EaStyle.Fonts.fontFamily
        font.pixelSize: EaStyle.Sizes.textMinorPixelSize
    }
    // What the gap before a field's unit may give to a number with no other room: all but 2 px, and nothing where the unit
    // begins with a digit, which would read as the number's own.
    function unitGapSpare(unit: string): real {
        return unit === "" || /^[0-9]/.test(unit) ? 0 : Math.max(0, EaStyle.Sizes.fontPixelSize * 0.5 - 2);
    }
    // A parameter field's least readable width beside its unit: a value at four significant digits with its sign, or the
    // shortest form of a very small one, free and so in bold, whichever is wider, and the field's paddings
    // (ParamTextField), less what the gap before the unit gives to such a number. The power's three raised signs are
    // measured as the ones PT Sans has, so the columns are the same on every system. A row of fields keeps every field
    // at least this wide, wrapping into even rows (six as three and three) rather than cropping a number (the owner,
    // 2026-11-23, "field rows reduce precision, then wrap").
    function fieldMinimumFor(unit: string): real {
        const small = autoBold.advanceWidth("-8×10¹¹¹") + autoUnits.advanceWidth(unit) + EaStyle.Sizes.fontPixelSize * (unit === "" ? 1.25 : 1.75) - unitGapSpare(unit);
        return Math.max(fieldWidthFor("-0.000", unit), Math.ceil(small));
    }
    // The width that shows `text` whole beside its unit.
    function fieldWidthFor(text: string, unit: string): real {
        return Math.ceil(autoPlain.advanceWidth(text) + autoPlain.advanceWidth(" " + unit) + EaStyle.Sizes.fontPixelSize * 1.5);
    }
    // The columns a row of `count` fields takes: `most` where each is still at least fieldMinimumFor(unit) wide, else the most
    // even rows that are (one field a row at the narrowest).
    function fieldColumns(count: int, most: int, width: real, spacing: real, unit: string): int {
        return fieldColumnsOf(count, most, width, spacing, fieldMinimumFor(unit));
    }
    // The columns of a row in a group whose rows share `shared` columns: all of them where each field is at least `least`
    // wide, else every second or third edge of the same grid, so the rows still stand in line (one field a row at the
    // narrowest).
    function alignedColumns(shared: int, width: real, spacing: real, least: real): int {
        for (let columns = shared; columns > 1; --columns)
            if (shared % columns === 0 && (width - (columns - 1) * spacing) / columns >= least)
                return columns;
        return 1;
    }
    // The same as fieldColumns for fields that need at least `least`.
    function fieldColumnsOf(count: int, most: int, width: real, spacing: real, least: real): int {
        const fits = columns => (width - (columns - 1) * spacing) / columns >= least;
        if (fits(most))
            return most;
        for (let columns = Math.min(most - 1, count); columns > 1; --columns) {
            const even = Math.ceil(count / Math.ceil(count / columns));
            if (fits(even))
                return even;
        }
        return 1;
    }
    // The mark after a shared or constrained value (ValueMark): one glyph of the icon face at the small icon size. The
    // Value column holds it besides the value, never the Start column (the owner, 2026-12-08).
    readonly property real valueBadgeSpace: Math.ceil(markMetrics.advanceWidth(EaStyle.Fonts.icon("ed:value-shared").text))
    // The room after a value at the right of its cell for its list's arrow (SearchableComboBox): a small gap, then the arrow,
    // which is five eighths of its size wide.
    readonly property real listArrowRoom: EaStyle.Sizes.fontPixelSize * 0.45 + EaStyle.Sizes.smallIconPixelSize * 0.625
    readonly property FontMetrics markMetrics: FontMetrics {
        font.family: EaStyle.Fonts.icon("ed:value-shared").family
        font.pixelSize: EaStyle.Sizes.smallIconPixelSize
    }
    readonly property real autoValueColumn: Math.ceil(autoBold.advanceWidth("-0.00000")) + 2 * tableCellMargin
    readonly property real autoUncertaintyColumn: Math.ceil(autoPlain.advanceWidth("0.00000")) + 2 * tableCellMargin
    // A change of any size stays whole: at last a digit and its power of ten, over the cell's left margin.
    readonly property real autoChangeColumn: Math.ceil(Math.max(autoPlain.advanceWidth("\u2212100.0%"), autoPlain.advanceWidth("\u22120\u00d710\u2070\u2070%") - tableCellMargin)) + 2 * tableCellMargin
    // As the parameter table sizes them: the bounds at their title or an infinite bound, the unit at deg² less the pull
    // that draws it one space after its value, the row number at two digits in bold, the Free column at its title and
    // arrow with its paddings (ParametersGroup.freeColumnWidth).
    readonly property real autoBoundColumn: Math.ceil(Math.max(autoPlain.advanceWidth("Max"), autoPlain.advanceWidth("-inf"))) + 2 * tableCellMargin
    readonly property real autoIndexColumn: Math.ceil(autoBold.advanceWidth("99")) + tableCellMargin * 2
    readonly property real autoFreeColumn: Math.ceil(unit * 1.35 + tableCellMargin + autoPlain.advanceWidth("Free"))
    // The Shared column, as Free's with its own title, and the room it adds while the Parameters table shows it (Joint
    // and Parametric): Auto and Full grow by it so no other column gives way.
    property bool sharedColumnShown: false
    readonly property real autoSharedColumn: Math.ceil(unit * 1.35 + tableCellMargin + autoPlain.advanceWidth("Shared"))
    readonly property real sharedColumnRoom: sharedColumnShown ? autoSharedColumn + EaStyle.Sizes.tableColumnSpacing : 0
    readonly property real autoUnitColumn: Math.ceil(autoPlain.advanceWidth("deg\u00b2") - Math.max(0, tableCellMargin + EaStyle.Sizes.tableColumnSpacing - autoPlain.advanceWidth(" "))) + tableCellMargin
    // The table's padding and border, and the sidebar's own insets around it.
    readonly property real autoChrome: EaStyle.Sizes.groupBoxSpacing + EaStyle.Sizes.sideBarPadding + 2 * EaStyle.Sizes.tableColumnSpacing + 2 * EaStyle.Sizes.borderThickness
    // The name column's budget at the Auto stop: the widest name, icons included, of the bundled examples (W5):
    // 156 px, 11.14 em at the 14 px font, over 23 of them (the scan and synthetic series, which download, left out;
    // the e58-names check, 2026-11-23), with the cell's margins (T1).
    readonly property real nameBudget: Math.ceil(unit * 11.15) + 2 * tableCellMargin
    // Every column; and the base the narrowest window keeps (the row number, Name, Value, its unit, s.u. and Free).
    readonly property real sideBarFullWidth: Math.ceil(autoIndexColumn + nameBudget + 2 * autoValueColumn + valueBadgeSpace + autoUncertaintyColumn + autoUnitColumn + autoChangeColumn + 2 * autoBoundColumn + autoFreeColumn + 9 * EaStyle.Sizes.tableColumnSpacing + autoChrome + sharedColumnRoom)
    readonly property real sideBarBaseWidth: Math.ceil(autoIndexColumn + nameBudget + autoValueColumn + valueBadgeSpace + autoUncertaintyColumn + autoUnitColumn + autoFreeColumn + 5 * EaStyle.Sizes.tableColumnSpacing + autoChrome)
    // The narrower widths the sidebar's width button names (SideBarWidthButton), each the full width less the columns
    // it leaves out of the Parameters table (noteSideBarSteps): {bounds, values, compact}.
    // How long a sidebar group folds or unfolds and its chevron turns (SideBarColumn), the base's 500 ms.
    readonly property int sideBarFoldMs: 500
    property var sideBarSteps: ({})
    function noteSideBarSteps(steps: var) {
        const full = steps => steps.steps !== undefined && steps.steps.length > 0 ? steps.steps[0] : 0;
        if (sideBarSteps.bounds !== steps.bounds || sideBarSteps.values !== steps.values || sideBarSteps.compact !== steps.compact || full(sideBarSteps) !== full(steps))
            sideBarSteps = steps;
    }
    // The widest the sidebar can be at a window width: the main view keeps its widest tab bar (as the switch does).
    // and never more than half the window (ADR-0103 decision 3): every width mode is a step inside this envelope.
    function sideBarMaximumFor(width: real): int {
        return Math.round(Math.min(width * 0.5, width - mainTabsWidth - EaStyle.Sizes.fontPixelSize * 2 - EaStyle.Sizes.borderThickness));
    }
    // The sidebar's width at the side for the chosen mode (Preferences.sideBarWidthMode): Auto the rule below; Full, a
    // named width or Manual that width, at most what leaves the main view its tabs and at least the rule's narrowest.
    // Full: one fixed width from the window alone, as on edi main (the sidebar reaches from the window's edge to the
    // Experiment button's centre in the top bar; Main.qml binds it): the same on every page, never moved by a fit, a
    // project or a table measuring (the owner, 2026-11-22 and 2026-11-23). The content stop is Auto's.
    property real sideBarMainWidth: 0
    function sideBarWidthChosen(width: real, mode: string, manual: int): int {
        let chosen = -1;
        if (mode === "full")
            chosen = (sideBarMainWidth > 0 ? sideBarMainWidth : sideBarDefaultFull) + sharedColumnRoom;
        else if (mode === "manual" && manual > 0)
            chosen = manual;
        else if (sideBarSteps[mode] > 0)
            chosen = sideBarSteps[mode];
        if (!(chosen > 0))
            return sideBarWidthFor(width);
        // Full is edi main's rule itself, never clamped to the other modes' envelope (W2).
        if (mode === "full")
            return Math.round(chosen);
        return Math.round(Math.min(chosen, sideBarMaximumFor(width)));
    }
    // Why a mode cannot give its width at a window width ("" when it does): no width shows exactly its columns, or the
    // window is too narrow for it; the width button says so beside the mode.
    function sideBarModeProblem(width: real, mode: string): string {
        if (mode === "auto" || mode === "manual" || mode === "full")
            return "";
        const wanted = sideBarSteps[mode] ?? -1;
        // Not measured yet (no table laid out, nothing cached): the mode is offered, it takes its width once measured.
        if (!(wanted > 0))
            return "";
        if (wanted > sideBarMaximumFor(width))
            return qsTr("needs a wider window");
        return "";
    }
    // The sidebar's width at the side in Auto, from the window's width (ADR-0103 decision 3): half the window, so at
    // the smallest landscape window it holds Name, Value, s.u. and Free, and it widens smoothly with the window while
    // the parameter table adds its columns one at a time as each fits (ParametersGroup.droppedAt); once every column
    // fits, at the content width of every column, it widens by at most one column spacing, then stops (the owner,
    // 2026-11-23). It always leaves the main view its tab bar.
    readonly property real sideBarBreathing: EaStyle.Sizes.tableColumnSpacing
    function sideBarWidthFor(width: real): int {
        // Every column at its kind's width, never as the open project's table measured it: a long parameter name must
        // not widen the sidebar, nor the measuring move it after the project opened (ADR-0103).
        return Math.round(Math.max(0, Math.min(sideBarFullWidth + sideBarBreathing, sideBarMaximumFor(width))));
    }

    // Home page (easydiffractionbeta Pages/Home/Page.qml)
    readonly property real homeBlockSpacer: unit * 2.5
    readonly property real homeLinkColumnsSpacing: unit * 3
    readonly property real homeLinkSpacing: unit
    readonly property real homeBranchTopPadding: unit * 0.5

    // Workflow pages (easydiffractionbeta Pages/*)
    readonly property real fieldSpacing: unit * 0.5           // a tag's padding
    // A table cell's margin on each side: with the column spacing, two neighbouring columns' contents are two thirds of
    // an em apart whatever their alignment (T1; one em until the owner asked for narrower columns, 2026-12-08).
    readonly property real tableCellMargin: (EaStyle.Sizes.fontPixelSize * 2 / 3 - EaStyle.Sizes.tableColumnSpacing) / 2
    readonly property real groupContentSpacing: unit          // between rows inside a group
    readonly property real indexColumnWidth: unit * 2.5       // a table's row-number column
    // A table's trailing row button: its glyph with a cell margin on both sides (T1, T3).
    readonly property real tableControlWidth: Math.round(unit + 2 * tableCellMargin)
    readonly property real iconColumnWidth: EaStyle.Sizes.tableRowHeight        // a table's action-button column
    // Icon buttons side by side, centre to centre, as the app bar's (one tool button each, no gap): a row's trailing
    // buttons keep the same pitch (the owner, 2026-12-09).
    readonly property real iconButtonPitch: EaStyle.Sizes.toolButtonHeight
    readonly property real iconOnlyColumnWidth: unit * 2      // an icon-only display column: the icon and a margin (note 19)
    readonly property real dataIndexColumnWidth: unit * 3.5   // a data table's row number (up to 5 digits)
    readonly property real dataColumnWidth: unit * 6          // a data table's value column
    readonly property real fileColumnWidth: unit * 7          // an explorer table's file column
    readonly property real datasetFileColumnWidth: unit * 11  // a scan's data file name (01_101_101p9130.dat)
    readonly property real descriptionNameColumnWidth: unit * 10
    readonly property real descriptionInnerSpacing: unit * 0.85
    readonly property real descriptionOuterSpacing: unit * 1.5
    readonly property real descriptionTitleFontPixelSize: unit * 3
    readonly property real textViewPadding: unit
    // A Text tab's text view fills the tab down to the sidebar's bottom, under the Continue pill, which floats
    // over it (edi ADR-0017 §7), never below the minimum. Its last lines can scroll clear of the pill: the
    // pill, one unit above the sidebar's bottom (the text's own padding), and half a unit's gap above it.
    readonly property real textViewMinimumHeight: unit * 5
    readonly property real textViewContinueClearance: EaStyle.Sizes.sideBarButtonHeight + unit * 0.5
    readonly property real reportPadding: unit * 2.5
    // A chart toolbar's controls (ChartToolButton, ToolbarComboBox) are this tall, and this far apart within a
    // group; the block selector row and the structure legend take the same values (edi ADR-0017 §7, §15, §16).
    readonly property real toolbarControlSize: Math.round(unit * 2.5)
    // The main area's side margin (the owner, 2026-10-05): the pattern chart's room right of its plot areas, which
    // is also where the selector row and the chart toolbars start on the left, and the pattern chart's gap from its
    // toolbar down to the main plot area.
    readonly property real mainAreaMargin: unit * 2
    // Where the block selector row ends, from the main area's right edge. The chart toolbars are centred under the row
    // (the owner, 2026-10-11), so their span ends there too, whatever the chart's own margin is.
    readonly property real selectorRowRightMargin: unit
    readonly property real toolbarSpacing: unit * 0.25
    // One row of a legend (the pattern chart's, the structure view's): one text line's height, the pattern
    // legend's spacing (the owner, 2026-10-11).
    readonly property real legendRowHeight: Math.round(unit * 1.3)
    // The widest a datablock's name is drawn in a chart (a Bragg row's label, a legend entry, a Stacked or Map row):
    // a longer one is cut in its middle, the full name in a tooltip, so a long name never squeezes the plot (the
    // owner, 2026-11-22).
    readonly property real chartNameMaximum: unit * 10
    // The structure view's legend rows: halfway between a legend row and a combo box list entry (the owner,
    // 2026-10-11).
    readonly property real structureLegendRowHeight: Math.round((legendRowHeight + EaStyle.Sizes.comboBoxHeight) / 2)
    // A combo box list entry's side padding: the base MenuItem's (a literal 16 there).
    readonly property real listItemPadding: 16
    // Between the input boxes of one group, as between a chart toolbar's buttons (the owner's note 23).
    readonly property real inputSpacing: toolbarSpacing
    // The messages dialog's fixed width (edi ADR-0017 §14): about the Preferences dialog's. Other dialogs wrap their
    // text at it, and are narrower when their text is shorter.
    readonly property real messagesDialogContentWidth: unit * 38
    // A dialog's content width: its widest item at its natural width, at most messagesDialogContentWidth, where long
    // text wraps; no room beyond the content (the owner, 2026-12-21). An item counts from its x, so a note under a
    // check box keeps its indent; a number is a width already worked out. A hidden or transparent item does not count.
    function fittedWidth(items: var): real {
        return fittedWidthUpTo(items, messagesDialogContentWidth);
    }
    // The same for a window of tables or cards, which gives its own cap, where it wraps or scrolls instead.
    function fittedWidthUpTo(items: var, cap: real): real {
        let widest = 0;
        for (const item of items) {
            if (typeof item === "number")
                widest = Math.max(widest, item);
            else if (item && item.visible && item.opacity > 0)
                widest = Math.max(widest, item.x + item.implicitWidth);
        }
        return Math.min(cap, Math.ceil(widest));
    }
    // The padding of a dialog's choice rows that read as one group (Save project as: Folder, Zip archive), closer
    // together than the usual rows (owner, 2026-10-25).
    readonly property real choiceRowPadding: Math.round(unit * 0.35)
    // The About window's content: room for the third-party table's columns and a licence text below it.
    readonly property real aboutWidth: unit * 52
    readonly property real aboutHeight: unit * 32
}
