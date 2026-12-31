// SPDX-License-Identifier: BSD-3-Clause
.pragma library

function waitForAdvance(test, probe, app, panel, from, clockStep, timeout) {
    test.tryVerify(() => {
        probe.advanceClock(clockStep);
        probe.incubate(app);
        return panel.step > from;
    }, timeout, "The panel advances after the declared action completes, including asynchronous loads");
    test.compare(panel.step, from + 1, "The panel reaches the next written step without skipping its target");
}
