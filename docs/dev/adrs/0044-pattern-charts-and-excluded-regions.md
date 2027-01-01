# 0044. Pattern charts and excluded regions

- **Status:** Accepted
- **Date:** 2026-10-21
- **Implementation:** ✅ Implemented
- **Priority:** High

## Context

A point inside an excluded region is not fitted, so it has no calculated, background or difference value. Project
files used to write `0.` in those cells, and a reader that does not check `_data.calc_status` takes that as a real
zero: the calculated curve drops to zero across every excluded region. The charts had the same problem in their own
way, joining the curves across a region or dropping them to zero, and offered no way to look at only the range that
is fitted.

## Decision

1. **Excluded rows carry no derived values.** On every excluded `_data` row, `intensity_calc` and `intensity_bkg` are
   `.` (inapplicable) on file and NaN in memory, and so is the difference. The d-spacing is a unit conversion of the
   measured axis and is written at every point. This is the engine's rule, and edi's loader refuses a file with
   anything but `.` in those two cells of an excluded row, naming the row. Every committed project, fixture and
   example was rewritten to this form; there is no fallback for the older `0.`.
2. **Curves break at excluded regions.** On every pattern chart (Experiment, Analysis, scans) the calculated,
   background and difference curves stop at an excluded region and start again after it, and no Bragg tick is drawn
   inside one (the owner, 2026-10-21). A reflection centred in an excluded region stays in the calculation, since its
   tails reach included points; only its tick is hidden. Measured points stay visible inside excluded regions, and each
   region has a faint tint just off the chart background.
3. **A toggle shows only the included range.** A button in the chart toolbar's group with the legend and tooltip
   buttons, with the eraser icon of the Excluded regions group and the tooltip "Show only the included range". When it
   is on, the x axis runs from the first to the last included point, interior excluded regions are empty tinted gaps
   with no measured points or curves, and reset view returns to that range. When it is off the chart
   shows the full measured range with the tint. The choice is an app setting kept between sessions.
4. **The axis selectors fit their text.** Each selector in the chart's toolbar is as wide as its longest entry or
   closed text needs, no wider, so the two need not match (the owner, 2026-10-22). The x-axis selector reads
   `x: d-spacing` once d-spacing is chosen.

5. **Pointer lifetime (2026-11-19).** All Qt Graphs panes use `ChartView` and `ChartHoverGuard`, including
   powder, residual, Bragg, Meas vs calc, single-crystal, scan and evolution/report panes. Correlations use edi's
   own items and have no Graphs series. Native Graphs hover is disabled and its hover events are filtered before
   the renderer can read its cached raw series pointers. A series' `hoverable` flag alone is insufficient: Qt
   reads that flag through the stale pointer. Edi's existing MouseAreas and measured/scan layers keep the
   readouts, selection, zoom and pan. Fixed series update in place; structure/Bragg slots keep their existing
   lifetime. Chart/report destruction and dynamic series removal have the same hover boundary.
   `edi_chart_hover_tests` repeatedly removes and deletes rendered series and sends hover events before polish,
   and checks the same boundary while replacing entire views.
   A chart that leaves its window also loses what Qt Graphs had queued for its axes (2027-01-01). A Loader and a
   Repeater take an item out of the window before they destroy it, and the queued call then logged "window doesn't
   exist." once per frame and chart, as when a project with fewer experiments replaced one in the report. Put into a
   window again, the chart gets a new frame and draws as before.

6. **An area holds points for the axes in force, or none (2026-11-25).** Qt Graphs lays a view out inside the call
   that changes its height, with the points its areas hold at that moment, and fills an area by triangulating all of
   it. Switching a chart to another axis published the new ranges and panes first, so the last pattern's areas were
   laid out on the new axes, far outside the plot, and Qt's triangulation crashed. So whatever moves an axis empties
   that axis' areas first: a drawing before it publishes a new x or y range, and the residual's scale, which follows
   the two panes' heights, before it publishes its own. A drawing sets its areas at its end, whether their
   axes moved or not, and the residual's area is set again at once when only the panes' heights moved its axis. While
   a slider is held (ADR-0070) a drawing leaves out the structures' areas and the residual's band: its first step
   empties them before anything is published and they stay empty until the release. It also leaves alone a measured
   series whose points it does not change. A step that moves a range empties the measured band first and sets it
   again, changed or not. A single crystal's bars are lines, not areas, and follow every step.

7. **Automatic regions (2026-11-30, ADR-0126).** A region the load popup's detector proposes (the low-angle direct
   beam of a constant-wavelength powder pattern) is added as an ordinary excluded region, editable and removable in
   the Excluded regions group like any other; it stands in place of the experiment's earlier regions when the popup's box is checked.

8. **Structure fills on macOS.** When the pattern pane attaches a structure curve, it selects Qt Quick Shapes'
   geometry renderer for the Qt Graphs area paths in that chart. The curve renderer can leave narrow interiors
   blank on Metal while the outline still draws. The same paired edges remain attached to the graph, so the axis
   and slider rules above still apply.

## Consequences

- Any reader of a project file sees an excluded region as having no calculated pattern, which is true.
- A file written before this change has to be rewritten before it loads.
- A chart shown against d-spacing covers the whole measured range, excluded points included.
- An interior gap stays on the axis at its true width; the scale is never broken.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Keep reading `0.` on excluded rows as no value | Rejected: the file would still say the pattern is zero there to every other reader. |
| A broken x axis that removes interior gaps | Rejected: it distorts the scale, so peak positions and widths read wrongly. |
| Hide measured points in excluded regions all the time | Rejected: what was excluded should stay visible unless the user asks to see only the fitted range. |
