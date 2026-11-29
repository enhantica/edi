// SPDX-License-Identifier: BSD-3-Clause
import { createHash } from "node:crypto";
import { copyFileSync, existsSync, readdirSync, readFileSync, renameSync, rmSync, writeFileSync } from "node:fs";
import { basename, dirname, join, normalize, sep } from "node:path";

import { createContext, runInContext } from "node:vm";

const systemRoot = "C:\\Windows";
const powershell = systemRoot + "\\System32\\WindowsPowerShell\\v1.0\\powershell.exe";

function windowsCommands(target, { mayWrite, isHeld, copyBytes }) {
    const local = value => normalize(value.replaceAll("@TargetDir@", target).replaceAll("\\", sep));
    const digest = path => existsSync(path) ? createHash("sha256").update(readFileSync(path)).digest("hex") : "";
    const child = name => {
        if (basename(local(name)) !== name) throw new Error(`Command must name a file in the installation: ${name}`);
        return join(target, name);
    };
    const files = pattern => {
        child(pattern);
        const regex = new RegExp("^" + pattern.split("*").map(part => part.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")).join(".*") + "$");
        return readdirSync(target).filter(name => regex.test(name));
    };
    function remove(pattern) {
        if (!mayWrite()) return;
        for (const name of files(pattern)) {
            if (!isHeld(name)) rmSync(child(name), { force: true });
        }
    }
    function check(args) {
        const [flag, name, algorithm, pipe, find, insensitive, exact, hash] = args.slice(1);
        if (flag !== "-hashfile" || algorithm !== "SHA256" || pipe !== "|" || find !== "findstr"
            || insensitive !== "/i" || exact !== "/x" || !/^[a-f0-9]{64}$/i.test(hash))
            throw new Error("The command must verify the exact packaged SHA-256");
        return digest(child(name)) === hash.toLowerCase();
    }
    function copy(args) {
        const [from, to] = args.slice(1).filter(word => !word.startsWith("/"));
        if (!mayWrite() || isHeld(to)) return false;
        copyFileSync(child(from), child(to));
        copyBytes(to, child(to));
        return true;
    }
    function move(args) {
        const [from, to] = args.slice(1).filter(word => !word.startsWith("/"));
        if (!mayWrite() || isHeld(to) || isHeld(from)) return false;
        renameSync(child(from), child(to));
        return true;
    }
    function command(program, args) {
        if (program === "certutil.exe") {
            const path = local(args[1]);
            if (dirname(path) !== target) throw new Error("The installed digest must come from the installation");
            const hash = digest(path);
            return hash ? [`SHA256 hash\n${hash}\nCertUtil: completed\n`, 0] : ["", 1];
        }
        if (program !== "cmd.exe" || args[0] !== "/c")
            throw new Error(`Unexpected updater command: ${program}`);
        const working = args.find(word => word.startsWith("workingdirectory="));
        if (!working || local(working.slice("workingdirectory=".length)) !== target)
            throw new Error("Windows commands must run in the installation");
        const words = args.slice(1).filter(word => word !== working);
        if (words[0] === "(") {
            const close = words.indexOf(")");
            if (close < 0 || words[close + 1] !== "&&")
                throw new Error("Step 4 must verify B before publishing a record");
            const checked = command(program, ["/c", ...words.slice(1, close), working]);
            return checked[1] === 0
                ? command(program, ["/c", ...words.slice(close + 2), working]) : checked;
        }
        if (words[0] === "move") return ["", move(words) ? 0 : 1];
        if (words[0] === "(echo") {
            const redirect = words.findIndex(word => word.startsWith(">"));
            const name = words[redirect].slice(1);
            if (!mayWrite() || isHeld(name)) return ["", 1];
            const [next, echo, prior] = words.slice(1, redirect);
            if (echo !== "echo" || words[redirect + 1] !== "&&" || words[redirect + 2] !== "move")
                throw new Error("The updater must write its digest record before moving it into place");
            writeFileSync(child(name), next.replace(/&$/, "") + "\n" + prior.replace(/\)$/, "") + "\n");
            return ["", move(words.slice(redirect + 2)) ? 0 : 1];
        }
        if (words[0] === "del") {
            for (const name of words.slice(1, words.indexOf("2>nul")).filter(word => !word.startsWith("/")))
                remove(name);
            if (words.includes("(for")) {
                const kept = words.find(word => word.startsWith("%f=="));
                if (!kept) throw new Error("Recovery retirement must exclude the newly committed copy");
                for (const name of files("MaintenanceTool.recovery-*.exe")) {
                    if (name !== kept.slice(4)) remove(name);
                }
            }
            return ["", words.some((word, index) => word === "exist" && files(words[index + 1]).length) ? 1 : 0];
        }
        if (words[0] === "(certutil") return checkedFiles(words);
        throw new Error(`Unexpected command: ${words[0]}`);
    }
    function checkedFiles(words) {
        const failure = words.indexOf("||");
        const actions = [[]];
        for (const word of words.slice(0, failure < 0 ? words.length : failure)) {
            if (word === "&&") actions.push([]);
            else actions.at(-1).push(word);
        }
        for (const action of actions) {
            const verb = action[0];
            const ok = verb === "(certutil" ? check(action)
                : verb === "copy" ? copy(action)
                : verb === "ren" || verb === "move" ? move(action)
                : undefined;
            if (ok === undefined) throw new Error(`Unexpected verification action: ${verb}`);
            if (!ok) {
                if (failure >= 0) {
                    const undo = words.slice(failure + 1);
                    if (undo[0] !== "(del") throw new Error("Unexpected failed-digest command");
                    remove(undo.slice(1).find(word => !word.startsWith("/")));
                    return ["", Number.parseInt(undo[undo.indexOf("exit") + 1], 10)];
                }
                return ["", 1];
            }
        }
        return ["", 0];
    }
    return { command, digest, local, child, remove };
}

const [script, controller, targetPath, incoming, evidence, configuration] = process.argv.slice(2);
const config = JSON.parse(configuration);
const target = normalize(targetPath);
const QInstaller = { Success: 0, Failure: 1, Running: 2, Canceled: 3 };
const staged = "MaintenanceTool.update.exe";
const part = "MaintenanceTool.verified.part";
const installed = "MaintenanceTool.exe";
const removed = "MaintenanceTool.exe.removed";
const record = "MaintenanceTool.expected";
const occupiedRetry = "MaintenanceTool.verified-2-123456789.exe";
const registered = [];
const warnings = [];
const logs = [];
const finished = [];
const removalFinished = [];
const statusChanged = [];
const operations = [];
const held = new Set(config.held || []);
const payload = readFileSync(incoming);
const recovery = `MaintenanceTool.recovery-${createHash("sha256").update(payload).digest("hex")}.exe`;
const removalSteps = [];
let restartDeletes = [];
let holderTidies = false;
let admin = Boolean(config.protection);
let grants = 0;
let answer;
let receiptFile;
let handoffAtReceipt;
let beforeUnpack;
let recordAtCommit;
let recoveryAtCommit;
let holderToken;
let extracted = false;
let performedExtracts = 0;
const mayWrite = () => !config.protection || admin;
const { command, digest, local, child, remove } = windowsCommands(target, {
    mayWrite,
    isHeld: name => held.has(name),
    copyBytes(name, to) {
        if (name === part && config.failure === "corrupt-copy")
            writeFileSync(to, "damaged during copying");
        if (name === "MaintenanceTool.exe.repair" && config.repair === "bad")
            writeFileSync(to, "damaged during repair");
    },
});

function readRecord(script) {
    const path = /^\$f = '((?:[^']|'')*)'; /.exec(script)?.[1];
    if (!path || local(path.replaceAll("''", "'")) !== child(record)
        || !script.includes("[IO.File]::ReadAllBytes($f)")
        || !script.includes("$b.Length -gt 256")
        || !script.includes("\\A([0-9a-f]{64})\\r?\\n([0-9a-f]{64}|none)(\\r?\\n)?\\z"))
        throw new Error("PowerShell must read the installation's record under the raw-byte contract");
    if (config.recordReadFailed) return ["", 1];
    if (!existsSync(child(record))) return ["", 2];
    const content = readFileSync(child(record));
    const fields = /^([0-9a-f]{64})\r?\n([0-9a-f]{64}|none)(?:\r?\n)?(?![\s\S])/.exec(content.toString("latin1"));
    return content.length <= 256 && fields ? [`${fields[1]} ${fields[2]}`, 0] : ["", 1];
}

