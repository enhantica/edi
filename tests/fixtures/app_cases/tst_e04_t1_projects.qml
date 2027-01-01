// live_examples: The catalogue-opening case opens the actual published app entries.
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import "../../unit/app/UiInteraction.js" as Ui
import "../../unit/app/RenderedTable.js" as Render
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../e04_t1/oracle.js" as Oracle
import "../e04_t1/app_selection.js" as Selection

TestCase {
    id: test
    name: "E04T1ExistingProjects"
    when: windowShown
    property var appWindow
    readonly property var experimentCorpus: Oracle.frozen.corpus.concat(Selection.live.corpus)
    readonly property string typeIvExample: "pd-neut-cwl_nio-d20_synthetic"
    Component {
        id: application
        Main {}
    }

    function initTestCase() {
        failOnWarning(Probe.softwareOffscreenWithoutGl() ? /\A(?!(?:QRhiGles2: Failed to create (?:temporary context|context)|window doesn\x27t exist\.)\z)[\s\S]*\z/ : /.*/);
        // The width of a desktop window: a narrower one shows only the sidebar or the main view.
        appWindow = application.createObject(null, {width: 1300, height: 1000});
        verify(appWindow !== null, "I19: existing-project tests load production Main");
        verify(waitForRendering(appWindow.contentItem), "I19: the real window is ready for input");
    }
    function appProjects() {
        const ids = expectedAppIds();
        return ids.map(id => {
            // Before: every example's values as they are now. After: those of the files the tested app opens, which are
            // the fixed copies for all but the few examples built into it.
            const project = Selection.live.projects.find(candidate => candidate.id === id) ?? Oracle.frozen.projects.find(candidate => candidate.id === id);
            verify(project !== undefined, "Every declared catalogue row has a project population witness: " + id);
            return project;
        });
    }
    function expectedAppIds() {
        return Selection.live.ids;
    }
    function init() {
        // A partial run can encounter Qt Graphs' first probe in any case.
        // Exempt its exact context/first-window diagnostics only on a software offscreen
        // host whose independent QOpenGLContext creation actually fails.
        failOnWarning(Probe.softwareOffscreenWithoutGl() ? /\A(?!(?:QRhiGles2: Failed to create (?:temporary context|context)|window doesn\x27t exist\.)\z)[\s\S]*\z/ : /.*/);
        Session.closeProject();
        Session.examples.searchText = "";
        Session.examples.filterValue = "";
        Session.examples.filterProperty = "purpose";
        click("appBar.tab.home");
        click("home.start");
    }
    function cleanupTestCase() {
        Probe.clearWatches();
        Session.closeProject();
        verify(waitForRendering(appWindow.contentItem), "I10: pending page loads settle before the test window is destroyed");
        appWindow.destroy();
    }
    function visibleControl(name) {
        return Ui.control(Probe, appWindow, name);
    }
    function click(name) {
        Ui.click(test, Probe, appWindow, name);
    }
    function openPublished(id) {
        click("appBar.tab.project");
        const pane = Ui.selectSidebarTab(test, Ui.page(appWindow), "basic");
        Ui.expandGroup(test, Probe, appWindow, "group.examples");
        let list, search;
        tryVerify(() => {
            list = Ui.find(pane, "examples.list", true);
            search = Ui.find(pane, "examples.search", true);
            return list !== null && search !== null;
        }, 2000, "The selected Main pane materializes the example list and search after expansion");
        compare(list.count, expectedAppIds().length, "Every catalogue and declared app-only example reaches its row");
        verify(Probe.rows(Session.examples).some(row => row.exampleId === id), "The requested example is in the unfiltered catalogue: " + id);
        Ui.scrollIntoView(search);
        tryVerify(() => search.enabled && visibleControl("examples.search") === search && Ui.exposed(search), 2000, "Scrolling exposes the actual catalogue search field for input");
        click("examples.search");
        verify(SettingsProof.type(search, id), "Actual input searches for the registered example ID: " + id);
        tryCompare(Session.examples, "searchText", id, 2000, "The catalogue applies the text typed into its search field");
        let index = -1;
        tryVerify(() => {
            index = Probe.rows(Session.examples).map(row => row.exampleId).indexOf(id);
            return index >= 0;
        }, 2000, "The filtered catalogue still contains the exact registered ID: " + id);
        list.positionViewAtIndex(index, ListView.Contain);
        list.forceLayout();
        tryVerify(() => list.itemAtIndex(index)?.exampleId === id, 2000, "Positioning materializes the matching catalogue row: " + id);
        const row = list.itemAtIndex(index);
        Ui.scrollIntoView(row);
        tryVerify(() => {
            const target = visibleControl("examples.open." + id);
            return target !== null && target.exampleId === id && target.enabled && Ui.exposed(target);
        }, 2000, "The matching catalogue row is visible and enabled for real input: " + id);
        click("examples.open." + id);
        // Rendering a frame does not prove that a deferred row press opened its
        // project. Observe the result, including identity, before reading it.
        tryVerify(() => (Session.hasProject && Session.openedExample === id) || Session.lastError !== "", 2000, "I19: the selected Example completes its open: " + id);
        verify(Session.hasProject && Session.openedExample === id, "I19: the selected Example opens without refusal: " + id + " " + Session.lastError);
    }

    function showMessages() {
        click("statusBar.warnings");
        const dialog = findChild(appWindow, "warnings");
        verify(dialog !== null, " idea 24: status click reaches the central Messages dialog");
        tryCompare(dialog, "opened", true, 2000, " idea 24: central dialog opens through real input");
        compare(Session.loadWarnings.unviewedCount, 0, " idea 24: showing the list marks messages viewed");
        return dialog;
    }

    function same(actual, expected, message) {
        compare(JSON.stringify(actual), JSON.stringify(expected), message);
    }
    function textVisible(fragment, message) {
        tryVerify(() => Ui.text(Ui.windowRoot(appWindow)).includes(fragment), 2000, message);
    }
    function visibleTitle(text) {
        return text.replace(/\u2060/g, "").replace(/\u00a0/g, " ");
    }
    function reportNumber(value, decimals) {
        const magnitude = Math.abs(value);
        return magnitude !== 0 && (magnitude < 0.001 || magnitude >= 1000) ? Number(value.toPrecision(3)) : Number(value.toFixed(decimals));
    }
    function populated(expected) {
        verify(Session.hasProject, "I19: selected project opens: " + expected.id + " " + Session.lastError);
        const project = Session.project;
        compare(project.name, expected.metadata["_metadata.name"], "I19: opened metadata belongs to the selected project");
        compare(project.title, expected.metadata["_metadata.title"] ?? "Untitled Project", "I19: title follows declared metadata or the UI default regression pin");
        same(Probe.rows(project.structures).map(r => r.name).sort(), expected.structures.map(r => r.name).sort(), "I19: every structure is loaded");
        const datasets = expected.datasets || [];
        if (datasets.length) {
            verify(project.scan, "Scan examples expose their dataset catalogue");
            same(Probe.rows(project.experiments).map(r => r.file), datasets.map(d => d.file), "Every independently inventoried scan filename appears once in scan order");
            same(Probe.rows(project.experiments).map(r => r.name), datasets.map(d => d.file.replace(/\.[^.]+$/, "")), "Every scan row is named after its independently inventoried data file");
        } else if (expected.series) {
            verify(project.series, "The authored per-bank scan opens as a joint series");
            compare(project.seriesPointCount, expected.series.points.length, "Every complete independently declared series point is listed");
            compare(project.experiments.count, expected.series.points.length, "The series exposes every point to its current-experiment selector");
            compare(project.bankLabels.length, expected.series.banks.length, "Every declared series bank remains selectable");
        } else {
            same(Probe.rows(project.experiments).map(r => r.name).sort(), expected.experiments.slice().sort(), "I19: every experiment is loaded");
        }
        click("appBar.tab.project");
        click("sideBar.tab.text");
        textVisible(expected.metadata["_metadata.name"], "I19: Project Text renders loaded metadata");
        click("appBar.tab.structure");
        const structures = Probe.rows(project.structures);
        for (let i = 0; i < structures.length; ++i) {
            project.currentStructureIndex = i;
            const structure = project.currentStructure;
            const frozen = expected.structures.find(s => s.name === structure.name);
            verify(frozen !== undefined, "I19: selected structure has an independent file oracle");
            compare(Probe.rows(structure.atomSites).length, frozen.atoms, "I19: Structure includes every committed atom");
            compare(structure.cell.lengthA.value, frozen.cellA, "I19: Structure contains the loaded cell");
            if (frozen.magneticGroup)
                compare(structure.magneticGroup.number_bns, frozen.magneticGroup, "I19: Structure retains the committed magnetic BNS identity");
            if (frozen.spaceGroupNumber)
                compare(structure.spaceGroup.itNumber, frozen.spaceGroupNumber, "I19: Structure retains the committed IT space-group number");
            click("sideBar.tab.text");
            textVisible("_cell.length_a", "I19: Structure Text is populated by the loaded block");
        }
        const experiments = expected.series ? expected.experiments : Probe.rows(project.experiments);
        const selected = datasets.length ? [...new Set([0, Math.floor(datasets.length / 2), datasets.length - 1])] : experiments.map((_, index) => index);
        for (const i of selected) {
            if (expected.series) {
                project.currentExperimentIndex = 0;
                project.currentBank = expected.series.banks.indexOf(expected.experiments[i]);
            } else {
                project.currentExperimentIndex = i;
            }
            tryCompare(project, "calculating", false, 5000, "A selected dataset finishes its lazy read and projection");
            const experiment = project.currentExperiment;
            const frozen = experimentCorpus.find(c => c.project === expected.path && c.experiment === experiment.name);
            verify(frozen !== undefined, "I19: selected experiment has an independent file oracle");
            if (frozen.singleCrystal) {
                const reflections = Probe.rows(experiment.singleCrystalReflections);
                const declared = frozen.loops.refln || [];
                compare(experiment.calculationOnly, declared.length === 0, "The declared reflection population distinguishes simulation from measured input");
                if (declared.length) {
                    compare(reflections.length, declared.length, "I19: single crystals retain every independently authored reflection");
                    reflections.forEach((row, index) => {
                        const saved = declared[index];
                        compare([row.h, row.k, row.l].join(" "), [saved.index_h.value, saved.index_k.value, saved.index_l.value].join(" "), "I19: single-crystal Miller indices retain their signed source order");
                        compare(row.intensityMeas, saved.intensity_meas.value, "I19: measured F squared equals the saved reflection input");
                        compare(row.intensityMeasSu, saved.intensity_meas_su.value, "I19: measured uncertainty equals the saved reflection input");
                    });
                } else {
                    compare(experiment.singleCrystalReflections.simulated, true, "The source without observations publishes generated reflections");
                    verify(reflections.length > 0, "The simulation generates a nonempty reflection table");
                    reflections.forEach(row => {
                        verify(Number.isNaN(row.intensityMeas) && Number.isNaN(row.intensityMeasSu), "Generated reflections never acquire invented measurements or uncertainties");
                        verify(Number.isFinite(row.intensityCalc) && row.intensityCalc >= 0, "The simulation publishes finite nonnegative calculated intensities");
                        verify([row.h, row.k, row.l].every(Number.isInteger), "Generated Miller indices are integral");
                    });
                }
            } else {
                compare(experiment.peakType, frozen.peakType, "I19: loaded powder profile is preserved");
                const pointInput = expected.series ? expected.series.first_point[experiment.name] : (datasets.length ? datasets[i] : null);
                const range = pointInput ? pointInput.range : frozen.range;
                tryCompare(experiment.measuredRange, "points", range[3], 5000, "The selected experiment publishes its independently measured point count");
                fuzzyCompare(experiment.measuredRange.minimum, range[0], 1e-10, "The selected dataset displays the independent ASCII axis minimum");
                fuzzyCompare(experiment.measuredRange.step, range[2], 0.00005, "The selected dataset preserves the independent mean axis step");
                fuzzyCompare(experiment.measuredRange.maximum, range[1], 1e-10, "The selected dataset displays the independent ASCII axis maximum");
            }
            if (datasets.length || expected.series) {
                const samples = expected.series ? expected.series.first_point[experiment.name].samples : datasets[i].samples;
                tryVerify(() => {
                    const rows = Probe.rows(experiment.pattern);
                    return samples.every(sample => {
                        const row = rows[sample.index];
                        return row !== undefined && Math.abs(row.x - sample.values[0]) < 1e-9 && Math.abs(row.intensityMeas - sample.values[1]) < 1e-9 && Math.abs(row.intensityMeasSu - sample.values[2]) < 1e-9;
                    });
                }, 5000, "Selected datasets publish their own independent measured values and uncertainties");
            }
            click("appBar.tab.experiment");
            click("sideBar.tab.text");
            if (frozen.singleCrystal) {
                const show = visibleControl("text.show");
                verify(show !== null, "Single-crystal input retains the actual text mode selector");
                click("text.show");
                tryCompare(show.popup, "opened", true, 1000, "Text choices open through actual input");
                verify(SettingsProof.key(show, Qt.Key_End), "The text selector receives End in its real window");
                verify(SettingsProof.key(show, Qt.Key_Return), "The text selector commits Everything through real input");
                tryCompare(Preferences, "textShow", "everything", 1000, "Measured reflections appear under Everything");
            }
            const field = frozen.singleCrystal ? (frozen.loops.refln ? "_refln.index_h" : "_experiment_type.sample_form") : "_peak_profile.function";
            textVisible(field, "I19: Experiment Text is populated by the loaded category");
            click("sideBar.tab.basic");
            click("sideBar.tab.extras");
            click("appBar.tab.analysis");
            click("sideBar.tab.basic");
            verify(Probe.rows(project.parameters).length > 0, "I19: Analysis has loaded parameter rows");
            click("sideBar.tab.extras");
            click("sideBar.tab.text");
        }
        // The owner's report defaults omit Data; explicitly include it for the
        // retained measured-range and point-count witness.
        project.report.hidden = Array.from(project.report.hidden).filter(key => key !== "data");
        click("appBar.tab.report");
        tryVerify(() => visibleControl("report.preview") !== null, 2000, "The selected Report page finishes loading its live preview");
        const preview = visibleControl("report.preview");
        tryVerify(() => project.report.modelRevision > 0, 15000, "The report publishes a model for the opened project: " + expected.id);
        // The report names its sections first and makes them one by one; a large project takes a while.
        tryVerify(() => project.report.complete, 60000, "The report finishes making every section before it is read: " + expected.id);
        tryVerify(() => {
            const title = findChild(preview, "report.preview.title");
            const expectedTitle = expected.metadata["_metadata.title"] || expected.metadata["_metadata.name"];
            return title !== null && visibleTitle(title.text) === visibleTitle(expectedTitle);
        }, 2000, "The rendered preview title belongs to the opened project: " + expected.id);
        tryVerify(() => preview.model.contents.some(item => item.key === "data" && item.included), 2000, "The preview includes the actual Data subsection before checking its measured summary");
        // A section is made once it comes near the view, and kept: go through the whole report first.
        const nearEnd = () => preview.contentY >= preview.contentHeight - preview.height - 1;
        for (let screen = 0; screen < 200; ++screen) {
            appWindow.update();
            verify(waitForRendering(preview), "The report draws each screen it is scrolled to: " + expected.id);
            tryVerify(() => Render.descendants(preview).every(item => item.asynchronous !== true || !item.active || item.status !== Loader.Loading), 5000, "The sections near the shown part of the report finish loading: " + expected.id);
            if (nearEnd()) break;
            preview.contentY = Math.min(preview.contentY + preview.height / 2, preview.contentHeight - preview.height);
        }
        verify(nearEnd(), "The report is read to its end: " + expected.id);
        tryVerify(() => {
            const loaders = Render.descendants(preview).filter(item => item.asynchronous === true && item.active && item.sourceComponent !== undefined);
            return loaders.length > 0 && loaders.every(loader => loader.status === Loader.Ready);
        }, 5000, "The preview finishes loading its report sections before sampling their visible text");
        appWindow.update();
        verify(waitForPolish(preview) && waitForRendering(preview), "The selected project's preview lays out and renders before reading its document");
        // Numeric cells render separate left, decimal-point and right Text items.
        // Join their actual rendered parts within each cell before parsing numbers.
        const cells = Render.descendants(preview).filter(item => typeof item.column === "number" && typeof item.text === "string" && typeof item.parts !== "undefined");
        const cellTexts = cells.map(cell => Render.texts(cell).map(item => item.text).join(""));
        const text = Render.texts(preview).map(item => Probe.plainText(item.text)).concat(cellTexts).join("\n");
        ["Project summary", "Analysis", "Structures", "Experiments"].forEach(heading => verify(text.includes(heading), "The live preview renders every required report section: " + heading));
        const superscripts = {
            "⁰": "0",
            "¹": "1",
            "²": "2",
            "³": "3",
            "⁴": "4",
            "⁵": "5",
            "⁶": "6",
            "⁷": "7",
            "⁸": "8",
            "⁹": "9",
            "⁻": "-",
            "⁺": "+"
        };
        const numericText = text.replace(/([-+]?\d+(?:\.\d+)?)×10([⁰¹²³⁴⁵⁶⁷⁸⁹⁻⁺]+)/g, (_, value, exponent) => value + "e" + Array.from(exponent).map(char => superscripts[char]).join(""));
        const numbers = (numericText.match(/[-+]?\d+(?:\.\d+)?(?:[eE][-+]?\d+)?/g) || []).map(Number);
        const reported = expected.structures.filter(s => !expected.hiddenStructures?.includes(s.name));
        if (expected.hiddenStructures)
            same(preview.model.structures.map(row => row.id).sort(), reported.map(s => s.name).sort(), "The preview lists only structures with active links");
        reported.forEach(s => {
            verify(preview.model.structures.some(row => row.id === s.name), "The preview contains each committed structure: " + s.name);
            if (s.spaceGroup)
                verify(text.includes(s.name) && text.includes(s.spaceGroup), "The preview renders the original structure name and space-group text: " + s.name);
            s.displayCell.forEach(value => verify(numbers.some(n => Math.abs(n - value) < 0.00005), "Preview cell lengths and angles agree with independently rounded committed input: " + s.name + " " + value + "; rendered cells=" + JSON.stringify(cellTexts)));
        });
        expected.experiments.forEach(name => {
            verify(text.includes(name), "The preview names every loaded experiment: " + name);
            const frozen = experimentCorpus.find(c => c.project === expected.path && c.experiment === name);
            if (frozen.singleCrystal && !frozen.loops.refln) {
                const reportExperiment = preview.model.experiments.find(row => row.id === name);
                verify(reportExperiment !== undefined, "The simulation has its own report experiment");
                const measured = reportExperiment.categories.find(row => row.id === "measured_reflections");
                verify(measured !== undefined && measured.rows.some(row => /reflection/i.test(row.label) && Number(row.text) === 0), "The simulation report declares zero measured reflections");
                verify(text.includes("Measured reflections"), "The rendered report distinguishes measurements from generated reflections");
            } else if (frozen.singleCrystal) {
                const reflection = frozen.loops.refln[0];
                // The dictionary displays measured F² and its uncertainty to three decimal places.
                const measured = reportNumber(reflection.intensity_meas.value, 3);
                const uncertainty = reportNumber(reflection.intensity_meas_su.value, 3);
                [frozen.loops.refln.length, measured, uncertainty].forEach(value => verify(numbers.some(n => Math.abs(n - value) < 0.00005), "Preview reflection count, measured value and uncertainty agree with committed single-crystal data at report precision: " + name + " " + value));
            } else {
                let reportRange = frozen.range;
                // Before: the points saved in the project file. After: the scan's first pattern, which its
                // report shows (ADR-0034, decision 4).
                if (expected.series)
                    reportRange = expected.series.first_point[name].range;
                else if (datasets.length)
                    reportRange = datasets[selected[selected.length - 1]].range;
                // The owner’s 2026-11-09 notation rule takes precedence outside [0.001, 1000).
                // Inside it, the dictionary gives two places for TOF and three for 2θ.
                const decimals = frozen.mode === "tof" ? 2 : 3;
                const endpoints = reportRange.slice(0, 2).map(value => reportNumber(value, decimals));
                endpoints.concat(reportRange[3]).forEach(value => verify(numbers.some(n => Math.abs(n - value) < 0.00005), "Preview Data endpoints and point count agree with the display format of the committed data: " + name + " " + value + "; rendered cells=" + JSON.stringify(cellTexts)));
            }
        });
        verify(text.includes("crysta"), "The rendered Analysis software subsection names the effective engine");
    }
    function test_examples_registry_is_complete() {
        same(Probe.rows(Session.examples).map(r => r.exampleId), expectedAppIds(), "The app contains exactly the approved catalogue and declared app-only cases in order");
        openPublished(typeIvExample);
        const project = Session.project;
        const structure = project.currentStructure;
        const experiment = project.currentExperiment;
        compare(structure.name, "nio", "The added catalogue row opens the authored NiO structure");
        compare(structure.magneticGroup.number_bns, "15.90", "The supplied NiO input retains its type IV BNS group");
        compare(experiment.name, "d20", "The catalogue example opens the authored D20 experiment");
        tryCompare(experiment.measuredRange, "points", 1401, 5000, "The complete independently specified simulated pattern is present");
        compare(experiment.measuredRange.minimum, 10, "The simulated pattern starts at its declared angle");
        compare(experiment.measuredRange.maximum, 150, "The simulated pattern ends at its declared angle");
    }
    function test_every_example_opens_through_its_page_row_data() {
        return appProjects().map(p => ({
                    tag: p.id,
                    expected: p
                }));
    }
    function test_every_example_opens_through_its_page_row(data) {
        const diagnostics = data.expected.loaderWarning ? data.expected.loaderWarning.split("\n").map(line => line.replace(/^Warning: /, "")) : [];
        compare(Probe.libraryLoadWarning(Probe.repoUrl(data.expected.path)), diagnostics.map(message => "Warning: " + message).join("\n"), "The library emits exactly the diagnostics implied by the saved project");
        openPublished(data.expected.id);
        if (data.expected.datasets?.length || data.expected.series) {
            const project = Session.project;
            tryVerify(() => project.scan && (!data.expected.series || project.series) && !project.calculating &&
                      project.currentExperiment?.measuredRange.points > 0, 8000,
                      "I19: the opened scan reads its initial measured pattern before checking calculation notices");
        }
        const expectedMessages = diagnostics.map(message => ["warning", message]);
        for (const experiment of experimentCorpus.filter(row => row.project === data.expected.path && row.angleCorrection)) {
            const {offset, excluded} = experiment.angleCorrection;
            expectedMessages.push(["information", experiment.experiment + ": " + excluded + " point(s) fall outside 0° to 180° once the 2θ offset of " + offset + "° is applied; they take no part in the calculation or the fit."]);
        }
        same(Probe.rows(Session.loadWarnings).map(row => [row.severity, row.message]), expectedMessages, "The app lists exactly the saved-project warnings and calculation notices with their severities");
        if (diagnostics.length) {
            const dialog = showMessages();
            diagnostics.forEach((diagnostic, index) => {
                tryVerify(() => {
                    const message = visibleControl("warnings.message." + index);
                    return message !== null && message.text === diagnostic;
                }, 2000, " ideas 24/26: each file-derived loader warning is shown in the central list");
            });
            if (data.expected.loaderWarning)
                compare(Session.project.analysis.minimizerType, "crysta", "review-4 F1: the GUI displays the effective supported minimizer");
            click("warnings.dismissAll");
            compare(Session.loadWarnings.count, 0, " idea 24: real Dismiss all input clears the central list");
            dialog.close();
            tryCompare(dialog, "opened", false, 2000, " idea 24: central dialog finishes closing before workflow input");
        }
        populated(data.expected);
    }
    // In the fixed copy the south-bank scales are free and the north-bank ones, which share them, are not.
    function test_shared_scales_that_differ_are_told() {
        const path = "tests/fixtures/projects/pd-neut-tof_ferrite-austenite-beer/project";
        const told = ["ferrite", "austenite"].map(phase => "crysta.domain.shared_ignored: shared parameter 'expt_s2.linked_structure." + phase + ".scale': every experiment takes its value and free flag");
        compare(Probe.libraryLoadWarning(Probe.repoUrl(path)), told.map(message => "Warning: " + message).join("\n"), "The library tells of both shared scales");
        Session.openProject(Probe.repoUrl(path));
        verify(Session.hasProject, "The project opens all the same");
        same(Probe.rows(Session.loadWarnings).map(row => [row.severity, row.message]), told.map(message => ["warning", message]), "The app lists both warnings");
        const dialog = showMessages();
        told.forEach((message, index) => tryVerify(() => visibleControl("warnings.message." + index)?.text === message, 2000, "Each warning is in the list"));
        dialog.close();
    }
    function test_verification_directories_keep_their_independent_project_population_data() {
        return Oracle.frozen.projects.filter(p => p.verification).map(p => ({
                    tag: p.id,
                    expected: p
                }));
    }
    function test_verification_directories_keep_their_independent_project_population(data) {
        verify(!Probe.rows(Session.examples).some(row => row.exampleId === data.expected.id), "A verification project remains outside the app catalogue");
        Session.openProject(Probe.repoUrl(data.expected.path));
        verify(Session.hasProject, "The retained verification directory remains loadable");
        compare(Session.openedExample, "", "A directory load cannot claim an example row selection");
        populated(data.expected);
    }
    function test_retained_fixture_directories_keep_their_independent_project_population_data() {
        const ids = expectedAppIds();
        return Oracle.frozen.projects.filter(p => !ids.includes(p.id) && !p.verification).map(p => ({
                    tag: p.id,
                    expected: p
                }));
    }
    function test_retained_fixture_directories_keep_their_independent_project_population(data) {
        verify(!Probe.rows(Session.examples).some(row => row.exampleId === data.expected.id), "A retained fixture stays outside the app examples");
        Session.openProject(Probe.repoUrl(data.expected.path));
        verify(Session.hasProject, "The retained fixture directory remains loadable");
        compare(Session.openedExample, "", "A fixture directory load cannot claim an example row selection");
        populated(data.expected);
    }
    function test_directory_warning_is_forwarded_without_special_casing_data() {
        return [
            {
                tag: "committed-scan",
                url: ExampleRoots.fixedUrl("pd-neut-cwl_cosio-d20_scan-3f/project"),
                token: "crysta (lm)"
            },
            {
                tag: "different-legacy-token",
                url: Probe.repoUrl("tests/fixtures/e04_t1/warning-project"),
                token: "legacy-e04-warning-witness"
            }
        ];
    }
    function test_directory_warning_is_forwarded_without_special_casing(data) {
        const expected = 'unsupported _minimizer.type "' + data.token + '" - using crysta';
        compare(Probe.libraryLoadWarning(data.url), "Warning: " + expected, "review-4 F1: independent core load observes the specific legacy warning on cerr");
        Session.openProject(data.url);
        verify(Session.hasProject, "review-4 F1: warning does not become a project-open refusal");
        const dialog = showMessages();
        tryVerify(() => {
            const message = visibleControl("warnings.message.0");
            return message !== null && message.text === expected;
        }, 2000, " idea 24: directory loading displays the current diagnostic in the central list");
        compare(Session.project.analysis.minimizerType, "crysta", "review-4 F1: legacy minimizer maps to the sole supported GUI choice");
        verify(Session.project.analysis.text.text.includes(data.token), "review-4 F1: displaying the effective minimizer preserves the legacy persisted token");
        dialog.close();
    }
    function test_bundled_xray_example_opens_by_real_input() {
        // Before: its values as they are now. After: those of the files the tested app opens.
        const expected = appProjects().find(project => project.id === "pd-xray-cwl_lam7o3-p021");
        openPublished(expected.id);
        verify(Session.hasProject, "owner X-ray record: selecting the bundled X-ray example opens it");
        const s = Session.project.currentStructure, e = Session.project.currentExperiment;
        compare(s.spaceGroup.nameHM, expected.structures[0].spaceGroup, "owner X-ray record: the structure is the one in the project files");
        fuzzyCompare(s.cell.lengthA.value, expected.structures[0].cellA, 1e-8, "The bundled X-ray cell comes from the committed project text");
        compare(e.radiationProbeToken, "xray", "owner X-ray record: bundled example reaches the X-ray page path");
        click("appBar.tab.experiment");
        click("sideBar.tab.extras");
        Ui.expandGroup(test, Probe, appWindow, "group.scattering_source");
        ["xray_form_factor", "xray_dispersion"].forEach(name => {
            tryVerify(() => visibleControl("scatteringSource." + name) !== null, 2000, "owner X-ray record: each bundled selector is exposed after expansion");
            const combo = visibleControl("scatteringSource." + name);
            verify(combo !== null && combo.enabled, "owner X-ray record: the bundled calculation-only project exposes both selectors");
            same(Probe.rows(combo.model).map(r => r.token), name === "xray_form_factor" ? ["wk1995", "it1992"] : ["cromer-liberman", "sasaki1989", "it1992", "none"], "owner X-ray record: bundled selector choices equal the library's independently declared sets");
        });
    }
    function test_arbitrary_directory_keeps_legacy_type_inference() {
        const expected = Oracle.frozen.projects.find(p => p.id === "pd-neut-tof_diamond-dream_basic");
        const legacy = Probe.readReferenceFile("unlisted legacy project/project/experiments/dream.edi");
        verify(!legacy.includes("_experiment_type.") && !legacy.includes("_type."), "I19: legacy witness genuinely declares no type axes");
        const source = Probe.readReferenceFile("unlisted legacy project/project/project.edi");
        const title = source.match(/^_metadata\.title[ \t]+"([^"\n]+)"[ \t]*$/m);
        verify(title !== null, "The archived directory declares its independent quoted title");
        const legacyExpected = JSON.parse(JSON.stringify(expected));
        legacyExpected.metadata["_metadata.title"] = title[1];
        Session.openProject(Probe.referenceUrl("unlisted legacy project/project"));
        populated(legacyExpected);
        compare(Session.project.currentExperiment.beamModeToken, "time-of-flight", "I19: arbitrary project directories retain the loader-derived TOF type");
    }
}
