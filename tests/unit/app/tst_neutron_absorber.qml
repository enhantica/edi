// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0

// A project with a strong neutron absorber opens with one message that names the atom and the share left out.
TestCase {
    id: test
    name: "NeutronAbsorber"
    when: windowShown

    readonly property string structureFile: "structures/phase.edi"

    function cleanup() {
        if (Session.hasProject)
            Session.closeProject();
    }
    function said() {
        return Probe.rows(Session.loadWarnings).map(row => row.message).filter(text => text.includes("scattering length"));
    }
    function settled() {
        return !Session.project.calculating && Probe.datasetReady(Session.project);
    }

    function test_the_absorber_is_named_once_data() {
        return [{tag: "gadolinium", type: "Gd", notes: 1}, {tag: "lanthanum", type: "La", notes: 0}];
    }
    function test_the_absorber_is_named_once(data) {
        const folder = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/constraint_expressions/project"));
        const original = SettingsProof.text(folder, structureFile);
        verify(original.includes(" La a "), "The project has lanthanum atoms to replace");
        verify(SettingsProof.write(folder, structureFile, original.split(" La a ").join(" " + data.type + " a ")),
               "The changed structure is written");
        verify(Session.openProject(folder), "The project opens: " + Session.lastError);
        tryVerify(() => settled(), 10000, "The project is calculated");
        compare(said().length, data.notes, "The opening names an absorber once, and no other atom: " + JSON.stringify(said()));
        if (data.notes) {
            // The default table has b' = 9.5 fm for gadolinium (Neutron Data Booklet, 2003). b'' = 13.82 fm follows
            // from its absorption cross-section, 49700 barn at 1.798 Å, as σ / 2λ.
            const share = Number(/(\d+) % for Gd/.exec(said()[0])[1]);
            fuzzyCompare(share, 100 * 13.82 ** 2 / (9.5 ** 2 + 13.82 ** 2), 1, "The share is of the published length");
        }
        Session.project.currentStructure.cell.lengthA.value += 0.01;
        tryVerify(() => settled(), 10000, "The changed project is calculated");
        compare(said().length, data.notes, "The next calculation does not repeat it");
        const fit = Session.project.fit;
        Session.project.currentStructure.cell.lengthA.free = true;
        tryVerify(() => settled() && fit.available, 10000, "The project can be fitted: " + fit.unavailableReason);
        fit.start();
        tryVerify(() => !fit.running && fit.outcome !== "", 30000, "The fit ends");
        compare(said().length, data.notes, "The fit, which lists everything said since, does not repeat it");
    }
}
