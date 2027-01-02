import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui
import "E04Review.js" as Review
import "DisplayedText.js" as Displayed
import "FileSpelling.js" as FileSpelling
import "MeasuredLoad.js" as MeasuredLoad
import "SaveOutcome.js" as SaveOutcome

Item {
TestCase {
    id: test
    name: "DictionaryDisplay"
    when: windowShown
    property var appWindow
    property var expected
    property var selectorGroup: null
    Component { id: application; Main {} }
    function init() {
        // test_dictionary_app_display.py writes the pinned dictionary and runs these cases with it.
        if (!SettingsProof.fileFacts(Probe.referenceUrl("."), "dictionary.json").exists)
            skip("The system test provides the pinned dictionary");
        expected = JSON.parse(Probe.readReferenceFile("dictionary.json"));
        appWindow = application.createObject(null);
        verify(appWindow !== null, "Display checks use the production application window");
        Session.openProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"));
        verify(Session.hasProject, "The independent P1 display project opens in the app");
        verify(waitForRendering(appWindow.contentItem), "The production window renders before inspection");
    }
    function cleanup() {
        if (selectorGroup) selectorGroup.destroy();
        selectorGroup = null;
        Session.closeProject();
        if (appWindow) appWindow.destroy();
    }
    // Whether `text` is a name of the owner's table, whose %1 stands for the part of a variant or basis (ADR-0139).
    function named(name, text) {
        const parts = name.split("%1").map(part => part.replace(/[.*+?^${}()|[\]\\]/g, "\\$&"));
        return new RegExp("^" + parts.join(".+") + "$").test(text);
    }
    function test_page_data() {
        return [{tag: "structure", page: "structure"},
                {tag: "experiment", page: "experiment"},
                {tag: "analysis", page: "analysis"},
                {tag: "report", page: "report"}];
    }
    function test_page(data) {
        Ui.click(test, Probe, appWindow, "appBar.tab." + data.page);
        tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem, 0, 0).x) < 1,
                  2000, "The selected workflow page reaches the actual viewport");
        const tier = data.page === "analysis" ? "extras" : "basic";
        const tab = Ui.control(Probe, appWindow, "sideBar.tab." + tier);
        if (tab && !tab.checked) Ui.click(test, Probe, appWindow, "sideBar.tab." + tier);
        tryVerify(() => !Ui.moving(Ui.page(appWindow)), 2000,
                  "The selected sidebar finishes its transition before inspection");
        const root = Ui.page(appWindow);
        const anchor = {structure: "cell", experiment: "instrument", analysis: "minimizer", report: "reportContents"}[data.page];
        Ui.expandGroup(test, Probe, appWindow, "group." + anchor);
        const anchorGroup = Ui.control(Probe, appWindow, "group." + anchor);
        verify(anchorGroup !== null, "Each checked page reaches its expected real sidebar group");
        const shown = Review.descendants(anchorGroup).filter(item => Ui.rendered(item));
        verify(shown.length > 0, "Every checked page has real rendered content");
        for (const item of shown) {
            if (typeof item.text !== "string") continue;
            verify(!/^_[a-zA-Z0-9_]+\./.test(item.text),
                   "A rendered field never shows a raw EDI data name");
            verify(!expected.tokens.includes(item.text),
                   "A rendered field shows its dictionary option name rather than the stored token");
        }
        for (const group of [anchorGroup]) {
            const id = String(group.objectName).slice(6);
            const reference = expected.categories[id];
            if (!reference || typeof group.title !== "string") continue;
            compare(group.title, reference.loop ? reference.loop_title : reference.title,
                    "Every rendered category title follows its dictionary source");
            compare(String(group.titleArea.ToolTip.text), reference.description,
                    "The tooltip of a category's title is the dictionary's sentence about it, without the category's name");
        }
        for (const field of shown.filter(item => item.item && typeof item.label === "string")) {
            const uid = String(field.item.category) + "." + String(field.item.name);
            const reference = expected.items[uid];
            if (!reference) continue;
            const names = expected.names[uid] || [];
            const labels = [reference.display_name];
            for (const token in (reference.variants || {})) {
                const variant = reference.variants[token];
                if (variant && variant.display_name) labels.push(variant.display_name);
            }
            verify(names.length > 0 ? names.some(row => test.named(row.title, field.label)) : labels.includes(field.label),
                   "Every rendered parameter field uses its sidebar title (ADR-0139), or its dictionary label without one: " +
                   uid + " " + field.label);
            // A parameter of the names table has its full name there and no file item any more (ADR-0139, points 2 and 3).
            const tag = reference.edi_names ? reference.edi_names[0] : reference.cif_tag;
            verify([field].concat(Review.descendants(field)).some(item =>
                       typeof item.mapToItem === "function" && item.ToolTip &&
                       (names.length > 0 ? names.some(row => test.named(row.full, item.ToolTip.text.split("\n")[0]))
                                         : item.ToolTip.text.includes(tag))),
                   "Every rendered parameter has its full name in a tooltip, or its file item without one: " + uid);
        }
        if (data.page !== "structure") return;
        const parameter = Session.project.currentStructure.cell.lengthA;
        parameter.value = 3.890915;
        Ui.expandGroup(test, Probe, appWindow, "group.cell");
        const field = Ui.control(Probe, appWindow, "cell.length_a");
        verify(field !== null, "Cell display is checked through its real field");
        Ui.scrollIntoView(field);
        const written = FileSpelling.parameter(Session.project.currentStructure.text.text, "cell.length_a");
        compare(written, "3.890915", "The fixed cell keeps its full input in the file and Text tab");
        tryCompare(field, "text", "3.890915", 2000, "The field shows every digit of a value that fits it");
        compare(field.label, "Length a", "The field has the sidebar title of the owner's table (ADR-0139)");
        verify(field.ToolTip.text.includes("Cell length a"), "The field tooltip has the parameter's full name");
        field.forceActiveFocus();
        tryCompare(field, "text", "3.890915", 2000, "The field being edited keeps every digit");
        root.forceActiveFocus();
        compare(parameter.value, 3.890915, "Leaving an unchanged edit preserves the stored double");
        parameter.value = 3.8;
        tryCompare(field, "text", FileSpelling.parameter(Session.project.currentStructure.text.text, "cell.length_a"), 2000,
                   "A field retains exactly the file/Text trailing-zero spelling");
        compare(parameter.value, 3.8, "Display padding leaves the stored value unchanged");
    }
    function test_instrument_selectors() {
        const component = Qt.createComponent(Probe.referenceUrl("instrument-group.qml"), Component.PreferSynchronous);
        compare(component.status, Component.Ready, "The production instrument component loads: " + component.errorString());
        selectorGroup = component.createObject(appWindow.contentItem, {
            experiment: Qt.binding(() => Session.project ? Session.project.currentExperiment : null),
            width: 500
        });
        verify(selectorGroup !== null, "The selector actor instantiates the actual production component");
        const anchorGroup = selectorGroup;
        const facility = Review.find(selectorGroup, "instrument.facility");
        const instrument = Review.find(selectorGroup, "instrument.name");
        verify(facility !== null && instrument !== null, "The instrument group has both description selectors");
        compare(facility.label, "Facility", "The facility selector has a capitalised label");
        compare(instrument.label, "Instrument", "The instrument selector has a capitalised label");
        compare(facility.token, "", "An omitted facility displays Not specified");
        compare(instrument.token, "", "An omitted instrument displays Not specified");
        verify(!facility.enabled && !instrument.enabled, "Native experiment metadata selectors are disabled");
        for (const selector of [facility, instrument]) {
            const options = Probe.rows(selector.options);
            compare(options[0].token, "", "Each description list starts with the unspecified token");
            compare(options[0].label, "Not specified", "Each description list starts with Not specified");
        }
        const left = facility.mapToItem(anchorGroup, 0, 0);
        const right = instrument.mapToItem(anchorGroup, 0, 0);
        compare(left.y, right.y, "Description selectors occupy the same row");
        verify(left.x < right.x, "Facility is left of Instrument");
        const wavelength = Review.find(selectorGroup, "instrument.setup_wavelength");
        verify(wavelength.mapToItem(anchorGroup, 0, 0).y > left.y,
               "The description row precedes numeric instrument fields");
        const directory = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"));
        verify(SettingsProof.write(directory, "pattern.xye", "10 21 2\n11 24 3\n12 26 4\n"),
               "The data-file control writes an independently authored measured pattern");
        MeasuredLoad.run(this, appWindow, Session.project, () => {
            verify(!Session.project.loadData(0, String(directory) + "/pattern.xye"),
                   "A file over measured data waits for the user's answer (ADR-0149)");
            MeasuredLoad.answerOneWay(this, Ui.experimentDialog(this, appWindow, "datasets.replaceData"), true);
        });
        verify(facility.enabled && instrument.enabled, "Data-file descriptions can be selected");
        compare(facility.token, "", "A data-file facility starts unspecified");
        compare(instrument.token, "", "A data-file instrument starts unspecified");
        Session.project.currentExperiment.facilityToken = "MLZ";
        compare(Probe.rows(instrument.options).map(row => row.token).join("|"), "|SPODI",
                "MLZ powder instruments exclude single-crystal HEiDi");
        Session.project.currentExperiment.facilityToken = "PSI";
        compare(Probe.rows(instrument.options).map(row => row.token).join("|"), "|HRPT",
                "Changing facility changes the powder instrument list");
        Session.project.currentExperiment.instrumentToken = "HRPT";
        compare(instrument.token, "HRPT", "Selecting an instrument updates the real experiment");
        Session.project.currentExperiment.facilityToken = "";
        compare(instrument.token, "", "Clearing a facility clears its dependent instrument");
        const unspecified = Session.project.currentExperiment.text.text;
        verify(/_instrument\.facility\s+\?/.test(unspecified), "An unspecified facility is written as ?");
        verify(/_instrument\.name\s+\?/.test(unspecified), "An unspecified instrument is written as ?");
        const cif = "data_authored\n" +
            "_easydiffraction_experiment_type.sample_form powder\n" +
            "_easydiffraction_experiment_type.beam_mode 'constant wavelength'\n" +
            "_easydiffraction_experiment_type.radiation_probe neutron\n" +
            "_easydiffraction_experiment_type.scattering_type bragg\n" +
            "_easydiffraction_peak.type cwl_gaussian\n" +
            "_diffrn_radiation_wavelength.value 1.5406\n_pd_calib.2theta_offset 0.123\n" +
            "_diffrn_source.facility 'Authored source'\n_diffrn_source.beamline 'Authored instrument'\n" +
            "_pd_phase_block.id phase\n_pd_phase_block.scale 2.3000\n" +
            "loop_\n_pd_meas.2theta_scan\n_pd_meas.intensity_total\n_pd_meas.intensity_total_su\n" +
            "10 21 2\n11 24 3\n12 26 4\n";
        verify(SettingsProof.write(directory, "authored.cif", cif), "The CIF metadata control writes authored text");
        verify(Session.project.loadExperiments([String(directory) + "/authored.cif"]),
               "The app imports the authored CIF experiment through its public entrance: " + Session.lastError);
        compare(facility.token, "Authored source", "A CIF facility is filled from metadata");
        compare(instrument.token, "Authored instrument", "A CIF instrument is filled from metadata");
        verify(!facility.enabled && !instrument.enabled, "CIF metadata selectors are disabled");
        verify(Probe.rows(instrument.options).some(row => row.token === "Authored instrument"),
               "File metadata outside the catalogue remains visible in the selector");
        const native = Probe.readFile(SettingsProof.localPath(Probe.repoUrl(
            "tests/fixtures/loop_parameter_ids/line-segment/experiments/bank.edi")))
            .replace("data_bank", "data_native_metadata") +
            "\n_instrument.name NativeInstrument\n_instrument.facility NativeFacility\n";
        verify(SettingsProof.write(directory, "native.edi", native), "The native metadata control writes authored text");
        verify(Session.project.loadExperiments([String(directory) + "/native.edi"]),
               "The app imports the authored native experiment");
        compare(facility.token, "NativeFacility", "A native facility is filled from metadata");
        compare(instrument.token, "NativeInstrument", "A native instrument is filled from metadata");
        verify(!facility.enabled && !instrument.enabled, "Native metadata selectors remain disabled");
        Session.closeProject();
        verify(Session.openProject(ExampleRoots.fixedUrl("sc-neut-cwl_pr2nio4-5c2_basic/project")),
               "The sample-form control opens a single-crystal example");
        const single = Session.project.currentExperiment;
        single.facilityToken = "MLZ";
        compare(Probe.rows(single.instrumentOptions).map(row => row.token).join("|"), "|HEiDi",
                "MLZ single-crystal instruments exclude powder SPODI");
    }

    // What a row shows (ADR-0017, point 21): a field the value with every digit where it fits, and fewer digits only
    // where it does not; a table cell three digits outside 0.001 to 1000, and otherwise at most six. Below 0.0001
    // both have a power of ten.
    function test_category_data() {
        return [
            {tag: "cell", page: "structure", tier: "basic", group: "cell", uid: "cell.length_a", value: 3.890915, shown: "3.890915"},
            {tag: "fractional", page: "structure", tier: "basic", group: "atom_site", uid: "atom_site.fract_x", value: 0.33333},
            {tag: "occupancy", page: "structure", tier: "basic", group: "atom_site", uid: "atom_site.occupancy", value: 0.5823456, shown: "0.582346"},
            {tag: "instrument", page: "experiment", tier: "basic", group: "instrument", uid: "instrument.setup_wavelength", value: 1.49412345, shown: "1.49412345"},
            {tag: "peak", page: "experiment", tier: "basic", group: "peak_profile", uid: "instrument_profile.broad_gauss_u", value: 0.123456789, shown: "0.12345679", tooWide: "0.123456789"},
            {tag: "peak-desktop", page: "experiment", tier: "basic", group: "peak_profile", uid: "instrument_profile.broad_gauss_u", value: 0.123456789, desktop: true},
            {tag: "background", page: "experiment", tier: "basic", group: "background", uid: "background.intensity", value: 0.000012345678, shown: "1.23×10⁻⁵"},
            {tag: "linked_structure", page: "experiment", tier: "basic", group: "linked_structure", uid: "linked_structure.scale", value: 1234567.8, shown: "1230000"},
            {tag: "absorption", page: "experiment", tier: "extras", group: "absorption", uid: "absorption.mu_r", value: 0.036123456, shown: "0.036123456"},
            {tag: "preferred_orientation", page: "experiment", tier: "extras", group: "preferred_orientation", uid: "preferred_orientation.march_r", value: 0.923456}
        ];
    }
    // A press on a title that still moves with the opening sidebar can end beside it.
    function atRest(name) {
        let last = "";
        tryVerify(Ui.kept(() => {
            const group = Ui.find(Ui.page(appWindow), name, true);
            appWindow.update();
            if (group === null || !waitForRendering(appWindow.contentItem, 200))
                return false;
            const at = group.titleArea.mapToItem(null, 0, 0), now = at.x + " " + at.y + " " + group.titleArea.width;
            const rests = now === last;
            last = now;
            return rests;
        }), 5000, "The title stands still in the opened sidebar: " + name);
    }
    function test_category(data) {
        if (data.desktop) {
            appWindow.width = 1280;
            appWindow.height = 768;
            tryCompare(appWindow, "width", 1280, 5000, "The peak field uses the ordinary desktop width");
            appWindow.update();
            verify(waitForRendering(appWindow.contentItem), "The desktop layout draws before peak inspection");
        }
        if (data.tooWide)
            Ui.inCompactWindow(test, appWindow, () => {
                // A window this narrow shows the main view or the sidebar, once the page's tabs have said how wide they are.
                Ui.click(test, Probe, appWindow, "appBar.tab." + data.page);
                tryVerify(() => AppSizes.oneSide, 2000, "The page's tabs leave the narrow window room for one side");
                Ui.showSidebar(test, Probe, appWindow);
                atRest("group." + data.group);
                checkCategory(data);
                AppState.showSideBar(false);
            });
        else
            checkCategory(data);
    }
    function desktopPeakSpelling(value, field) {
        // ADR-0017 §21: round to the most significant digits that fit.
        const fits = text => field.fullMetrics.advanceWidth(text) <= field.room;
        verify(!fits(value.toString()), "The full peak value is wider than the desktop field");
        for (let digits = 8; digits >= 2; --digits) {
            const rounded = value.toPrecision(digits);
            if (fits(rounded))
                return rounded;
        }
        verify(false, "The desktop field has room for a shorter plain peak value");
    }

    function checkCategory(data) {
        Ui.click(test, Probe, appWindow, "appBar.tab." + data.page);
        tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem, 0, 0).x) < 1,
                  2000, "The category's page reaches the viewport before sidebar interaction");
        const tab = Ui.control(Probe, appWindow, "sideBar.tab." + data.tier);
        if (tab && !tab.checked) Ui.click(test, Probe, appWindow, "sideBar.tab." + data.tier);
        tryVerify(() => !Ui.moving(Ui.page(appWindow)), 2000,
                  "The category's sidebar finishes its transition");
        if (data.tag === "absorption")
            Session.project.currentExperiment.absorptionType = "cylinder-hewat";
        Ui.expandGroup(test, Probe, appWindow, "group." + data.group);
        const group = Ui.control(Probe, appWindow, "group." + data.group);
        verify(group !== null, "Every numeric category reaches its real group");
        const candidates = Review.descendants(group).filter(item => item.item &&
            String(item.item.category) + "." + String(item.item.name) === data.uid);
        verify(candidates.length > 0, "Every numeric witness reaches its own real parameter editor");
        const field = candidates[0];
        Ui.scrollIntoView(field);
        field.item.value = data.value;
        verify(!field.item.hasUncertainty, "A typed value has no s.u.");
        const written = FileSpelling.parameter(FileSpelling.block(Session.project, field.item), data.uid);
        compare(Number(written), data.value, "The file keeps every digit of a value without s.u., free or fixed");
        const shown = data.desktop ? desktopPeakSpelling(data.value, field) : data.shown || String(data.value);
        let renderer;
        tryVerify(() => {
            renderer = Review.descendants(field).find(item => Displayed.problem(item, shown, false) === "");
            return renderer !== undefined;
        }, 2000, "Every value is drawn with the digits of its place: " + shown + ", not " +
            Review.descendants(field).filter(item => typeof item.text === "string" && item.text !== "").map(item => item.text));
        if (data.desktop)
            verify(renderer.contentWidth <= field.room,
                   "The whole rounded peak value fits: ink " + renderer.contentWidth + " px, room " + field.room + " px");
        if (data.tooWide) {
            verify(field.fullMetrics.advanceWidth(data.shown) <= field.room,
                   "The compact sidebar leaves room for the eight-digit value");
            verify(field.fullMetrics.advanceWidth(data.tooWide) > field.room,
                   "A field drops a digit only where the whole value does not fit: " + field.room);
        }
        compare(field.item.value, data.value, "The native rendered display preserves the input double");
    }

}

