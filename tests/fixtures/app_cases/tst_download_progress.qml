// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import EasyApplication.Gui.Style as EaStyle
import "../../../app/qml/Components" as AppComponents

Item {
    width: 400
    height: 100

    QtObject {
        id: project
        property int downloadLocal: 0
        property int downloadTotal: 0
    }

    AppComponents.FitProgressBar {
        id: progress
        width: 280
        fraction: 0.6
        text: "12/20 · 60% · current.xye"
        downloadLocal: project.downloadLocal
        downloadTotal: project.downloadTotal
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
                    icons: ["ed:download"],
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
                    icons: ["ed:minimizer", "ed:download"],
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
                    icons: [],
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
                    icons: [],
                    shown: false
                },
                {
                    tag: "no linked data and fitting",
                    fitting: true,
                    local: 0,
                    total: 0,
                    buffer: 0,
                    fill: 0.6,
                    caption: progress.text,
                    icons: [],
                    shown: true
                },
                {
                    tag: "no linked data and idle",
                    fitting: false,
                    local: 0,
                    total: 0,
                    buffer: 0,
                    fill: 0.6,
                    caption: progress.text,
                    icons: [],
                    shown: false
                }
            ];
        }

        function test_states(state) {
            progress.fitting = state.fitting;
            progress.fittedCount = 3;
            project.downloadLocal = state.local;
            project.downloadTotal = state.total;

            compare(progress.visible, state.shown);
            compare(progress.displayText, state.caption);
            compare(findChild(progress, "downloadFill").width, progress.width * state.buffer);
            compare(findChild(progress, "fitFill").width, progress.width * state.fill);
            const icons = findChild(progress, "downloadCaption").children.filter(child => child.visible && child.iconName);
            compare(icons.map(icon => icon.iconName), state.icons);
            for (const icon of icons) {
                const glyph = EaStyle.Fonts.icon(icon.iconName);
                verify(glyph.text.length > 0);
                compare(icon.text, glyph.text);
            }
        }

        function test_file_landings_update_the_same_bar() {
            progress.fitting = true;
            progress.fittedCount = 1;
            project.downloadLocal = 1;
            project.downloadTotal = 3;
            compare(progress.displayText, "1/3 · 33% · 1/3");

            project.downloadLocal = 2;
            compare(progress.displayText, "1/3 · 33% · 2/3");
            compare(findChild(progress, "downloadFill").width, progress.width * (2 / 3));
            compare(findChild(progress, "fitFill").width, progress.width * (1 / 3));

            project.downloadLocal = 3;
            compare(progress.displayText, progress.text);
            verify(!findChild(progress, "downloadFill").visible);
            verify(!findChild(progress, "downloadCaption").visible);
        }

        function test_stripes_resume_when_all_data_is_local() {
            progress.fitting = true;
            progress.indeterminate = true;
            progress.fittedCount = 0;
            project.downloadTotal = 1;
            project.downloadLocal = 0;
            try {
                compare(progress.displayText, "0/1 · 0% · 0/1");
                compare(progress.fillWidth, 0);
                project.downloadLocal = 1;
                compare(progress.displayText, progress.text);
                compare(progress.fillWidth, progress.width);
            } finally {
                progress.indeterminate = false;
            }
        }
    }
}
