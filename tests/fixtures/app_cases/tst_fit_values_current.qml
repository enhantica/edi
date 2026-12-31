// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// The line above the chart gives the last fit's Rwp and χ² only while the status bar shows that fit's result: not
// beside values changed since, nor after a fit that was refused or stopped. The record keeps them all the time.
TestCase {
    id: test

    name: "FitValuesCurrent"
    when: windowShown

    property var window: null
    readonly property var project: Session.project

    function init() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        window.width = 1440;
        window.height = 900;
        window.visible = true;
    }
    function cleanup() {
        Session.closeProject();
        window.destroy();
        window = null;
    }

    // The one on the page shown: the others stand beside the window.
    function find(item, name) {
        if (!item.visible)
            return null;
        if (item.objectName === name) {
            const x = item.mapToItem(null, item.width / 2, 0).x;
            return x > 0 && x < window.width ? item : null;
        }
        for (const child of item.children) {
            const found = find(child, name);
            if (found)
                return found;
        }
        return null;
    }
    // What the line shows after the experiment's name.
    function values() {
        const line = find(window.contentItem, "mainArea.blocks.line");
        return line ? line.segments.map(piece => piece.text ?? "").filter(text => text.includes("Rwp")).join() : "no line";
    }
    function fitted() {
        project.fit.start();
        verify(project.fit.running);
        tryVerify(() => !project.fit.running, 60000);
    }
    function settled() {
        tryVerify(() => !project.calculating, 30000);
    }
    function says(status, shown) {
        settled();
        tryVerify(() => find(window.contentItem, "statusBar.fit.outcome")?.valueText === status, 5000, status);
        compare(values(), shown, status);
    }
    SignalSpy {
        id: refused
        target: test.project ? test.project.fit : null
        signalName: "refused"
    }

    function test_values_go_with_their_result_data() {
        return [
            {
                tag: "one experiment",
                example: "pd-neut-cwl_lbco-hrpt",
                parameter: "lbco.cell.length_a",
                width: "hrpt.instrument_profile.broad_gauss_w",
                over: "reduced"
            },
            {
                tag: "joint",
                example: "pd-neut-xray-cwl_pbso4-d1a-lab",
                parameter: "pbso4.cell.length_a",
                width: "d1a.instrument_profile.broad_gauss_w",
                over: "joint reduced"
            }
        ];
    }
    function test_values_go_with_their_result(data) {
        verify(Session.openProject(Qt.resolvedUrl(`../../../docs/user/cli/${data.example}/project`)), Session.lastError);
        AppState.open(AppState.Page.Analysis);
        tryVerify(() => find(window.contentItem, "mainArea.blocks.line") !== null, 30000);
        settled();
        tryVerify(() => project.fit.available, 30000);
        fitted();
        tryVerify(() => values() !== "");
        const shown = values();
        verify(shown.includes(`· ${data.over} χ²`), shown);

        says("Success", shown);

        const cell = project.parameterNamed(data.parameter);
        verify(cell);
        cell.value = cell.value * 1.001;
        compare(cell.lastError, "");
        says("Outdated", "");
        verify(project.fit.results.count > 0, "the record stays");
        project.undo();
        says("Success", shown);

        // A width no fit starts from: refused, and still outdated.
        const width = project.parameterNamed(data.width);
        verify(width);
        width.value = -1000;
        says("Outdated", "");
        const refusals = refused.count;
        project.fit.start();
        tryVerify(() => !project.fit.running, 60000);
        compare(refused.count, refusals + 1);
        says("Outdated", "");
        project.undo();
        says("Success", shown);

        project.fit.start();
        project.fit.cancel();
        tryVerify(() => !project.fit.running, 60000);
        says("Stopped", "");
        project.undo();
        says("Success", shown);
    }
}
