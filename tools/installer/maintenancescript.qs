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

// Windows: this run's token, which names its checked copy and its holder's answer.
var RUN_TOKEN = String(Date.now()) + String(Math.floor(Math.random() * 1e9));

// Windows: the checked copy the Framework is to read, this run's own. Step 5b moves it to a fresh name rather than
// reuse a rejected one, and meanwhile to a path no file can have while the tool runs from MaintenanceTool.exe.
var registeredName = "MaintenanceTool.verified-" + RUN_TOKEN + ".exe";
var NO_CANDIDATE = "MaintenanceTool.exe/none";

// Windows: the files of one run's handoff, by name in the installation folder; the strict retire command checks the
// first four. The Framework's final write and the tool it moved aside, the recovery copy and the record are the last
// committed update's recovery inputs, kept until a later update has published its own record (step 5b).
var RUN_FILES = ["MaintenanceTool.update.exe", "MaintenanceTool.verified.part", "MaintenanceTool.verified*.exe",
                 "MaintenanceTool.exe.repair", "MaintenanceTool.expected.part", "MaintenanceTool.expected.staged.part",
                 "MaintenanceTool.expected.staged"];
var RECORD = "MaintenanceTool.expected";

// Windows: the record an update stages in step 4 where there is no record file: the signed tool's SHA-256, then the
// release it belongs to. The app takes it as a record replacing none once the Framework has committed that release
// (`components.xml` lists it as the tool's component), and step 1 of the next update makes it the record; otherwise
// it is one run's file.
var STAGED = "MaintenanceTool.expected.staged";

// Windows, step 1: makes a staged record of the committed release the record, where no record file is and its
// recovery copy is the signed tool; anything else of it is left to the retire command. The same rule as the app's.
var PROMOTE_STAGED = "$r = 'MaintenanceTool.expected'; $s = 'MaintenanceTool.expected.staged'; if ((Test-Path "
    + "-LiteralPath $r) -or -not (Test-Path -LiteralPath $s)) { exit 0 }; try { $b = [IO.File]::ReadAllBytes($s); if "
    + "($b.Length -gt 256) { exit 0 }; $t = [Text.Encoding]::GetEncoding(28591).GetString($b); if ($t -cnotmatch "
    + "'\\A([0-9a-f]{64})\\r?\\n([0-9A-Za-z][0-9A-Za-z.+~_-]{0,63})(\\r?\\n)?\\z') { exit 0 }; $d = $Matches[1]; "
    + "$v = $Matches[2]; $x = New-Object Xml.XmlDocument; $x.Load([IO.Path]::GetFullPath('components.xml')); $c = "
    + "@($x.SelectNodes('//Package[Name=\"org.easydiffraction.app.maintenancetool\"]')); if ($c.Count -ne 1 -or "
    + "@($c[0].SelectNodes('Version')).Count -ne 1 -or $c[0].SelectSingleNode('Version').InnerText -cne $v) { exit 0 }; "
    + "$k = 'MaintenanceTool.recovery-' + $d + '.exe'; if (-not (Test-Path -LiteralPath $k) -or (Get-FileHash "
    + "-LiteralPath $k -Algorithm SHA256).Hash.ToLower() -ne $d) { exit 0 }; [IO.File]::WriteAllBytes("
    + "[IO.Path]::GetFullPath('MaintenanceTool.expected.part'), [Text.Encoding]::ASCII.GetBytes($d + \"`r`nnone`r`n\")); "
    + "[IO.File]::Move('MaintenanceTool.expected.part', $r); Remove-Item -LiteralPath $s -Force; exit 0 } catch { exit 1 }";

// Windows: the recovery copy of the signed tool `digest`, named by it so a new one never replaces the one the
// published record names.
function recoveryCopy(digest) {
    return "MaintenanceTool.recovery-" + digest + ".exe";
}

// Windows: whether this run took the installation; nothing of the handoff is touched without it. Its steps need no
// more: a killed holder leaves the mutex abandoned, which no other writer takes while this run's process runs.
var ownsHandoff = false;

