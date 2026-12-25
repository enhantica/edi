// SPDX-License-Identifier: BSD-3-Clause
#include "web_storage.hpp"
#include "web_files.hpp"

#include "edi/project_archive.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QQmlEngine>
#include <algorithm>
#include <memory>
#include <cstdlib>
#include <cstdint>

#if defined(Q_OS_WASM)
#include <QtGui/private/qwasmlocalfileaccess_p.h>
#include <emscripten.h>
#include <emscripten/val.h>

// The page's side of the storage (edi ADR-0052 §9), installed once as globalThis.ediStorage. A job's files are staged
// from the app's memory first (stage), then one call starts the job; its answer goes back through
// Module._edi_storage_answered(job, json). The browser's own storage is written from a small worker, whose
// synchronous file handles every current browser has; the disk is written through the File System Access API.
// Records: IndexedDB "edi-projects", store "places", one per place by its key. Files: the origin private file system
// under edi/projects/<key> and edi/recovery/<key>.
EM_JS_DEPS(edi_web_storage, "$FS,$stringToNewUTF8,$UTF8ToString,$Emval,_emval_decref");

EM_JS(int, edi_storage_install, (), {
    if (globalThis.ediStorage) {
        return globalThis.ediStorage.disk ? 1 : 0;
    }
    const S = {handles : new Map(), staged : new Map(), workerJobs : new Map(), runs : new Map(), next : 1};
    globalThis.ediStorage = S;
    S.disk = typeof globalThis.showDirectoryPicker === "function" && typeof globalThis.showOpenFilePicker === "function"
             && typeof globalThis.showSaveFilePicker === "function";
    S.answer = (job, value) => {
        const text = stringToNewUTF8(JSON.stringify(value));
        Module._edi_storage_answered(job, text);
    };
    S.fail = (job, error) => {
        if (error && error.name === "AbortError") {
            S.answer(job, {cancelled : true});
        } else {
            S.answer(job, {ok : false, message : String(error && error.message ? error.message : error), details : error && error.details || ""});
        }
    };
    // An error whose `message` is one sentence, and whose `details` say the rest.
    S.error = (message, details) => Object.assign(new Error(message), {details : details});
    S.policy = (operation, value) => {
        const result = Module._edi_storage_policy(operation, Emval.toHandle(value));
        try { return Emval.toValue(result); } finally { __emval_decref(result); }
    };
    S.key = () => S.policy(0, undefined);

    S.db = () => S.opened || (S.opened = new Promise((resolve, reject) => {
        const request = indexedDB.open("edi-projects", 1);
        request.onupgradeneeded = () => request.result.createObjectStore("places", {keyPath : "key"});
        request.onsuccess = () => resolve(request.result);
        request.onerror = () => reject(request.error);
    }));
    S.store = (mode, act) => S.db().then(db => new Promise((resolve, reject) => {
        const transaction = db.transaction("places", mode);
        const request = act(transaction.objectStore("places"));
        transaction.oncomplete = () => resolve(request ? request.result : undefined);
        transaction.onerror = () => reject(transaction.error);
        transaction.onabort = () => reject(transaction.error);
    }));
    S.record = key => S.store("readonly", store => store.get(key));
    // One readwrite transaction whose body resolves a value: it is the answer once the transaction commits.
    S.transact = body => S.db().then(db => new Promise((resolve, reject) => {
        const transaction = db.transaction("places", "readwrite");
        let value;
        body(transaction.objectStore("places")).then(result => { value = result; });
        transaction.oncomplete = () => resolve(value);
        transaction.onerror = () => reject(transaction.error);
        transaction.onabort = () => reject(transaction.error);
    }));
    // An untitled place's first save (ADR-0100) keeps one claim per stage, "claim:<stage>", written only for that
    // stage: live while it may still publish, then revoked or published for good. "claim:source:<untitled key>" names
    // the stage the untitled place was published from, so a second stage of the same place never publishes it again.
    S.claimKey = stage => "claim:" + stage;
    S.sourceKey = untitled => "claim:source:" + untitled;
    // Marks the stage's claim revoked unless it is published; with no claim yet it leaves the revoked mark that
    // stops the claim from being taken later.
    S.revokeClaim = (untitled, op, stage) => S.transact(store => new Promise(resolve => {
        const read = store.get(S.claimKey(stage));
        read.onsuccess = () => {
            const claim = read.result;
            if (!claim) {
                store.put({key : S.claimKey(stage), untitled : untitled, op : op, stage : stage, state : "revoked"});
            } else if (claim.op === op && claim.stage === stage && claim.state === "live") {
                claim.state = "revoked";
                store.put(claim);
            }
            resolve(true);
        };
    }));
    S.removeEntry = async (parts, name) => {
        try {
            await (await S.opfs(parts, false)).removeEntry(name, {recursive : true});
        } catch (error) {
            if (!S.missing(error)) throw error;
        }
    };
    S.removeStage = stage => S.removeEntry([ "edi", "projects" ], stage);
    // A stage nobody publishes any more is removed when the places are listed. What it is, is read again inside the
    // same serialization that writing and publishing use: under its Web Lock (no tab writes or publishes it while
    // the lock is free), in one transaction that also revokes a live claim its dead writer left. Without Web Locks
    // only a revoked stage is removed: it can never be published.
    S.sweepStage = async (name, locked) => {
        const removable = await S.transact(store => new Promise(resolve => {
            const named = store.get(name);
            named.onsuccess = () => {
                if (named.result) return resolve(false);
                const read = store.get(S.claimKey(name));
                read.onsuccess = () => {
                    const claim = read.result;
                    if (!claim) return resolve(locked);
                    if (claim.state === "revoked") return resolve(true);
                    if (claim.state === "live" && locked) {
                        claim.state = "revoked";
                        store.put(claim);
                        return resolve(true);
                    }
                    resolve(false);
                };
            };
        }));
        if (removable) await S.removeStage(name);
    };
    S.sweep = async () => {
        let folder;
        try {
            folder = await S.opfs([ "edi", "projects" ], false);
        } catch (error) {
            return;
        }
        const names = [];
        for await (const [name] of folder.entries()) {
            if (name.startsWith("stage-")) names.push(name);
        }
        for (const name of names) {
            if (navigator.locks) {
                await navigator.locks.request("edi-stage:" + name, {ifAvailable : true},
                                              lock => lock ? S.sweepStage(name, true) : undefined);
            } else {
                await S.sweepStage(name, false);
            }
        }
    };
    S.put = record => S.store("readwrite", store => store.put(record));
    S.remove = key => S.store("readwrite", store => store.delete(key));
    // Every tab's writes, drops and an untitled place's publication for one key take turns under its Web Lock, so
    // the files of an old untitled place are never removed while another tab writes them.
    S.placeLock = (key, body) => navigator.locks ? navigator.locks.request("edi-place:" + key, body) : (async () => body())();
    S.publishedElsewhere = () => new Error("this untitled project was already saved under a name in another tab");
    // A record goes back for `key` only while no untitled first save has published that place under a name: a second
    // tab still holding the untitled place never lists it again (ADR-0100). Whether it was put.
    S.putUnlessPublished = (key, make) => S.transact(store => new Promise(resolve => {
        const marker = store.get(S.sourceKey(key));
        marker.onsuccess = () => {
            if (marker.result) return resolve(false);
            const read = store.get(key);
            read.onsuccess = () => {
                store.put(make(read.result));
                resolve(true);
            };
        };
    }));

    S.opfs = async (parts, create) => {
        let folder = await navigator.storage.getDirectory();
        for (const part of parts) {
            folder = await folder.getDirectoryHandle(part, {create : create});
        }
        return folder;
    };
    S.walk = async (folder, prefix, out) => {
        for await (const [name, handle] of folder.entries()) {
            const path = prefix ? prefix + "/" + name : name;
            if (handle.kind === "directory") {
                await S.walk(handle, path, out);
            } else {
                out.push([ path, handle ]);
            }
        }
        return out;
    };
    S.copyIn = async (folder, root, seen) => {
        const files = await S.walk(folder, "", []);
        for (const [path, handle] of files) {
            const file = await handle.getFile();
            const data = new Uint8Array(await file.arrayBuffer());
            if (seen) seen.set(path, await S.digest(data));
            const full = root + "/" + path;
            FS.mkdirTree(full.substring(0, full.lastIndexOf("/")));
            FS.writeFile(full, data);
        }
        return files.map(file => file[0]);
    };
    // Into a `fresh` folder only new files are written: a path that has come there meanwhile is another program's.
    S.writeTo = async (folder, files, fresh) => {
        for (const [path, data] of files) {
            const appeared = () => new Error(path + " appeared in the folder while it was being written");
            const names = path.split("/");
            let at = folder;
            for (const name of names.slice(0, -1)) {
                at = await at.getDirectoryHandle(name, {create : true});
            }
            const name = names[names.length - 1];
            if (fresh && await S.taken(at, name)) throw appeared();
            const file = await at.getFileHandle(name, {create : true});
            const writable = await file.createWritable();
            await writable.write(data);
            if (fresh && (await file.getFile()).size > 0) {
                await writable.abort();
                throw appeared();
            }
            await writable.close();
        }
    };
    // Whether the folder holds a file or a folder of this name.
    S.taken = async (folder, name) => {
        try {
            await folder.getDirectoryHandle(name);
            return true;
        } catch (error) {
            if (S.missing(error)) return false;
            if (error && error.name === "TypeMismatchError") return true;
            throw error;
        }
    };
    // What this tab last read or wrote of each place on the disk (ADR-0052 decision 9): by the place's key, each file's
    // SHA-256 by its path, an archive's under "". A Save changes a file only while it still holds that: an equal size and
    // time do not say so.
    S.seen = new Map();
    S.digest = async data => new Uint8Array(await crypto.subtle.digest("SHA-256", data)).join();
    S.digestOf = async file => S.digest(await file.arrayBuffer());
    S.fileAt = async (folder, path) => {
        const names = path.split("/");
        try {
            let at = folder;
            for (const name of names.slice(0, -1)) at = await at.getDirectoryHandle(name);
            return await (await at.getFileHandle(names[names.length - 1])).getFile();
        } catch (error) {
            if (S.missing(error)) return null;
            throw error;
        }
    };
    S.stale = (name, paths, begun) => S.error(name + " has changed on the disk, so use Save project as to keep your version.",
        "It changed since it was opened or saved here" + (paths.length ? " (" + paths.slice(0, 3).join(", ") + (paths.length > 3 ? " and " + (paths.length - 3) + " more" : "") + ")" : "") +
        ". The version on the disk was kept" + (begun ? ", but some other files were already saved." : " and nothing was saved.") +
        " Save project as keeps your version under another name; or open the project again to continue from the one on the disk.");
    // Says of a path whether the project these files are surely never reads it, as notes beside it: it is no `.edi`, lies
    // outside the project's own folders and its scan folder, and no project text names it. What a stored copy leaves out
    // (a hidden file, a build folder) is read only from the scan folder or where a project text gives its whole path:
    // the project's folders hold such files unread, and a .git has ones named as common words.
    S.neverRead = files => {
        const plain = text => text.normalize("NFC").toLowerCase();
        const parts = path => path.split("/").filter(part => part && part !== ".");
        const texts = files.filter(([path]) => plain(path).endsWith(".edi") || plain(path).endsWith(".cif"))
                          .map(([, data]) => plain(new TextDecoder().decode(data)));
        const scans = [];
        for (const text of texts) {
            for (const after of text.split("_sequential_fit.data_dir").slice(1)) {
                // The value, quoted or up to the next space.
                const value = after.trim();
                const quote = value[0] === "'" || value[0] === '"' ? value[0] : "";
                let end = quote ? 1 : 0;
                while (end < value.length && (quote ? value[end] !== quote : value[end].trim())) ++end;
                const folder = [];
                for (const part of parts(value.slice(quote ? 1 : 0, end))) {
                    if (part === "..") folder.pop();
                    else folder.push(part);
                }
                scans.push(folder);
            }
        }
        const whole = texts.map(text => text.split("/./").join("/").split("//").join("/"));
        return path => {
            const names = parts(plain(path));
            const name = names[names.length - 1];
            const within = folder => folder.every((part, at) => names[at] === part);
            if (name === ".ds_store") return true;
            // A scan reads the files right in its folder.
            if (scans.some(folder => within(folder) && names.length === folder.length + 1)) return false;
            if (S.policy(22, {path : path})) return !whole.some(text => text.includes(names.join("/")));
            return !name.endsWith(".edi") && !["structures", "experiments", "analysis"].includes(names[0]) && !scans.some(within) && !texts.some(text => text.includes(name));
        };
    };
    // Saves into the project's own folder. Every file is checked before the first is changed and again at its turn: one
    // another tab or program changed, removed or added meanwhile refuses the save, as the next Open would read another project
    // than this one. Only a file the project never reads (S.neverRead) does not: an added one stays, and one that this save
    // would put back as it was read stays as the disk has it. Returns the latter.
    S.saveInto = async (folder, key, files) => {
        const seen = S.seen.get(key) || new Map();
        S.seen.set(key, seen);
        // Unsaved changes kept by an earlier version can name the folder above the project's own.
        if (!seen.has("project.edi"))
            throw S.error("The project was not read from the folder " + folder.name + " itself, so nothing was saved there.", "Use Save project as to keep your version.");
        const written = new Map(files);
        const neverRead = S.neverRead(files);
        const paths = [...written.keys(), ...S.policy(3, {key : key, paths : files.map(file => file[0])})];
        // What is left to do for a file: "write", "remove" or "none"; "stale" when the disk has another version, "kept" when that stays.
        const step = async path => {
            const file = await S.fileAt(folder, path);
            const now = file ? await S.digestOf(file) : undefined;
            if (written.has(path) && now !== undefined && now === await S.digest(written.get(path))) return "none";
            if (!written.has(path) && now === undefined) return "none";
            if (now === seen.get(path)) return written.has(path) ? "write" : "remove";
            const carried = written.has(path) && seen.get(path) === await S.digest(written.get(path));
            return carried && neverRead(path) ? "kept" : "stale";
        };
        const stale = [];
        for (const path of paths) {
            if (await step(path) === "stale") stale.push(path);
        }
        // A file the project reads that a stored copy leaves out is neither written nor removed here, but has to be as read.
        const staged = new Set(paths);
        for (const [path, was] of seen) {
            if (staged.has(path) || neverRead(path)) continue;
            const file = await S.fileAt(folder, path);
            if (!file || await S.digestOf(file) !== was) stale.push(path);
        }
        for (const [path] of await S.walk(folder, "", [])) {
            if (!seen.has(path) && !written.has(path) && !neverRead(path)) stale.push(path);
        }
        if (stale.length) throw S.stale(folder.name, stale, false);
        const kept = [];
        let begun = false;
        try {
            for (const path of paths) {
                const next = await step(path);
                if (next === "kept") {
                    kept.push(path);
                    continue;
                }
                if (next === "stale") throw S.stale(folder.name, [path], begun);
                if (next === "write") await S.writeTo(folder, [[path, written.get(path)]]);
                if (next === "remove") await S.removePath(folder, path);
                begun = begun || next !== "none";
                if (written.has(path)) seen.set(path, await S.digest(written.get(path)));
                else seen.delete(path);
            }
        } finally {
            S.policy(2, {key : key, paths : [...seen.keys()]});
        }
        return kept;
    };
    // The files a .zip holds beside its project's folder, named for a message, by the place's key; "" for none. A save
    // writes the project only, so rewriting that .zip would remove them (ADR-0052).
    S.others = new Map();
    S.othersIn = data => S.policy(23, {data : new Uint8Array(data)});
    S.holdsOthers = (name, others) => S.error(name + " also holds files beside the project, which this would remove: " + others + ".",
        "Use Save project as with another name: this archive then stays as it is.");
    // The browser's save chooser. It empties an existing file that the user picks, so the .zip of the place `key` is read
    // before it when it holds other files, and put back when it was picked. Changes kept by an earlier version do not
    // say what else the .zip holds: it is looked at here, as before a write.
    S.pickSave = async (options, key) => {
        let others = S.others.get(key);
        let from = null;
        if (others !== "") {
            try {
                from = await S.handle(key);
            } catch (error) {
                if (others) throw error;
            }
        }
        if (!from || from.kind !== "file") return showSaveFilePicker(options);
        const asks = (await from.queryPermission({mode : "readwrite"})) !== "granted";
        if (!(await S.permitted(from)))
            throw S.error("The browser was not allowed to read " + from.name + (others ? ", which also holds other files: " + others : ", which may hold other files beside the project") + ". Picked again, it would lose them.",
                          "Allow it when the browser asks, or save the project as a folder.");
        if (asks && navigator.userActivation && !navigator.userActivation.isActive)
            throw S.error("The project was not saved yet: the browser had to ask about " + from.name + " first.", "Use Save project as again.");
        let data = null;
        try {
            data = await (await from.getFile()).arrayBuffer();
        } catch (error) {
            if (!S.missing(error)) throw error;
        }
        if (others === undefined) S.others.set(key, others = data ? S.othersIn(data) : "");
        if (!others) return showSaveFilePicker(options);
        const handle = await showSaveFilePicker(options);
        if (data && await handle.isSameEntry(from)) {
            try {
                const writable = await handle.createWritable();
                await writable.write(data);
                await writable.close();
            } catch (error) {
                throw S.error(handle.name + " is empty now: the browser emptied it when it was picked, and it could not be written back (" + String(error && error.message ? error.message : error) + ").",
                              "It held the project and, beside it: " + others + ".");
            }
            throw S.holdsOthers(handle.name, others);
        }
        return handle;
    };
    // The kept changes of a place on the disk carry what their version was read from, so after a reload a Save still
    // knows what the disk held.
    S.withSeen = (key, record) => {
        if (S.seen.has(key)) {
            record.seen = [...S.seen.get(key)];
            record.inside = S.inside.get(key) || "";
            record.others = S.others.get(key);
        }
        return record;
    };
    // Only an entry proven missing counts as removed; any other refusal fails the write, so the place keeps its
    // known files and the project stays unsaved.
    S.missing = error => error && error.name === "NotFoundError";
    S.removePath = async (folder, path) => {
        const names = path.split("/");
        let at = folder;
        try {
            for (const name of names.slice(0, -1)) {
                at = await at.getDirectoryHandle(name);
            }
            await at.removeEntry(names[names.length - 1]);
        } catch (error) {
            if (!S.missing(error)) {
                throw error;
            }
        }
    };
    S.permitted = async handle => {
        const mode = {mode : "readwrite"};
        return (await handle.queryPermission(mode)) === "granted" || (await handle.requestPermission(mode)) === "granted";
    };
    // A folder failure in the user's terms (ADR-0052): not there yet, as a cloud folder still syncing, or not allowed.
    // A cancelled picker and anything else pass as they came.
    S.folderProblem = (error, name) => {
        const code = error && error.name;
        const folder = name ? "the folder " + name : "the folder";
        if (code === "NotFoundError" || code === "NotReadableError" || code === "InvalidStateError" || code === "InvalidModificationError")
            return S.error("T" + folder.slice(1) + " is not available yet: a cloud folder (OneDrive, for example) may still be syncing.", "Wait until it is available, or choose another folder.");
        if (code === "NotAllowedError" || code === "SecurityError")
            return S.error("The browser was not allowed to write to " + folder + ".", "Allow it when the browser asks, or choose another folder.");
        return error;
    };
    // Saves into places already on the disk take turns across tabs.
    S.diskTurn = body => navigator.locks ? navigator.locks.request("edi-disk-save", body) : body();
    // Every step on a folder of the disk goes through here, so each failure is told the same way.
    S.onFolder = async (name, steps) => {
        try {
            return await steps();
        } catch (error) {
            throw S.folderProblem(error, name);
        }
    };
    S.pickFolder = options => S.onFolder("", () => showDirectoryPicker(Object.assign({id : "edi-project", mode : "readwrite"}, options)));
    S.requirePermission = async folder => {
        if (!(await S.permitted(folder))) throw new DOMException("denied", "NotAllowedError");
    };
    // Project folders still to be made (ADR-0052), by the place's key: the picked folder and the new folder's name.
    S.fresh = new Map();
    // Saves that make a folder take turns across tabs, from the check of its name until its place is recorded. The
    // browser is asked for permission first, so an open question holds up no other tab.
    S.makeFolder = async (key, body) => {
        const {parent} = S.fresh.get(key);
        await S.onFolder(parent.name, () => S.requirePermission(parent));
        return navigator.locks.request("edi-new-folder", body);
    };
    // Makes the new folder of `key` and writes it whole, in the turn of S.makeFolder. A name already taken is refused.
    // A save that fails later leaves the folder as it is and `left` says so: the browser cannot tell whose files are in
    // it, and they may be the only copy of the work.
    S.writeFresh = async (key, files) => {
        const {parent, name} = S.fresh.get(key);
        S.fresh.delete(key);
        const refuse = () => { throw S.error(name + " already exists in " + parent.name + ": choose another name or folder.", "Nothing was saved."); };
        if (await S.onFolder(parent.name, () => S.taken(parent, name))) refuse();
        const folder = await S.onFolder(parent.name, () => parent.getDirectoryHandle(name, {create : true}));
        const left = (message, details) => {
            const kept = "The folder " + name + " in " + parent.name + " may be incomplete and was left there.";
            const advice = "Check it before you remove it, or save under another name.";
            return message ? {message : message, details : (details ? details + " " : "") + kept + " " + advice} : {message : kept, details : advice};
        };
        const failed = error => {
            const said = left(String(error && error.message ? error.message : error), error && error.details);
            return S.error(said.message, said.details);
        };
        // The browser cannot say whether it made the folder: one that came since the check, as from a cloud, shows by
        // what it holds.
        let found;
        try {
            found = await S.onFolder(name, () => folder.entries().next());
        } catch (error) {
            throw failed(error);
        }
        if (!found.done) refuse();
        try {
            await S.onFolder(name, () => S.writeTo(folder, files, true));
        } catch (error) {
            throw failed(error);
        }
        S.policy(2, {key : key, paths : files.map(file => file[0])});
        const seen = new Map();
        for (const [path, data] of files) seen.set(path, await S.digest(data));
        S.seen.set(key, seen);
        return {folder : folder, left : left, failed : failed};
    };
    S.handle = async key => {
        let handle = S.handles.get(key);
        if (!handle) {
            const record = await S.record(key);
            handle = record && record.handle;
            if (handle) {
                S.handles.set(key, handle);
            }
        }
        if (!handle) {
            throw new Error("the place on the disk is no longer known to this browser");
        }
        return handle;
    };

    // Where the project is in a picked folder, from the paths of its files: "" with project.edi at the top, else the one
    // visible folder that holds it, as WebFiles::projectIn finds it in an uploaded copy.
    S.projectIn = (name, paths) => {
        if (paths.includes("project.edi")) return "";
        const folders = [...new Set(paths.filter(path => path.includes("/") && (path[0] !== "." || (path[1] >= "0" && path[1] <= "9"))).map(path => path.split("/")[0]))];
        const projects = folders.filter(folder => paths.includes(folder + "/project.edi"));
        if (folders.length === 1 && projects.length === 1) return projects[0];
        throw S.error("The folder " + name + " has no project.edi in it.", projects.length
            ? "Choose the project's own folder inside it: " + projects.slice(0, 3).join(", ") + (projects.length > 3 ? " or another" : "") + "."
            : "Choose the folder that holds project.edi.");
    };
    // The project's folder inside the picked one, by the place's key: "" when it is the picked one.
    S.inside = new Map();
    // Reads a picked folder whole, as the project may link data beside its own folder. Only what is in the project's
    // folder is known to the place: a Save writes and removes there and nowhere else.
    S.readFolder = async (key, picked, root) => {
        const top = S.policy(8, {root : root, name : picked.name});
        const read = new Map();
        await S.copyIn(picked, top, read);
        const inside = S.projectIn(picked.name, [...read.keys()]);
        const folder = inside ? await picked.getDirectoryHandle(inside) : picked;
        const seen = new Map();
        for (const [path, digest] of read) {
            if (!inside) seen.set(path, digest);
            else if (path.startsWith(inside + "/")) seen.set(path.slice(inside.length + 1), digest);
        }
        S.handles.set(key, picked);
        S.inside.set(key, inside);
        S.seen.set(key, seen);
        S.policy(2, {key : key, paths : [...seen.keys()]});
        return {name : folder.name, answer : S.policy(18, {key : key, kind : "folder", handle : folder, root : inside ? top : root})};
    };
    // A picked folder becomes the project's place on the disk.
    S.openFolder = async (handle, root) => {
        const key = S.key();
        const {name, answer} = await S.onFolder(handle.name, () => S.readFolder(key, handle, root));
        await S.put(S.policy(12, {key : key, kind : "folder", name : name, handle : handle}));
        return answer;
    };
    // The browser storage writer: a dedicated worker with synchronous access handles, which Firefox and Safari offer
    // where they offer no writable streams. It writes every file of a job, then removes what the folder has besides.
    const writerMain = () => {
        const pendingPlans = new Map();
        const walk = async (folder, prefix, out) => {
            for await (const [name, handle] of folder.entries()) {
                const path = prefix ? prefix + "/" + name : name;
                out.push([ path, handle.kind ]);
                if (handle.kind === "directory") {
                    await walk(handle, path, out);
                }
            }
            return out;
        };
        onmessage = async event => {
            if (event.data.phase === "retention") {
                const done = pendingPlans.get(event.data.id);
                pendingPlans.delete(event.data.id);
                done(event.data);
                return;
            }
            const {id, parts, files} = event.data;
            try {
                let folder = await navigator.storage.getDirectory();
                for (const part of parts) {
                    folder = await folder.getDirectoryHandle(part, {create : true});
                }
                const paths = [];
                for (const [path, data] of files) {
                    paths.push(path);
                    const names = path.split("/");
                    let at = folder;
                    for (const name of names.slice(0, -1)) {
                        at = await at.getDirectoryHandle(name, {create : true});
                    }
                    const file = await at.getFileHandle(names[names.length - 1], {create : true});
                    const access = await file.createSyncAccessHandle();
                    access.truncate(0);
                    access.write(data, {at : 0});
                    access.flush();
                    access.close();
                }
                const entries = await walk(folder, "", []);
                const plan = await new Promise(resolve => {
                    pendingPlans.set(id, resolve);
                    postMessage({id : id, phase : "retention", entries : entries, paths : paths});
                });
                if (plan.error !== undefined) throw new Error(plan.error);
                for (const path of plan.paths) {
                    const names = path.split("/");
                    let at = folder;
                    for (const name of names.slice(0, -1)) {
                        at = await at.getDirectoryHandle(name);
                    }
                    await at.removeEntry(names[names.length - 1], {recursive : true});
                }
                postMessage({id : id, ok : true});
            } catch (error) {
                postMessage({id : id, ok : false, message : String(error && error.message ? error.message : error)});
            }
        };
    };
    S.writer = () => {
        if (!S.worker) {
            const source = "(" + writerMain.toString() + ")();";
            S.worker = new Worker(URL.createObjectURL(new Blob([source], {type : "text/javascript"})));
            S.worker.onmessage = event => {
                if (event.data.phase === "retention") {
                    try {
                        S.worker.postMessage({id : event.data.id, phase : "retention", paths : S.policy(4, event.data)});
                    } catch (error) {
                        S.worker.postMessage({id : event.data.id, phase : "retention", error : String(error && error.message ? error.message : error)});
                    }
                    return;
                }
                const done = S.workerJobs.get(event.data.id);
                S.workerJobs.delete(event.data.id);
                if (done) {
                    done(event.data);
                }
            };
        }
        return S.worker;
    };
    S.writeBrowser = (parts, files) => new Promise((resolve, reject) => {
        const id = S.next++;
        S.workerJobs.set(id, result => result.ok ? resolve() : reject(new Error(result.message)));
        S.writer().postMessage({id : id, parts : parts, files : files});
    });

    // Choosers of the page itself, where the browser has no File System Access: a folder or an archive is uploaded.
    S.upload = (kind, root) => new Promise((resolve, reject) => {
        document.getElementById("edi-open-project")?.remove();
        const input = document.createElement("input");
        input.type = "file";
        input.id = "edi-open-project";
        input.style.display = "none";
        if (kind === "folder") {
            input.webkitdirectory = true;
            input.multiple = true;
        } else {
            input.accept = ".zip,.h5,application/zip,application/x-hdf5";
        }
        input.addEventListener("cancel", () => {
            input.remove();
            reject(new DOMException("cancelled", "AbortError"));
        });
        input.addEventListener("change", async () => {
            const files = Array.from(input.files);
            input.remove();
            try {
                if (files.length === 0) {
                    throw new DOMException("cancelled", "AbortError");
                }
                for (const file of files) {
                    const path = root + "/" + (file.webkitRelativePath || file.name);
                    FS.mkdirTree(path.substring(0, path.lastIndexOf("/")));
                    FS.writeFile(path, new Uint8Array(await file.arrayBuffer()));
                }
                const first = files[0].webkitRelativePath || files[0].name;
                const name = first.split("/")[0];
                resolve({ok : true, kind : "browser", name : name, path : root + "/" + name});
            } catch (error) {
                reject(error);
            }
        });
        document.body.appendChild(input);
        input.click();
    });
    return S.disk ? 1 : 0;
});

