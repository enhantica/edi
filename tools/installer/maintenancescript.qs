// SPDX-License-Identifier: BSD-3-Clause

// macOS and Windows: install the separately signed maintenance tool shipped in this component. Without this the
// installer writes the tool from its own binary, which breaks a real signature (edi ADR-0091). On macOS the
// installer moves the bundle to the installation root and removes this folder. On Windows the tool is handed to the
// Framework in the installation folder, step by step as edi ADR-0109 decision 9 sets out. On Linux the component
// carries only the tool's Qt runtime; the installer writes the tool itself. The staging folder's name differs from the
// tool's even on a case-insensitive disk.
function stagedTool() {
    if (systemInfo.kernelType === "darwin")
        return "@TargetDir@/maintenance-update/MaintenanceTool.app";
    if (systemInfo.kernelType === "winnt")
        return "@TargetDir@/" + registeredName;
    return "";
}

// Windows (decision 9): the signed tool's SHA-256, written in by package.py.
var STAGED_TOOL_SHA256 = "";

// Windows: the checked copy the Framework is to read. Step 5b moves it to a fresh name rather than reuse a rejected one.
var registeredName = "MaintenanceTool.verified.exe";

// Windows: every file of the handoff, by name in the installation folder, and the record the app reads.
var HANDOFF_FILES = ["MaintenanceTool.update.exe", "MaintenanceTool.verified.part", "MaintenanceTool.verified*.exe",
                     "MaintenanceTool.exe.repair", "MaintenanceTool.exe.new", "MaintenanceTool.exe.tmp.*"];
var RECORD = "MaintenanceTool.expected";

// Windows: cmd.exe with `words` after /c, run in the installation folder so it names only the files there, never a
// path; true when it exits 0. Run with the rights the run holds.
function inInstallation(words) {
    return installer.performOperation("Execute", ["cmd.exe", "/c"].concat(words,
                                                  ["workingdirectory=" + installer.value("TargetDir")]));
}

// Windows: the retire command, which removes the handoff's files by name (and, `withRecord`, the record); with
// `strict` it fails when a file this run reads or writes is still there: the first four. A `.new` or `.tmp.*` file
// left is never read, and a tool moved aside may still be closing. Each `if` is in parentheses: without them cmd.exe
// makes the rest of the line the `if`'s command.
function retireWords(withRecord, strict) {
    var files = HANDOFF_FILES.concat(withRecord ? [RECORD] : []);
    var words = ["del", "/f", "/q"].concat(files, ["2>nul"]);
    if (strict) {
        for (var i = 0; i < 4; ++i)
            words = words.concat(["&", "(if", "exist", HANDOFF_FILES[i], "exit", "1)"]);
    }
    return words.concat(["&", "exit", "0"]);
}

// Windows: certutil's SHA-256 of `file` in the installation folder is the signed tool's.
function signedDigest(file) {
    return ["(certutil", "-hashfile", file, "SHA256", "|", "findstr", "/i", "/x", STAGED_TOOL_SHA256, ">nul)"];
}

// Windows, step 4: the unpacked tool is the signed tool; a copy of it is too; only then does the copy get `verified`,
// the name the Framework reads. Any failure leaves no file of that name, so a rejected file is never read, even one
// that cannot be deleted.
function checkWords(verified) {
    return signedDigest("MaintenanceTool.update.exe").concat(
        ["&&", "copy", "/y", "/b", "MaintenanceTool.update.exe", "MaintenanceTool.verified.part", ">nul", "&&"],
        signedDigest("MaintenanceTool.verified.part"),
        ["&&", "ren", "MaintenanceTool.verified.part", verified, "||", "(del", "/f", "/q",
         "MaintenanceTool.verified.part", "2>nul", "&", "exit", "1)"]);
}

// The folder the swap puts in place, and the file inside it that shows it is usable (edi ADR-0109).
function swapped() {
    if (systemInfo.kernelType === "darwin")
        return { item: "MaintenanceTool.app", probe: "Contents/MacOS/MaintenanceTool" };
    if (systemInfo.kernelType === "linux")
        return { item: "installer-runtime", probe: "dependencies.json" };
    return null;
}

// maintenance_swap.sh, maintenance_restore.sh and maintenance_cleanup.sh, written in by package.py. Each runs as
// sh -c with its own text as its name, so it can run itself again under the lock.
var SWAP_SCRIPT = "@EDI_SWAP_SCRIPT@";
var RESTORE_SCRIPT = "@EDI_RESTORE_SCRIPT@";
var CLEANUP_SCRIPT = "@EDI_CLEANUP_SCRIPT@";

function Component() {
    if (installer.isInstaller() && stagedTool() !== "")
        installer.setInstallerBaseBinary(stagedTool());
    // Windows: a failed unpack or operation rolls the run back instead of asking, so no Ignore lets a run go on without
    // the signed tool (edi ADR-0109 decision 9).
    if (systemInfo.kernelType === "winnt")
        installer.setMessageBoxAutomaticAnswer("installationErrorWithCancel", QMessageBox.Cancel);
    // Component scripts come from the repository being installed, so this runs even in an update driven by an older
    // maintenance tool.
    installer.installationFinished.connect(this, Component.prototype.removeLeftovers);
}