// Windows: the system's own PowerShell.
function systemPowerShell() {
    var root = installer.environmentVariable("SystemRoot");
    return (root === "" ? "C:\\Windows" : root) + "\\System32\\WindowsPowerShell\\v1.0\\powershell.exe";
}

// Windows (decision 9, ownership): the installation's owner holds a named mutex, Global\EasyDiffraction-Handoff- and
// the SHA-256 of the installation folder's identity on its volume (the volume's serial number and the folder's file
// index), so every spelling of the folder, through a junction or a link, gives the same name (LOCK_KEY). A PowerShell
// started in the folder, the helper, takes it (LOCK_ACQUIRE) for the writer that started it, its parent, and with
// `$give` gives that writer a handle of its own (DuplicateHandle): a mutex lives while a process holds a handle to it,
// so a helper killed while its writer runs leaves it abandoned rather than gone, and an abandoned mutex is always busy.
// The asker that meets it owns it then and ends without letting go, so it stays abandoned for as long as a handle
// does. A helper whose wait fails ends without letting go too. Any doubt (no parent, no folder identity, no handle
// given) takes nothing. The app's helper takes no `$give`: it makes the app's renames itself, so nothing of the app
// outlives them. The same lines are in Installer.qs and desktop_updates.cpp (check_packaging.py compares them), and
// app/tests/handoff_model_tests.cpp checks the rules.
// handoff-lock-key:
var LOCK_KEY = "$p = (Get-CimInstance Win32_Process -Filter ('ProcessId=' + $PID)).ParentProcessId; $d = [IO.Path]::GetFullPath('.'); $k = $d.TrimEnd('\\').ToLowerInvariant(); $w = $false; if ($env:OS -eq 'Windows_NT') { try { Add-Type -TypeDefinition 'public static class EdiHandoff { [System.Runtime.InteropServices.DllImport(\"kernel32.dll\", CharSet = System.Runtime.InteropServices.CharSet.Unicode)] static extern Microsoft.Win32.SafeHandles.SafeFileHandle CreateFileW(string n, uint a, uint s, System.IntPtr sa, uint d, uint f, System.IntPtr t); [System.Runtime.InteropServices.DllImport(\"kernel32.dll\")] static extern bool GetFileInformationByHandle(Microsoft.Win32.SafeHandles.SafeFileHandle h, uint[] i); [System.Runtime.InteropServices.DllImport(\"kernel32.dll\")] static extern System.IntPtr OpenProcess(uint a, bool i, int p); [System.Runtime.InteropServices.DllImport(\"kernel32.dll\")] static extern System.IntPtr GetCurrentProcess(); [System.Runtime.InteropServices.DllImport(\"kernel32.dll\")] static extern bool DuplicateHandle(System.IntPtr sp, System.IntPtr sh, System.IntPtr tp, out System.IntPtr th, uint a, bool i, uint o); [System.Runtime.InteropServices.DllImport(\"kernel32.dll\")] static extern uint WaitForSingleObject(System.IntPtr h, uint ms); public static string Id(string p) { using (var h = CreateFileW(p, 0, 7, System.IntPtr.Zero, 3, 0x02000000, System.IntPtr.Zero)) { var i = new uint[13]; if (h.IsInvalid || !GetFileInformationByHandle(h, i)) throw new System.Exception(); return i[7] + \"-\" + i[11] + \"-\" + i[12]; } } public static System.IntPtr Give(System.Threading.Mutex m, int pid) { var p = OpenProcess(0x00100040, false, pid); System.IntPtr t; if (p == System.IntPtr.Zero || !DuplicateHandle(GetCurrentProcess(), m.SafeWaitHandle.DangerousGetHandle(), p, out t, 0, false, 2)) return System.IntPtr.Zero; return p; } public static System.IntPtr Watch(int pid) { return OpenProcess(0x00100000, false, pid); } public static bool Wait(System.IntPtr p) { return WaitForSingleObject(p, 0xFFFFFFFF) == 0; } }'; $k = [EdiHandoff]::Id($d); $w = $true } catch { $p = $null } }; $h = -join ([Security.Cryptography.SHA256]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes($k)) | ForEach-Object { $_.ToString('x2') }); $n = 'Global\\EasyDiffraction-Handoff-' + $h; ";
// handoff-lock-acquire:
var LOCK_ACQUIRE = "$c = $false; $g = [IntPtr]::Zero; if ($p) { try { $m = New-Object Threading.Mutex($false, $n); try { $c = $m.WaitOne(0) } catch [Threading.AbandonedMutexException] { $c = $false } } catch { $c = $false } }; if ($c -and $w -and $give) { $g = [EdiHandoff]::Give($m, $p); if ($g -eq [IntPtr]::Zero) { $m.ReleaseMutex(); $c = $false } }; ";
var LOCK_NAME = LOCK_KEY + LOCK_ACQUIRE;

