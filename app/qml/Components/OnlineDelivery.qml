// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import edi.app

// What OnlineSearch downloaded, handed to the project's ordinary loaders, for From online database… and From web
// address… alike (ADR-0068). Several measured files, and a file holding a series, go to the page, which asks how to load
// them.
QtObject {
    id: delivery

    required property OnlineSearch search
    required property ProjectViewModel project
    // Whether the window that asked is still open: an answer after it closed is dropped.
    required property bool active
    // Whether the measured data is added to its experiment as datasets of it.
    property bool joining: false
    // Copy or link, when the window asked it already.
    property bool copyAsked: false
    property bool copy: true

    // The window's work is done: it closes.
    signal delivered
    // A load with copy or link asked was refused, at once or after the window had closed.
    signal refused(string reason)
    // A file to be linked turned out to be a GSAS or Bruker data file, which is always copied: nothing was loaded yet.
    signal copyNeeded(string reason)
    signal datasetsReady(var files, var experiment, var origins)
    signal seriesReady(url file, var experiment, int patterns)

    // Runs `start`, which starts a load and returns whether it did. A window that asked copy or link shows a refusal made
    // in this call itself, as it shows a later one, in place of the project's own dialog.
    function attempt(start) {
        if (!delivery.copyAsked)
            return start();
        const project = delivery.project;
        let started = false;
        let reason = "";
        project.holdRefusals();
        try {
            started = start();
        } finally {
            reason = project.releaseRefusals(started);
        }
        if (reason !== "")
            delivery.refused(reason);
        return started;
    }

    // The file a worker looks at is no longer wanted: its answer is ignored.
    function forget() {
        if (delivery.countedFile !== null)
            delivery.countedFile.project.cancelFilePatterns(delivery.countedFile.request);
        delivery.countedFile = null;
        if (delivery.readFiles !== null)
            delivery.readFiles.project.forgetReadDownloads();
        delivery.readFiles = null;
        delivery.checkedFile = null;
        delivery.waitingTarget = null;
    }

    // Downloaded structures and experiments are read on a worker first, so the window shows the reading and Cancel drops
    // it with the project unchanged; `load` then adds what was read. The read belongs to the request that downloaded the
    // files: a new search, a source or kind change, Clear or another load drops it.
    property var readFiles: null
    function readThen(kind, files, structures, load) {
        const project = delivery.project;
        const request = project.readDownloads(kind, files, structures);
        if (request === 0) {
            load();
            return;
        }
        delivery.readFiles = {
            request: request,
            project: project,
            generation: delivery.search.generation(),
            load: load
        };
    }
    readonly property Connections replaced: Connections {
        target: delivery.readFiles !== null ? delivery.search : null
        function onBusyChanged() {
            if (delivery.search.busy)
                delivery.forget();
        }
    }
    readonly property Connections readAnswer: Connections {
        target: delivery.readFiles !== null ? delivery.readFiles.project : null
        function onDownloadsRead(request: int) {
            const read = delivery.readFiles;
            if (read === null || request !== read.request)
                return;
            delivery.readFiles = null;
            if (delivery.active && read.project === delivery.project && read.generation === delivery.search.generation())
                read.load();
            read.project.forgetReadDownloads();
        }
    }
    // The experiment that file is for, null once it is removed.
    property ExperimentViewModel waitingTarget: null

    // A new experiment's type from the entry: its technique and radiation when it states them, else the page's
    // pending selectors (ProjectViewModel.newExperiment…); the project refuses an impossible pair before anything
    // is created.
    function typeTokens(entry) {
        const technique = String(entry.technique || "").toLowerCase();
        const radiation = String(entry.radiation || "").toLowerCase();
        return {
            sampleForm: technique === "" ? "" : technique.indexOf("single") >= 0 ? "single crystal" : "powder",
            beamMode: technique === "" ? "" : (technique.indexOf("time") >= 0 || technique.indexOf("tof") >= 0) ? "time-of-flight" : "constant wavelength",
            radiationProbe: radiation === "" ? "" : radiation.indexOf("x") === 0 ? "xray" : "neutron"
        };
    }

    // A late answer is refused when its project is no longer the open one, or its measured-data target has gone.
    property string message: ""
    // A data file is read after the dialog closes (edi ADR-0110): its entry counts as loaded once the load this dialog
    // started, and no other, ends with the data in the project. A newer load replacing it ends it as not loaded.
    property var pendingDataEntry: null
    readonly property Connections settling: Connections {
        target: delivery.pendingDataEntry !== null ? delivery.project : null
        function onDataLoadSettled(load: int, loaded: bool) {
            const entry = delivery.pendingDataEntry;
            if (entry === null || load !== entry.load)
                return;
            delivery.pendingDataEntry = null;
            if (loaded)
                AppState.onlineEntryLoaded(entry.kind, entry.id);
        }
    }

    readonly property Connections refusing: Connections {
        target: delivery.copyAsked && delivery.pendingDataEntry !== null ? delivery.project : null
        function onStoredLoadRefused(load: int, message: string) {
            if (load === delivery.pendingDataEntry.load)
                delivery.refused(message);
        }
    }

    readonly property Connections answers: Connections {
        target: delivery.search
        // A new address or entry replaces the one before it.
        function onBusyChanged() {
            if (delivery.search.busy)
                delivery.forget();
        }
        function onFilesReady(files, project, target, origins) {
            if (!delivery.active || delivery.project === null || project !== delivery.project || !project.takesChanges())
                return;
            if (delivery.search.kind === "data") {
                delivery.delivered();
                // The entries count as loaded only when the load the recipient starts with them ends with the data in.
                delivery.datasetsReady(files, target, origins);
                return;
            }
            const kind = delivery.search.kind;
            // A web folder's structures: those that load stay, and the window stays too, naming the others.
            if (kind === "structure" && delivery.copyAsked) {
                delivery.readThen(kind, files, [], () => {
                    const reasons = delivery.project.loadStructures(files);
                    if (reasons.length === 0)
                        delivery.delivered();
                    else
                        delivery.refused((reasons.length < files.length ? [qsTr("%1 of %2 structures were loaded, the others were not:").arg(files.length - reasons.length).arg(files.length)] : []).concat(reasons).join("\n"));
                });
                return;
            }
            // A folder's structures or experiments, each file as From file… loads it.
            delivery.readThen(kind, files, [], () => {
                const loaded = delivery.attempt(() => kind === "structure" ? files.filter(file => delivery.project.loadStructure(file)).length > 0 : delivery.project.loadExperiments(files));
                if (loaded)
                    delivery.delivered();
            });
        }
        function onFileReady(kind, file, entry, project, target, newTarget) {
            if (!delivery.active || delivery.project === null)
                return;
            if (project !== delivery.project) {
                delivery.message = qsTr("The project changed while the download was running; nothing was loaded");
                return;
            }
            if (!project.takesChanges())
                return;
            // A refused load says why once (the owner, 2026-11-04): under the address, or in the project's dialog.
            let done = false;
            if (kind === "structure") {
                delivery.readThen(kind, [file], [], () => {
                    if (delivery.attempt(() => delivery.project.loadStructure(file)))
                        delivery.settleLoaded(kind, entry);
                });
                return;
            } else if (kind === "experiment") {
                delivery.readThen(kind, [file], entry.structureFiles, () => {
                    if (delivery.attempt(() => delivery.project.loadExperimentWithStructures(file, entry.structureFiles, entry.name !== "" ? entry.name : entry.id)))
                        delivery.settleLoaded(kind, entry);
                });
                return;
            } else if (!newTarget && target === null) {
                delivery.message = qsTr("The experiment the data was for is no longer in the project; nothing was loaded");
                return;
            } else if (!newTarget) {
                const request = target.sampleForm !== ExperimentViewModel.SingleCrystal ? delivery.project.countFilePatterns(file) : 0;
                if (request !== 0) {
                    delivery.waitingTarget = target;
                    delivery.countedFile = {
                        request: request,
                        project: project,
                        file: file,
                        entry: entry
                    };
                    return;
                }
                delivery.loadInto(target, file, entry);
                return;
            } else {
                const type = delivery.typeTokens(entry);
                done = delivery.attempt(() => delivery.project.loadDataIntoNewExperiment(file, type.sampleForm, type.beamMode, type.radiationProbe, entry.origin));
            }
            if (done)
                delivery.settleLoaded(kind, entry);
        }
    }
    // A started data load ends later; a structure or an experiment file is loaded now.
    function settleLoaded(kind, entry) {
        const load = kind !== "structure" && kind !== "experiment" ? delivery.project.startedDataLoad() : 0;
        if (load !== 0)
            delivery.pendingDataEntry = {
                kind: kind,
                id: entry.id,
                load: load
            };
        else
            AppState.onlineEntryLoaded(kind, entry.id);
        delivery.delivered();
    }
    // A file to be linked is checked on a worker first, as GSAS and Bruker data files are always copied.
    function loadInto(target, file, entry) {
        const request = delivery.copyAsked && !delivery.copy ? delivery.project.checkFilesTogether([file], true) : 0;
        if (request < 0)
            return;
        if (request === 0) {
            delivery.startLoad(target, file, entry);
            return;
        }
        delivery.waitingTarget = target;
        delivery.checkedFile = {
            request: request,
            project: delivery.project,
            file: file,
            entry: entry,
            gsas: false
        };
    }
    property var checkedFile: null
    readonly property Connections checking: Connections {
        target: delivery.checkedFile !== null ? delivery.checkedFile.project : null
        function onFilesHoldGsas(request: int) {
            if (delivery.checkedFile !== null && request === delivery.checkedFile.request)
                delivery.checkedFile.gsas = true;
        }
        function onFilesRefused(request: int, reason: string) {
            if (delivery.checkedFile !== null && request === delivery.checkedFile.request)
                delivery.refused(reason);
        }
        function onFilesChecked(request: int, accepted: bool) {
            const checked = delivery.checkedFile;
            if (checked === null || request !== checked.request)
                return;
            delivery.checkedFile = null;
            if (!accepted || checked.project !== delivery.project)
                return;
            if (delivery.waitingTarget === null)
                delivery.message = qsTr("The experiment the data was for is no longer in the project; nothing was loaded");
            else if (checked.gsas)
                delivery.copyNeeded(qsTr("This is a GSAS or Bruker data file. It is converted when it is loaded, so it is always copied into the project. Press OK to copy it."));
            else
                delivery.startLoad(delivery.waitingTarget, checked.file, checked.entry);
        }
    }
    function startLoad(target, file, entry) {
        if (target !== delivery.project.newExperimentTarget)
            delivery.project.setDataJoin(delivery.joining ? target : null);
        const started = delivery.attempt(() => delivery.copyAsked ? delivery.project.loadDataStored(target, file, entry.origin, delivery.copy) : delivery.project.loadDataInto(target, file, entry.origin));
        if (started)
            delivery.settleLoaded("data", entry);
    }
    // A downloaded NeXus or HDF5 file whose patterns a worker counts; closing the window drops it (forget).
    property var countedFile: null
    readonly property Connections counting: Connections {
        target: delivery.countedFile !== null ? delivery.countedFile.project : null
        function onFilePatternsCounted(request: int, patterns: int) {
            const counted = delivery.countedFile;
            if (counted === null || request !== counted.request)
                return;
            delivery.countedFile = null;
            if (counted.project !== delivery.project)
                return;
            const target = delivery.waitingTarget;
            if (target === null) {
                delivery.message = qsTr("The experiment the data was for is no longer in the project; nothing was loaded");
                return;
            }
            if (patterns < 2) {
                delivery.loadInto(target, counted.file, counted.entry);
                return;
            }
            delivery.project.noteDownloaded(counted.file, counted.entry.origin);
            delivery.delivered();
            delivery.seriesReady(counted.file, target, patterns);
        }
    }
}
