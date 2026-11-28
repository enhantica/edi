// SPDX-License-Identifier: BSD-3-Clause

// macOS and Windows: install the separately signed maintenance tool shipped in this component. Without this the
// installer writes the tool from its own binary, which breaks a real signature (edi ADR-0091). On macOS the
// installer moves the bundle to the installation root and removes this folder. On Windows the component unpacks the
// tool into a folder of this run's own in the user's temporary folder, never the installation folder
// (createOperationsForArchive below). On Linux
// the component carries only the tool's Qt runtime; the installer writes the tool itself. The staging folder's name
// differs from the tool's even on a case-insensitive disk.
function stagedTool() {
    if (systemInfo.kernelType === "darwin")
        return "@TargetDir@/maintenance-update/MaintenanceTool.app";
    if (systemInfo.kernelType === "winnt" && windowsStaging() !== "")
        return handoffFile("MaintenanceTool.verified.exe");
    return "";
}

// Windows: `name` in this run's folder.
function handoffFile(name) {
    return windowsStaging() + "\\" + handoffFolder() + "\\" + name;
}

// Windows: the handoff of the staged tool to the Framework follows edi ADR-0109 decision 9, step by step.

// Windows: the signed tool's SHA-256, written in by package.py.
var STAGED_TOOL_SHA256 = "";

// Windows: this run's folder in the temporary folder (step 1), so a tool an earlier run left there can never stand in
// for this update's.
var handoffName = "";

function handoffFolder() {
    if (handoffName === "")
        handoffName = "EasyDiffraction-MaintenanceTool-" + String(Date.now()) + "-"
            + String(Math.floor(Math.random() * 1e9));
    return handoffName;
}

// Windows: the user's temporary folder, where the staged tool is unpacked (edi ADR-0109).
function windowsStaging() {
    var temp = installer.environmentVariable("TEMP");
    if (temp === "" && installer.environmentVariable("LOCALAPPDATA") !== "")
        temp = installer.environmentVariable("LOCALAPPDATA") + "\\Temp";
    return temp;
}

// Windows: the Framework writes the installed tool from the staged one only as it quits, after every script, and then
// deletes it but goes on if it cannot (IFW 4.11). Unpacked into this run's folder in the temporary folder, the staged
// tool is never in the installation folder, so no operation has to move or remove it there.
Component.prototype.createOperationsForArchive = function (archive) {
    if (systemInfo.kernelType !== "winnt")
        return undefined;
    if (windowsStaging() === "")
        throw new Error("The update found no temporary folder for the Maintenance Tool.");
    component.addOperation("Extract", archive, windowsStaging() + "\\" + handoffFolder());
    return true;
};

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
    // Windows, step 2: the empty folders earlier runs left, once their names say they are a day older than this run's.
    // An empty folder holds nothing any run needs, and a run's folder is empty only for the moment before its unpack; a
    // folder still holding a file stays, as its run may still be open. The names hold the time in milliseconds, all
    // with the same number of digits, so cmd.exe's comparison of the names orders them by time.
    if (systemInfo.kernelType === "winnt" && windowsStaging() !== "") {
        var dayOld = "EasyDiffraction-MaintenanceTool-" + String(Date.now() - 24 * 60 * 60 * 1000);
        inTemporaryFolder(["for", "/d", "%d", "in", "(EasyDiffraction-MaintenanceTool-*)", "do", "@if", "%d", "LSS",
                           dayOld, "rmdir", "%d", "2>nul", "&", "exit", "0"]);
    }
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
    if (systemInfo.kernelType === "winnt" && windowsStaging() !== "") {
        // Step 4: the Framework reads only the verified copy, which exists once the unpacked tool and the copy have
        // both proved to be the signed tool, whole.
        component.addOperation("Execute", stagedToolCheck("MaintenanceTool.verified.exe"));
    }
    if (installer.isUpdater() && stagedTool() !== "")
        installer.setInstallerBaseBinary(stagedTool());
};

// Windows: certutil's SHA-256 of `file` in this run's folder is the signed tool's.
function signedDigest(file) {
    return ["(certutil", "-hashfile", file, "SHA256", "|", "findstr", "/i", "/x", STAGED_TOOL_SHA256, ">nul)"];
}

// Windows, step 4: the unpacked tool is the signed tool; a copy of it is too; only then does the copy get `verified`,
// the name the Framework reads. Any failure leaves no file of that name, so a rejected file is never read, even one
// that cannot be deleted. It runs in this run's folder and names only the files.
function stagedToolCheck(verified) {
    return ["cmd.exe", "/c"].concat(signedDigest("MaintenanceTool.update.exe"),
        ["&&", "copy", "/y", "/b", "MaintenanceTool.update.exe", "MaintenanceTool.verified.part", ">nul", "&&"],
        signedDigest("MaintenanceTool.verified.part"),
        ["&&", "ren", "MaintenanceTool.verified.part", verified, "||", "(del", "/f", "/q",
         "MaintenanceTool.verified.part", "2>nul", "&", "exit", "1)",
         "workingdirectory=" + windowsStaging() + "\\" + handoffFolder()]);
}