// Whether the browser lets the page keep files: a private window may refuse its storage or give it no room (Safari
// answers with UnknownError). One small file is written through the same worker and removed again.
EM_JS(void, edi_storage_probe, (int job), {
    const S = globalThis.ediStorage;
    (async () => {
        await S.writeBrowser([ "edi", "probe" ], [ [ "probe", new Uint8Array([1]) ] ]);
        await (await S.opfs(["edi"], false)).removeEntry("probe", {recursive : true});
        return {ok : true};
    })().then(value => S.answer(job, value), error => S.answer(job, {ok : false, message : String(error)}));
});

EM_JS(void, edi_storage_stage, (int job, const char* path, const char* data, int size), {
    const S = globalThis.ediStorage;
    if (!S.staged.has(job)) {
        S.staged.set(job, []);
    }
    S.staged.get(job).push([ UTF8ToString(path), HEAPU8.slice(data, data + size) ]);
});

// The browser's save chooser for `name`, then the staged bytes written where the user chose; a cancelled chooser
// answers {cancelled}.
EM_JS(void, edi_storage_save_file, (int job, const char* name_utf8), {
    const S = globalThis.ediStorage;
    const name = UTF8ToString(name_utf8);
    const files = S.staged.get(job) || [];
    S.staged.delete(job);
    (async () => {
        const handle = await showSaveFilePicker({suggestedName : name});
        const writable = await handle.createWritable();
        await writable.write(files.length ? files[0][1] : new Uint8Array());
        await writable.close();
        return {ok : true, name : handle.name};
    })().then(value => S.answer(job, value), error => S.fail(job, error));
});

