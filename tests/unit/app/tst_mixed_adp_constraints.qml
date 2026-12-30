// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0

TestCase {
    id: test
    name: "MixedAdpConstraints"
    when: windowShown

    readonly property string source: "analysis/analysis.edi"
    readonly property string allowed: "third_adp = left_adp"
    readonly property string mixed: "right_adp = left_adp"

    SignalSpy {
        id: refusal
        signalName: "refused"
    }

    function cleanup() {
        refusal.target = null;
        Session.closeProject();
    }

    function openMixedSites() {
        const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/constraint_expressions/project"));
        const phaseFile = "structures/phase.edi";
        const phase = SettingsProof.text(root, phaseFile)
            .replace(/^A La /m, "Left La ")
            .replace(/^B La a Biso (.+) 0.8$/m, "Right La a Uiso $1 0.01");
        const third = "Third La a Biso 0.42 0.56 0.71 1 0.8";
        verify(phase.includes("Right La a Uiso"), "The fixture declares a real Uiso site");
        verify(SettingsProof.write(root, phaseFile, phase.trim() + "\n" + third + "\n"),
               "The staged structure includes two Biso sites and one Uiso site");
        const analysis = "_edi.schema_version 3\n_fitting_mode.type single\n"
            + "loop_\n_alias.id\n_alias.parameter_unique_name\n"
            + "left_adp phase.atom_site.Left.adp_iso\nright_adp phase.atom_site.Right.adp_iso\n"
            + "third_adp phase.atom_site.Third.adp_iso\n"
            + 'loop_\n_constraint.expression\n"' + allowed + '"\n';
        verify(SettingsProof.write(root, source, analysis), "The staged analysis starts from a legal Biso tie");
        verify(Session.openProject(root), "The project opens with the authored same-convention tie");
        tryVerify(() => !Session.project.calculating && Session.project.readyForEdit(), 8000,
                  "The actual editor has finished opening the project");
        return analysis;
    }

    function checkMessage(message) {
        const text = message.toLowerCase();
        for (const word of ["left", "right", "biso", "uiso"])
            verify(text.includes(word), "The refusal names " + word + ": " + message);
        verify(/same|match|select|change/.test(text), "The refusal explains how to set a common displacement type");
    }

    function checkOriginal() {
        const project = Session.project;
        const constraints = project.analysis.constraints;
        compare(constraints.count, 1, "The original constraint remains the only row");
        compare(constraints.text(0, "expression"), allowed, "The accepted Biso tie survives the refused edit");
        compare(project.parameterNamed("phase.atom_site.Right.adp_iso").value, 0.01,
                "The Uiso value never receives either the raw Biso value or a conversion");
    }

    function test_the_constraints_table_refuses_a_mixed_tie() {
        openMixedSites();
        const project = Session.project, constraints = project.analysis.constraints;
        checkOriginal();
        refusal.target = project;
        refusal.clear();
        verify(!constraints.setText(0, "expression", mixed),
               "The actual Constraints table rejects a Biso to Uiso edit");
        tryCompare(refusal, "count", 1, 2000, "The rejected table edit raises one user-visible refusal");
        checkMessage(refusal.signalArguments[0][0]);
        checkOriginal();
    }

    function test_the_analysis_text_editor_refuses_a_mixed_tie() {
        const analysis = openMixedSites();
        checkOriginal();
        const error = Session.project.applyText(source, analysis.replace(allowed, mixed));
        verify(error.length > 0, "Applying the Analysis Text buffer refuses a mixed displacement tie");
        checkMessage(error);
        checkOriginal();
    }
}