// Whether this update holds rights it gained for a protected installation folder, as IFW 4.11 does before it calls
// beginInstallation. It drops them before installationFinished but keeps its helper running, so taking them again
// there asks nothing (RemoteClient::setActive); the cleanup needs them to remove what the swap kept.
var updateRights = false;

function withUpdateRights(run) {
    var again = updateRights && !installer.hasAdminRights();
    if (again)
        installer.gainAdminRights();
    try {
        run();
    } finally {
        if (again)
            installer.dropAdminRights();
    }
}

// IFW 4.11 calls this before it unpacks any component. The claim tells the app that this run's tool owns the staging
// folder, so a start of the app during the unpacking leaves it alone (edi ADR-0109). Without the claim the update
// stops here, before anything has changed.
Component.prototype.beginInstallation = function () {
    updateRights = installer.hasAdminRights();
    // Windows, step 1: what an earlier run left of the handoff goes, with the rights this run holds, or the run stops
    // before anything changes. The record stays: it describes the tool installed now.
    var target = installer.value("TargetDir");
    if (systemInfo.kernelType === "winnt" && target !== "" && installer.fileExists(target)
            && !inInstallation(retireWords(false, true)))
        throw new Error("The update could not remove what an earlier update left of the Maintenance Tool.");
    var swap = swapped();
    if (swap === null || !installer.isUpdater() || installer.value("TargetDir") === "")
        return;
    var result = installer.execute("/bin/sh", ["-c", SWAP_SCRIPT, SWAP_SCRIPT, installer.value("TargetDir"), "claim",
                                               swap.item, swap.probe, "claim"]);
    if (result.length !== 2 || result[1] !== 0)
        throw new Error("The update could not prepare the Maintenance Tool's files.");
};

// The component carries the app version, so every update lists it. An update unpacks the new signed tool as well
// and asks for it here, where only a component being updated runs, so an update without it keeps the installed
// tool. On Windows the framework replaces the tool at the end, once it has quit. On macOS the framework moves the
// staged bundle into place on a first installation only (measured on CI), so the update swaps the bundles itself
// once the new one is unpacked. On Linux the runtime the tool loads its Qt libraries from is swapped the same way,
// on a first installation too, so that no undo ever deletes the runtime in place. The swap can be run again after
// any failure, keeps the installed item until the update has succeeded, and its undo puts it back (edi ADR-0109).
// The running tool keeps its open files.
Component.prototype.createOperations = function () {
    if (!installer.isInstaller() && !installer.isUpdater())
        return;
    component.createOperations();
    var swap = swapped();
    if (swap !== null && (installer.isUpdater() || systemInfo.kernelType === "linux")) {
        // One token for this operation. The scripts mark the backup with it and with the running tool's process, so
        // the undo puts back only a backup this operation kept in this run: a later update that undoes the saved,
        // committed operation leaves the tools alone.
        var token = String(Date.now()) + "-" + String(Math.floor(Math.random() * 1e9));
        component.addOperation("Execute", "/bin/sh", "-c", SWAP_SCRIPT, SWAP_SCRIPT, "@TargetDir@", token,
                               swap.item, swap.probe,
                               "UNDOEXECUTE", "/bin/sh", "-c", RESTORE_SCRIPT, RESTORE_SCRIPT, "@TargetDir@", token,
                               swap.item, swap.probe);
        return;
    }
    if (systemInfo.kernelType === "winnt") {
        // Step 4, whose undo is the retire command: it runs on a rollback, at the start of every later update and at
        // removal, with the rights of that run.
        var folder = "workingdirectory=@TargetDir@";
        component.addOperation("Execute", ["cmd.exe", "/c"].concat(checkWords(registeredName), [folder, "UNDOEXECUTE",
                               "cmd.exe", "/c"], retireWords(true, false), [folder]));
    }
    if (installer.isUpdater() && stagedTool() !== "")
        installer.setInstallerBaseBinary(stagedTool());
};