// Whether the user's click is still live (the browser's transient activation); a browser that cannot tell is trusted.
EM_JS(int, edi_storage_user_active, (), {
    const activation = navigator.userActivation;
    return activation === undefined || activation.isActive ? 1 : 0;
});

EM_JS(void, edi_storage_pick_open, (int job, const char* kind_utf8, const char* root_utf8), {
    const S = globalThis.ediStorage;
    const kind = UTF8ToString(kind_utf8);
    const root = UTF8ToString(root_utf8);
    (async () => {
        if (!S.disk) {
            return await S.upload(kind, root);
        }
        if (kind === "folder") {
            return await S.openFolder(await S.pickFolder(), root);
        }
        const [handle] = await showOpenFilePicker(
            {id : "edi-project", types : [ {description : "edi project archive", accept : {"application/zip" : [".zip"], "application/x-hdf5" : [".h5"]}} ]});
        const file = await handle.getFile();
        const path = root + "/" + file.name;
        const data = new Uint8Array(await file.arrayBuffer());
        FS.mkdirTree(root);
        FS.writeFile(path, data);
        // An archive the user does not let the page write is worked on in the browser.
        if (!(await S.permitted(handle))) {
            return {ok : true, kind : "browser", name : file.name, path : path};
        }
        const key = S.key();
        S.handles.set(key, handle);
        S.seen.set(key, new Map([[ "", await S.digest(data) ]]));
        S.others.set(key, S.othersIn(data));
        await S.put(S.policy(12, {key : key, kind : "zip", name : file.name, handle : handle}));
        return {ok : true, key : key, kind : "zip", name : file.name, path : path};
    })().then(value => S.answer(job, value), error => S.fail(job, error));
});

