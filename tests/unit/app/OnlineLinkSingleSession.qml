// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render
import "SaveOutcome.js" as SaveOutcome

MeasuredDataOptionsSession {
    function check_single_storage_choice() {
        resetProject(false);
        Preferences.askDataLoadOptions = true;
        const project = Session.project;
        verify(project.createExperiment(), "The measured file has an existing target experiment");
        project.currentExperiment.instrument.parameterNamed("setup_wavelength").value = 1.87;
        openPage();
        const specimen = Probe.repoUrl("tests/fixtures/online_sources/easydiffraction/data/lbco_hrpt.xye");
        verify(project.loadDataInto(project.currentExperiment, specimen),
               "The existing measured-file route accepts the independent pattern");
        const panel = options();
        const controls = Render.descendants(panel.contentItem).filter(
            item => item.visible && typeof item.clicked === "function" && item.text === "Copy data into the project");
        compare(controls.length, 1, "The single measured-data popup presents one storage choice");
        const storage = controls[0];
        verify(storage.checked && storage.enabled, "A small measured file defaults to copy and can be linked");
        click(storage);
        verify(!storage.checked, "The ordinary checkbox accepts a link choice");
        answer(panel, "OK");
        tryVerify(() => !project.readingData && !project.currentExperiment.calculationOnly, 5000,
                  "The measured data load completes with the chosen storage mode");
        const destination = SettingsProof.childUrl(mailbox, "saved");
        SaveOutcome.verifySave(this, Session, () => Session.saveAs(destination),
                               "The single linked load saves through the ordinary project path");
    }
}
