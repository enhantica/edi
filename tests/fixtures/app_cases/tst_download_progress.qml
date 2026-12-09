// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import "../../../app/qml/Components" as AppComponents

Item {
    width: 400
    height: 100

    AppComponents.FitProgressBar {
        id: progress
        width: 280
        fraction: 0.6
        text: "12/20 · 60% · current.xye"
    }

    TestCase {
        name: "DownloadProgress"
        when: windowShown

        function test_states_data() {
            return [
                {
                    tag: "downloading",
                    fitting: false,
                    local: 8,
                    total: 20,
                    buffer: 0.4,
                    fill: 0,
                    caption: "8/20",
                    shown: true
                },
                {
                    tag: "downloading and fitting",
                    fitting: true,
                    local: 8,
                    total: 20,
                    buffer: 0.4,
                    fill: 0.15,
                    caption: "3/20 · 15% · 8/20",
                    shown: true
                },
                {
                    tag: "all local and fitting",
                    fitting: true,
                    local: 20,
                    total: 20,
                    buffer: 0,
                    fill: 0.6,
                    caption: progress.text,
                    shown: true
                },
                {
                    tag: "all local and idle",
                    fitting: false,
                    local: 20,
                    total: 20,
                    buffer: 0,
                    fill: 0.6,
                    caption: progress.text,
                    shown: false
                },
                {
                    tag: "no linked data",
                    fitting: true,
                    local: 0,
                    total: 0,
                    buffer: 0,
                    fill: 0.6,
                    caption: progress.text,
                    shown: true
                }
            ];
        }

        function test_states(state) {
            progress.fitting = state.fitting;
            progress.fittedCount = 3;
            progress.downloadLocal = state.local;
            progress.downloadTotal = state.total;

            compare(progress.visible, state.shown);
            compare(progress.displayText, state.caption);
            compare(progress.bufferFraction, state.buffer);
            compare(progress.fillWidth, progress.width * state.fill);
        }

        function test_stripes_resume_when_all_data_is_local() {
            progress.fitting = true;
            progress.indeterminate = true;
            progress.fittedCount = 0;
            progress.downloadTotal = 1;
            progress.downloadLocal = 0;
            try {
                compare(progress.displayText, "0/1 · 0% · 0/1");
                compare(progress.fillWidth, 0);
                progress.downloadLocal = 1;
                compare(progress.displayText, progress.text);
                compare(progress.fillWidth, progress.width);
            } finally {
                progress.indeterminate = false;
            }
        }
    }
}