const QMessageBox = { Cancel: "Cancel", Ok: "Ok", warning: id => warnings.push(id) };
const installer = {
    status: QInstaller.Running,
    isInstaller: () => config.mode === "install",
    isUpdater: () => config.mode === "update",
    isMaintainer: () => config.mode === "update",
    isUninstaller: () => false,
    hasAdminRights: () => admin,
    gainAdminRights() {
        grants++;
        admin = Boolean(config.protection);
        return admin;
    },
    dropAdminRights() { admin = false; },
    environmentVariable: name => ({ SystemRoot: systemRoot, EDI_INSTALLER_CAPTURE: "mock" })[name] || "",
    value: name => name === "TargetDir" ? target : "",
    fileExists: name => existsSync(local(name)),
    setInstallerBaseBinary(name) { registered.push(local(name)); },
    setMessageBoxAutomaticAnswer(name, value) {
        if (name === "installationErrorWithCancel") answer = value;
    },
    installationFinished: { connect: (owner, slot) => finished.push(slot ? slot.bind(owner) : owner) },
    uninstallationFinished: { connect: callback => removalFinished.push(callback) },
    statusChanged: { connect: callback => statusChanged.push(callback) },
    titleMessageChanged: { connect() {} },
    updateFinished: { connect() {} },
    setDefaultPageVisible() {},
    setCanceled() { installer.status = QInstaller.Canceled; },
    executeDetached(program, args, directory) {
        const script = args.at(-1);
        const token = /EasyDiffraction-Owner-(\d+)'/.exec(script)?.[1];
        if (program !== powershell || local(directory) !== target || !token
            || !script.includes(`EasyDiffraction-Busy-${token}'`))
            throw new Error("The holder must report ownership for this run in this installation");
        if (installer.isUninstaller())
            holderTidies = script.includes(`Remove-Item -LiteralPath '${removed}'`);
        holderToken = token;
        return true;
    },
    execute(program, args) {
        if (program !== powershell) return command(program, args);
        const probe = args.at(-1);
        if (probe.startsWith("$f = ")) return readRecord(probe);
        if (!holderToken || !probe.includes(`EasyDiffraction-Owner-${holderToken}'`)
            || !probe.includes(`EasyDiffraction-Busy-${holderToken}'`))
            throw new Error("The probe must read the detached holder's answer for this run");
        return ["", installer.isUninstaller() && config.purgeOutcome === "busy" ? 1 : 0];
    },
    performOperation(kind, args) {
        if (kind === "Execute" && args[0] === powershell) {
            const [, profile, interaction, option, script, directory] = args;
            if (!installer.isUninstaller() || installer.status !== QInstaller.Success || !holderToken
                || profile !== "-NoProfile" || interaction !== "-NonInteractive" || option !== "-Command"
                || directory !== "workingdirectory=" + target)
                throw new Error("Removal follow-up requires a successful owner in the installation");
            if (script.includes("Wait-Process") && script.includes("'cscript.exe'")
                && script.includes("'*uninstall.vbs*'")) {
                removalSteps.push({ action: "wait", files: readdirSync(target), renamed: digest(child(removed)) });
                return true;
            }
            if (!admin || !script.includes(`MoveFileExW((Join-Path $d '${removed}'), $null, 4)`)
                || !script.includes("MoveFileExW($d, $null, 4)"))
                throw new Error("Reboot cleanup must queue the renamed tool and then its folder with removal rights");
            const ok = !config.restartFails;
            removalSteps.push({ action: "schedule", ok });
            if (ok) restartDeletes = [child(removed), target];
            return true;  // The PowerShell command can succeed even when Windows queues neither deletion.
        }
        if (kind === "Execute") {
            const ok = command(args[0], args.slice(1))[1] === 0;
            if (installer.isUninstaller()) {
                const action = args[2] === "move" ? "rename" : "purge";
                removalSteps.push({ action, ok, admin });
            }
            return ok;
        }
        if (kind === "Extract") {
            performedExtracts++;
            if (local(args[1]) !== target) throw new Error("Retry extraction must use the installation");
            if (config.retry === "failed") return false;
            writeFileSync(child(staged), config.retry === "bad" ? "partial retry" : payload);
            return true;
        }
        throw new Error(`Unexpected immediate operation: ${kind}`);
    },
};
const component = {
    archives: ["tool.7z", "tool.7z.sha1"],
    createOperations() { operations.push(["Extract", "tool.7z", "@TargetDir@"]); },
    addOperation(kind, ...args) {
        operations.push([kind, ...(args.length === 1 && Array.isArray(args[0]) ? args[0] : args)]);
    },
};
const scope = createContext({
    installer, component, QInstaller, QMessageBox, console: { log: value => logs.push(String(value)) },
    systemInfo: { kernelType: "winnt" },
    Math: Object.assign(Object.create(Math), { random: () => 0.123456789 }),
});
runInContext(readFileSync(script, "utf8"), scope);
const tool = runInContext("new Component()", scope);