TestCase {
    id: stateTest
    visible: true
    width: 600
    height: 800
    name: "DescriptionLoadState"
    when: windowShown
    property var selectorGroup: null
    function cleanup() {
        if (selectorGroup) selectorGroup.destroy();
        selectorGroup = null;
        Session.closeProject();
    }
    function test_description_load_state_data() {
        const rows = [];
        for (const form of ["powder", "single"]) {
            for (const path of ["fresh", "replace", "reopen", "native_filename", "cif"]) {
                if (form === "single" && path === "native_filename") continue;
                rows.push({tag: form + "_" + path, form: form, path: path});
            }
        }
        return rows;
    }
    function test_description_load_state(data) {
        if (!SettingsProof.fileFacts(Probe.referenceUrl("."), "instrument-group.qml").exists)
            skip("The system test provides the production instrument group");
        const single = data.form === "single";
        const project = single ? ExampleRoots.fixed("sc-neut-cwl_pr2nio4-5c2_basic/project")
                               : "tests/fixtures/loop_parameter_ids/line-segment";
        verify(Session.openProject(Probe.repoUrl(project)), "The load-state witness opens its sample form");
        const directory = SettingsProof.copyProject(Probe.repoUrl(project));
        const component = Qt.createComponent(Probe.referenceUrl("instrument-group.qml"), Component.PreferSynchronous);
        compare(component.status, Component.Ready, "The load-state witness loads the production instrument group");
        selectorGroup = component.createObject(stateTest, {
            experiment: Qt.binding(() => Session.project ? Session.project.currentExperiment : null), width: 500
        });
        verify(selectorGroup !== null, "Load-state assertions inspect the actual production selectors");
        const facility = Review.find(selectorGroup, "instrument.facility");
        const instrument = Review.find(selectorGroup, "instrument.name");
        verify(facility !== null && instrument !== null, "Both sample forms expose facility and instrument selectors");
        const file = single ? "pattern.hkl" : "pattern.xye";
        const points = single ? "2 0 0 21 2\n4 0 0 24 3\n6 0 0 26 4\n"
                              : "10 21 2\n11 24 3\n12 26 4\n";
        verify(SettingsProof.write(directory, file, points), "Load-state data are independently authored observations");
        if (data.path === "cif") {
            const cif = "data_state\n" +
                "_easydiffraction_experiment_type.sample_form '" + (single ? "single crystal" : "powder") + "'\n" +
                "_easydiffraction_experiment_type.beam_mode 'constant wavelength'\n" +
                "_easydiffraction_experiment_type.radiation_probe neutron\n" +
                "_easydiffraction_experiment_type.scattering_type bragg\n" +
                (single ? "" : "_easydiffraction_peak.type cwl_gaussian\n_pd_calib.2theta_offset 0.123\n") +
                "_diffrn_radiation_wavelength.value 1.5406\n" +
                "_diffrn_source.facility 'Authored source'\n_diffrn_source.beamline 'Authored instrument'\n" +
                "_pd_phase_block.id " + (single ? "pr2nio4" : "phase") + "\n_pd_phase_block.scale 2.3\n" +
                (single ? "loop_\n_refln.index_h\n_refln.index_k\n_refln.index_l\n_refln.intensity_meas\n_refln.intensity_meas_su\n"
                        : "loop_\n_pd_meas.2theta_scan\n_pd_meas.intensity_total\n_pd_meas.intensity_total_su\n") + points;
            verify(SettingsProof.write(directory, "state.cif", cif), "The metadata control uses authored CIF declarations");
            verify(Session.project.loadExperiments([String(directory) + "/state.cif"]),
                   "Both sample forms import metadata-bearing CIF: " + Session.lastError);
        } else if (data.path === "native_filename") {
            const name = single ? "pr2nio4" : "bank";
            let native = Probe.readFile(SettingsProof.localPath(Probe.repoUrl(project + "/experiments/" + name + ".edi")));
            native = native.replace(/^data_\S+/, "data_state_native");
            native = native.replace(/_instrument\.(name|facility)[^\n]*\n/g, "");
            native += "\n_instrument.name 'Authored instrument'\n_instrument.facility 'Authored source'\n_data_source.file_name " + file + "\n";
            verify(SettingsProof.write(directory, "state.edi", native), "Native metadata includes a persisted data filename");
            verify(Session.project.loadExperiments([String(directory) + "/state.edi"]),
                   "The native import restores authored metadata and data provenance: " + Session.project.lastError);
        } else {
            if (data.path === "replace") {
                Session.project.currentExperiment.facilityToken = single ? "MLZ" : "PSI";
                Session.project.currentExperiment.instrumentToken = single ? "HEiDi" : "HRPT";
                compare(instrument.token, single ? "HEiDi" : "HRPT", "The replacement control starts with nonempty metadata");
            }
            MeasuredLoad.run(this, null, Session.project, () =>
                verify(Session.project.loadData(0, String(directory) + "/" + file),
                   "The public data-file entrance loads observations for both sample forms"));
            verify(facility.enabled && instrument.enabled, "A current data-file load enables both description selectors");
            compare(facility.token, "", "Every data-file transition resets facility to Not specified");
            compare(instrument.token, "", "Every data-file transition resets instrument to Not specified");
            if (data.path !== "reopen") return;
            Session.project.currentExperiment.facilityToken = single ? "MLZ" : "PSI";
            Session.project.currentExperiment.instrumentToken = single ? "HEiDi" : "HRPT";
            const destination = Probe.scratchProjectUrl();
            SaveOutcome.verifySave(this, Session, () => Session.saveAs(destination),
                                   "Data-loaded observations and chosen descriptions save through the project writer");
            Session.closeProject();
            verify(Session.openProject(destination), "The saved project reopens through its native entrance");
        }
        const saved = data.path === "reopen";
        compare(facility.token, saved ? (single ? "MLZ" : "PSI") : "Authored source",
                "A native or CIF entrance displays the facility stored in that file");
        compare(instrument.token, saved ? (single ? "HEiDi" : "HRPT") : "Authored instrument",
                "A native or CIF entrance displays the instrument stored in that file");
        verify(!facility.enabled && !instrument.enabled,
               "Native and CIF entrances lock descriptions even when measured-data provenance is present");
    }

}
}
