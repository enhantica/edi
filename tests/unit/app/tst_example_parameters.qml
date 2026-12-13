// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "ExampleParameters"
    when: windowShown
    property var app

    Component {
        id: application
        Main {}
    }

    // The Crysta dictionary's instrument families and ADR-0049's single-crystal exception.
    readonly property var cwlInstrument: ["setup_wavelength", "calib_twotheta_offset", "calib_sample_displacement", "calib_sample_transparency"]
    readonly property var xrayInstrument: ["setup_wavelength_2", "setup_wavelength_2_to_1_ratio", "setup_polarization_coefficient", "setup_monochromator_twotheta"]
    readonly property var tofInstrument: ["setup_twotheta_bank", "calib_d_to_tof_offset", "calib_d_to_tof_linear", "calib_d_to_tof_quadratic", "calib_d_to_tof_reciprocal"]

    // ADR-0017 §5 and ADR-0080 give the profile-specific fields.
    readonly property var cwlWidth: ["broad_gauss_u", "broad_gauss_v", "broad_gauss_w"]
    readonly property var tch: ["broad_lorentz_x", "broad_lorentz_y"]
    readonly property var mixing: ["mixing_eta_0", "mixing_eta_1"]
    readonly property var tofWidth: ["broad_gauss_sigma_0", "broad_gauss_sigma_1", "broad_gauss_sigma_2", "broad_gauss_size", "broad_gauss_strain"]
    readonly property var tofLorentz: ["broad_lorentz_gamma_0", "broad_lorentz_gamma_1", "broad_lorentz_gamma_2", "broad_lorentz_size", "broad_lorentz_strain"]
    readonly property var tofDecay: ["rise_alpha_0", "rise_alpha_1", "decay_beta_0", "decay_beta_1"]
    readonly property var profiles: ({
        "cwl-gaussian": cwlWidth,
        "cwl-lorentzian": cwlWidth,
        "cwl-pseudo-voigt": cwlWidth.concat(mixing),
        "cwl-pseudo-voigt-berar-baldinozzi": cwlWidth.concat(mixing, ["asym_beba_a0", "asym_beba_b0", "asym_beba_a1", "asym_beba_b1", "asym_beba_limit"]),
        "cwl-tch-pseudo-voigt": cwlWidth.concat(tch),
        "cwl-tch-pseudo-voigt-fcj": cwlWidth.concat(tch, ["asym_fcj_1", "asym_fcj_2"]),
        "tof-jorgensen": tofWidth.concat(tofDecay),
        "tof-jorgensen-von-dreele": tofWidth.concat(tofDecay, tofLorentz),
        "tof-pseudo-voigt": tofWidth.concat(tofLorentz)
    })

    // The correction families specify their numerical fields in ADR-0049 and the Crysta dictionary.
    readonly property var extinctionFields: ({
        "none": [],
        "becker-coppens-type-1": ["crystal_radius", "mosaic_spread"],
        "becker-coppens-type-2": ["crystal_radius", "domain_radius"],
        "becker-coppens-mixed": ["crystal_radius", "domain_radius", "mosaic_spread"],
        "larson-isotropic": ["coefficient"],
        "larson-anisotropic": ["coefficient_11", "coefficient_22", "coefficient_33", "coefficient_12", "coefficient_13", "coefficient_23"]
    })
    readonly property var absorptionFields: ({
        "none": [],
        "cylinder": ["abscor1"],
        "cylinder-hewat": ["mu_r"],
        "cylinder-lobanov": ["mu_r"]
    })
    readonly property var backgroundFields: ({
        "line-segment": [],
        "polynomial": ["origin"],
        "chebyshev": ["xMin", "xMax"]
    })

    function initTestCase() {
        app = application.createObject(null, { width: 1490, height: 900, visible: true });
        verify(app !== null, "The catalogue census uses the production Main window");
    }

    function cleanup() {
        Session.closeProject();
    }

    function cleanupTestCase() {
        if (app)
            app.destroy();
    }

    function test_loaded_example_data() {
        const ids = Probe.readFile(":/edi/examples/index.txt").trim().split(/\s+/).filter(Boolean);
        verify(ids.length > 0, "The build's shipped Examples index supplies the complete case list");
        return ids.map(id => ({ tag: id }));
    }

    function openGroup(pane, missing, context, id) {
        const group = Ui.find(pane, "group." + id, true);
        if (!group) {
            missing.push(context + " group " + id);
            return null;
        }
        group.collapsed = false;
        return group;
    }

    function checkFields(parent, missing, context, names) {
        const controls = Render.descendants(parent);
        for (const name of names) {
            if (!controls.some(control => control.visible && control.objectName === name))
                missing.push(context + " " + name);
        }
    }

    function checkGroup(pane, missing, context, id, prefix, names) {
        const group = openGroup(pane, missing, context, id);
        if (group)
            checkFields(group, missing, context, names.map(name => prefix + "." + name));
        return group;
    }

    function checkTable(group, missing, context, name, model, fields) {
        if (!group)
            return;
        const table = Render.descendants(group).find(item => item.objectName === name && item.visible);
        if (!table || table.count !== model.count) {
            missing.push(context + " " + name + " rows");
            return;
        }
        for (let row = 0; row < model.count; ++row) {
            table.positionViewAtIndex(row, ListView.Contain);
            table.forceLayout();
            checkFields(table.itemAtIndex(row), missing, context, fields.map(field => field + "." + row));
        }
    }

    function checkExperiment(page, experiment, missing) {
        const context = experiment.name;
        const single = experiment.sampleForm === ExperimentViewModel.SingleCrystal;
        const cwl = experiment.beamMode === ExperimentViewModel.ConstantWavelength;
        const xray = experiment.radiationProbe === ExperimentViewModel.Xray;
        verify(single || experiment.sampleForm === ExperimentViewModel.Powder, "Each shipped experiment declares a recognized sample form: " + context);
        verify(cwl || experiment.beamMode === ExperimentViewModel.TimeOfFlight, "Each shipped experiment declares a recognized beam mode: " + context);
        verify(xray || experiment.radiationProbe === ExperimentViewModel.Neutron, "Each shipped experiment declares a recognized radiation probe: " + context);

        const basic = Ui.selectSidebarTab(test, page, "basic");
        const instrument = single ? (cwl ? ["setup_wavelength"] : ["wavelengthBand"]) :
            (cwl ? cwlInstrument.concat(xray ? xrayInstrument : []) : tofInstrument);
        checkGroup(basic, missing, context, "instrument", "instrument", instrument);
        const linked = openGroup(basic, missing, context, "linked_structure");
        checkTable(linked, missing, context, "linkedStructure.list", experiment.linkedStructures, ["linkedStructure.scale"]);
        if (single) {
            const fields = extinctionFields[experiment.extinctionType];
            verify(fields !== undefined, "The census declares the fields of the selected extinction family: " + experiment.extinctionType);
            const selectors = experiment.extinctionType.startsWith("becker-coppens") ? ["type", "mosaicDistribution"] : ["type"];
            checkGroup(basic, missing, context, "extinction", "extinction", selectors.concat(fields));
        } else {
            const profile = profiles[experiment.peakType];
            const background = backgroundFields[experiment.backgroundType];
            verify(profile !== undefined, "The census declares the fields of the selected peak profile: " + experiment.peakType);
            verify(background !== undefined, "The census declares the fields of the selected background family: " + experiment.backgroundType);
            checkGroup(basic, missing, context, "peak", "peak", ["type"].concat(profile));
            const group = checkGroup(basic, missing, context, "background", "background", ["type"].concat(background));
            if (experiment.backgroundType === "line-segment")
                checkTable(group, missing, context, "background.list", experiment.background, ["background.intensity"]);
            else
                checkTable(group, missing, context, "background.terms", experiment.backgroundTerms, ["background.coef"]);
        }
        const extras = Ui.selectSidebarTab(test, page, "extras");
        checkGroup(extras, missing, context, "scattering_source", "scatteringSource",
            xray ? ["xray_form_factor", "xray_dispersion"] : ["neutron_scattering_length"]);
        if (!single) {
            const absorption = absorptionFields[experiment.absorptionType];
            verify(absorption !== undefined, "The census declares the fields of the selected absorption family: " + experiment.absorptionType);
            checkGroup(extras, missing, context, "absorption", "absorption", ["type"].concat(absorption));
            checkGroup(extras, missing, context, "peak", "peak", ["cutoff_fwhm"]);
            if (cwl) {
                const texture = openGroup(extras, missing, context, "preferred_orientation");
                checkTable(texture, missing, context, "preferredOrientation.list", experiment.preferredOrientation,
                    ["preferredOrientation.marchR", "preferredOrientation.marchRandomFract"]);
            }
        }
    }

    function test_loaded_example(data) {
        const folder = Probe.repoUrl("docs/user/cli/" + data.tag + "/project");
        verify(Session.openProject(folder), "The production loader opens the shipped project: " + data.tag + " " + Session.lastError);
        tryVerify(() => app.pagesBuilt > 0 && app.pagesBuilt === app.pagesWanted, 5000,
            "The Experiment page is built for the shipped example: " + data.tag);
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        const project = Session.project;
        const banks = project.bankLabels;
        verify(banks.length > 0, "The shipped example supplies at least one experiment template: " + data.tag);
        const missing = [];
        for (let bank = 0; bank < banks.length; ++bank) {
            project.currentBank = bank;
            tryVerify(() => project.currentExperiment && project.currentExperiment.name === banks[bank], 5000,
                "Each loaded experiment is selected, including every bank of a joint example: " + banks[bank]);
            checkExperiment(Ui.page(app), project.currentExperiment, missing);
        }
        verify(missing.length === 0, "Every type-declared parameter is visible in its Experiment group: " + missing.join(", "));
    }
}