function result(status) {
    process.stdout.write(JSON.stringify({
        status, registered, grants, performedExtracts, receiptFile, handoffAtReceipt, beforeUnpack, recordAtCommit,
        warnings, logs, removalSteps, restartDeletes, recoveryAtCommit,
        replacement: registered.length ? digest(registered.at(-1)) : "",
    }));
}

function finish(status) {
    installer.status = status;
    admin = config.protection === "already-elevated";
    for (const callback of finished) callback();
}

function rollback() {
    if (answer !== QMessageBox.Cancel) throw new Error("Failed Windows operations must answer Cancel");
    if (extracted) remove(staged);
    if (config.removedAtCancel) writeFileSync(child(removed), "an interrupted removal residue");
    finish(QInstaller.Canceled);
}

function snapshotPublication() {
    recordAtCommit = existsSync(child(record)) ? readFileSync(child(record), "utf8") : null;
    recoveryAtCommit = digest(child(recovery));
}

function run() {
    try {
        tool.beginInstallation();
    } catch (error) {
        if (config.failure !== "blocked-start"
            || error.message !== "The update could not remove what an earlier update left of the Maintenance Tool.")
            throw error;
        result("blocked-start");
        return;
    }
    if (config.failure === "blocked-start") throw new Error("Blocked staging must stop the update before extraction");
    beforeUnpack = readdirSync(target);
    tool.createOperations();
    const extract = operations.find(([kind]) => kind === "Extract");
    if (!extract || local(extract[2]) !== target)
        throw new Error("The component must extract into the protected installation");
    if (dirname(registered.at(-1)) !== target
        || basename(registered.at(-1)) !== `MaintenanceTool.verified-${holderToken}.exe`
        || existsSync(registered.at(-1)))
        throw new Error("IFW must register only the verified destination before publication");

    if (config.failure === "unpack") {
        rollback();
        result("canceled-unpack");
        return;
    }
    if (config.failure !== "missing")
        writeFileSync(child(staged), config.failure === "partial" ? payload.subarray(0, 5) : payload);
    extracted = true;
    if (config.failure === "before-check" || config.failure === "held-rollback") {
        if (config.failure === "held-rollback") held.add(staged);
        snapshotPublication();
        rollback();
        result("canceled-before-check");
        return;
    }

    for (const [kind, ...args] of operations) {
        if (kind === "Extract") continue;
        if (kind !== "Execute") throw new Error(`Unexpected ordinary operation: ${kind}`);
        if (args.includes(evidence)) {
            if (config.failure !== "receipt") throw new Error("Unexpected injected failure in a success scenario");
            const hash = args.indexOf("-hashfile");
            receiptFile = args[hash + 1];
            const publish = args.indexOf("published");
            const published = args.indexOf("published-end");
            handoffAtReceipt = digest(child(receiptFile));
            if (registered.at(-1) !== child(receiptFile) || !handoffAtReceipt
                || publish === -1 || publish >= hash || args[publish + 1] !== receiptFile
                || hash >= published || published >= args.indexOf("dir")
                || args[args.lastIndexOf("exit") + 1] !== "1")
                throw new Error("The injected failure must emit the registered candidate's hash after publication");
            writeFileSync(evidence, [
                `published ${receiptFile}`, `SHA256 hash of ${receiptFile}:`, handoffAtReceipt,
                "published-end", child(receiptFile),
            ].join("\n") + "\n");
            if (config.holdAtReceipt) held.add(receiptFile);
            snapshotPublication();
            rollback();
            result("canceled-after-check");
            return;
        }
        const split = args.indexOf("UNDOEXECUTE");
        if (split !== -1) throw new Error("The new component must not save a record-erasing retirement undo");
        if (command(args[0], args.slice(1))[1] !== 0) {
            if ((existsSync(registered.at(-1)) && digest(registered.at(-1)) !== digest(incoming))
                || existsSync(child(part)))
                throw new Error("A rejected candidate cannot become the registered replacement");
            snapshotPublication();
            rollback();
            if (existsSync(registered.at(-1)))
                throw new Error("Rollback must retire B when publication fails");
            result("canceled-verification");
            return;
        }
    }
    if (digest(registered.at(-1)) !== digest(incoming)) throw new Error("The registered replacement must be verified");
    snapshotPublication();
    if (config.failure === "after-check") {
        rollback();
        result("canceled-after-check");
        return;
    }
    if (config.mode === "install") {
        writeFileSync(child(installed), config.fallback ? "framework fallback" : payload);
        rmSync(registered.at(-1));
    } else if (config.retry) {
        if (config.retry === "missing") rmSync(registered.at(-1));
        else {
            writeFileSync(registered.at(-1), "rejected replacement");
            if (config.holdRejected) held.add(basename(registered.at(-1)));
        }
        if (config.occupiedRetry) writeFileSync(child(occupiedRetry), "occupied retry destination");
    }
    finish(QInstaller.Success);
    if (config.finalWriteFailed) rmSync(registered.at(-1), { force: true });
    if (config.purge) {
        for (const name of config.purge) writeFileSync(child(name), "purge me");
        if (config.holdAtPurge) held.add(config.holdAtPurge);
        holderToken = undefined;  // The updating tool has quit and let go of the mutex.
        installer.isUninstaller = () => true;
        const removalScope = createContext({
            installer, QInstaller, QMessageBox, console: { log: value => logs.push(String(value)) },
            systemInfo: { kernelType: "winnt" }, gui: { showSettingsButton() {} },
        });
        runInContext(readFileSync(controller, "utf8"), removalScope);
        runInContext("new Controller()", removalScope);
        installer.status = QInstaller.Running;
        for (const callback of statusChanged) callback(installer.status);
        if (installer.status === QInstaller.Running)
            installer.status = config.purgeOutcome === "failed" ? QInstaller.Failure : QInstaller.Success;
        for (const callback of removalFinished) callback();
        if (installer.status === QInstaller.Success && holderTidies && !config.protection)
            remove(removed);  // The tool can disappear after the removal process exits.
        result(installer.status === QInstaller.Canceled ? "purge-canceled"
            : installer.status === QInstaller.Failure ? "purge-failed" : "purged");
        return;
    }
    result("finished");
}
run();
