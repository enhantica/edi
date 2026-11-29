// SPDX-License-Identifier: BSD-3-Clause
import { createHash } from "node:crypto";
import { copyFileSync, existsSync, readdirSync, readFileSync, renameSync, rmSync, writeFileSync } from "node:fs";
import { basename, dirname, join, normalize, sep } from "node:path";

import { createContext, runInContext } from "node:vm";

const handoffLock = "MaintenanceTool.handoff";
const appClaim = "MaintenanceTool.handoff.app";
const removalMarker = "MaintenanceTool.handoff.removing";
const systemRoot = "C:\\Windows";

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
        if (words[0] === "(echo") {
            const redirect = words.findIndex(word => word.startsWith(">"));
            const name = words[redirect].slice(1);
            if (!mayWrite() || isHeld(name)) return ["", 1];
            if (name === handoffLock && redirect === 2) {
                writeFileSync(child(name), words[1].replace(/\)$/, "") + "\n");
                return ["", 0];
            }
            const [next, echo, prior] = words.slice(1, redirect);
            if (echo !== "echo" || words[redirect + 1] !== "&&" || words[redirect + 2] !== "move")
                throw new Error("The updater must write its digest record before moving it into place");
            writeFileSync(child(name), next.replace(/&$/, "") + "\n" + prior.replace(/\)$/, "") + "\n");
            return ["", move(words.slice(redirect + 2)) ? 0 : 1];
        }
        if (words[0] === "(for") {
            if (words.includes(appClaim)) {
                remove(appClaim);
                return ["", 0];
            }
            if (words.includes(">>" + handoffLock + ")"))
                return ["", isHeld(handoffLock) ? 0 : 1];
        }
        if (words[0] === "findstr" && words[3] === handoffLock) {
            const token = readFileSync(child(handoffLock), "utf8").trim();
            return ["", words[2] === "/c:" + token ? 0 : 1];
        }
        if (words[0] === "((type" && words.includes(">>" + handoffLock + ")")
            && words.includes(">" + removalMarker)) {
            if (!mayWrite() || isHeld(handoffLock)) return ["", 1];
            remove(handoffLock);
            writeFileSync(child(removalMarker), "removing\n");
            return ["", 0];
        }
        if (words[0] === "del") {
            for (const name of words.slice(1, words.indexOf("2>nul")).filter(word => !word.startsWith("/")))
                remove(name);
            return ["", words.some((word, index) => word === "exist" && files(words[index + 1]).length) ? 1 : 0];
        }
        if (words[0] === "(certutil") {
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
        throw new Error(`Unexpected command: ${words[0]}`);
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
const original = "MaintenanceTool.verified.exe";
const occupiedRetry = "MaintenanceTool.verified-2-123456789.exe";
const registered = [];
const warnings = [];
const logs = [];
const finished = [];
const operations = [];
const held = new Set(config.held || []);
const payload = readFileSync(incoming);
let admin = Boolean(config.protection);
let grants = 0;
let answer;
let receiptFile;
let handoffAtReceipt;
let beforeUnpack;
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

const QMessageBox = { Cancel: "Cancel", Ok: "Ok", warning: id => warnings.push(id) };
const installer = {
    status: QInstaller.Running,
    isInstaller: () => config.mode === "install",
    isUpdater: () => config.mode === "update",
    isMaintainer: () => config.mode === "update",
    hasAdminRights: () => admin,
    gainAdminRights() {
        grants++;
        admin = Boolean(config.protection);
        return admin;
    },
    dropAdminRights() { admin = false; },
    environmentVariable: name => name === "SystemRoot" ? systemRoot : "",
    value: name => name === "TargetDir" ? target : "",
    fileExists: name => existsSync(local(name)),
    setInstallerBaseBinary(name) { registered.push(local(name)); },
    setMessageBoxAutomaticAnswer(name, value) {
        if (name === "installationErrorWithCancel") answer = value;
    },
    installationFinished: { connect: (owner, slot) => finished.push(slot.bind(owner)) },
    executeDetached(program, args, directory) {
        if (program !== systemRoot + "\\System32\\WindowsPowerShell\\v1.0\\powershell.exe"
            || local(directory) !== target || !args.some(arg => arg.includes(handoffLock))
            || !existsSync(child(handoffLock)))
            throw new Error("The holder must open the token in this installation using system PowerShell");
        held.add(handoffLock);
        return true;
    },
    execute: command,
    performOperation(kind, args) {
        if (kind === "Execute") return command(args[0], args.slice(1))[1] === 0;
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
        status, registered, grants, performedExtracts, receiptFile, handoffAtReceipt, beforeUnpack,
        warnings, logs,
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
    finish(QInstaller.Canceled);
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
    if (dirname(registered.at(-1)) !== target || basename(registered.at(-1)) !== original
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
            rollback();
            result("canceled-after-check");
            return;
        }
        const split = args.indexOf("UNDOEXECUTE");
        if (split !== -1) throw new Error("The new component must not save a record-erasing retirement undo");
        if (command(args[0], args.slice(1))[1] !== 0) {
            if (existsSync(registered.at(-1)) || existsSync(child(part)))
                throw new Error("A rejected candidate cannot become the registered replacement");
            rollback();
            result("canceled-verification");
            return;
        }
    }
    if (digest(registered.at(-1)) !== digest(incoming)) throw new Error("The registered replacement must be verified");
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
        held.delete(handoffLock);  // IFW has quit, so its detached holder has closed the file.
        installer.isUninstaller = () => true;
        runInContext(readFileSync(controller, "utf8"), scope);
        runInContext("takeInstallationForRemoval(); removeToolFiles()", scope);
    }
    result("finished");
}
run();