// Windows: `verified` is there and still the signed tool.
function verifiedTool(verified) {
    return ["cmd.exe", "/c"].concat(signedDigest(verified),
        ["workingdirectory=" + windowsStaging() + "\\" + handoffFolder()]);
}

// Windows: A, the unpacked tool, once the run no longer needs it.
function removeUnpacked() {
    installer.performOperation("Execute", ["cmd.exe", "/c", "del", "/f", "/q", "MaintenanceTool.update.exe", "2>nul",
                                           "&", "exit", "0",
                                           "workingdirectory=" + windowsStaging() + "\\" + handoffFolder()]);
}

// Windows: runs cmd.exe in the temporary folder with `words` after /c, so it names only this run's folder and never reads
// a path; true when it exits 0.
function inTemporaryFolder(words) {
    return installer.performOperation("Execute", ["cmd.exe", "/c"].concat(words, ["workingdirectory=" + windowsStaging()]));
}

// Windows, step 6: the unpack leaves the tool the Framework is to write from out of what its undo removes (IFW 4.11
// ExtractArchiveOperation), and a run can fail before any operation of this component was recorded. So after any run
// that did not succeed this removes the run's folder, trying for ten seconds while something still holds the file.
function removeHandoff() {
    var name = handoffFolder();
    inTemporaryFolder(["for", "/l", "%i", "in", "(1,1,10)", "do", "@(rmdir", "/s", "/q", name, "2>nul", "&", "if", "not",
                       "exist", name, "exit", "0", "&", "ping", "-n", "2", "127.0.0.1", ">nul)", "&", "exit", "1"]);
    if (installer.fileExists(windowsStaging() + "\\" + name))
        console.log("The Maintenance Tool's update folder " + name + " could not be removed from the temporary folder");
}

// Windows, step 5b, after a successful update: the Framework writes the installed tool from the registered file only
// as it quits. If the verified copy is missing or no longer the signed tool, it is never registered again: a new name
// is, the tool is unpacked again from the component's archives, which the Framework keeps for the whole run, and step
// 4 runs into that name. Without a file at the registered name the Framework keeps the installed signed tool, and the
// user is told.
function handOff() {
    if (!installer.performOperation("Execute", verifiedTool("MaintenanceTool.verified.exe"))) {
        var again = "MaintenanceTool.verified-2.exe";
        installer.setInstallerBaseBinary(handoffFile(again));
        var archives = component.archives;
        for (var i = 0; i < archives.length; ++i) {
            if (!/\.sha1$/.test(archives[i]))
                installer.performOperation("Extract", [archives[i], windowsStaging() + "\\" + handoffFolder()]);
        }
        if (!installer.performOperation("Execute", stagedToolCheck(again)))
            QMessageBox.warning("maintenanceToolNotUpdated", "Maintenance Tool",
                                "The Maintenance Tool could not be updated. Run Update again to update it.",
                                QMessageBox.Ok);
    }
    removeUnpacked();
}

// Windows, step 5a', after a successful installation: the Framework has written the installed tool from the verified
// copy byte for byte, unless that write failed and it built the tool from its own bytes, which are not the signed tool.
// Then A, proved in step 4, is copied over it and checked again; if that fails too, the user is told.
function checkInstalledTool() {
    var target = installer.value("TargetDir");
    var check = ["cmd.exe", "/c"].concat(signedDigest("MaintenanceTool.exe"), ["workingdirectory=" + target]);
    if (!installer.performOperation("Execute", check)) {
        installer.performOperation("Copy", [handoffFile("MaintenanceTool.update.exe"),
                                            target + "/MaintenanceTool.exe"]);
        if (!installer.performOperation("Execute", check))
            QMessageBox.warning("maintenanceToolNotInstalled", "Maintenance Tool",
                                "The Maintenance Tool was not installed as shipped. Install EasyDiffraction again.",
                                QMessageBox.Ok);
    }
    removeUnpacked();
}

// After a successful update nothing of the swap is left: no backup and no staging folder, whichever tool drove the
// update (edi ADR-0109). After a rollback the undo has put the kept item back, and only this run's claim on the
// staging folder goes. On Windows a run that did not succeed leaves no folder of its own in the temporary folder, and
// a successful update hands the Framework this run's tool.
Component.prototype.removeLeftovers = function () {
    if (systemInfo.kernelType === "winnt" && windowsStaging() !== "") {
        if (installer.status !== QInstaller.Success)
            removeHandoff();
        else if (installer.isUpdater())
            handOff();
        else if (installer.isInstaller())
            checkInstalledTool();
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
