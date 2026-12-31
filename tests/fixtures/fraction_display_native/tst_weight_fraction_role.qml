// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0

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

        function checkSharedBanks() {
            // Equal masses and volumes. The shared scale has s.u. 1/4; fixed companion scales 2 and
            // 6 give gradients 1/8 and 3/32. The complements have the same s.u. with opposite gradients.
            for (const [index, bank] of [[0, "a"], [1, "b"]]) {
                Session.project.currentExperimentIndex = index;
                tryCompare(group.experiment, "name", bank, 3000, "The live Linked structures table switches to bank " + bank);
                tryVerify(() => group.rows && group.rows.count === 2, 3000, "Both structures appear in bank " + bank);
                const value = bank === "a" ? 1 / 2 : 1 / 4;
                const uncertainty = bank === "a" ? 1 / 32 : 3 / 128;
                checkRole(0, value, uncertainty);
                checkRole(1, 1 - value, uncertainty);
                for (const row of [0, 1]) {
                    const cell = fractionCell(row);
                    compare(cell.error, bank === "a" ? "0.032" : "0.024",
                            "The actual Linked structures cell exposes the propagated two-digit s.u.");
                    compare(Number(cell.shownValue), row === 0 ? value : 1 - value,
                            "The live Linked structures cell displays its bank's fraction");
                }
            }
        }

        function test_shared_scale_fraction_before_save_and_after_reopen() {
            const source = Qt.resolvedUrl("sharedProject");
            const saved = Qt.resolvedUrl("sharedSaved");
            verify(Session.openProject(source), "The two banks with one held scale fit open: " + Session.lastError);
            checkSharedBanks();
            verify(Session.saveAs(saved), "Save as accepts the linked-fraction project: " + Session.lastError);
            tryVerify(() => {
                const a = SettingsProof.fileObservation(saved, "experiments/a.edi");
                const b = SettingsProof.fileObservation(saved, "experiments/b.edi");
                return a.exists && b.exists && a.text.includes("0.500(32)") &&
                    b.text.includes("0.250(24)") && b.text.includes("0.750(24)");
            }, 10000, "Packet item 9: Save writes the hand-derived two-digit s.u. for both banks");
            Session.closeProject();
            verify(Session.openProject(saved), "The real reader reopens the two saved banks: " + Session.lastError);
            checkSharedBanks();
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
