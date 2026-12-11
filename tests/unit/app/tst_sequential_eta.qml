// SPDX-License-Identifier: BSD-3-Clause
import QtTest
import ReportAcceptance 1.0

TestCase {
    name: "SequentialEta"

    function test_production_clock_origin() {
        for (const [deliveryLag, resumed, minimum, maximum] of [[0.25, false, 53, 54], [4, true, 49, 50]]) {
            const eta = SettingsProof.scanClockSample(deliveryLag, resumed);
            const seconds = Number(eta.replace(/s$/, ""));
            verify(seconds >= minimum && seconds <= maximum,
                   "The GUI ETA starts at the worker's scan preamble on fresh and resumed scans: " + eta);
        }
    }

    function test_slow_first_file_does_not_make_eta_jump() {
        const completions = Array.from({length: 400}, (_, i) => 8 + i);
        const values = SettingsProof.timeLeftSamples(0, 0, completions, 15);
        for (let tick = 12; tick <= 14; ++tick) {
            const drop = values[tick - 1] - values[tick];
            verify(values[tick] > 0 && drop >= 1 && drop <= 10,
                   "A visible ETA catches up without dropping tens of seconds around the sixth file: " + tick + "s, drop " + drop);
        }
    }

    function test_steady_fractional_pace_data() {
        return [{tag: "offset clock", delay: 0}, {tag: "delayed delivery", delay: 0.9}];
    }

    function test_steady_fractional_pace(data) {
        const interval = 3.4;
        const phase = 0.79;
        const total = 115;
        const completionTimes = Array.from({length: total}, (_, i) => (i + 1) * interval);
        const values = SettingsProof.timeLeftSamples(phase, data.delay, completionTimes, 100);
        verify(values[30] > 0, "A long sequential fit has a visible ETA once its steady pace is established");
        for (let i = 31; i < values.length; ++i) {
            compare(values[i], values[i - 1] - 1,
                    "Under steady fractional file completions the ETA falls one second per display tick at " + i);
        }
        verify(Math.abs(values[99] - Math.ceil(total * interval - phase - 99)) <= 2 * interval,
               "The steady countdown tracks the finish implied by the supplied file schedule");
    }
}
