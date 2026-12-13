// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0

Item {
    id: scene
    width: 900
    height: 450

    LinkedStructureGroup {
        id: group
        width: scene.width
        project: Session.project
        experiment: project?.currentExperiment ?? null
    }

    TestCase {
        name: "WeightFractionRole"
        when: windowShown

        function cleanup() {
            Session.closeProject();
        }

        function checkRole(index, value, uncertainty) {
            const role = Probe.rows(group.rows)[index].weightFraction;
            verify(Math.abs(role.value - value) < 1e-12, "Each row publishes its own normalized weight fraction");
            verify(Math.abs(role.uncertainty - uncertainty) < 1e-12, "The model role publishes the propagated scale uncertainty");
        }

        function fractionCell(index) {
            const table = findChild(group, "linkedStructure.list");
            tryVerify(() => table.itemAtIndex(index) !== null, 2000, "The linked structure row has a real delegate");
            const cell = findChild(table.itemAtIndex(index), "linkedStructure.weightFraction." + index);
            verify(cell && cell.readOnly && cell.clickOpensMenu, "The actual derived cell opens its read-only menu");
            return cell;
        }

        function test_live_fraction_and_uncertainty() {
            verify(Session.openProject(Qt.resolvedUrl("project")), "The app opens the authored two-phase project: " + Session.lastError);
            tryVerify(() => group.rows && group.rows.count === 2, 2000, "The app publishes both linked structures");
            // Both phases have the same cell mass and volume. The independent
            // scales and standard uncertainties are 3.0(1) and 5.00(19).
            const sigma = Math.hypot(5 * 0.1, 3 * 0.19) / (8 * 8);
            checkRole(0, 3 / 8, sigma);
            checkRole(1, 5 / 8, sigma);

            const cell = fractionCell(0);
            cell.openContextMenu(cell);
            const popup = findChild(cell, cell.objectName + ".popup");
            verify(popup !== null, "The derived cell creates its real parameter menu");
            tryCompare(popup, "visible", true, 2000, "The parameter menu is visible on the derived cell");
            const su = findChild(popup.contentItem, cell.objectName + ".popup.su");
            verify(su && su.visible, "The opened menu displays a separate uncertainty field");
            compare(su.text, "0.012", "The menu displays the live uncertainty at IUCr precision");
            popup.close();

            verify(group.rows.setEnabled(1, false), "A production link edit leaves exactly one enabled phase");
            const singleRole = Probe.rows(group.rows)[0].weightFraction;
            verify(singleRole.value === 1 && singleRole.uncertainty === 0, "The single enabled phase publishes exact unity and zero uncertainty");
            verify(Probe.rows(group.rows)[1].weightFraction?.value === undefined, "The disabled phase has no fraction");
            const unity = fractionCell(0);
            compare(unity.shownValue, "1", "The remaining phase displays exact unity");
            compare(unity.error, "", "The unity cell supplies no uncertainty to its menu");
        }
    }
}
