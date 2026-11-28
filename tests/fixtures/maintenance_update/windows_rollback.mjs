// SPDX-License-Identifier: BSD-3-Clause
import { copyFileSync, existsSync, mkdirSync, readdirSync, readFileSync, rmSync } from "node:fs";
import { basename, dirname, join, normalize, sep } from "node:path";
import { createContext, runInContext } from "node:vm";

const [script, target, temporary, incoming, phase] = process.argv.slice(2);
const QInstaller = { Success: 0, Failure: 1, Running: 2, Canceled: 3 };
const callbacks = [];
const operations = [];
const workingDirectory = "workingdirectory=";
let replacement;
let handoff;

function filesystemPath(value) {
    return normalize(value.replaceAll("\\", sep));
}

function workingFolder(args) {
    const argument = args.find(arg => arg.toLowerCase().startsWith(workingDirectory));
    return argument ? filesystemPath(argument.slice(workingDirectory.length)) : "";
}

function execute(program, args) {
    if (program !== "cmd.exe") throw new Error(`Unexpected Windows updater command: ${program}`);
    const remove = args.findIndex(word => ["rmdir", "@rmdir", "@(rmdir"].includes(word));
    if (remove !== -1) {
        const name = args.slice(remove + 1).find(arg => arg !== "/s" && arg !== "/q");
        if (workingFolder(args) !== filesystemPath(temporary))
            throw new Error("Cleanup must run in the update's temporary directory");
        if (name === "%d" && !handoff && args.includes("(EasyDiffraction-MaintenanceTool-*)")) {
            for (const entry of readdirSync(temporary, { withFileTypes: true })) {
                if (entry.isDirectory() && entry.name.startsWith("EasyDiffraction-MaintenanceTool-"))
                    rmSync(join(temporary, entry.name), { recursive: true });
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
    installationFinished: { connect: (owner, slot) => callbacks.push(slot.bind(owner)) },
    execute,
    performOperation(kind, args) {
        if (kind !== "Execute") throw new Error(`Unexpected immediate operation: ${kind}`);
        return execute(args[0], args.slice(1))[1] === 0;
    },
};
const component = {
    createOperations() {},
    addOperation: (...args) => operations.push(args),
};
const scope = createContext({ installer, component, QInstaller, systemInfo: { kernelType: "winnt" } });
runInContext(readFileSync(script, "utf8"), scope);
const tool = runInContext("new Component()", scope);
tool.beginInstallation?.();
tool.createOperationsForArchive("tool.7z");
tool.createOperations();

// IFW 4.11 unpacks every component before it performs and records ordinary operations.
const extracts = operations.filter(([kind]) => kind === "Extract");
if (extracts.length !== 1) throw new Error("The tool component must unpack one replacement");
handoff = filesystemPath(extracts[0][2]);
if (dirname(handoff) !== filesystemPath(temporary) || !replacement
    || replacement !== join(handoff, "MaintenanceTool.update.exe"))
    throw new Error("The registered replacement must be unpacked into a run folder under TEMP");
mkdirSync(handoff);
copyFileSync(incoming, replacement);

const receipt = operations.find(args => args[0] === "Execute" && args.includes("certutil"));
if (!receipt || workingFolder(receipt) !== handoff
    || receipt[receipt.indexOf("handoff") + 1] !== basename(handoff)
    || receipt[receipt.indexOf("-hashfile") + 1] !== basename(replacement))
    throw new Error("The failure receipt must hash the staged tool from its run folder and report only its name");

const recorded = [];
if (phase === "after-ordinary-operations") {
    for (const operation of operations) {
        if (operation === receipt) break;  // The tool component's injected operation fails here.
        const [kind, ...args] = operation;
        if (kind === "Extract") continue;
        if (kind !== "Execute") throw new Error(`Unexpected ordinary operation: ${kind}`);
        const split = args.indexOf("UNDOEXECUTE");
        const perform = split === -1 ? args : args.slice(0, split);
        execute(perform[0], perform.slice(1));
        if (split !== -1) recorded.push(args.slice(split + 1));
    }
}
if (!existsSync(replacement)) throw new Error("The replacement must have unpacked before failure");

// ExtractArchiveOperation omits the registered installer base binary from its rollback list.
for (const [program, ...args] of recorded.reverse()) execute(program, args);
installer.status = QInstaller.Failure;
for (const callback of callbacks) callback();
process.stdout.write(handoff);
