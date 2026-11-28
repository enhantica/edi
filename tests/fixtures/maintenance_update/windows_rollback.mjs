// SPDX-License-Identifier: BSD-3-Clause
import { createHash } from "node:crypto";
import { copyFileSync, existsSync, mkdirSync, readdirSync, readFileSync, renameSync, rmdirSync, rmSync, writeFileSync } from "node:fs";
import { basename, dirname, join, normalize, sep } from "node:path";
import { createContext, runInContext } from "node:vm";

const [script, target, temporary, incoming, evidence, phase, now] = process.argv.slice(2);
const QInstaller = { Success: 0, Failure: 1, Running: 2, Canceled: 3 };
const QMessageBox = { Cancel: "Cancel" };
const callbacks = [];
const operations = [];
const workingDirectory = "workingdirectory=";
let failureAnswer;
let unpacked;
let part;
let replacement;
let handoff;

function filesystemPath(value) {
    return normalize(value.replaceAll("\\", sep));
}

function workingFolder(args) {
    const argument = args.find(arg => arg.toLowerCase().startsWith(workingDirectory));
    return argument ? filesystemPath(argument.slice(workingDirectory.length)) : "";
}

function fileDigest(file) {
    if (!existsSync(file)) return "";
    return createHash("sha256").update(readFileSync(file)).digest("hex");
}

function checksDigest(args) {
    return args.includes("-hashfile") && args.includes("findstr");
}

function matchesSignedDigest(args, hash, file) {
    const expected = args[hash + 7];
    if (args[hash + 1] !== basename(file) || args[hash + 2] !== "SHA256"
        || args[hash + 6] !== "/x" || !/^[0-9a-f]{64}$/.test(expected))
        throw new Error("Verification must compare the file's exact SHA-256 with the packaged digest");
    return fileDigest(file) === expected;
}

function verifyAndPublish(args) {
    const firstHash = args.indexOf("-hashfile");
    const copy = args.indexOf("copy");
    const secondHash = args.indexOf("-hashfile", firstHash + 1);
    const rename = args.indexOf("ren");
    const [copyFrom, copyTo] = args.slice(copy + 1).filter(word => !word.startsWith("/"));
    if (workingFolder(args) !== handoff || !(firstHash < copy && copy < secondHash && secondHash < rename)
        || args[copy - 1] !== "&&" || args[secondHash - 2] !== "&&" || args[rename - 1] !== "&&"
        || copyFrom !== basename(unpacked) || copyTo !== basename(part)
        || args[rename + 1] !== basename(part) || args[rename + 2] !== basename(replacement))
        throw new Error("The updater must check the unpacked file, then check a copy before publishing it");

    if (matchesSignedDigest(args, firstHash, unpacked)) {
        copyFileSync(unpacked, part);
        if (phase === "corrupt-copy-rejected") writeFileSync(part, "damaged during copying");
        if (matchesSignedDigest(args, secondHash, part)) {
            renameSync(part, replacement);
            return 0;
        }
    }
    const remove = args.findIndex(word => word === "del" || word === "(del");
    if (args[remove - 1] === "||"
        && args.slice(remove + 1).find(word => !word.startsWith("/")) === basename(part))
        rmSync(part, { force: true });
    return Number.parseInt(args[args.lastIndexOf("exit") + 1], 10) || 0;
}

function execute(program, args) {
    if (program !== "cmd.exe") throw new Error(`Unexpected Windows updater command: ${program}`);
    if (checksDigest(args)) return ["", verifyAndPublish(args)];
    const remove = args.findIndex(word => ["rmdir", "@rmdir", "@(rmdir"].includes(word));
    if (remove !== -1) {
        const name = args.slice(remove + 1).find(arg => arg !== "/s" && arg !== "/q");
        if (workingFolder(args) !== filesystemPath(temporary))
            throw new Error("Cleanup must run in the update's temporary directory");
        if (name === "%d" && !handoff && args.includes("(EasyDiffraction-MaintenanceTool-*)")) {
            const before = args.includes("LSS") ? args[args.indexOf("LSS") + 1] : null;
            for (const entry of readdirSync(temporary, { withFileTypes: true })) {
                if (!entry.isDirectory() || !entry.name.startsWith("EasyDiffraction-MaintenanceTool-")) continue;
                if (before && entry.name >= before) continue;
                const folder = join(temporary, entry.name);
                if (args.includes("/s")) rmSync(folder, { recursive: true });
                else if (!readdirSync(folder).length) rmdirSync(folder);
            }
        } else if (!name || !handoff || join(temporary, name) !== handoff) {
            throw new Error("Cleanup must target only this update's handoff folder");
        } else {
            rmSync(handoff, { recursive: true, force: true });
        }
    }
    return ["", 0];
}

