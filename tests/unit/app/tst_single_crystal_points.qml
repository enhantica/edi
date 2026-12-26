// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import SingleCrystalPointTests 1.0

// The table rows and the chart points of a single crystal's reflections. Every expected value is worked out by hand
// from the reflections of PointCases. The margin of 5 % around the axes, the axis from 0 to 1 of an empty chart and
// the order of the signals are pins of today's output.
TestCase {
    name: "SingleCrystalPoints"

    // The five measured reflections have F² 4, 9, 0, -1, 1 with su 5, 7, 4, 9, 0.
    readonly property var frame: [9, 2, 16, -4, 36]

    function same(actual, expected, what) {
        compare(actual.length, expected.length, what + ": the number of points");
        for (let i = 0; i < expected.length; ++i)
            near(actual[i], expected[i], what + " " + i);
    }
    function near(actual, expected, what) {
        if (isNaN(expected))
            verify(isNaN(actual), what + " has no value, got " + actual);
        else
            verify(Math.abs(actual - expected) < 1e-12, what + " is " + expected + ", got " + actual);
    }
    function cells(model, role) {
        const texts = [];
        for (let row = 0; row < model.count; ++row)
            texts.push(model.text(row, role));
        return texts;
    }
    function numbers(model, role) {
        return cells(model, role).map(text => Number(text));
    }

    function test_measured_points_without_a_calculation() {
        const model = PointCases.measured(0);
        compare(model.calculatedShown, false, "Nothing is calculated");
        compare(model.simulated, false, "The reflections are measured");
        same(model.measured, [4, 9, 0, -1, 1], "Measured F²");
        same(model.measuredSu, [5, 7, 4, 9, 0], "The su of F²");
        same(model.calculated, [NaN, NaN, NaN, NaN, NaN], "Calculated F²");
        same(model.positions, [], "Positions");
        // From -1 - 9 to 9 + 7, with 5 % of 26 on either side.
        near(model.low, -11.3, "The lower end");
        near(model.high, 17.3, "The upper end");
    }
    function test_measured_rows_with_a_calculation() {
        const model = PointCases.measured(0);
        PointCases.showFrame(model, frame);
        compare(model.calculatedShown, true, "The calculated values are shown");
        same(model.calculated, frame, "Calculated F²");
        // From -1 - 9 to 36, with 5 % of 46 on either side.
        near(model.low, -12.3, "The lower end");
        near(model.high, 38.3, "The upper end");
        same(numbers(model, "h"), [1, 0, 2, 1, 3], "h");
        same(numbers(model, "k"), [0, -2, 1, 1, 0], "k");
        same(numbers(model, "l"), [0, 1, 3, 1, 0], "l");
        same(numbers(model, "dSpacing"), [5, 4, 2.5, 2, 1], "d");
        same(numbers(model, "sinThetaOverLambda"), [0.1, 0.125, 0.2, 0.25, 0.5], "sin(θ)/λ");
        same(numbers(model, "intensityMeas"), [4, 9, 0, -1, 1], "Measured F² of a row");
        same(numbers(model, "intensityMeasSu"), [5, 7, 4, 9, 0], "The su of a row");
        same(numbers(model, "intensityCalc"), frame, "Calculated F² of a row");
        // (measured - calculated) / su; none without an su.
        same(numbers(model, "residual"), [-1, 1, -4, 1 / 3, NaN], "The residual");
        same(numbers(model, "wavelength"), [1.5, 0.8, NaN, 2.5, 1], "The wavelength");
    }
    function test_calculation_of_another_length_is_not_shown() {
        const model = PointCases.measured(0);
        PointCases.showFrame(model, [9, 2]);
        compare(model.calculatedShown, false, "Two values cannot belong to five reflections");
        same(model.calculated, [NaN, NaN, NaN, NaN, NaN], "Calculated F²");
        same(numbers(model, "dSpacing"), [NaN, NaN, NaN, NaN, NaN], "d");
    }
    function test_reflections_used_by_the_fit() {
        const all = PointCases.measured(0);
        compare(Array.from(all.used), [true, true, true, true, true], "Every reflection is used without a cutoff");
        verify(isNaN(all.fitCutoff), "There is no cutoff");
        // F² > su holds for 9 > 7 and 1 > 0 alone.
        const model = PointCases.measured(1);
        compare(model.fitCutoff, 1, "The cutoff");
        compare(Array.from(model.used), [false, true, false, false, true], "The reflections above the cutoff");
        same(numbers(model, "fitUse"), [0, 1, 0, 0, 1], "The use of a row");
        compare(cells(model, "status"), ["<", "o", "<", "<", "o"], "The status of a row");
        compare(cells(model, "reason"), ["below_cutoff", "used", "below_cutoff", "below_cutoff", "used"], "The reason of a row");
    }
    function test_amplitudes() {
        const model = PointCases.measured(0);
        // F is the root of F², and 0 for a negative one; its su is su / (F + root(F² + su)): 5 / (2 + 3), 7 / (3 + 4),
        // 4 / (0 + 2) and 9 / (0 + 3).
        same(model.measuredF, [2, 3, 0, 0, 1], "Measured F");
        same(model.measuredFSu, [1, 1, 2, 3, NaN], "The su of F");
        same(model.calculatedF, [NaN, NaN, NaN, NaN, NaN], "Calculated F");
        compare(model.lowF, 0, "The F axis starts at 0");
        near(model.highF, 4 * 1.05, "The F axis ends above 3 + 1");
        PointCases.showFrame(model, frame);
        same(model.calculatedF, [3, Math.SQRT2, 4, 0, 6], "Calculated F of a frame");
        near(model.highF, 6 * 1.05, "The F axis ends above the calculated 6");
    }
    function test_wavelength_range() {
        const measured = PointCases.measured(0);
        near(measured.wavelengthLow, 0.8, "The smallest wavelength");
        near(measured.wavelengthHigh, 2.5, "The largest wavelength");
        const generated = PointCases.generated();
        verify(isNaN(generated.wavelengthLow) && isNaN(generated.wavelengthHigh), "Generated reflections have no wavelength");
    }
    function test_generated_reflections() {
        const model = PointCases.generated();
        compare(model.simulated, false, "Nothing is calculated yet");
        compare(model.count, 0, "No row without a calculation");
        near(model.low, -0.05, "The lower end of an empty chart");
        near(model.high, 1.05, "The upper end of an empty chart");
        compare(model.highF, 1, "The upper end of an empty F chart");
        compare(model.positionHigh, 1, "The last position of an empty chart");
        PointCases.showFrame(model, [49, 4]);
        compare(model.simulated, true, "The generated reflections are shown");
        compare(model.calculatedShown, true, "Their calculated values are shown");
        same(model.calculated, [49, 4], "Calculated F²");
        same(model.calculatedF, [7, 2], "Calculated F");
        same(model.measured, [NaN, NaN], "Measured F²");
        same(model.measuredSu, [NaN, NaN], "The su of F²");
        same(model.positions, [0.125, 0.25], "Positions");
        near(model.positionHigh, 0.25 * 1.05, "The position axis ends above 0.25");
        compare(Array.from(model.used), [true, true], "Every generated reflection counts as used");
        // From 4 to 49, with 5 % of 45 on either side; the axis always holds 0.
        near(model.low, 0, "The lower end");
        near(model.high, 51.25, "The upper end");
        compare(cells(model, "h").concat(cells(model, "k"), cells(model, "l")), ["1", "0", "0", "2", "0", "-1"], "h, k and l");
        same(numbers(model, "dSpacing"), [4, 2], "d");
        same(numbers(model, "sinThetaOverLambda"), [0.125, 0.25], "sin(θ)/λ");
        same(numbers(model, "intensityCalc"), [49, 4], "Calculated F² of a row");
        same(numbers(model, "intensityMeas"), [NaN, NaN], "Measured F² of a row");
        compare(cells(model, "status"), ["o", "o"], "The status of a row");
        compare(cells(model, "reason"), ["used", "used"], "The reason of a row");
    }
    function test_chart_alone_leaves_the_rows() {
        const model = PointCases.measured(0);
        PointCases.showFrame(model, frame);
        PointCases.syncChart(model);
        same(model.calculated, [NaN, NaN, NaN, NaN, NaN], "The chart no longer shows the frame");
        same(numbers(model, "intensityCalc"), frame, "The table keeps its rows until it is built again");
    }
    function test_only_changed_points_are_announced() {
        const model = PointCases.measured(0);
        const told = [];
        for (const name of ["calculatedF", "measuredF", "measuredFSu", "lowF", "highF", "calculated", "measured", "measuredSu", "used", "fitCutoff", "low", "high", "calculatedShown", "wavelengthLow", "wavelengthHigh", "positions", "positionHigh", "simulated", "points"])
            model[name + "Changed"].connect(() => told.push(name));
        PointCases.showFrame(model, frame);
        compare(told, ["calculatedF", "highF", "calculated", "low", "high", "calculatedShown", "points"], "A frame changes these, and the points come last");
        PointCases.showFrame(model, frame);
        compare(told.length, 7, "The same frame again changes nothing");
    }
}