// The folder in which a project folder is to be made (ADR-0052), for edi_storage_new_folder.
EM_JS(void, edi_storage_pick_folder, (int job, const char* start_utf8), {
    const S = globalThis.ediStorage;
    const start = S.handles.get(UTF8ToString(start_utf8));
    (async () => {
        const handle = await S.pickFolder({startIn : start || "documents"});
        const key = S.key();
        S.handles.set(key, handle);
        return {ok : true, key : key, kind : "parent", name : handle.name};
    })().then(value => S.answer(job, value), error => S.fail(job, error));
});

EM_JS(void, edi_storage_new_folder, (const char* parent_utf8, const char* name_utf8, const char* key_utf8), {
    const S = globalThis.ediStorage;
    S.fresh.set(UTF8ToString(key_utf8), {parent : S.handles.get(UTF8ToString(parent_utf8)), name : UTF8ToString(name_utf8)});
});

EM_JS(void, edi_storage_pick_file, (int job, const char* suggested_utf8, const char* start_utf8), {
    const S = globalThis.ediStorage;
    const suggested = UTF8ToString(suggested_utf8);
    const startKey = UTF8ToString(start_utf8);
    const start = S.handles.get(startKey);
    // Where the project is on the disk, else the user's documents; a .zip or a NeXus .h5 is offered under its name.
    const options = {id : "edi-project", startIn : start || "documents", suggestedName : suggested};
    options.types = suggested.toLowerCase().endsWith(".h5") ? [ {description : "NeXus project", accept : {"application/x-hdf5" : [".h5"]}} ]
                                                           : [ {description : "Project archive", accept : {"application/zip" : [".zip"]}} ];
    (async () => {
        const handle = await S.pickSave(options, startKey);
        const key = S.key();
        S.handles.set(key, handle);
        // The browser asked about replacing the file as it is now.
        const file = await handle.getFile();
        S.seen.set(key, new Map([[ "", await S.digestOf(file) ]]));
        return {ok : true, key : key, kind : "zip", name : handle.name};
    })().then(value => S.answer(job, value), error => S.fail(job, error));
});

EM_JS(void, edi_storage_write, (int job, const char* key_utf8, const char* kind_utf8, const char* name_utf8, int recovery), {
    const S = globalThis.ediStorage;
    const key = UTF8ToString(key_utf8);
    const kind = UTF8ToString(kind_utf8);
    const name = UTF8ToString(name_utf8);
    const files = S.staged.get(job) || [];
    S.staged.delete(job);
    const write = () => S.placeLock(key, async () => {
        // An untitled place published under a name is gone for good: nothing is written for its old key, and the
        // answer says so.
        if (await S.record(S.sourceKey(key))) throw S.publishedElsewhere();
        let handle = null;
        let made = null;  // the new folder on the disk, when this save makes one
        let keptOnDisk = [];  // files another program changed, which this save left as they are
        const destination = S.policy(15, {kind : kind, recovery : recovery});
        if (destination === "browser") {
            await S.writeBrowser(S.policy(7, {key : key, recovery : recovery}), files);
        } else if (S.fresh.has(key)) {
            made = await S.writeFresh(key, files);
            handle = made.folder;
        } else if (destination === "folder") {
            handle = await S.handle(key);
            await S.onFolder(handle.name, () => S.requirePermission(handle));
            // One folder can be open in several tabs, each under its own key.
            const inside = S.inside.get(key);
            keptOnDisk = await S.onFolder(handle.name, async () => {
                const folder = inside ? await handle.getDirectoryHandle(inside) : handle;
                return S.diskTurn(() => S.saveInto(folder, key, files));
            });
        } else {
            handle = await S.handle(key);
            if (!(await S.permitted(handle))) {
                throw new Error("the browser was not allowed to write to " + handle.name);
            }
            const data = files.length > 0 ? files[0][1] : new Uint8Array();
            await S.diskTurn(async () => {
                const seen = S.seen.get(key) || new Map();
                let file = null;
                try {
                    file = await handle.getFile();
                } catch (error) {
                    if (!S.missing(error)) throw error;
                }
                // Moved or deleted since, it is not made again.
                if ((file ? await S.digestOf(file) : undefined) !== seen.get("")) throw S.stale(handle.name, [], false);
                // Changes kept by an earlier version do not say what else the file holds.
                if (S.others.get(key) === undefined) S.others.set(key, file ? S.othersIn(await file.arrayBuffer()) : "");
                if (S.others.get(key)) throw S.holdsOthers(handle.name, S.others.get(key));
                const writable = await handle.createWritable();
                await writable.write(data);
                await writable.close();
                S.seen.set(key, seen.set("", await S.digest(data)));
            });
        }
        // The record is read and put in one transaction that sees whether the place was published meanwhile; if it
        // was, the files just written to the browser go too.
        let kept = false;
        try {
            kept = await S.putUnlessPublished(key, record => S.withSeen(key, S.policy(5, {record : record, key : key, kind : kind, name : name, handle : handle, recovery : recovery})));
            if (!kept && made) throw S.publishedElsewhere();
        } catch (error) {
            throw made ? made.failed(error) : error;
        }
        if (made) S.handles.set(key, handle);
        if (!kept && destination === "browser") {
            const parts = S.policy(7, {key : key, recovery : recovery});
            await S.removeEntry([ parts[0], parts[1] ], key);
        }
        if (!kept) throw S.publishedElsewhere();
        if (!keptOnDisk.length) return {ok : true};
        return {ok : true, message : "Saved. Changed on the disk since the project was opened, and left as they are there: " + keptOnDisk.join(", ") + "."};
    });
    S.runs.set(job, () => S.fresh.has(key) ? S.makeFolder(key, write) : write());
});