// Windows: the holder: with the mutex it opens a second one named with `token`, which tells the run it owns the
// installation, keeps both until its writer's process has ended, the Framework's final write and rename included, and
// then lets go. A removal's holder first waits, for as long as it takes, while any deferred deletion may still run
// (a `cscript` started since the holder, running `uninstall.vbs` or one whose command line it cannot read), then
// deletes the tool and the folder if it is empty; if it cannot list the processes it ends without letting go. A wait
// on the writer that fails ends it without letting go too. Without the mutex, a mutex named with the token says busy
// for thirty seconds.
function holderScript(token, removal) {
    var tidy = "try { do { $v = @(Get-CimInstance Win32_Process -ErrorAction Stop | Where-Object { $_.Name -eq "
        + "'cscript.exe' -and $_.CreationDate -gt $s0 -and ($null -eq $_.CommandLine -or $_.CommandLine -like "
        + "'*uninstall.vbs*') }); if ($v.Count -gt 0) { Start-Sleep -Milliseconds 500 } } while ($v.Count -gt 0) } "
        + "catch { exit 1 }; Remove-Item -LiteralPath 'MaintenanceTool.exe' -Force -ErrorAction SilentlyContinue; "
        + "[IO.Directory]::SetCurrentDirectory([IO.Path]::GetTempPath()); Set-Location ([IO.Path]::GetTempPath()); "
        + "try { [IO.Directory]::Delete($d) } catch { }; ";
    return "$give = $true; $s0 = Get-Date; " + LOCK_NAME + "if (-not $c) { $b = New-Object Threading.Mutex($false, "
        + "'Global\\EasyDiffraction-Busy-" + token + "'); Start-Sleep -Seconds 30; exit 1 }; $o = New-Object "
        + "Threading.Mutex($false, 'Global\\EasyDiffraction-Owner-" + token + "'); if ($w) { if (-not "
        + "[EdiHandoff]::Wait($g)) { exit 1 } } else { Wait-Process -Id $p -ErrorAction SilentlyContinue }; "
        + (removal ? tidy : "") + "$m.ReleaseMutex()";
}

// Windows: waits up to twenty seconds for the holder's answer: 0 owner, 1 busy, 2 no answer.
function probeScript(token) {
    return "for ($i = 0; $i -lt 40; $i++) { $x = $null; if ([Threading.Mutex]::TryOpenExisting("
        + "'Global\\EasyDiffraction-Owner-" + token + "', [ref]$x)) { exit 0 }; if ([Threading.Mutex]::TryOpenExisting("
        + "'Global\\EasyDiffraction-Busy-" + token + "', [ref]$x)) { exit 1 }; Start-Sleep -Milliseconds 500 }; exit 2";
}

// Windows (decision 9, ownership): takes the installation for this run or throws before anything has changed. It
// needs no rights: the mutex is not a file.
function takeInstallation() {
    var started = installer.executeDetached(systemPowerShell(), ["-NoProfile", "-NonInteractive", "-WindowStyle",
                                                                 "Hidden", "-Command", holderScript(RUN_TOKEN, false)],
                                            installer.value("TargetDir"));
    if (!started)
        throw new Error("The update could not start the process that keeps other updates out of this installation.");
    var answer = installer.execute(systemPowerShell(), ["-NoProfile", "-NonInteractive", "-Command",
                                                        probeScript(RUN_TOKEN)]);
    if (answer.length !== 2 || answer[1] !== 0)
        throw new Error("Another installer, Maintenance Tool or EasyDiffraction is working on this installation. Close "
                        + "it and try again.");
    ownsHandoff = true;
}