const installer = {
    status: QInstaller.Running,
    isInstaller: () => false,
    isUpdater: () => true,
    isMaintainer: () => true,
    hasAdminRights: () => false,
    environmentVariable: name => name === "TEMP" ? temporary : "",
    value: name => name === "TargetDir" ? target : "",
    fileExists: name => existsSync(filesystemPath(name)),
    setInstallerBaseBinary: name => { replacement = filesystemPath(name); },
    setMessageBoxAutomaticAnswer(name, answer) {
        if (name === "installationErrorWithCancel") failureAnswer = answer;
    },
    installationFinished: { connect: (owner, slot) => callbacks.push(slot.bind(owner)) },
    execute,
    performOperation(kind, args) {
        if (kind !== "Execute") throw new Error(`Unexpected immediate operation: ${kind}`);
        return execute(args[0], args.slice(1))[1] === 0;
    },
};
const component = {
    createOperations() {},
    addOperation(kind, ...args) {
        operations.push([kind, ...(args.length === 1 && Array.isArray(args[0]) ? args[0] : args)]);
    },
};
const scope = createContext({
    installer, component, QInstaller, QMessageBox, Date: { now: () => Number(now) },
    systemInfo: { kernelType: "winnt" },
});
runInContext(readFileSync(script, "utf8"), scope);
const tool = runInContext("new Component()", scope);
tool.beginInstallation?.();
tool.createOperationsForArchive("tool.7z");
tool.createOperations();

// IFW 4.11 unpacks every component before it performs and records ordinary operations.
const extracts = operations.filter(([kind]) => kind === "Extract");
if (extracts.length !== 1) throw new Error("The tool component must unpack one replacement");
handoff = filesystemPath(extracts[0][2]);
unpacked = join(handoff, "MaintenanceTool.update.exe");
part = join(handoff, "MaintenanceTool.verified.part");
if (dirname(handoff) !== filesystemPath(temporary)
    || replacement !== join(handoff, "MaintenanceTool.verified.exe"))
    throw new Error("IFW must register only the verified replacement in the run folder under TEMP");
mkdirSync(handoff);
const payload = readFileSync(incoming);
if (phase !== "unpack-canceled")
    writeFileSync(unpacked, phase === "partial-tool-rejected" ? payload.subarray(0, 5) : payload);
if (existsSync(replacement))
    throw new Error("Extraction must leave the registered replacement absent until verification");

const receipt = operations.find(args => args[0] === "Execute" && args.includes(evidence));
if (!receipt || workingFolder(receipt) !== handoff
    || receipt[receipt.indexOf("handoff") + 1] !== basename(handoff)
    || receipt[receipt.indexOf("-hashfile") + 1] !== basename(unpacked))
    throw new Error("The failure receipt must hash the unpacked tool in the run folder and report only its name");
const digestCheck = operations.find(args => args[0] === "Execute" && checksDigest(args));
if (!digestCheck || operations.indexOf(digestCheck) >= operations.indexOf(receipt))
    throw new Error("The staged digest check must be scheduled before the deliberate failure");

const recorded = [];
let checked = false;
const rejected = ["partial-tool-rejected", "corrupt-copy-rejected"].includes(phase);
const runsOperations = phase !== "before-cleanup-recorded" && phase !== "unpack-canceled";
if (runsOperations) {
    for (const operation of operations) {
        if (operation === receipt) break;
        const [kind, ...args] = operation;
        if (kind === "Extract") continue;
        if (kind !== "Execute") throw new Error(`Unexpected ordinary operation: ${kind}`);
        const split = args.indexOf("UNDOEXECUTE");
        const perform = split === -1 ? args : args.slice(0, split);
        const [, status] = execute(perform[0], perform.slice(1));
        if (operation === digestCheck) checked = true;
        if (operation === digestCheck && rejected) {
            if (status !== 1 || existsSync(part) || existsSync(replacement))
                throw new Error("Rejected bytes can leave no partial copy or registered replacement");
            break;
        }
        if (status !== 0) throw new Error("Ordinary operations must succeed before the injected failure");
        if (split !== -1) recorded.push(args.slice(split + 1));
    }
}
if (runsOperations && !checked)
    throw new Error("The rollback scenario must reach the staged digest check");
if (phase === "after-ordinary-operations") {
    if (!readFileSync(replacement).equals(payload) || existsSync(part))
        throw new Error("Passing both digest checks must publish only the complete replacement");
    if (receipt[receipt.lastIndexOf("exit") + 1] !== "1")
        throw new Error("The receipt operation must fail deliberately after the staged digest check passes");
    writeFileSync(evidence, [
        `handoff ${basename(handoff)}`,
        fileDigest(unpacked),
        join(target, "bin", "EasyDiffraction.exe"),
    ].join("\n") + "\n");
}

if (failureAnswer !== QMessageBox.Cancel)
    throw new Error("IFW must answer a failed Windows unpack or operation with Cancel");
// ExtractArchiveOperation can now undo the unpacked file: IFW registered the separate verified file.
for (const [program, ...args] of recorded.reverse()) execute(program, args);
rmSync(unpacked, { force: true });
installer.status = QInstaller.Canceled;
for (const callback of callbacks) callback();
process.stdout.write(handoff);