// An untitled project's first save (ADR-0100). Its files go to a stage of their own (the named place's folder in the
// browser, under the stage key, or the new folder edi_storage_new_folder gave that key), then one transaction checks the claim on the untitled place and, only if it
// is still this operation's and live, records the named place, removes the untitled one and marks the claim
// published. A revoke (edi_storage_revoke) is a transaction on the same record, so whichever commits first decides;
// a lost publish removes its own stage, but leaves a folder on the disk and says so. Every step compares the claim's operation id and stage key.
EM_JS(void, edi_storage_publish_untitled, (int job, const char* untitled_utf8, double op, const char* stage_utf8, const char* name_utf8), {
    const S = globalThis.ediStorage;
    const untitled = UTF8ToString(untitled_utf8);
    const stage = UTF8ToString(stage_utf8);
    const name = UTF8ToString(name_utf8);
    const files = S.staged.get(job) || [];
    S.staged.delete(job);
    const claimKey = S.claimKey(stage);
    const ours = claim => claim && claim.op === op && claim.stage === stage;
    S.runs.set(job, async () => {
        const write = async () => {
            // The claim, taken only once: a revoke that came first left its mark, and a place already published
            // from another stage is not published again.
            let kept = false;  // whether the untitled place had a record when the claim was taken
            const claimed = await S.transact(store => new Promise(resolve => {
                const read = store.get(claimKey);
                read.onsuccess = () => {
                    if (read.result) return resolve(false);
                    const source = store.get(S.sourceKey(untitled));
                    source.onsuccess = () => {
                        const place = store.get(untitled);
                        place.onsuccess = () => {
                            // The untitled place itself: none for new work never kept, else unsaved work. A saved
                            // place is never published over.
                            kept = !!place.result;
                            if (source.result || (place.result && place.result.saved)) {
                                store.put({key : claimKey, untitled : untitled, op : op, stage : stage, state : "revoked"});
                                return resolve(false);
                            }
                            store.put({key : claimKey, untitled : untitled, op : op, stage : stage, state : "live"});
                            resolve(true);
                        };
                    };
                };
            }));
            if (!claimed) return {ok : true, outcome : "lost"};
            let made = null;  // the new folder on the disk, when it goes there
            try {
                if (S.fresh.has(stage)) {
                    // Asked before anything shows in the user's folder, and again when publishing.
                    const verdict = S.policy(21, {job : job});
                    if (verdict.outcome !== "go") {
                        await S.revokeClaim(untitled, op, stage);
                        return {ok : true, outcome : verdict.outcome, message : verdict.message};
                    }
                    made = await S.writeFresh(stage, files);
                } else {
                    await S.writeBrowser(S.policy(7, {key : stage, recovery : 0}), files);
                }
            } catch (error) {
                await S.revokeClaim(untitled, op, stage).catch(() => undefined);
                await S.removeStage(stage).catch(() => undefined);
                throw error;
            }
            // The commit and the removal of the untitled place's files hold the place's lock, which every tab's write
            // and drop for that key also holds: a write either lands before the commit (and goes with the place) or
            // finds the place published and writes nothing.
            return S.placeLock(untitled, async () => {
                const outcome = await S.transact(store => new Promise(resolve => {
                    const read = store.get(claimKey);
                    read.onsuccess = () => {
                        const claim = read.result;
                        if (!ours(claim) || claim.state !== "live") return resolve({outcome : "lost"});
                        const source = store.get(S.sourceKey(untitled));
                        const place = store.get(untitled);
                        place.onsuccess = () => {
                            // The app's own word, in this transaction: is the operation still open, and is the snapshot
                            // written still the project's? Refused, nothing is published and the untitled place stays.
                            // Nor is a place saved since the claim; one another tab discarded since is refused, so the
                            // user hears of it and may save again.
                            const taken = source.result || (place.result && place.result.saved);
                            const discarded = kept && !place.result;
                            const verdict = taken ? {outcome : "lost"} : discarded ? {outcome : "rejected",
                                message : "The unsaved project was discarded in another tab: nothing was saved."}
                                : S.policy(21, {job : job});
                            if (verdict.outcome !== "go") {
                                claim.state = "revoked";
                                store.put(claim);
                                return resolve(verdict);
                            }
                            store.put(S.policy(5, {key : stage, kind : made ? "folder" : "browser", name : name, handle : made && made.folder, recovery : 0}));
                            store.delete(untitled);
                            store.put({key : S.sourceKey(untitled), untitled : untitled, op : op, stage : stage, state : "published"});
                            claim.state = "published";
                            store.put(claim);
                            resolve({outcome : "published"});
                        };
                    };
                }));
                // What the transaction committed is the answer; removing files after it cannot change that.
                // Anything left is removed by a later sweep (a stage) or stays as an unlisted recovery folder.
                try {
                    if (outcome.outcome === "published") {
                        if (made) S.handles.set(stage, made.folder);
                        for (const part of [ "recovery", "projects" ]) await S.removeEntry([ "edi", part ], untitled);
                    } else if (!made) {
                        await S.removeStage(stage);
                    }
                } catch (error) {
                    console.warn("edi: cleanup after the first save failed", error);
                }
                const message = outcome.message || "";
                return Object.assign({ok : true, outcome : outcome.outcome}, made && outcome.outcome !== "published" ? made.left(message) : {message : message});
            }).catch(error => { throw made ? made.failed(error) : error; });
        };
        const run = () => S.fresh.has(stage) ? S.makeFolder(stage, write) : write();
        return navigator.locks ? navigator.locks.request("edi-stage:" + stage, run) : run();
    });
});

// Revokes this operation's claim at once, outside the place's queue, so it races the publish; with no claim yet it
// leaves the revoked mark the claim step respects. Only this stage's claim is ever touched.
EM_JS(void, edi_storage_revoke, (int job, const char* untitled_utf8, double op, const char* stage_utf8), {
    const S = globalThis.ediStorage;
    S.revokeClaim(UTF8ToString(untitled_utf8), op, UTF8ToString(stage_utf8))
        .then(() => S.answer(job, {ok : true}), error => S.fail(job, error));
});


EM_JS(void, edi_storage_load, (int job, const char* key_utf8, int recovery, const char* root_utf8), {
    const S = globalThis.ediStorage;
    const key = UTF8ToString(key_utf8);
    const root = UTF8ToString(root_utf8);
    (async () => {
        const record = await S.record(key);
        if (S.policy(6, {record : record, recovery : recovery})) {
            const folder = await S.opfs(S.policy(7, {key : key, recovery : recovery}), false);
            await S.copyIn(folder, S.policy(8, {root : root, name : record.name}));
            if (record.kind !== "browser") {
                // What the disk held, files removed since included, so the next Save removes them there.
                S.seen.set(key, new Map(record.seen || []));
                S.inside.set(key, record.inside || "");
                S.others.set(key, record.others);
                S.policy(2, {key : key, paths : [...S.seen.get(key).keys()]});
            }
            return S.policy(17, {key : key, record : record, root : root});
        }
        const handle = await S.handle(key);
        if (!(await S.permitted(handle))) {
            throw new Error("the browser was not allowed to open " + handle.name);
        }
        if (S.policy(16, {record : record})) {
            return (await S.onFolder(handle.name, () => S.readFolder(key, handle, root))).answer;
        }
        const file = await handle.getFile();
        const data = new Uint8Array(await file.arrayBuffer());
        FS.mkdirTree(root);
        FS.writeFile(S.policy(8, {root : root, name : file.name}), data);
        S.seen.set(key, new Map([[ "", await S.digest(data) ]]));
        S.others.set(key, S.othersIn(data));
        return S.policy(18, {key : key, kind : "zip", handle : file, root : root});
    })().then(value => S.answer(job, value), error => S.fail(job, error));
});


