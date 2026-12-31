// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app

// The fit results' agreement factors show whole, a single crystal's undefined one too (D1), which reads as a dash
// (edi ADR-0095; it read "undefined" before 2026-12-11).
Item {
    id: root

    width: 1400
    height: 900

    FitResultsDialog {
        id: dialog

        parent: root
    }

    TestCase {
        name: "FitResultsValues"
        when: windowShown

        function cleanup() {
            dialog.close();
            tryVerify(() => !dialog.visible);
            Session.closeProject();
        }
        function cells(item, found) {
            for (const child of item.children) {
                if (child.objectName.startsWith("fit.results.agreement.value."))
                    found.push(child);
                cells(child, found);
            }
            return found;
        }
        function test_every_value_shows_whole() {
            verify(Session.openProject(ExampleRoots.fixedUrl("sc-neut-cwl_tb2ti2o7-heidi_basic/project")), Session.lastError);
            const fit = Session.project.fit;
            tryVerify(() => fit.available, 30000);
            fit.start();
            tryVerify(() => !fit.running && fit.results.agreement !== null && fit.results.agreement.count > 0, 60000);
            dialog.open();
            tryVerify(() => dialog.opened);
            tryVerify(() => cells(dialog.contentItem, []).length > 2);
            const shown = cells(dialog.contentItem, []);
            verify(shown.some(cell => cell.number === "—"), shown.map(cell => cell.number).join(" "));
            for (const cell of shown) {
                compare(cell.text, cell.number);
                verify(!cell.truncated && cell.implicitWidth <= cell.width + 0.5, `${cell.number}: ${cell.implicitWidth} px in ${cell.width} px`);
            }
        }
        // In a window narrower than the table the metric's column gives the room: the outcome's word and every value
        // stay inside their cells and the cells inside the window.
        function test_a_narrow_window_keeps_the_outcome_in_its_cell_data() {
            return [340, 300, 260].map(width => ({
                        tag: `${width} px`,
                        width
                    }));
        }
        function test_a_narrow_window_keeps_the_outcome_in_its_cell(data) {
            verify(Session.openProject(Qt.resolvedUrl("../../../docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_basic/project")), Session.lastError);
            const fit = Session.project.fit;
            tryVerify(() => fit.available, 30000);
            fit.start();
            tryVerify(() => !fit.running && fit.results.count > 0, 60000);
            const view = root.Window.window, before = view.width;
            view.width = root.width = data.width;
            tryCompare(view, "width", data.width);
            dialog.open();
            tryVerify(() => dialog.opened);
            const values = [];
            for (let row = 0; row < fit.results.count; ++row) {
                const value = findChild(dialog.contentItem, `fit.results.value.${row}`);
                if (value)
                    values.push(value);
            }
            verify(values.length > 2);
            verify(values.some(value => value.color !== values[1].color), "one of them is the outcome");
            for (const value of values) {
                const cell = value.mapToItem(null, 0, 0, value.width, value.height);
                verify(cell.x >= 0 && cell.x + cell.width <= data.width + 0.5, `${value.text}: ${cell.x} to ${cell.x + cell.width} px`);
                verify(value.width > 0 && value.contentWidth + value.rightPadding <= value.width + 0.5, `${value.text}: ${value.contentWidth} px in ${value.width} px`);
            }
            const ok = findChild(dialog.footer, "fit.results.ok");
            const box = dialog.footer.mapToItem(null, 0, 0, dialog.footer.width, dialog.footer.height);
            const gap = () => box.x + box.width - ok.mapToItem(null, ok.width, 0).x;
            tryVerify(() => gap() >= 0 && gap() < 40, 1000, `OK ends ${gap()} px before the dialog's right edge`);
            dialog.close();
            view.width = root.width = before;
        }
    }
}
