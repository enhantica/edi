// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad

WebAddressSession {
    property var partiallyLoadedAddress: null
    function check_folder_refusal_data() {
        return [{tag: "nexus-linked", copy: false, nexus: true},
                {tag: "nexus-copied", copy: true, nexus: true}];
    }

    function check_mixed_download_data() {
        return [{tag: "linked", copy: false}, {tag: "copied", copy: true},
                {tag: "copied-separate", copy: true, separate: true}];
    }

    function check_mixed_download(data) {
        if (!data.separate) {
            check_folder_refusal(data);
            return;
        }
        prepareMeasured();
        const project = Session.project;
        const before = project.experiments.count;
        submitFolder(origin() + "/folder/", true);
        const choice = openChoice("datasets.choice", "Load 2 datasets as");
        MeasuredLoad.run(this, app, project, () => chooseOrganization(choice, "separate"),
                         {uncheck: ["excludedRegions", "background", "scale"]});
        compare(project.analysis.fittingMode, "single", "Loading separate web datasets leaves Analysis in Single");
        checkLoadedFolder(project, before, ["01-good.dat", "02-gsas.gss"], false);
    }

    function snapshot(project) {
        return [project.experiments.count, project.currentExperiment.text.inputText,
                measured(), project.scan, project.series, project.seriesPointCount,
                project.analysis.fittingMode, project.canUndo, project.modified];
    }

    function finishOptionsIfOffered(refused) {
        const options = findChild(app, "dataLoad.options");
        tryVerify(() => {
            settle();
            return refused() || options?.opened;
        }, 12000, "The submitted folder reaches its refusal or the measured-data options");
        if (!refused())
            MeasuredLoad.confirm(this, app);
    }

    function addressRefusal(dialog, address, reasonMatches) {
        const note = findChild(dialog.contentItem, "webAddress.note");
        verify(note !== null, "The address window owns a dedicated message below the input");
        const returned = () => dialog.opened && note.visible && note.opacity > 0;
        finishOptionsIfOffered(returned);
        tryVerify(() => {
            settle();
            return returned() && reasonMatches(note.text);
        }, 12000, "The address window returns and displays the specific refusal inline");
        const field = addressField(dialog);
        compare(field.text, address, "The refused address is still entered for correction");
        const root = dialog.contentItem;
        verify(note.mapToItem(root, 0, 0).y >= field.mapToItem(root, 0, field.height).y - 1,
               "The visible refusal is drawn below the retained address");
        return note.text;
    }

    function submitFolder(address, copy) {
        const dialog = openAddress("data");
        const storage = storageControls(dialog)[0];
        if (storage.checked !== copy) {
            verify(waitForPolish(dialog.contentItem), "The address dialog finishes layout before input");
            app.update();
            verify(waitForRendering(dialog.contentItem), "The storage choice renders before input");
            click(storage);
        }
        compare(storage.checked, copy, "The downloaded folder uses the selected storage policy");
        submitAddress(dialog, address);
        return dialog;
    }

    function chooseOrganization(question, organization, copy = true) {
        const action = findChild(question.contentItem, "datasets." + organization);
        verify(action?.visible && action.enabled, "The folder offers the requested load organization");
        click(action);
        const storage = storageControls(question)[0];
        if (storage && storage.enabled && storage.checked !== copy)
            click(storage);
        if (storage)
            compare(storage.checked, storage.enabled ? copy : true,
                    "The folder keeps its requested storage mode or the mandated native copy");
        const ok = question.standardButton(Dialog.Ok);
        tryCompare(ok, "enabled", true, 4000, "The selected folder route can be submitted for admission");
        click(ok);
    }

    function check_folder_refusal(data) {
        prepareMeasured();
        const project = Session.project;
        const before = snapshot(project);
        const url = origin() + (data.nexus ? "/nexus-folder/" : "/folder/");
        const address = submitFolder(url, data.copy);
        const question = openChoice("datasets.choice", "Load 2 datasets as");
        tryCompare(address, "opened", false, 3000, "The address window closes while the folder choices are shown");
        chooseOrganization(question, "scan", data.copy);
        if (!data.copy && !data.nexus)
            compare(project.startedDataLoad(), 0, "The linked scan refuses in the submit call");
        const specific = data.nexus ? text => /(?:NeXus|HDF5)/i.test(text) &&
                            /separate experiments/i.test(text) : text => /\bGSAS\b/i.test(text) &&
                            text.includes("02-gsas.gss") && /\.dat/i.test(text) && /separate experiments/i.test(text);
        const reason = addressRefusal(address, url, specific);
        if (data.nexus)
            verify(/\b(?:one|single)\b[^.\n]*\bseries\b/i.test(reason),
                   "The NeXus refusal names both supported alternatives");
        compare(storageControls(address)[0].checked, data.copy || !data.nexus,
                "The returned address keeps the choice unless GSAS conversion requires a copy");
        compare(snapshot(project), before, "Refusing a downloaded folder leaves the original experiment and Undo intact");
        address.reject();
    }

    function check_mixed_folder_data() {
        return ["local", "web"].map(location => ["separate", "scan"].map(organization =>
            ["readable", "with-gsas", "gsas-as-hdf5", "mixed-text", "powder-with-reflections", "same-suffix"].map(kind => ({
                tag: location + "-" + organization + "-" + kind, location, organization, kind
            }))).reduce((all, part) => all.concat(part), [])).reduce((all, part) => all.concat(part), []);
    }

    function chooseLocalFolder(folder) {
        const route = {page: AppState.Page.Experiment, group: "experiments", action: "dataFolder"};
        click(menuAction(route));
        let dialogs = [];
        tryVerify(() => (dialogs = SettingsProof.projectFileDialogs(app, true)).length === 1,
                  4000, "The local folder source opens the production folder picker");
        verify(SettingsProof.chooseProjectLocation(dialogs[0], folder, true),
               "The real folder picker submits the supplied directory for enumeration");
    }

    function datasetQuestion() {
        return Probe.objectsWithProperty(app, "objectName").find(
            item => item.objectName === "datasets.choice" && item.opened);
    }

    function folderPath(kind) {
        return JSON.parse(SettingsProof.fileObservation(mailbox, "folder-paths.json").text)[kind];
    }

    function check_mixed_folder(data) {
        prepareMeasured();
        const project = Session.project;
        const before = snapshot(project);
        const local = data.location === "local";
        const scan = data.organization === "scan";
        const includesNexus = data.kind === "readable";
        const includesGsas = data.kind === "with-gsas";
        const disguised = data.kind === "gsas-as-hdf5";
        const mixedText = data.kind === "mixed-text";
        const ignoresReflections = data.kind === "powder-with-reflections";
        const sameSuffix = data.kind === "same-suffix";
        const succeeds = ignoresReflections || !scan;
        const files = sameSuffix ? ["01-text.txt", "02-text.txt", "03-gsas.txt"] : ["01-first.dat", "02-second.dat"];
        if (includesNexus)
            files.push("03-observed.nxs", "04-observed.h5", "05-observed.hdf",
                       "06-observed.nx5", "07-observed.hdf5");
        if (includesGsas)
            files.push("03-observed.nxs", "04-bank.gss");
        if (disguised)
            files.push("03-bank.h5");
        if (mixedText)
            files.push("03-different.xy");
        const title = "Load " + files.length + " datasets as";
        const folder = folderPath(data.kind);
        const url = origin() + "/" + data.kind + "/";
        const gsas = text => /\bGSAS\b/i.test(text) &&
                             text.includes(disguised ? "03-bank.h5" : sameSuffix ? "03-gsas.txt" : "04-bank.gss") &&
                             (sameSuffix ? /plain|column|text data|(?:others?|rest)[^.\n]*(?:not|aren.t)/i.test(text) : /\.dat/i.test(text)) &&
                             /separate experiments|move/i.test(text);
        const nexus = text => /(?:NeXus|HDF5)/i.test(text) &&
                              files.some(leaf => /\.(?:nxs|nx5|h5|hdf5?)$/.test(leaf) && text.includes(leaf)) &&
                              /separate experiments|text.*only/i.test(text);
        const extension = text => text.includes("03-different.xy") && /\.dat\b/i.test(text) &&
                                   /one kind of (?:text )?file|same (?:format|extension)/i.test(text);
        // Where both formats prevent a scan, either named incompatibility can be reported first.
        const reasonMatches = text => includesNexus ? nexus(text) : mixedText ? extension(text) :
                                     gsas(text) || (scan && includesGsas && nexus(text));

        let refusal = "";
        const record = message => refusal = message;
        project.refused.connect(record);
        try {
            let question;
            let address;
            if (local) {
                // Before: the folder went straight to a scan or used a simulated file selection.
                // After: the real folder picker offers both organizations for admissible inputs.
                chooseLocalFolder(folder);
                if (succeeds) {
                    question = openChoice("datasets.choice", title);
                } else {
                    tryVerify(() => {
                        settle();
                        question = datasetQuestion();
                        return question !== undefined || refusal !== "";
                    }, 10000, "The selected folder is either offered for organization or refused with a reason");
                }
            } else {
                address = submitFolder(url, true);
                question = openChoice("datasets.choice", title);
                tryCompare(address, "opened", false, 3000, "The web folder hands all measurements to the dataset choices");
            }
            if (question)
                compare(question.title, title, "The folder counts the measurement files and excludes the ancillary note");
            if (succeeds) {
                MeasuredLoad.run(this, app, project, () => chooseOrganization(question, data.organization),
                                 {uncheck: ["excludedRegions", "background", "scale"]});
                compare(project.analysis.fittingMode, "single", "Loading the folder leaves Analysis in Single");
                checkLoadedFolder(project, before[0], files, scan);
            } else {
                if (question)
                    chooseOrganization(question, data.organization);
                if (address) {
                    addressRefusal(address, url, reasonMatches);
                    address.reject();
                } else {
                    finishOptionsIfOffered(() => refusal !== "");
                    tryVerify(() => reasonMatches(refusal), 10000,
                              "The local refusal identifies the unusable file and the format reason");
                }
                compare(snapshot(project), before, "A rejected folder publishes no partial experiment, scan or Undo change");
            }
        } finally {
            project.refused.disconnect(record);
        }
    }

    function check_folder_readability_data() {
        const cases = [];
        for (const source of ["desktop", "html", "indexed", "html-missing"])
            for (const count of [0, 1, 2])
                cases.push({tag: source + "-" + count, source, count});
        return cases;
    }

    function check_folder_readability(data) {
        prepareMeasured();
        const project = Session.project;
        const before = snapshot(project);
        const desktop = data.source === "desktop";
        const folder = "readable-" + data.count;
        const missed = ["90-aborted.xye", "91-unreadable.dat"];
        const missing = data.source === "html-missing";
        if (missing)
            missed.push("00-gone.xye");
        const namesSkipped = text => missed.every(name => String(text).includes(name));
        const options = findChild(app, "dataLoad.options");
        let address;
        let refusal = "";
        const recordRefusal = message => refusal = message;
        const settlements = [];
        const record = (id, loaded) => settlements.push([id, loaded]);
        project.dataLoadSettled.connect(record);
        project.refused.connect(recordRefusal);
        try {
            if (desktop)
                chooseLocalFolder(folderPath(folder));
            else
                address = submitFolder(origin() + "/" +
                                       (data.source === "indexed" ? "index-" : missing ? "missing-" : "") + folder + "/", true);
            tryVerify(() => {
                settle();
                return datasetQuestion() || options?.opened || refusal !== "" ||
                       (address?.opened && address.error !== "") || settlements.length > 0;
            }, 12000, "The folder presents its outcome based on the number of readable measurements");
            const question = datasetQuestion();
            // The old paths could count named files. Only readable measurements now count on any source.
            if (data.count === 0) {
                verify(!question && !options?.opened && settlements.length === 0,
                       "Zero readable measurements are refused without asking a question or starting a load");
                if (desktop) {
                    verify(refusal !== "", "The desktop folder reports its refusal");
                    verify(namesSkipped(refusal.split("\n").slice(1).join("\n")), refusal);
                } else {
                    verify(address.opened && address.error !== "", "The address reports its own folder refusal");
                    verify(namesSkipped(address.search.detail), address.search.detail);
                    address.reject();
                }
                compare(snapshot(project), before, "A refusal keeps the project and Undo unchanged");
                return;
            }

            verify(refusal === "" && !(address?.opened && address.error !== ""), "Readable data are not refused");
            if (data.count === 1) {
                verify(!question, "One readable RAW file skips the organization question even beside unreadable files");
                MeasuredLoad.confirm(this, app);
                tryVerify(() => {
                    settle();
                    return settlements.length === 1 && !project.loadingData &&
                           JSON.stringify(measured()) === JSON.stringify([[12.5, 20, 2], [15, 48, 4], [17.5, 128, 8]]);
                }, 10000, "The single experiment receives the exact GSAS observations");
                compare(project.experiments.count, before[0]);
            } else {
                verify(!!question, "Two readable files of different formats offer the shared organization question");
                compare(question.title, "Load 2 datasets as", "All skipped files are excluded from the count");
                MeasuredLoad.run(this, app, project, () => chooseOrganization(question, "separate"));
                // These are source filenames for separate experiments. Copied scans use converted filenames.
                checkLoadedFolder(project, before[0], ["01-powder.raw", "02-observed.xye"], false);
            }
            compare(settlements.length, 1);
            verify(settlements[0][1], "One load publishes the readable folder's data");
            verify(!project.scan && !project.series);
            compare(project.analysis.fittingMode, "single");
            skippedMeasurements(missed);
        } finally {
            project.dataLoadSettled.disconnect(record);
            project.refused.disconnect(recordRefusal);
        }
    }

    function checkLoadedFolder(project, originalCount, files, scan) {
        compare(project.scan, scan, "The selected organization creates the requested scan or separate experiments");
        const start = scan ? 0 : originalCount;
        compare(project.experiments.count, start + files.length,
                "The folder contributes exactly one row for each powder measurement");
        const expected = {
            "02-observed.xye": [[20, 25, 5], [35, 36, 6], [50, 49, 7]],
            "01-first.dat": [[20, 25, 5], [35, 36, 6], [50, 49, 7]],
            "02-second.dat": [[25, 9, 3], [40, 16, 4], [55, 25, 5]],
            "03-different.xy": [[30, 100, 10], [45, 121, 11], [60, 144, 12]],
            "01-good.dat": [[20, 25, 5], [35, 36, 6], [50, 49, 7]],
            "01-text.txt": [[20, 25, 5], [35, 36, 6], [50, 49, 7]],
            "02-text.txt": [[25, 9, 3], [40, 16, 4], [55, 25, 5]],
            "run01.xye": [[20, 25, 5], [35, 36, 6], [50, 49, 7]],
            "run02.dat": [[25, 9, 3], [40, 16, 4], [55, 25, 5]],
            "run02.xye": [[25, 9, 3], [40, 16, 4], [55, 25, 5]],
            "run02.XYE": [[25, 9, 3], [40, 16, 4], [55, 25, 5]]
        };
        const gsas = [[12.5, 20, 2], [15, 48, 4], [17.5, 128, 8]];
        for (const leaf of ["04-bank.gss", "03-bank.h5", "02-gsas.gss", "03-gsas.txt",
                            "01-powder.raw", "01-powder.xye", "02-powder.xye"])
            expected[leaf] = gsas;
        const nativeAxis = [[10.04, 100, 10], [10.21, 400, 20]];
        const seen = [];
        for (let index = start; index < start + files.length; ++index) {
            settle();
            wait(0);
            project.currentExperimentIndex = index;
            let leaf;
            tryVerify(() => {
                settle();
                leaf = scan ? Probe.rows(project.experiments)[index]?.file : project.currentExperiment.dataFile;
                return project.currentExperimentIndex === index && !project.calculating &&
                       Probe.datasetReady(project) && files.includes(leaf);
            }, 5000, "The selected folder row identifies a powder measurement and resolves its observations");
            tryVerify(() => JSON.stringify(measured()) === JSON.stringify(expected[leaf] ?? nativeAxis),
                      5000, "The loaded powder measurement keeps its authored x, intensity and uncertainty");
            seen.push(leaf);
        }
        compare(seen.sort(), files.slice().sort(), "The scan or separate load retains every powder file exactly once");
    }

    function check_series_among_files_data() {
        return [{tag: "local"}, {tag: "web"}];
    }

    function check_series_among_files(data) {
        prepareMeasured();
        const project = Session.project;
        const before = snapshot(project);
        const leaf = "03-series.h5";
        const specific = text => text.includes(leaf) &&
                                 text.trim().endsWith("Load it on its own, all its patterns or the first only.");
        if (data.tag === "web") {
            const url = origin() + "/series-among-files/";
            const address = submitFolder(url, true);
            addressRefusal(address, url, specific);
            address.reject();
        } else {
            let refusal = "";
            let selected;
            const record = message => refusal = message;
            const listed = (experiment, files) => {
                if (experiment === project.currentExperiment)
                    selected = Array.from(files, file => String(file).split("/").pop()).sort();
            };
            project.refused.connect(record);
            project.datasetFolderListed.connect(listed);
            try {
                chooseLocalFolder(folderPath("series-among-files"));
                tryVerify(() => selected !== undefined, 8000, "The folder picker enumerates the authored selection");
                compare(selected, ["01-first.dat", "02-second.dat", leaf],
                        "The local batch contains the two powder files and the NeXus series");
                tryVerify(() => specific(refusal), 10000,
                          "The refusal names the series and tells how to load it on its own");
            } finally {
                project.datasetFolderListed.disconnect(listed);
                project.refused.disconnect(record);
            }
        }
        compare(snapshot(project), before, "The refused multi-file series publishes no partial project change");
    }

    function jointFiles(folder) {
        return [1, 2].map(run => [1, 2].map(bank =>
            SettingsProof.childUrl(folder, "run0" + run + ".bank" + bank + ".xye"))).reduce((all, part) => all.concat(part), []);
    }

    function namesEmptyPattern(text, leaf) {
        return text.includes(leaf) && /\b(?:empty|no\b[^.\n]*(?:rows|points|observations|measurements|data))\b/i.test(text);
    }

    function check_header_only_pattern_data() {
        return ["local-copied", "local-linked", "web-linked", "joint-local"].map(tag => ({tag}));
    }

    function skippedMeasurements(names) {
        tryVerify(() => {
            settle();
            return Probe.rows(Session.loadWarnings).some(row => {
                const details = String(row.details ?? String(row.message).split("\n").slice(1).join("\n"));
                return names.every(name => details.includes(name));
            });
        }, 5000, "One Details entry names the discarded measurements");
    }

    function check_header_only_pattern(data) {
        prepareMeasured();
        const project = Session.project;
        const before = snapshot(project);
        if (data.tag === "joint-local") {
            // Explicitly selecting all four files still sends the header-only file to the joint-series reader.
            let refusal = "";
            const record = message => refusal = message;
            project.refused.connect(record);
            try {
                project.loadSeriesOfJointFits(project.currentExperiment,
                                              jointFiles(folderPath("joint-explicit-header-only")), true);
                finishOptionsIfOffered(() => refusal !== "");
                tryVerify(() => namesEmptyPattern(refusal, "run02.bank2.xye"), 10000,
                          "The explicit joint-series selection still names the header-only file");
                compare(snapshot(project), before, "Refusing an explicit joint series leaves the project and Undo intact");
            } finally {
                project.refused.disconnect(record);
            }
            return;
        }

        // These folder actors formerly expected two datasets and a refused scan.
        // The readable file now reaches the ordinary options and loads alone with the chosen storage.
        const web = data.tag === "web-linked";
        const copy = data.tag === "local-copied";
        const options = findChild(app, "dataLoad.options");
        let address;
        let settlements = [];
        const record = (id, loaded) => settlements.push([id, loaded]);
        project.dataLoadSettled.connect(record);
        try {
            if (web)
                address = submitFolder(origin() + "/header-only/", false);
            else
                chooseLocalFolder(folderPath("header-only"));
            tryVerify(() => {
                settle();
                return options?.opened || datasetQuestion() || (address?.opened && address.error !== "");
            }, 12000, "The folder delivers the one readable pattern to the measured-data options");
            verify(options?.opened && !datasetQuestion(), "One readable pattern skips the organization question");
            const storage = findChild(options.contentItem, "dataLoad.copy");
            if (!web) {
                verify(storage?.visible && storage.enabled, "The local measurement offers Copy or Link");
                if (storage.checked !== copy) {
                    // The early click could hit Scale while the single-file dialog was still laying out.
                    verify(waitForPolish(options.contentItem), "The storage choice finishes layout before input");
                    app.update();
                    verify(waitForRendering(options.contentItem), "The storage indicator is rendered before input");
                    const indicator = storage.indicator;
                    const point = indicator.mapToItem(storage, indicator.width / 2, indicator.height / 2);
                    mouseClick(storage, point.x, point.y);
                }
                compare(storage.checked, copy, "The single readable measurement uses the requested storage");
            }
            MeasuredLoad.confirm(this, app);
            const expected = [[20, 25, 5], [35, 36, 6], [50, 49, 7]];
            tryVerify(() => {
                settle();
                return settlements.length === 1 && !project.loadingData &&
                       JSON.stringify(measured()) === JSON.stringify(expected);
            }, 12000, "The single experiment receives the exact readable observations");
            compare(settlements, [[project.startedDataLoad(), true]]);
            compare(project.experiments.count, before[0]);
            verify(!project.scan && !project.series, "One readable measurement creates no scan or joint series");
            compare(project.analysis.fittingMode, "single");
            compare(project.hasLinkedData(), !copy, "The admitted file keeps the chosen storage");
            skippedMeasurements(["run02.xye"]);
            project.undo();
            tryVerify(() => {
                settle();
                return JSON.stringify(snapshot(project)) === JSON.stringify(before);
            }, 8000, "One Undo restores the prior data, fitting mode, and Undo position");
        } finally {
            project.dataLoadSettled.disconnect(record);
        }
    }

    function check_mixed_case_reopen_data() {
        return [{tag: "copied", copy: true}, {tag: "linked", copy: false}];
    }

    function check_mixed_case_reopen(data) {
        const location = prepareMeasured();
        const project = Session.project;
        const files = ["run01.xye", "run02.XYE"];
        // A folder formerly implied a scan. The same witness now selects Scan and its storage policy.
        chooseLocalFolder(folderPath("mixed-case"));
        const question = openChoice("datasets.choice", "Load 2 datasets as");
        MeasuredLoad.run(this, app, project, () => chooseOrganization(question, "scan", data.copy),
                         {uncheck: ["excludedRegions", "background", "scale"]});
        compare(project.analysis.fittingMode, "single", "The newly loaded scan starts in Single");
        checkLoadedFolder(project, 0, files, true);
        if (!data.copy)
            Session.setNextSaveData("linked");
        verify(Session.save(), "The scan saves using the requested storage mode");
        const analysis = SettingsProof.text(location, "analysis/analysis.edi");
        const match = analysis.match(/^_sequential_fit\.data_dir\s+([^\r\n]+)$/m);
        verify(match !== null, "The save declares the actual scan folder");
        const folder = match[1].trim().replace(/^['"]|['"]$/g, "").replace(/\\/g, "/");
        if (data.copy) {
            verify(folder.startsWith("scans/") &&
                   files.every(file => SettingsProof.fileObservation(location, folder + "/" + file).exists),
                   "The copied scan saves both powder patterns in its own project");
        } else {
            verify(folder === "mixed-case" || folder.endsWith("/mixed-case"),
                   "The linked scan still points at the source folder beside the reflection lists");
        }
        Session.closeProject();
        verify(Session.openProject(location), "The saved mixed-case scan reopens");
        checkLoadedFolder(Session.project, 0, files, true);
    }

    function check_linked_duplicate_spellings() {
        prepareMeasured();
        const project = Session.project;
        const before = snapshot(project);
        const folder = SettingsProof.fileObservation(mailbox, "duplicate-bank-url").text.trim();
        const files = jointFiles(folder).concat(SettingsProof.childUrl(folder, "run02.bank1.XYE"));
        let refusal = "";
        const record = reason => refusal = reason;
        project.refused.connect(record);
        try {
            project.loadSeriesOfJointFits(project.currentExperiment, files, false);
            finishOptionsIfOffered(() => refusal !== "");
            tryVerify(() => !project.loadingData && refusal !== "", 5000,
                      "The series candidate settles with its refusal");
            verify(refusal.includes("run02.bank1.xye") && refusal.includes("run02.bank1.XYE") &&
                   /capital|case/i.test(refusal),
                   "A linked series names both different files claiming the same run and bank");
            compare(snapshot(project), before, "Refusing ambiguous inputs preserves the project and Undo");
        } finally {
            project.refused.disconnect(record);
        }
    }

    function check_web_joint_series_data() {
        return [{tag: "good"}, {tag: "late-refusal", refuses: true}];
    }

    function check_web_joint_series(data) {
        prepareMeasured();
        const project = Session.project;
        const before = snapshot(project);
        const url = origin() + (data.refuses ? "/joint-header-only/" : "/joint-runs/");
        const address = submitFolder(url, true);
        // Previously all four named files went to the series worker. The two unusable bank files are now screened out.
        const question = openChoice("datasets.choice", data.refuses ? "Load 2 datasets as" : "Load 4 datasets as");
        tryCompare(address, "opened", false, 3000, "The web folder hands only its readable files to organization");
        if (data.refuses) {
            compare(Array.from(question.files, file => String(file).split("/").pop()).sort(),
                    ["run01.bank1.xye", "run02.bank1.xye"], "Only the first bank's measurements reach the dialog");
            const root = question.contentItem;
            const series = findChild(root, "datasets.series");
            const explanation = findChild(root, "datasets.series.groups");
            verify(series?.enabled, "The series organization can explain why the remaining files do not group");
            verify(explanation !== null && !explanation.visible,
                   "The web folder's refusal preview starts hidden on separate experiments");
            verify(waitForPolish(root), "The web folder's initial organization choices have finished laying out");
            const compactHeight = question.height;
            click(series);
            tryCompare(series, "checked", true, 2000, "Pointer input selects the web folder's series organization");
            tryVerify(() => explanation.visible && explanation.opacity > 0 &&
                           /file names do not split into one pattern per experiment/i.test(explanation.text),
                      5000, "The remaining files form a single bank and cannot make a joint series");
            compare(question.standardButton(Dialog.Ok).enabled, false, "The invalid grouping cannot start a series load");
            tryVerify(() => question.height > compactHeight, 2000, "The dialog grows to fit the web folder's refusal reason");
            skippedMeasurements(["run01.bank2.xye", "run02.bank2.xye"]);
            click(findChild(root, "datasets.separate"));
            tryCompare(explanation, "visible", false, 2000, "Separate experiments hide the web folder's refusal preview");
            tryCompare(question, "height", compactHeight, 2000, "The web folder dialog returns to its compact height");
            question.reject();
            compare(snapshot(project), before, "The incomplete groups leave the original project and Undo intact");
            return;
        }
        MeasuredLoad.run(this, app, project, () => chooseOrganization(question, "series"),
                         {uncheck: ["excludedRegions", "background", "scale"]});
        tryVerify(() => project.series && project.seriesPointCount === 2, 5000,
                  "The downloaded joint series exposes exactly two runs");
        compare(project.bankLabels.length, 2, "The series has one bank for each authored file pattern");
        for (let run = 0; run < 2; ++run) {
            compare(project.pointProblem(run), "", "Each run includes both of its bank files");
            project.currentExperimentIndex = run;
            for (let bank = 0; bank < 2; ++bank) {
                project.currentBank = bank;
                const offset = (run + 1) * 100 + (bank + 1) * 10;
                const points = [[20, offset + 1, 2], [35, offset + 2, 3], [50, offset + 3, 4]];
                tryVerify(() => {
                    settle();
                    return !project.calculating && Probe.datasetReady(project) &&
                           JSON.stringify(measured()) === JSON.stringify(points);
                }, 5000, "Each selected run and bank reads its own authored pattern");
            }
        }
    }

    function check_partial_structure_folder() {
        resetProject(false);
        const project = Session.project;
        compare(project.structures.count, 0, "The structure folder starts from an empty project");
        const address = openAddress("structure");
        const url = origin() + "/partial-structures/";
        let hidden = false;
        const record = () => hidden = true;
        address.aboutToHide.connect(record);
        try {
            submitAddress(address, url);
            addressRefusal(address, url, text => text.includes("02-truncated.cif"));
            verify(!hidden, "A partial structure load keeps the address window open continuously");
            compare(project.structures.count, 1, "The valid CIF is the only structure admitted");
            verify(project.currentStructure.cell.lengthA.value === 3.88,
                   "The imported structure keeps the independently recorded cell length");
            partiallyLoadedAddress = address;
        } finally {
            address.aboutToHide.disconnect(record);
            if (address.opened && partiallyLoadedAddress === null)
                address.reject();
        }
    }

    function check_repaired_structure_folder_data() {
        return [{tag: "identical"}, {tag: "different-cell", changed: true}];
    }

    function check_repaired_structure_folder(data) {
        const dialog = partiallyLoadedAddress;
        verify(dialog && dialog.opened, "The partially loaded folder still owns its original address window");
        compare(addressField(dialog).text, origin() + "/partial-structures/",
                "The retry starts with the unchanged folder address");
        const project = Session.project;
        click(findChild(dialog.footer, "webAddress.ok"));
        if (data.changed) {
            addressRefusal(dialog, origin() + "/partial-structures/", text =>
                text.includes("01-good.cif") && /already|exists|same name/i.test(text));
        } else {
            tryCompare(dialog, "opened", false, 8000,
                       "Retrying with the identical first structure closes the address window");
        }
        tryCompare(project.structures, "count", 2, 5000, "The repaired member loads on either retry");
        const rows = Probe.rows(project.structures);
        compare(rows.map(row => row.name).sort(), ["lbco", "repaired"],
                "The first and repaired structures each occur once");
        verify(rows.find(row => row.name === "lbco").structure.cell.lengthA.value === 3.88,
               "The first structure keeps its stored cell length after the retry");
        if (data.changed)
            dialog.reject();
        partiallyLoadedAddress = null;
    }

    function measured() {
        return Probe.rows(Session.project.currentExperiment.pattern)
                    .filter(row => Number.isFinite(row.intensityMeas))
                    .map(row => [row.x, row.intensityMeas, row.intensityMeasSu]);
    }

    function check_partial_recovery_data() {
        return [{tag: "nexus"}, {tag: "gsas"}];
    }

    function check_partial_recovery(data) {
        const input = JSON.parse(SettingsProof.fileObservation(mailbox, "legacy-links.json").text)[data.tag];
        Session.closeProject();
        verify(Session.openProject(input.project), "The saved project remains openable with its legacy online links");
        const project = Session.project;
        compare(project.experiments.count, 2, "Both linked experiments remain in the opened project");
        compare(project.currentExperiment.name, input.refused, "The unsupported link is the first experiment to resolve");
        project.downloadCollectionData();
        tryVerify(() => {
            settle();
            return Probe.rows(Session.loadWarnings).some(row => row.severity === "warning" &&
                (data.tag === "gsas" ? row.message.includes(input.leaf) && /copy data into the project/i.test(row.message)
                                     : /wavelength|calibration/i.test(row.message) && /copy/i.test(row.message)));
        }, 12000, "Resolving the bad link warns about its missing calibration and copying the data");
        compare(measured(), [], "The refused online link never publishes recalculated measurements");
        project.currentExperimentIndex = 1;
        tryCompare(project.currentExperiment, "name", input.usable, 3000,
                   "The usable linked experiment remains selectable");
        tryVerify(() => {
            settle();
            return JSON.stringify(measured()) === JSON.stringify([[20, 25, 5], [35, 36, 6], [50, 49, 7]]);
        }, 10000, "The same open project still reads the usable link and its exact authored columns");
        compare(Session.project, project, "Recovering the usable link keeps the opened project");
    }

    function check_gsas_folder_data() {
        return [{tag: "local"}, {tag: "web"}, {tag: "web-raw"}];
    }

    function check_gsas_folder(data) {
        prepareMeasured();
        const project = Session.project;
        const before = snapshot(project);
        const local = data.tag === "local";
        if (local) {
            chooseLocalFolder(folderPath("gsas-only"));
        } else {
            const address = openAddress("data");
            verify(storageControls(address)[0]?.checked, "The web address offers copying as its initial storage choice");
            const folder = data.tag === "web-raw" ? "/raw-folder/" : "/gsas-only/";
            submitAddress(address, origin() + folder);
        }
        // The local picker used to start a scan immediately. Both sources now ask how the two datasets are used.
        const question = openChoice("datasets.choice", "Load 2 datasets as");
        const scan = findChild(question.contentItem, "datasets.scan");
        verify(scan?.visible && scan.enabled, "The GSAS folder offers loading as a scan");
        click(scan);
        if (local) {
            const copy = storageControls(question)[0];
            verify(copy?.checked && !copy.enabled, "The local GSAS scan requires native copies");
        } else {
            compare(storageControls(question).length, 0, "The GSAS scan does not ask for storage again after the default copy choice");
        }
        compare(snapshot(project), before, "Choosing the scan leaves the original measurements and Undo intact until confirmation");
        MeasuredLoad.run(this, app, project, () => click(question.standardButton(Dialog.Ok)),
                         {uncheck: ["excludedRegions", "background", "scale"]});
        checkLoadedFolder(project, before[0], ["01-powder.xye", "02-powder.xye"], true);
    }

    function check_raw_too_few_data() {
        return [{tag: "local"}, {tag: "web"}];
    }

    function noReadableRaw(text) {
        return /folder.*no.*(?:data files|measurements)/i.test(text) ||
               (/folder/i.test(text) && /\.raw/i.test(text) && /GSAS/i.test(text));
    }

    function check_raw_too_few(data) {
        prepareMeasured();
        const project = Session.project;
        const before = snapshot(project);
        const local = data.tag === "local";
        const ignored = "02-instrument.raw";
        let refusal = "";
        let selected;
        const record = message => refusal = message;
        const listed = (experiment, files) => {
            if (experiment === project.currentExperiment)
                selected = Array.from(files, file => String(file).split("/").pop());
        };
        project.refused.connect(record);
        project.datasetFolderListed.connect(listed);
        try {
            if (local) {
                chooseLocalFolder(folderPath("raw-only-binary"));
                tryVerify(() => noReadableRaw(refusal), 8000,
                          "A folder with zero readable measurements is refused");
                const error = findChild(app, "refusal.dialog");
                if (error?.opened)
                    error.accept();
                refusal = "";
            } else {
                const url = origin() + "/raw-only-binary/";
                const empty = submitFolder(url, true);
                addressRefusal(empty, url, noReadableRaw);
                empty.reject();
            }
            verify(!datasetQuestion(), "Zero readable measurements never opens the organization dialog");
            compare(snapshot(project), before, "Refusing the zero-readable folder keeps the project and Undo unchanged");

            // Before, both tests expected the old scan minimum. One usable file now takes the single-file path.
            let address;
            if (local) {
                chooseLocalFolder(folderPath("raw-too-few"));
                tryVerify(() => selected !== undefined, 8000, "The native folder enumerates its readable measurement");
                compare(selected, ["01-powder.raw"], "The unrelated binary RAW is excluded from the measurement list");
            } else {
                address = submitFolder(origin() + "/raw-too-few/", true);
            }
            const note = address ? findChild(address.contentItem, "webAddress.note") : null;
            const options = findChild(app, "dataLoad.options");
            const expected = [[12.5, 20, 2], [15, 48, 4], [17.5, 128, 8]];
            const published = () => !project.loadingData && JSON.stringify(measured()) === JSON.stringify(expected);
            const outcome = () => {
                settle();
                return options?.opened || published() || refusal !== "" || !!datasetQuestion() ||
                       (address?.opened && note?.visible && note.opacity > 0);
            };
            tryVerify(outcome, 8000, "The folder starts loading its single readable measurement");
            verify(!datasetQuestion(), "One readable measurement skips the dataset organization question");
            if (options?.opened)
                MeasuredLoad.confirm(this, app, {uncheck: ["excludedRegions", "background", "scale"]});
            tryVerify(published, 8000, "The single admitted file gives the exact authored measured rows: " +
                      (note?.text || refusal));
            compare(project.experiments.count, before[0], "The one readable file loads as the selected experiment");
            verify(!project.scan && !project.series, "One folder measurement does not become a scan or series");
            project.undo();
            tryVerify(() => {
                settle();
                return JSON.stringify(snapshot(project)) === JSON.stringify(before);
            }, 8000, "One Undo restores the original project and its Undo position");

            const notice = row => String(row.details ?? String(row.message).split("\n").slice(1).join("\n"));
            tryVerify(() => Probe.rows(Session.loadWarnings).some(row => notice(row).includes(ignored)), 5000,
                      "Message details name the ignored binary RAW file");
        } finally {
            project.datasetFolderListed.disconnect(listed);
            project.refused.disconnect(record);
        }
    }

    function check_superseded_address_data() {
        return [{tag: "gsas"}, {tag: "plain"}];
    }

    function check_superseded_address(data) {
        prepareMeasured();
        const project = Session.project;
        const address = openAddress("data");
        const storage = storageControls(address)[0];
        if (storage.checked)
            click(storage);
        compare(storage.checked, false, "The first address requests a link and therefore a content check");
        const prefix = origin() + "/replacement/";
        const before = project.startedDataLoad();
        const settlements = [];
        const record = (id, loaded) => settlements.push([id, loaded]);
        const delivery = Probe.objectsWithProperty(address, "checkedFile")[0];
        verify(delivery, "The address window owns a measured-file check");
        const field = addressField(address);
        let firstRequest = 0;
        let firstAnswer = null;
        const checked = (request, accepted) => {
            if (request === firstRequest)
                firstAnswer = {accepted: accepted, startedLoad: project.startedDataLoad()};
        };
        // Enter the replacement as soon as the first check is pending, before its result can reach the dialog.
        const replacePending = () => {
            if (firstRequest || delivery.checkedFile === null)
                return;
            firstRequest = delivery.checkedFile.request;
            compare(project.startedDataLoad(), before, "The first check is pending before it starts a load");
            field.forceActiveFocus();
            verify(SettingsProof.type(field, prefix + "second.dat"), "The replacement is typed into the address field");
            compare(field.text, prefix + "second.dat", "The replacement field holds the second address");
            verify(address.canLoad, "The second address can be submitted while the first check is pending");
            verify(SettingsProof.key(field, Qt.Key_Return), "Enter submits the replacement address");
        };
        delivery.checkedFileChanged.connect(replacePending);
        project.filesChecked.connect(checked);
        project.dataLoadSettled.connect(record);
        try {
            MeasuredLoad.run(this, app, project,
                             () => submitAddress(address, prefix + "first-" + data.tag + ".dat"),
                             {uncheck: ["excludedRegions", "background", "scale"]});
            verify(firstAnswer?.accepted && firstAnswer.startedLoad === before,
                   "The superseded file check succeeds without starting its original load");
            compare(settlements, [[project.startedDataLoad(), true]],
                    "Only the second address publishes a measured-data load");
            tryVerify(() => !project.loadingData &&
                           JSON.stringify(measured()) === JSON.stringify([[25, 9, 3], [40, 16, 4], [55, 25, 5]]),
                      5000, "The experiment contains exactly the second address's measured observations");
            compare(storage.checked, false, "The superseded GSAS result cannot force the second plain address to copy");
            verify(!address.opened, "The superseded address cannot reopen the window with an old refusal");
        } finally {
            delivery.checkedFileChanged.disconnect(replacePending);
            project.filesChecked.disconnect(checked);
            project.dataLoadSettled.disconnect(record);
        }
    }

    function check_single_raw_folder_data() {
        return [{tag: "binary"}, {tag: "gsas"}];
    }

    function check_single_raw_folder(data) {
        prepareMeasured();
        const project = Session.project;
        const before = snapshot(project);
        const url = origin() + "/raw-only-" + data.tag + "/";
        if (data.tag === "binary") {
            const address = submitFolder(url, true);
            addressRefusal(address, url, noReadableRaw);
            compare(snapshot(project), before, "Refusing the only binary RAW preserves the observations and Undo");
            address.reject();
        } else {
            MeasuredLoad.run(this, app, project, () => submitFolder(url, true),
                             {uncheck: ["excludedRegions", "background", "scale"]});
            tryVerify(() => !project.loadingData &&
                           JSON.stringify(measured()) === JSON.stringify([[12.5, 20, 2], [15, 48, 4], [17.5, 128, 8]]),
                      5000, "The single GSAS RAW file in the folder supplies one measured experiment");
            verify(!project.scan && !project.series, "One listed measurement cannot be treated as a scan or series");
            compare(project.experiments.count, before[0], "The one-file route publishes only the selected experiment");
        }
        verify(!datasetQuestion(), "One listed RAW candidate cannot open the scan choices");
    }

    function check_single_gsas() {
        const location = prepareMeasured();
        const project = Session.project;
        const address = openAddress("data");
        const copy = storageControls(address)[0];
        click(copy);
        compare(copy.checked, false, "The user first asks to link the pattern");
        const before = measured();
        submitAddress(address, origin() + "/single/pattern.dat");
        const note = findChild(address.contentItem, "webAddress.note");
        tryVerify(() => {
            settle();
            return address.opened && copy.checked && note.visible && /GSAS.*Press OK to copy it\./.test(note.text);
        }, 8000, "The converted GSAS format asks for a second OK with Copy checked");
        compare(measured(), before, "The app applies no measurements before the user confirms Copy");
        click(findChild(address.footer, "webAddress.ok"));
        const expected = [[12.5, 20, 2], [15, 48, 4], [17.5, 128, 8]];
        const published = () => !project.loadingData && JSON.stringify(measured()) === JSON.stringify(expected);
        const options = findChild(app, "dataLoad.options");
        tryVerify(() => {
            settle();
            return options?.opened || published();
        }, 8000, "The web GSAS address reaches a copied load using its ordinary defaults");
        if (options?.opened) {
            compare(storageControls(options).length, 0, "The web GSAS options never offer linking");
            MeasuredLoad.confirm(this, app);
        }
        tryVerify(published, 8000, "The copied web pattern contains the authored centidegree conversion and observations");
        Session.save();
        // Save may continue asynchronously while the calculation from the load settles (ADR-0149).
        tryVerify(() => { settle(); return !project.modified && !project.saving; }, 8000,
                  "Ordinary Save completes after the downloaded GSAS observations are applied");
        const saved = SettingsProof.text(location, "experiments/" + project.currentExperiment.name + ".edi");
        verify(saved.includes("_data.intensity_meas") && !/^_data_source\.(url|path)\s/m.test(saved),
               "The native experiment stores the web observations without an external source");
    }

}