EM_JS(void, edi_storage_list, (int job), {
    const S = globalThis.ediStorage;
    S.store("readonly", store => store.getAll())
        .then(async records => {
            // A claim is the untitled place's first save in progress, not a place (ADR-0100).
            await S.sweep().catch(() => undefined);
            const places = records.filter(record => !String(record.key).startsWith("claim:"));
            return {ok : true, places : places.map(record => S.policy(11, {record : record}))};
        })
        .then(value => S.answer(job, value), error => S.fail(job, error));
});


EM_JS(void, edi_storage_drop, (int job, const char* key_utf8, int whole), {
    const S = globalThis.ediStorage;
    const key = UTF8ToString(key_utf8);
    S.runs.set(job, () => S.placeLock(key, async () => {
        const record = await S.record(key);
        const removed = [];
        for (const part of S.policy(10, {whole : whole})) {
            try {
                await (await S.opfs([ "edi", part ], false)).removeEntry(key, {recursive : true});
            } catch (error) {
                if (!S.missing(error)) {
                    // Keep the original removal refusal; a proven earlier removal can still update its metadata.
                    try {
                        if (S.policy(20, {record : record, removed : removed})) await S.putUnlessPublished(key, () => record);
                    } finally {
                        throw error;
                    }
                }
            }
            removed.push(part);
        }
        const disposition = S.policy(9, {record : record, whole : whole});
        if (disposition === "remove") {
            await S.remove(key);
        } else if (disposition === "put") {
            await S.putUnlessPublished(key, () => record);
        }
        S.handles.delete(key);
        return {ok : true};
    }));
});


// One browser-realm primitive operation; native WebStorage selects every operand and policy step.
EM_JS(emscripten::EM_VAL, edi_storage_add, (emscripten::EM_VAL left, emscripten::EM_VAL right), {
    return Emval.toHandle(Emval.toValue(left) + Emval.toValue(right));
});

// Browser promise turns are scheduling/I/O adapters; WebStorage alone selects the next job for each place.
EM_JS(void, edi_storage_resume, (int job), {
    const S = globalThis.ediStorage;
    const run = S.runs.get(job);
    S.runs.delete(job);
    const next = Promise.resolve().then(run);
    // Queue liveness is independent of answer delivery, matching the original caught tail's microtask order.
    next.then(() => Module._edi_storage_serial_finished(job), () => Module._edi_storage_serial_finished(job));
    // A write asks the user nothing, so an AbortError is the browser's own, as of a record it could not keep: a
    // failed save, not a cancelled one.
    next.then(value => S.answer(job, value),
              error => S.fail(job, error && error.name === "AbortError" ? new Error(error.message) : error));
});

extern "C" EMSCRIPTEN_KEEPALIVE emscripten::EM_VAL edi_storage_policy(int operation, emscripten::EM_VAL input) {
    const auto value = emscripten::val::take_ownership(input);
    return edi_app::WebStorage::policy(operation, value).release_ownership();
}
extern "C" EMSCRIPTEN_KEEPALIVE void edi_storage_serial_finished(int job) { edi_app::WebStorage::serialFinished(job); }

extern "C" EMSCRIPTEN_KEEPALIVE void edi_storage_answered(int job, char* json) {
    const QString text = QString::fromUtf8(json);
    std::free(json);
    edi_app::WebStorage::answered(job, text);
}
#endif

