// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import edi.app.test 1.0
import edi.app

// A structure's agreement factors name it by its coloured icon just before the factor, in a one-line header, with its
// name in the header's tooltip; with several structures each column keeps its own icon (the owner, 2026-12-11).
Item {
    id: root

    width: 1400
    height: 900

    FitResultsDialog {
        id: dialog

        parent: root
    }

    TestCase {
        name: "FitResultsStructureIcons"
        when: windowShown

        function cleanup() {
            dialog.close();
            tryVerify(() => !dialog.visible);
            Session.closeProject();
        }
        function named(item, prefix, found) {
            for (const child of item.children) {
                if (child.objectName.startsWith(prefix))
                    found.push(child);
                named(child, prefix, found);
            }
            return found;
        }
        function openResults(example) {
            verify(Session.openProject(TestFiles.url(TestFiles.copyFolder(ExampleRoots.fixedUrl(`${example}/project`)))), Session.lastError);
            const fit = Session.project.fit;
            tryVerify(() => fit.available, 30000);
            if (!fit.results || !fit.results.agreement || fit.results.agreement.count === 0) {
                fit.start();
                tryVerify(() => !fit.running && fit.results.agreement !== null && fit.results.agreement.count > 0, 120000);
            }
            dialog.open();
            tryVerify(() => dialog.opened);
            tryVerify(() => named(dialog.contentItem, "fit.results.agreement.header.", []).length > 2);
        }
        function structureHeaders() {
            const headers = named(dialog.contentItem, "fit.results.agreement.header.", []);
            const shown = [];
            for (const header of headers) {
                const index = header.objectName.split(".").pop();
                const icon = named(dialog.contentItem, `fit.results.agreement.structure.${index}`, [])[0];
                const cell = header.parent.parent;
                if (icon && icon.visible)
                    shown.push({
                        header: header,
                        icon: icon,
                        cell: cell
                    });
                else
                    verify(!cell.toolTip.includes("\n"), `${header.text} names no structure`);
            }
            return shown;
        }
        function checkOneLine(structures) {
            const shown = structureHeaders();
            verify(shown.length > 0, "the structures' factors carry their icon");
            const names = new Set();
            for (const item of shown) {
                const name = item.cell.modelData.structure;
                names.add(name);
                verify(!item.header.text.includes(name), `${item.header.text} does not spell ${name}`);
                verify(item.cell.toolTip.startsWith(name), `the tooltip names ${name}: ${item.cell.toolTip}`);
                const iconAt = item.icon.mapToItem(item.cell, 0, 0);
                const headerAt = item.header.mapToItem(item.cell, 0, 0);
                verify(iconAt.x + item.icon.width <= headerAt.x + 0.5, "the icon is just before the factor");
                fuzzyCompare(iconAt.y, headerAt.y, 0.5, "on the header's one line");
                compare(item.cell.height, item.header.height, "the header is one line");
            }
            compare(names.size, structures, "each structure's columns carry its own icon");
        }

        function test_one_structure() {
            openResults("pd-neut-cwl_lbco-hrpt");
            checkOneLine(1);
        }
        function test_two_structures() {
            openResults("pd-neut-tof_lbco-si-mcstas");
            checkOneLine(2);
        }
    }
}