// Windows: the SHA-256 certutil gives for `file` in the installation folder, or "". certutil is no shell: the path
// reaches it as given.
function digestOf(file) {
    var path = (installer.value("TargetDir") + "/" + file).replace(/\//g, "\\");
    var result = installer.execute("certutil.exe", ["-hashfile", path, "SHA256"]);
    if (result.length !== 2 || result[1] !== 0)
        return "";
    var lines = String(result[0]).split(/\r?\n/);
    return lines.length > 1 && /^[0-9a-fA-F]{64}$/.test(lines[1].trim()) ? lines[1].trim().toLowerCase() : "";
}

// Windows: the record the app reads to recover a final write or rename (step 5c, 5d): the signed tool's SHA-256, then
// the one of the tool it replaces.
function writeRecord(previous) {
    inInstallation(["(echo", STAGED_TOOL_SHA256 + "&", "echo", (previous === "" ? "none" : previous) + ")", ">" + RECORD]);
}

// Windows, step 5b, after a successful update: the Framework writes the installed tool from the registered file only
// as it quits. If that file is missing or no longer the signed tool, a name no file has is registered first, so a
// rejected copy is never read; the rejected copy goes, the archives are unpacked again, and only when that worked is
// a fresh copy published under the new name. Without one the Framework keeps the installed signed tool, and the user is
// told.
function handOff() {
    if (!inInstallation(signedDigest(registeredName))) {
        var fresh = "";
        for (var k = 2; k < 10 && fresh === ""; ++k) {
            if (!installer.fileExists(installer.value("TargetDir") + "/MaintenanceTool.verified-" + k + ".exe"))
                fresh = "MaintenanceTool.verified-" + k + ".exe";
        }
        var rejected = registeredName;
        registeredName = fresh !== "" ? fresh : "MaintenanceTool.verified-none.exe";
        installer.setInstallerBaseBinary(stagedTool());
        if (!inInstallation(gone(rejected)))
            console.log("The rejected copy " + rejected + " stays until the next update's retire command");
        var unpacked = fresh !== "";
        var archives = component.archives;
        for (var i = 0; i < archives.length && unpacked; ++i) {
            if (!/\.sha1$/.test(archives[i]))
                unpacked = installer.performOperation("Extract", [archives[i], installer.value("TargetDir")]);
        }
        if (!unpacked || !inInstallation(checkWords(registeredName))) {
            QMessageBox.warning("maintenanceToolNotUpdated", "Maintenance Tool",
                                "The Maintenance Tool could not be updated. Run Update again to update it.",
                                QMessageBox.Ok);
            removeUnpacked();
            return;
        }
    }
    writeRecord(digestOf("MaintenanceTool.exe"));
    removeUnpacked();
}

// Windows, step 5a', after a successful installation: the Framework has written the installed tool from the verified
// copy byte for byte, unless that write failed and it built the tool from its own bytes, which are not the signed tool.
// Then A, proved in step 4, is copied to a repair copy, which is checked and only then moved over the tool; on any
// failure the tool is left as it was and the user is told.
function checkInstalledTool() {
    if (!inInstallation(signedDigest("MaintenanceTool.exe"))) {
        var repaired = inInstallation(signedDigest("MaintenanceTool.update.exe").concat(
            ["&&", "copy", "/y", "/b", "MaintenanceTool.update.exe", "MaintenanceTool.exe.repair", ">nul", "&&"],
            signedDigest("MaintenanceTool.exe.repair"),
            ["&&", "move", "/y", "MaintenanceTool.exe.repair", "MaintenanceTool.exe", ">nul", "||", "(del", "/f", "/q",
             "MaintenanceTool.exe.repair", "2>nul", "&", "exit", "1)"]));
        if (!repaired || !inInstallation(signedDigest("MaintenanceTool.exe")))
            QMessageBox.warning("maintenanceToolNotInstalled", "Maintenance Tool",
                                "The Maintenance Tool was not installed as shipped. Install EasyDiffraction again.",
                                QMessageBox.Ok);
    }
    writeRecord("");
    removeUnpacked();
}

// Windows: deletes `file` and exits 0 only when it is gone.
function gone(file) {
    return ["del", "/f", "/q", file, "2>nul", "&", "(if", "exist", file, "(exit", "1)", "else", "(exit", "0))"];
}

// Windows: A once the run has ended; one that stays goes with the next update's retire command.
function removeUnpacked() {
    if (!inInstallation(gone("MaintenanceTool.update.exe")))
        console.log("MaintenanceTool.update.exe stays until the next update's retire command");
}

// After a successful update nothing of the swap is left: no backup and no staging folder, whichever tool drove the
// update (edi ADR-0109). After a rollback the undo has put the kept item back, and only this run's claim on the
// staging folder goes. On Windows this settles the handoff (decision 9).
Component.prototype.removeLeftovers = function () {
    if (systemInfo.kernelType === "winnt") {
        // With the rights the run held: the Framework dropped them before this signal (decision 9).
        withUpdateRights(function () {
            if (installer.value("TargetDir") === "" || !installer.fileExists(installer.value("TargetDir")))
                return;
            if (installer.status !== QInstaller.Success)
                inInstallation(retireWords(false, false));  // step 6
            else if (installer.isUpdater())
                handOff();  // step 5b
            else if (installer.isInstaller())
                checkInstalledTool();  // step 5a'
        });
        return;
    }
    var swap = swapped();
    var target = installer.value("TargetDir");
    if (!installer.isUpdater() || swap === null || target === "")
        return;
    var command = ["-c", CLEANUP_SCRIPT, CLEANUP_SCRIPT, target, swap.item, swap.probe];
    if (installer.status !== QInstaller.Success)
        command.push("release");
    withUpdateRights(function () { installer.execute("/bin/sh", command); });
};