namespace edi_app {

namespace {
QPointer<WebStorage>& the_instance() {
    static QPointer<WebStorage> instance;
    return instance;
}

QJsonObject object_of(const QString& json) { return QJsonDocument::fromJson(json.toUtf8()).object(); }

WebStorageAnswer answer_of(const QString& json) {
    const QJsonObject object = object_of(json);
    WebStorageAnswer answer;
    answer.ok = object.value(QStringLiteral("ok")).toBool();
    answer.cancelled = object.value(QStringLiteral("cancelled")).toBool();
    answer.message = object.value(QStringLiteral("message")).toString();
    answer.details = object.value(QStringLiteral("details")).toString();
    answer.key = object.value(QStringLiteral("key")).toString();
    answer.kind = object.value(QStringLiteral("kind")).toString();
    answer.name = object.value(QStringLiteral("name")).toString();
    answer.path = object.value(QStringLiteral("path")).toString();
    answer.outcome = object.value(QStringLiteral("outcome")).toString();
    return answer;
}

// A refusal as the script would have sent it, for a job that fails before reaching the script.
[[maybe_unused]] QString refusal(const QString& message) {
    const QJsonObject object{{QStringLiteral("ok"), false}, {QStringLiteral("message"), message}};
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

[[maybe_unused]] WebStorageAnswer refused(const QString& message) {
    WebStorageAnswer answer;
    answer.message = message;
    return answer;
}
}  // namespace

// ---- WebPlaceListModel --------------------------------------------------------------------------

int WebPlaceListModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(places_.size());
}

QVariant WebPlaceListModel::data(const QModelIndex& index, int role) const {
    const Place* place = index.isValid() ? at(index.row()) : nullptr;
    if (place == nullptr) {
        return {};
    }
    switch (role) {
        case KeyRole: return place->key;
        case KindRole: return place->kind;
        case NameRole: return place->name;
        case SavedRole: return place->saved;
        case RecoveryRole: return place->recovery;
        default: return {};
    }
}

QHash<int, QByteArray> WebPlaceListModel::roleNames() const {
    return {{KeyRole, "key"}, {KindRole, "kind"}, {NameRole, "name"}, {SavedRole, "saved"}, {RecoveryRole, "recovery"}};
}

const WebPlaceListModel::Place* WebPlaceListModel::at(int row) const {
    return row >= 0 && row < places_.size() ? &places_[row] : nullptr;
}

QString WebPlaceListModel::key(int row) const { return at(row) != nullptr ? at(row)->key : QString(); }
QString WebPlaceListModel::kind(int row) const { return at(row) != nullptr ? at(row)->kind : QString(); }
QString WebPlaceListModel::name(int row) const { return at(row) != nullptr ? at(row)->name : QString(); }
bool WebPlaceListModel::saved(int row) const { return at(row) != nullptr && at(row)->saved; }
bool WebPlaceListModel::recovery(int row) const { return at(row) != nullptr && at(row)->recovery; }

void WebPlaceListModel::setPlaces(QList<Place> places) {
    const bool counted = places.size() != places_.size();
    beginResetModel();
    places_ = std::move(places);
    endResetModel();
    if (counted) {
        emit countChanged();
    }
}

// ---- WebStorage ---------------------------------------------------------------------------------

#if defined(Q_OS_WASM)
namespace {
using emscripten::val;
QString storage_text(const val& value) { return QString::fromStdU16String(value.as<std::u16string>()); }
val storage_add(const val& left, const val& right) { return val::take_ownership(edi_storage_add(left.as_handle(), right.as_handle())); }
val storage_string(const QString& value) { return val(value.toStdU16String()); }
QStringList storage_paths(const val& values) {
    QStringList paths;
    for (const val& value : values) { const auto path = storage_text(value); if (!paths.contains(path)) paths.append(path); }
    return paths;
}
val storage_array(const QStringList& paths) {
    val out = val::array(); unsigned index = 0; for (const QString& path : paths) out.set(index++, storage_string(path)); return out;
}
val storage_path(const val& root, const val& name) { const auto prefix = storage_add(root, val("/")); return storage_add(prefix, name); }
val storage_result(const val& args, bool handle) {
    val out = val::object(); out.set("ok", true); out.set("key", args["key"]);
    out.set("kind", handle ? args["kind"] : args["record"]["kind"]);
    out.set("name", handle ? args["handle"]["name"] : args["record"]["name"]);
    out.set("path", storage_path(args["root"], handle ? args["handle"]["name"] : args["record"]["name"])); return out;
}
} // namespace

emscripten::val WebStorage::policy(int operation, const emscripten::val& args) {
    using emscripten::val;
    if (operation == 0) {
        const auto stamp = val::global("Date").call<val>("now").call<val>("toString", 36);
        const auto prefix = storage_add(stamp, val("-"));
        const auto suffix = val::global("Math").call<val>("random").call<val>("toString", 36).call<val>("slice", 2, 10);
        return storage_add(prefix, suffix);
    }
    if (operation == 2) { instance()->loaded_files_.insert(storage_text(args["key"]), storage_paths(args["paths"])); return val::undefined(); }
    if (operation == 3) {
        const auto written = storage_paths(args["paths"]); QStringList obsolete;
        for (const QString& path : instance()->loaded_files_.value(storage_text(args["key"]))) {
            // What a stored copy never holds (a .git, a build folder) is not missing from it: it stays on the disk.
            if (!written.contains(path) && !edi::stored_member_excluded(path.toStdString())) obsolete.append(path);
        }
        return storage_array(obsolete);
    }
    if (operation == 4) {
        const auto kept = storage_paths(args["paths"]); const val entries = args["entries"]; val removed = val::array(); unsigned next = 0;
        std::uint32_t remaining = entries["length"].as<std::uint32_t>();
        while (remaining > 0) {
            const val entry = entries[--remaining]; const QString path = storage_text(entry[0]); bool used = false;
            if (entry[1].strictlyEquals(val("directory"))) { const auto prefix = path + QStringLiteral("/"); used = std::any_of(kept.begin(), kept.end(), [&](const QString& file) { return file.startsWith(prefix); }); }
            else used = kept.contains(path);
            if (!used) removed.set(next++, entry[0]);
        } return removed;
    }
    if (operation == 5) {
        val record = args["record"];
        if (!record) { record = val::object(); record.set("key", args["key"]); record.set("kind", args["kind"]); record.set("name", args["name"]); record.set("saved", false); }
        record.set("kind", args["kind"]); record.set("name", args["name"]);
        if (!(!args["handle"])) record.set("handle", args["handle"]);
        if (!(!args["recovery"])) { record.set("recovery", true); record.set("recoveryTime", val::global("Date").call<val>("now")); }
        else { record.set("saved", true); record.set("time", val::global("Date").call<val>("now")); }
        return record;
    }
    if (operation == 6) {
        const val record = args["record"];
        if (!record) val::global("Error").new_(val("this browser no longer keeps that project")).throw_();
        return val(!(!args["recovery"]) || record["kind"].strictlyEquals(val("browser")));
    }
    if (operation == 7) { val out = val::array(); out.set(0, "edi"); out.set(1, !(!args["recovery"]) ? "recovery" : "projects"); out.set(2, args["key"]); return out; }
    if (operation == 8) return storage_path(args["root"], args["name"]);
    if (operation == 9) {
        val record = args["record"]; if (!record) return val("none");
        if (!(!args["whole"]) || !record["saved"]) return val("remove");
        record.set("recovery", false); return val("put");
    }
    if (operation == 10) { val out = val::array(); out.set(0, "recovery"); if (!(!args["whole"])) out.set(1, "projects"); return out; }
    if (operation == 11) {
        const val record = args["record"]; val place = val::object();
        place.set("key", record["key"]); place.set("kind", record["kind"]); place.set("name", record["name"]); place.set("saved", !(!record["saved"]));
        const val time = record["time"]; place.set("time", !time ? val(0) : time); place.set("recovery", !(!record["recovery"]));
        const val recovery = record["recoveryTime"]; place.set("recoveryTime", !recovery ? val(0) : recovery); return place;
    }
    if (operation == 12) {
        val record = val::object(); record.set("key", args["key"]); record.set("kind", args["kind"]); record.set("name", args["name"]); record.set("handle", args["handle"]); record.set("saved", true); record.set("time", val::global("Date").call<val>("now")); return record;
    }
    if (operation == 15) {
        if (!(!args["recovery"]) || args["kind"].strictlyEquals(val("browser"))) return val("browser");
        return val(args["kind"].strictlyEquals(val("folder")) ? "folder" : "zip");
    }
    if (operation == 16) return val(args["record"]["kind"].strictlyEquals(val("folder")));
    if (operation == 17) return storage_result(args, false);
    if (operation == 18) return storage_result(args, true);
    if (operation == 21) {
        // Whether an untitled first save may publish now (ADR-0100): asked inside its publish transaction.
        const auto check = instance()->checks_.value(args["job"].as<int>());
        const auto verdict = check ? check() : PublishVerdict{QStringLiteral("lost"), {}};
        val out = val::object();
        out.set("outcome", verdict.outcome.toStdString());
        out.set("message", verdict.message.toStdString());
        return out;
    }
    if (operation == 22) return val(edi::stored_member_excluded(storage_text(args["path"]).toStdString()));
    if (operation == 23) {
        const auto zip = emscripten::convertJSArrayToNumberVector<char>(args["data"]);
        return storage_string(QString::fromStdString(edi::files_beside_project_in({zip.data(), zip.size()})));
    }
    if (operation == 20) {
        val record = args["record"];
        if (!record || !record["recovery"]) return val(false);
        for (const val& part : args["removed"]) if (part.strictlyEquals(val("recovery"))) { record.set("recovery", false); return val(true); }
        return val(false);
    }
    return val::undefined();
}

void WebStorage::queueSerial(int job, const QString& key) {
    const auto encoded = key.toUtf8(); const auto transportKey = QString::fromUtf8(encoded.constData());
    auto& queue = serial_jobs_[transportKey]; const bool first = queue.isEmpty(); queue.append(job); if (first) edi_storage_resume(job);
}
void WebStorage::serialFinished(int job) {
    const QPointer<WebStorage> storage = the_instance(); if (storage.isNull()) return;
    for (auto it = storage->serial_jobs_.begin(); it != storage->serial_jobs_.end(); ++it) {
        if (it->isEmpty() || it->front() != job) continue;
        it->removeFirst(); if (it->isEmpty()) storage->serial_jobs_.erase(it); else edi_storage_resume(it->front()); return;
    }
}
#endif

WebStorage::WebStorage(QObject* parent) : QObject(parent), places_(new WebPlaceListModel(this)) {
#if defined(Q_OS_WASM)
    edi_storage_install();
    edi_storage_probe(begin([this](const WebStorageAnswer& answer) {
        if (answer.ok) {
            usable_ = true;
            emit usableChanged();
        }
    }));
#endif
    refresh();
}

void WebStorage::markUnusable() {
    if (usable_) {
        usable_ = false;
        emit usableChanged();
    }
}

WebStorage* WebStorage::instance() {
    if (the_instance().isNull()) {
        the_instance() = new WebStorage(QCoreApplication::instance());
    }
    return the_instance().data();
}

WebStorage* WebStorage::create(QQmlEngine*, QJSEngine*) {
    WebStorage* storage = instance();
    QQmlEngine::setObjectOwnership(storage, QQmlEngine::CppOwnership);
    return storage;
}

bool WebStorage::diskAccess() {
#if defined(Q_OS_WASM)
    return edi_storage_install() != 0;
#else
    return false;
#endif
}

int WebStorage::begin(Reply reply) {
    jobs_.insert(++last_, std::move(reply));
    return last_;
}

int WebStorage::begin(Answer answer) {
    return begin(Reply([answer = std::move(answer)](const QString& json) { answer(answer_of(json)); }));
}

void WebStorage::finish(int job, const QString& json) {
    checks_.remove(job);
    const Reply done = jobs_.take(job);
    if (done) {
        done(json);
    }
}

void WebStorage::answered(int job, const QString& json) {
    const QPointer<WebStorage> storage = the_instance();
    if (storage.isNull()) {
        return;
    }
    // Answered on the app's own turn, never inside the browser's promise.
    QMetaObject::invokeMethod(
        storage.data(), [storage, job, json] {
            if (!storage.isNull()) {
                storage->finish(job, json);
            }
        },
        Qt::QueuedConnection);
}

void WebStorage::refresh() {
#if defined(Q_OS_WASM)
    const int job = begin(Reply([this](const QString& json) {
        const QJsonObject answer = object_of(json);
        if (!answer.value(QStringLiteral("ok")).toBool()) {
            return;
        }
        QList<QJsonObject> records;
        for (const QJsonValue& record : answer.value(QStringLiteral("places")).toArray()) {
            records.append(record.toObject());
        }
        const auto latest = [](const QJsonObject& place) {
            return std::max(place.value(QStringLiteral("time")).toDouble(), place.value(QStringLiteral("recoveryTime")).toDouble());
        };
        std::sort(records.begin(), records.end(), [&latest](const QJsonObject& a, const QJsonObject& b) { return latest(a) > latest(b); });
        QList<WebPlaceListModel::Place> places;
        for (const QJsonObject& place : records) {
            places.append({place.value(QStringLiteral("key")).toString(), place.value(QStringLiteral("kind")).toString(),
                           place.value(QStringLiteral("name")).toString(), place.value(QStringLiteral("saved")).toBool(),
                           place.value(QStringLiteral("recovery")).toBool()});
        }
        places_->setPlaces(std::move(places));
        emit placesChanged();
    }));
    edi_storage_list(job);
#endif
}

bool WebStorage::activated() const {
#if defined(Q_OS_WASM)
    return edi_storage_user_active() != 0;
#else
    return !activation_ || activation_();
#endif
}

void WebStorage::onClick(const QString& what, std::function<void()> act, std::function<void()> declined,
                         std::function<bool()> wanted) {
    if (wanted && !wanted()) return;
    if (waiting_clicks_.empty() && activated()) return act();
    waiting_clicks_.push_back({what, std::move(act), std::move(declined), std::move(wanted)});
    if (waiting_clicks_.size() == 1) emit clickNeeded(what);
}

void WebStorage::askNext() {
    while (!waiting_clicks_.empty() && waiting_clicks_.front().wanted && !waiting_clicks_.front().wanted())
        waiting_clicks_.pop_front();
    if (!waiting_clicks_.empty()) emit clickNeeded(waiting_clicks_.front().what);
}

void WebStorage::clicked() {
    if (waiting_clicks_.empty()) return;
    const WaitingClick waiting = std::move(waiting_clicks_.front());
    waiting_clicks_.pop_front();
    const QPointer<WebStorage> self(this);
    if (!waiting.wanted || waiting.wanted()) waiting.act();
    if (self) askNext();
}

void WebStorage::declineClick() {
    if (waiting_clicks_.empty()) return;
    const WaitingClick waiting = std::move(waiting_clicks_.front());
    waiting_clicks_.pop_front();
    const QPointer<WebStorage> self(this);
    if (waiting.declined) waiting.declined();
    if (self) askNext();
}

static WebStorageAnswer cancelledAnswer() {
    WebStorageAnswer answer;
    answer.cancelled = true;
    return answer;
}

// NOLINTNEXTLINE(performance-unnecessary-value-param): the browser build moves `answer` into its job.
void WebStorage::pickOpen(const QString& kind, const QString& root, Answer answer) {
    const auto held = std::make_shared<Answer>(std::move(answer));
    onClick(tr("Choose the project to open"), [this, kind, root, held] {
#if defined(Q_OS_WASM)
        edi_storage_pick_open(begin(std::move(*held)), kind.toUtf8().constData(), root.toUtf8().constData());
#else
        if (opener_) return opener_(root, std::move(*held));
        (*held)(refused(QStringLiteral("opening through the browser is the browser build's")));
#endif
    }, [held] { (*held)(cancelledAnswer()); });
}

// NOLINTNEXTLINE(performance-unnecessary-value-param): the browser build moves `answer` into its job.
void WebStorage::pickFolder(const QString& startKey, Answer answer) {
    const auto held = std::make_shared<Answer>(std::move(answer));
    onClick(tr("Choose the folder to save in"), [this, startKey, held] {
#if defined(Q_OS_WASM)
        edi_storage_pick_folder(begin(std::move(*held)), startKey.toUtf8().constData());
#else
        Q_UNUSED(startKey);
        if (picker_) return picker_(std::move(*held));
        (*held)(refused(QStringLiteral("choosing a folder through the browser is the browser build's")));
#endif
    }, [held] { (*held)(cancelledAnswer()); });
}

void WebStorage::newFolderIn(const QString& parentKey, const QString& name, const QString& key) {
#if defined(Q_OS_WASM)
    edi_storage_new_folder(parentKey.toUtf8().constData(), name.toUtf8().constData(), key.toUtf8().constData());
#else
    Q_UNUSED(parentKey);
    Q_UNUSED(name);
    Q_UNUSED(key);
#endif
}

// NOLINTNEXTLINE(performance-unnecessary-value-param): the browser build moves `answer` into its job.
void WebStorage::pickFile(const QString& suggested, const QString& startKey, Answer answer) {
    const auto held = std::make_shared<Answer>(std::move(answer));
    onClick(tr("Choose where to save %1").arg(suggested), [this, suggested, startKey, held] {
#if defined(Q_OS_WASM)
        edi_storage_pick_file(begin(std::move(*held)), suggested.toUtf8().constData(), startKey.toUtf8().constData());
#else
        Q_UNUSED(suggested);
        Q_UNUSED(startKey);
        if (picker_) return picker_(std::move(*held));
        (*held)(refused(QStringLiteral("saving through the browser is the browser build's")));
#endif
    }, [held] { (*held)(cancelledAnswer()); });
}

void WebStorage::saveFile(const QByteArray& data, const QString& name, std::function<void(bool)> handed,
                          std::function<bool()> wanted) {
    const auto told = std::make_shared<std::function<void(bool)>>(std::move(handed));
    const auto tell = [told](bool given) {
        if (*told) std::exchange(*told, {})(given);
    };
    onClick(
        tr("Save %1").arg(name),
        [this, data, name, tell] {
            const Answer answered = [tell](const WebStorageAnswer& answer) { tell(answer.ok); };
#if defined(Q_OS_WASM)
            if (diskAccess()) {
                const int job = begin(answered);
                edi_storage_stage(job, "", data.constData(), static_cast<int>(data.size()));
                edi_storage_save_file(job, name.toUtf8().constData());
                return;
            }
            // No chooser the page can hear (the browser downloads the file, or asks in a dialog of its own): handed.
            QWasmLocalFileAccess::saveFile(data, name.toStdString());
            tell(true);
#else
            if (saver_) return saver_(data, name, answered);
            tell(false);
#endif
        },
        [tell] { tell(false); }, std::move(wanted));
}

// The browser build moves `answer` into its job.
void WebStorage::write(const QString& key, const QString& kind, const QString& name, const QString& folder,
                       bool recovery, Answer answer) {  // NOLINT(performance-unnecessary-value-param)
#if defined(Q_OS_WASM)
    const int job = begin(Reply([this, answer = std::move(answer)](const QString& json) {
        refresh();
        answer(answer_of(json));
    }));
    if (kind == QStringLiteral("zip") && !recovery) {
        try {
            const QByteArray bytes = WebFiles::packAs(folder, name);
            edi_storage_stage(job, "", bytes.constData(), static_cast<int>(bytes.size()));
        } catch (const std::exception& error) {
            finish(job, refusal(QString::fromUtf8(error.what())));
            return;
        }
    } else {
        // The members a stored copy holds, by the same rule as a .zip, so the save planned and checked exactly
        // what is stored here (edi ADR-0052, ADR-0069); each is read whole, so none may pass the web app's bound.
        try {
            WebFiles::requireMembersBounded(folder);
        } catch (const std::exception& error) {
            finish(job, refusal(QString::fromUtf8(error.what())));
            return;
        }
        const QDir root(folder);
        QDirIterator files(folder, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            const QString path = files.next();
            if (edi::stored_member_excluded(root.relativeFilePath(path).toStdString())) continue;
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) {
                finish(job, refusal(QStringLiteral("cannot read %1").arg(root.relativeFilePath(path))));
                return;
            }
            const QByteArray data = file.readAll();
            edi_storage_stage(job, root.relativeFilePath(path).toUtf8().constData(), data.constData(),
                              static_cast<int>(data.size()));
        }
    }
    edi_storage_write(job, key.toUtf8().constData(), kind.toUtf8().constData(), name.toUtf8().constData(),
                      recovery ? 1 : 0);
    queueSerial(job, key);
#else
    Q_UNUSED(key);
    Q_UNUSED(kind);
    Q_UNUSED(name);
    Q_UNUSED(folder);
    Q_UNUSED(recovery);
    if (writer_) return writer_(folder, std::move(answer));
    answer(refused(QStringLiteral("the browser's storage is the browser build's")));
#endif
}