// Windows: the record's one validity rule, the same in the app, over the file's bytes: at most 256 of them, the signed
// tool's SHA-256, a line break, the replaced tool's or "none", and at most one more line break, in lower case. A
// byte-order mark or any other byte makes it no record: it vouches for nothing. Read by PowerShell, as the
// Framework's own reader decodes text.
function readRecord() {
    var path = (installer.value("TargetDir") + "/" + RECORD).replace(/\//g, "\\").replace(/'/g, "''");
    var result = installer.execute(systemPowerShell(), ["-NoProfile", "-NonInteractive", "-Command", "$f = '" + path
        + "'; if (-not (Test-Path -LiteralPath $f)) { exit 2 }; $b = [IO.File]::ReadAllBytes($f); if ($b.Length -gt "
        + "256) { exit 1 }; $t = [Text.Encoding]::GetEncoding(28591).GetString($b); if ($t -cmatch "
        + "'\\A([0-9a-f]{64})\\r?\\n([0-9a-f]{64}|none)(\\r?\\n)?\\z') { [Console]::Out.Write($Matches[1] + ' ' + "
        + "$Matches[2]); exit 0 }; exit 1"]);
    if (result.length !== 2 || result[1] !== 0)
        return null;
    var fields = String(result[0]).trim().split(" ");
    return fields.length === 2 ? { signed: fields[0], previous: fields[1] } : null;
}

// Windows: cmd.exe with `words` after /c, run in the installation folder so it names only the files there, never a
// path; true when it exits 0. Run with the rights the run holds.
function inInstallation(words) {
    return installer.performOperation("Execute", ["cmd.exe", "/c"].concat(words,
                                                  ["workingdirectory=" + installer.value("TargetDir")]));
}

// Windows: the retire command, which removes one run's files by name and nothing else; with `strict` it fails when
// one of the first four is still there. Each `if` is in parentheses: without them cmd.exe makes the rest of the line
// the `if`'s command.
function retireWords(strict) {
    var words = ["del", "/f", "/q"].concat(RUN_FILES, ["2>nul"]);
    if (strict) {
        for (var i = 0; i < 4; ++i)
            words = words.concat(["&", "(if", "exist", RUN_FILES[i], "exit", "1)"]);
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
    // Windows, step 1: the run takes the installation; an update finds it still installed and a first installation
    // finds none; and what an earlier run left of the handoff goes, with the rights this run holds. Any failure stops
    // the run before anything changes. The recovery inputs stay.
    var target = installer.value("TargetDir");
    if (systemInfo.kernelType === "winnt" && target !== "" && installer.fileExists(target)) {
        takeInstallation();
        // What the folder held when this run's folder page was shown may have changed since: a removal or another
        // installer in another session can have finished in between. Such a run gives up the handoff, so its failure
        // deletes nothing of what it found.
        var installed = installer.fileExists(target + "/components.xml")
            || installer.fileExists(target + "/MaintenanceTool.exe");
        if (installer.isUpdater() && !installer.fileExists(target + "/components.xml")) {
            ownsHandoff = false;
            throw new Error("EasyDiffraction was removed from this folder.");
        }
        if (installer.isInstaller() && installed) {
            ownsHandoff = false;
            throw new Error("EasyDiffraction is already installed in this folder.");
        }
        if (installer.isUpdater() && !installer.performOperation("Execute", [systemPowerShell(), "-NoProfile",
                "-NonInteractive", "-Command", PROMOTE_STAGED, "workingdirectory=" + target]))
            console.log("The staged record could not become the record; the retire command removes it");
        if (!inInstallation(retireWords(true)))
            throw new Error("The update could not remove what an earlier update left of the Maintenance Tool.");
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
    if (systemInfo.kernelType === "winnt") {
        // Step 4, without an undo: a later update or a removal replays nothing that deletes the record, and the run
        // retires its own files itself (step 6). A first installation writes its record here, before the commit, so
        // a committed installation always has one. An update publishes its record only once committed (5b). Where
        // there is no record file, it also stages one, after a checked recovery copy: should it stop between its
        // commit and 5b, the app and the next update take that once the release is committed, and until then nothing.
        var words = checkWords(registeredName);
        var record = ["(echo", STAGED_TOOL_SHA256 + "&", "echo", "none)", ">" + RECORD + ".part", "&&", "move", "/y",
                      RECORD + ".part", RECORD, ">nul"];
        if (installer.isInstaller())
            words = ["("].concat(words, [")", "&&"], record);
        if (installer.isUpdater()) {
            var release = String(component.value("Version"));
            if (!/^[0-9A-Za-z][0-9A-Za-z.+~_-]{0,63}$/.test(release))
                throw new Error("The update's release cannot be recorded.");
            var copy = recoveryCopy(STAGED_TOOL_SHA256);
            words = ["("].concat(words, [")", "&&", "(if", "not", "exist", RECORD, "(copy", "/y", "/b",
                                         "MaintenanceTool.update.exe", copy, ">nul", "&&"], signedDigest(copy),
                                 ["&&", "(echo", STAGED_TOOL_SHA256 + "&", "echo", release + ")", ">" + STAGED + ".part",
                                  "&&", "move", "/y", STAGED + ".part", STAGED, ">nul))"]);
        }
        component.addOperation("Execute", ["cmd.exe", "/c"].concat(words, ["workingdirectory=@TargetDir@"]));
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

// Windows: the installed tool's SHA-256 as the tool this update replaces, `<P>`, only when a valid record names it;
// "" otherwise, so no update vouches for a tool nothing has checked.
function acceptedPrevious() {
    var installed = digestOf("MaintenanceTool.exe");
    var record = readRecord();
    var named = record && (installed === record.signed || installed === record.previous);
    return named && installed !== "" ? installed : "";
}

// Windows: the record the app reads (decision 9): the signed tool `signed`, then the tool it replaces or "none".
// Written whole to a part file, then moved over the record; true when that worked.
function writeRecord(signed, previous) {
    return inInstallation(["(echo", signed + "&", "echo", (previous === "" ? "none" : previous) + ")",
                           ">" + RECORD + ".part", "&&", "move", "/y", RECORD + ".part", RECORD, ">nul"]);
}

// Windows: tells the user the record could not be written, so the app cannot check the Maintenance Tool.
function recordNotWritten() {
    QMessageBox.warning("maintenanceToolNotRecorded", "Maintenance Tool",
                        "EasyDiffraction could not record which Maintenance Tool it installed, so it keeps the one it "
                        + "had. If the Maintenance Tool does not open, remove EasyDiffraction in the system's settings "
                        + "and install it again.",
                        QMessageBox.Ok);
}

// Windows, step 5b, after a successful update: the Framework writes the installed tool from the registered file only
// as it quits. If that file is missing or no longer the signed tool, a path no file can have is registered first, so
// a rejected copy is never read; the rejected copy goes, the archives are unpacked again, and only when each unpack
// worked is a fresh copy published under a name no file has and registered. Without one the Framework keeps the
// installed signed tool, and the user is told. Either way the update is committed, so this update publishes its
// recovery inputs, in an order that leaves the published ones whole at every point: A becomes the recovery copy of
// this tool under its own name, then the record naming it is published, and only then does what the last record named
// go. A record that cannot be published leaves the last one, and the Framework keeps the tool it names.
function handOff() {
    var previous = acceptedPrevious();
    if (!inInstallation(signedDigest(registeredName))) {
        var rejected = registeredName;
        registeredName = NO_CANDIDATE;
        installer.setInstallerBaseBinary(stagedTool());
        if (!inInstallation(gone(rejected)))
            console.log("The rejected copy " + rejected + " stays until the next run's step 1");
        var unpacked = true;
        var archives = component.archives;
        for (var i = 0; i < archives.length && unpacked; ++i) {
            if (!/\.sha1$/.test(archives[i]))
                unpacked = installer.performOperation("Extract", [archives[i], installer.value("TargetDir")]);
        }
        var fresh = "";
        for (var k = 2; k < 12 && unpacked && fresh === ""; ++k) {
            var name = "MaintenanceTool.verified-" + k + "-" + String(Math.floor(Math.random() * 1e9)) + ".exe";
            if (!installer.fileExists(installer.value("TargetDir") + "/" + name))
                fresh = name;
        }
        if (fresh !== "" && inInstallation(checkWords(fresh))) {
            registeredName = fresh;
            installer.setInstallerBaseBinary(stagedTool());
        } else {
            QMessageBox.warning("maintenanceToolNotUpdated", "Maintenance Tool",
                                "The Maintenance Tool could not be updated. The previous one still works.",
                                QMessageBox.Ok);
        }
    }
    var recovery = recoveryCopy(STAGED_TOOL_SHA256);
    var placed = inInstallation(signedDigest("MaintenanceTool.update.exe").concat(["&&", "move", "/y",
                                                                               "MaintenanceTool.update.exe", recovery,
                                                                               ">nul"]));
    if (!placed) {
        removeUnpacked();
        console.log("No recovery copy of the signed tool is kept");
    }
    // A record only with this update's recovery copy, which is what the app can put in place if the final write fails.
    // Without one, the last record and its recovery inputs stay as they are, and so does the tool.
    if (!placed) {
        registeredName = NO_CANDIDATE;
        installer.setInstallerBaseBinary(stagedTool());
        QMessageBox.warning("maintenanceToolNotUpdated", "Maintenance Tool",
                            "The Maintenance Tool could not be updated. The previous one still works.",
                            QMessageBox.Ok);
        return;
    }
    if (!writeRecord(STAGED_TOOL_SHA256, previous)) {
        registeredName = NO_CANDIDATE;
        installer.setInstallerBaseBinary(stagedTool());
        recordNotWritten();
        return;
    }
    inInstallation(["del", "/f", "/q", STAGED, "MaintenanceTool.exe.new", "MaintenanceTool.exe.tmp.*", "2>nul", "&",
                    "(for",
                    "%f", "in", "(MaintenanceTool.recovery-*.exe)", "do", "@if", "/i", "not", "%f==" + recovery, "del",
                    "/f", "/q", "%f)", "&", "exit", "0"]);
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
    removeUnpacked();
}

// Windows: deletes `file` and exits 0 only when it is gone.
function gone(file) {
    return ["del", "/f", "/q", file, "2>nul", "&", "(if", "exist", file, "(exit", "1)", "else", "(exit", "0))"];
}

// Windows: A once a first installation has ended; one that stays goes with the next run's step 1.
function removeUnpacked() {
    if (!inInstallation(gone("MaintenanceTool.update.exe")))
        console.log("MaintenanceTool.update.exe stays until the next run's step 1");
}

// After a successful update nothing of the swap is left: no backup and no staging folder, whichever tool drove the
// update (edi ADR-0109). After a rollback the undo has put the kept item back, and only this run's claim on the
// staging folder goes. On Windows this settles the handoff (decision 9).
Component.prototype.removeLeftovers = function () {
    if (systemInfo.kernelType === "winnt") {
        // Only in a run that took the installation, with the rights it held: the Framework dropped them before this
        // signal (decision 9).
        if (!ownsHandoff)
            return;
        withUpdateRights(function () {
            if (installer.status !== QInstaller.Success) {  // step 6; a first installation's record goes too
                // A staged record now is this run's (step 1 left none), so its recovery copy is too.
                if (installer.isUpdater())
                    inInstallation(["(if", "exist", STAGED, "del", "/f", "/q", recoveryCopy(STAGED_TOOL_SHA256),
                                    "2>nul)", "&", "exit", "0"]);
                inInstallation(retireWords(false));
                if (installer.isInstaller())
                    inInstallation(["del", "/f", "/q", RECORD, "2>nul", "&", "exit", "0"]);
            }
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
