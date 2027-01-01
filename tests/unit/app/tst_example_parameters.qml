// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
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

    // ADR-0017 §5 and crysta's constant-wavelength profile family give the profile-specific fields.
    readonly property var cwlWidth: ["broad_gauss_u", "broad_gauss_v", "broad_gauss_w"]
    readonly property var tch: ["broad_lorentz_x", "broad_lorentz_y"]
    readonly property var mixing: ["mixing_eta_0", "mixing_eta_1"]
    readonly property var tofWidth: ["broad_gauss_sigma_0", "broad_gauss_sigma_1", "broad_gauss_sigma_2"]
    readonly property var tofLorentz: ["broad_lorentz_gamma_0", "broad_lorentz_gamma_1", "broad_lorentz_gamma_2"]
    readonly property var tofDecay: ["rise_alpha_0", "rise_alpha_1", "decay_beta_0", "decay_beta_1"]
    readonly property var profiles: ({
        "cwl_gaussian": cwlWidth,
        "cwl_lorentzian": cwlWidth,
        "cwl_pseudo_voigt": cwlWidth.concat(mixing),
        "cwl_pseudo_voigt_berar_baldinozzi": cwlWidth.concat(mixing, ["asym_bb_a0", "asym_bb_b0", "asym_bb_a1", "asym_bb_b1", "asym_bb_limit"]),
        "cwl_tch_pseudo_voigt": cwlWidth.concat(tch),
        "cwl_tch_pseudo_voigt_fcj": cwlWidth.concat(tch, ["asym_fcj_sl", "asym_fcj_dl"]),
        "tof_jorgensen": tofWidth.concat(tofDecay),
        "tof_jorgensen_von_dreele": tofWidth.concat(tofDecay, tofLorentz),
        "tof_pseudo_voigt": tofWidth.concat(tofLorentz)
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
            const peak = openGroup(basic, missing, context, "peak_profile");
            if (peak) {
                const fields = profile.map(name => (mixing.includes(name) ? "peak_profile." : "instrument_profile.") + name);
                checkFields(peak, missing, context, ["peak_profile.function"].concat(fields));
            }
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
            checkGroup(extras, missing, context, "peak_profile", "peak_profile", ["cutoff_widths"]);
            if (cwl) {
                const texture = openGroup(extras, missing, context, "preferred_orientation");
                checkTable(texture, missing, context, "preferredOrientation.list", experiment.preferredOrientation,
                    ["preferredOrientation.marchR", "preferredOrientation.marchRandomFract"]);
            }
        }
    }

    function test_loaded_example(data) {
        const folder = ExampleRoots.fixedUrl(data.tag + "/project");
        verify(Session.openProject(folder), "The production loader opens the shipped project: " + data.tag + " " + Session.lastError);
        tryVerify(() => app.pagesBuilt > 0 && app.pagesBuilt === app.pagesWanted, 5000,
            "The Experiment page is built for the shipped example: " + data.tag);
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        Ui.waitForWorkflowPage(test, app);
        const project = Session.project;
        // A scan's experiment rows are runs. Its templates come from the selected experiment or its banks.
        const banks = project.scan ? project.bankLabels : [];
        const count = project.scan ? Math.max(1, banks.length) : project.experiments.count;
        verify(count > 0, "The shipped example supplies at least one experiment template: " + data.tag);
        const missing = [];
        for (let index = 0; index < count; ++index) {
            const name = project.scan ? (banks[index] ?? project.currentExperiment?.name)
                                      : project.experiments.text(index, "name");
            if (!project.scan)
                project.currentExperimentIndex = index;
            else if (banks.length)
                project.currentBank = index;
            tryVerify(() => name && project.currentExperiment?.name === name && project.readyForEdit(), 5000,
                "Each loaded experiment or scan bank is selected and ready: " + data.tag + " " + name);
            checkExperiment(Ui.page(app), project.currentExperiment, missing);
        }
        verify(missing.length === 0, "Every type-declared parameter is visible in its Experiment group: " + missing.join(", "));
    }
}