// NOLINTNEXTLINE(performance-unnecessary-value-param): the browser build moves `answer` into its job.
void WebStorage::load(const QString& key, bool recovery, const QString& root, Answer answer) {
#if defined(Q_OS_WASM)
    edi_storage_load(begin(std::move(answer)), key.toUtf8().constData(), recovery ? 1 : 0, root.toUtf8().constData());
#else
    Q_UNUSED(key);
    Q_UNUSED(recovery);
    Q_UNUSED(root);
    answer(refused(QStringLiteral("the browser's storage is the browser build's")));
#endif
}

void WebStorage::publishUntitled(const QString& untitledKey, quint64 op, const QString& stage, const QString& name,
                                 const QString& folder, PublishCheck check,  // NOLINT(performance-unnecessary-value-param)
                                 Answer answer) {  // NOLINT(performance-unnecessary-value-param)
#if defined(Q_OS_WASM)
    const int job = begin(Reply([this, answer = std::move(answer)](const QString& json) {
        refresh();
        answer(answer_of(json));
    }));
    checks_.insert(job, std::move(check));
    // Staged whole like a stored copy, so held to the same bound, each member and all together.
    try {
        WebFiles::requireMembersBounded(folder);
    } catch (const std::exception& error) {
        finish(job, refusal(QString::fromUtf8(error.what())));
        return;
    }
    const QDir root(folder);
    QDirIterator files(folder, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const QString path = files.next();
        if (edi::stored_member_excluded(root.relativeFilePath(path).toStdString())) continue;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            finish(job, refusal(QStringLiteral("cannot read %1").arg(root.relativeFilePath(path))));
            return;
        }
        const QByteArray data = file.readAll();
        edi_storage_stage(job, root.relativeFilePath(path).toUtf8().constData(), data.constData(),
                          static_cast<int>(data.size()));
    }
    edi_storage_publish_untitled(job, untitledKey.toUtf8().constData(), static_cast<double>(op),
                                 stage.toUtf8().constData(), name.toUtf8().constData());
    queueSerial(job, untitledKey);
#else
    Q_UNUSED(untitledKey);
    Q_UNUSED(op);
    Q_UNUSED(stage);
    Q_UNUSED(name);
    Q_UNUSED(folder);
    Q_UNUSED(check);
    answer(refused(QStringLiteral("the browser's storage is the browser build's")));
#endif
}

void WebStorage::revoke(const QString& untitledKey, quint64 op, const QString& stage) {
#if defined(Q_OS_WASM)
    edi_storage_revoke(begin(Reply([](const QString&) {})), untitledKey.toUtf8().constData(), static_cast<double>(op),
                       stage.toUtf8().constData());
#else
    Q_UNUSED(untitledKey);
    Q_UNUSED(op);
    Q_UNUSED(stage);
#endif
}

void WebStorage::dropRecovery(const QString& key) {
#if defined(Q_OS_WASM)
    const int job = begin(Reply([this](const QString&) { refresh(); }));
    edi_storage_drop(job, key.toUtf8().constData(), 0);
    queueSerial(job, key);
#else
    Q_UNUSED(key);
#endif
}

void WebStorage::forget(const QString& key) {
#if defined(Q_OS_WASM)
    const int job = begin(Reply([this](const QString&) { refresh(); }));
    edi_storage_drop(job, key.toUtf8().constData(), 1);
    queueSerial(job, key);
#else
    Q_UNUSED(key);
#endif
}

}  // namespace edi_app
