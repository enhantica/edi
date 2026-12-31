// SPDX-License-Identifier: BSD-3-Clause
#include "web_data_cache.hpp"

#if defined(__EMSCRIPTEN__)
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdlib>
#include <map>
#include <utility>

#include <emscripten.h>

#include "edi/online_link.hpp"
#include "online_fetch.hpp"

// The design is in edi ADR-0130 ("The browser's persistent cache"). In short: an entry is visible only through its
// IndexedDB record, written in one transaction that is the commit; its files are staged in a folder named after the
// writer's tab lock, so a sweep removes a stage only once its writer is gone; every change that eviction can see runs
// under the exclusive "edi-cache" lock, a restore under the shared one; a page acts only in the epoch in which it holds
// its tab lock and has written its holds, and a restore reserves the exact size of the record it reads, before it
// reads any of it.

EM_JS_DEPS(edi_web_data_cache, "$FS,$stringToNewUTF8,$UTF8ToString");

// clang-format off
EM_JS(void, edi_data_cache_run, (int job, const char* op_utf8, const char* args_utf8), {
    const op = UTF8ToString(op_utf8);
    const args = JSON.parse(UTF8ToString(args_utf8));
    if (!globalThis.ediDataCache) {
        const C = {tab : "", lock : "", epoch : 0, owning : -1, waiters : [], reserved : 0, restored : new Map(),
                   pending : new Map(), held : [], heldVersion : 0, older : [], leftovers : new Set(), holding : Promise.resolve(), root : ""};
        globalThis.ediDataCache = C;
        C.enabled = !!(globalThis.navigator && navigator.locks && navigator.locks.request && navigator.storage &&
                       navigator.storage.getDirectory && globalThis.indexedDB && globalThis.crypto &&
                       crypto.subtle);
        C.tab = (crypto.randomUUID ? crypto.randomUUID() : String(Math.random()).slice(2)).replace(/-/g, "");
        C.limit = 5e9;
        C.chunk = 1 << 20;
        C.mine = epoch => C.enabled && C.owning === epoch && C.epoch === epoch;
        // Waiting for ownership ends either way: owning, or this page has fallen back to its memory cache, and then
        // every waiting call answers so (nothing that waits on it hangs).
        C.own = () => {
            if (!C.enabled) return Promise.reject(new Error("session only"));
            if (C.owning === C.epoch) return Promise.resolve(C.epoch);
            return new Promise((resolve, reject) => C.waiters.push({resolve : resolve, reject : reject}));
        };
        C.fail = () => {
            C.enabled = false;
            // Its holds stop counting for other tabs.
            if (C.release) C.release();
            for (const release of C.older.splice(0)) release();
            const waiting = C.waiters;
            C.waiters = [];
            for (const w of waiting) w.reject(new Error("session only"));
        };
        C.request = r => new Promise((resolve, reject) => {
            r.onsuccess = () => resolve(r.result);
            r.onerror = () => reject(r.error);
        });
        C.db = () => C.opened || (C.opened = new Promise((resolve, reject) => {
            const r = indexedDB.open("edi-cache", 2);
            r.onupgradeneeded = () => {
                for (const [name, key] of [ [ "entries", "digest" ], [ "holds", "tab" ], [ "meta", "key" ], [ "garbage", "folder" ] ])
                    if (!r.result.objectStoreNames.contains(name)) r.result.createObjectStore(name, {keyPath : key});
            };
            // An upgrade another tab's open connection blocks is a database this page cannot use now.
            r.onblocked = () => reject(new Error("the cache database is in use by an older page"));
            r.onsuccess = () => {
                r.result.onversionchange = () => {
                    r.result.close();
                    C.opened = null;
                };
                resolve(r.result);
            };
            r.onerror = () => reject(r.error);
        }));
        // One transaction whose body's value is the answer once it has committed; a body that throws aborts it.
        C.tx = (stores, mode, body) => C.db().then(db => new Promise((resolve, reject) => {
            const t = db.transaction(stores, mode);
            let value;
            Promise.resolve().then(() => body(t)).then(v => { value = v; }, error => {
                try { t.abort(); } catch (ignored) {}
                reject(error);
            });
            t.oncomplete = () => resolve(value);
            t.onabort = () => reject(t.error || new Error("the transaction was aborted"));
            t.onerror = () => reject(t.error);
        }));
        C.get = (store, key) => C.tx([ store ], "readonly", t => C.request(t.objectStore(store).get(key)));
        C.generation = t => C.request(t.objectStore("meta").get("generation")).then(g => g ? g.value : 0);
        C.locked = (mode, body) => navigator.locks.request("edi-cache", {mode : mode}, body);
        C.folders = async create => {
            const root = await navigator.storage.getDirectory();
            const cache = await root.getDirectoryHandle("edi-cache", {create : create});
            return cache.getDirectoryHandle("files", {create : create});
        };
        C.removeFolder = async name => {
            try {
                await (await C.folders(true)).removeEntry(name, {recursive : true});
            } catch (error) {
                if (!error || error.name !== "NotFoundError") throw error;
            }
        };
        C.sha = async bytes => Array.from(new Uint8Array(await crypto.subtle.digest("SHA-256", bytes)))
                                    .map(b => b.toString(16).padStart(2, "0")).join("");
        // The memory file system as the pinned WasmFS offers it: mode bits for the kind of a path, and reads and
        // writes a chunk at a time, each checked to have moved every byte.
        C.kind = path => {
            try {
                const mode = FS.stat(path).mode & 0o170000;
                return mode === 0o100000 ? "file" : mode === 0o040000 ? "dir" : "other";
            } catch (error) {
                return null;
            }
        };
        C.size = path => FS.stat(path).size;
        C.names = path => FS.readdir(path).filter(name => name !== "." && name !== "..");
        // A file's bytes, refused before any allocation unless its size is `expected` (when given).
        C.readMemory = (path, expected) => {
            const size = C.size(path);
            if (expected !== undefined && size !== expected) throw new Error(path + " changed");
            const bytes = new Uint8Array(size);
            const stream = FS.open(path, "r");
            try {
                for (let at = 0; at < size;) {
                    const got = FS.read(stream, bytes, at, Math.min(C.chunk, size - at), at);
                    if (got <= 0) throw new Error(path + " ended early");
                    at += got;
                }
            } finally {
                FS.close(stream);
            }
            return bytes;
        };
        C.writeMemory = (path, bytes) => {
            const stream = FS.open(path, "w");
            try {
                for (let at = 0; at < bytes.length;) {
                    const put = FS.write(stream, bytes, at, Math.min(C.chunk, bytes.length - at), at);
                    if (put <= 0) throw new Error(path + " could not be written");
                    at += put;
                }
            } finally {
                FS.close(stream);
            }
            if (C.size(path) !== bytes.length) throw new Error(path + " is short");
        };
        C.removeMemory = path => {
            const kind = C.kind(path);
            if (kind === "dir") {
                for (const name of C.names(path)) C.removeMemory(path + "/" + name);
                FS.rmdir(path);
            } else if (kind) {
                FS.unlink(path);
            }
        };
        // The lock names held now, or null when the browser cannot tell: then nothing is taken for gone.
        C.heldLocks = async () => {
            try {
                const state = await navigator.locks.query();
                return new Set(state.held.map(lock => lock.name));
            } catch (error) {
                return null;
            }
        };
        // Every digest a live tab holds, this one included; with no lock listing (`held` null), every recorded hold
        // counts. `held` is read before the transaction: waiting for anything else in it would let it commit.
        C.liveHolds = async (t, held) => {
            const records = await C.request(t.objectStore("holds").getAll());
            const live = new Set(C.held);
            for (const record of records)
                if (record.tab === C.tab || held === null || held.has(record.lock))
                    for (const digest of record.digests) live.add(digest);
            return live;
        };
        // In a transaction body, after its reads and right before its writes (requests complete in separate tasks):
        // the epoch must still be this page's, else the transaction aborts and nothing changes.
        C.guard = epoch => {
            if (!C.mine(epoch)) throw new Error("stale epoch");
        };
        // Writes the holds as they are now, and again while they change under the write; answers once the written set
        // is the current one.
        C.writeHolds = async (epoch, lock) => {
            for (;;) {
                const version = C.heldVersion;
                const written = await C.locked("exclusive", () => C.tx([ "holds" ], "readwrite", t => {
                    // A page that fell back to its memory cache writes no hold.
                    if (epoch !== C.epoch || !C.enabled) return false;
                    t.objectStore("holds").put({tab : C.tab, lock : lock, digests : C.held.slice()});
                    return true;
                }));
                if (!written) return false;
                if (version === C.heldVersion) return true;
            }
        };
        // A page owns an epoch once it holds its tab lock and its current holds are written in it. A page restored
        // from the back/forward cache starts a new epoch under a new tab lock, so nothing begun before acts after. A
        // lock or a hold that cannot be had leaves the page with its memory cache only.
        C.acquire = async () => {
            const epoch = ++C.epoch;
            C.owning = -1;
            // Older epochs' locks are let go only once a newer epoch's holds are written, so the lock the last
            // written hold names is always held.
            if (C.release) C.older.push(C.release);
            C.release = null;
            const name = "edi-tab:" + C.tab + "." + epoch;
            let mine = null;
            const granted = await new Promise(resolve => {
                navigator.locks.request(name, {mode : "exclusive"}, () => {
                    resolve(true);
                    return new Promise(done => { mine = done; });
                }).catch(() => resolve(false));
            });
            if (!granted) return C.epoch === epoch ? C.fail() : undefined;
            // Superseded, or fallen back to the memory cache, before writing anything: no hold names this lock.
            if (C.epoch !== epoch || !C.enabled) return mine();
            C.release = mine;
            let written;
            try {
                written = await C.writeHolds(epoch, name);
            } catch (error) {
                return C.epoch === epoch ? C.fail() : undefined;
            }
            // Fallen back meanwhile: this lock goes too. Superseded: the newer epoch lets it go after its own holds.
            if (!C.enabled) return mine();
            if (!written || C.epoch !== epoch) return;
            C.lock = name;
            for (const release of C.older.splice(0)) release();
            C.owning = epoch;
            const waiting = C.waiters;
            C.waiters = [];
            for (const w of waiting) w.resolve(epoch);
            C.locked("exclusive", () => C.mine(epoch) ? C.sweep(epoch) : undefined).catch(() => {});
        };
        // A folder leaves in two steps: a marker in "garbage", written in the transaction that stops naming it, then
        // the removal, after which the marker goes. A removal that fails keeps its marker for the next sweep.
        C.mark = (t, folders) => { for (const folder of folders) t.objectStore("garbage").put({folder : folder}); };
        C.drop = async folders => {
            for (const folder of folders) {
                try {
                    await C.removeFolder(folder);
                } catch (error) {
                    continue;
                }
                await C.tx([ "garbage" ], "readwrite", t => { t.objectStore("garbage").delete(folder); }).catch(() => {});
            }
        };
        // A stage that did not commit. If it can be neither marked nor removed now, this page keeps retrying it at each
        // sweep (the sweep skips a live writer's unmarked stage).
        C.discard = async folder => {
            const marked = await C.tx([ "garbage" ], "readwrite", t => C.mark(t, [ folder ])).then(() => true, () => false);
            await C.drop([ folder ]);
            if (marked) return;
            // Kept for retry unless the folder is proven gone.
            try {
                await (await C.folders(true)).getDirectoryHandle(folder);
            } catch (error) {
                if (error && error.name === "NotFoundError") return;
            }
            C.leftovers.add(folder);
        };
        // Called under the exclusive lock: every marked folder no record names, stages no record names whose
        // writer's tab lock is free (the writer is gone), and the holds of tabs that are gone.
        C.sweep = async epoch => {
            const held = await C.heldLocks();
            const [records, garbage] = await C.tx([ "entries", "garbage" ], "readonly", t => Promise.all([
                C.request(t.objectStore("entries").getAll()), C.request(t.objectStore("garbage").getAll()) ]));
            if (!C.mine(epoch)) return;
            const named = new Set(records.map(r => r.folder));
            for (const folder of [...C.leftovers]) {
                C.leftovers.delete(folder);
                if (!named.has(folder)) await C.discard(folder);
            }
            await C.drop(garbage.map(g => g.folder).filter(folder => !named.has(folder)));
            const stray = garbage.filter(g => named.has(g.folder)).map(g => g.folder);
            if (stray.length)
                await C.tx([ "garbage" ], "readwrite", t => { for (const folder of stray) t.objectStore("garbage").delete(folder); });
            if (held === null) return;
            const gone = [];
            for await (const [name, handle] of (await C.folders(true)).entries()) {
                if (handle.kind !== "directory" || named.has(name)) continue;
                if (!held.has(name.slice(0, name.lastIndexOf("-")))) gone.push(name);
            }
            if (!C.mine(epoch)) return;
            if (gone.length) {
                await C.tx([ "garbage" ], "readwrite", t => C.mark(t, gone));
                await C.drop(gone);
            }
            await C.tx([ "holds" ], "readwrite", async t => {
                const records = await C.request(t.objectStore("holds").getAll());
                C.guard(epoch);
                for (const record of records)
                    if (record.tab !== C.tab && !held.has(record.lock)) t.objectStore("holds").delete(record.tab);
            });
        };
        // A dot hides a name unless a digit follows it, as edi::hidden_name reads `.5K.dat`.
        C.safeName = name => !!name && !name.includes("/") && (name[0] !== "." || (name[1] >= "0" && name[1] <= "9"));
        // The files one link names, with the SHA-256 each must have, from the link alone: a file under its name and
        // its block table, or a folder's list and every member it names. Nothing else is taken; a folder whose list is
        // not there yet (still downloading) and a file not yet whole are not complete. Only the list is read here.
        C.plan = async (root, wanted, bound) => {
            const folder = root + "/data/" + wanted.digest;
            if (wanted.folder) {
                const path = folder + ".files";
                if (C.kind(path) !== "file") return null;
                const listed = C.size(path);
                if (listed > bound) return null;
                let text;
                try {
                    text = C.readMemory(path, listed);  // at the size just admitted
                } catch (error) {
                    return null;
                }
                if (await C.sha(text) !== wanted.digest) return null;
                const files = [ {name : "", ledger : true, path : path, sha : wanted.digest, size : text.length} ];
                for (const line of new TextDecoder().decode(text).split("\n").filter(line => line.length)) {
                    const tab = line.indexOf("\t");
                    const name = line.slice(0, tab);
                    const member = folder + "/" + name;
                    if (tab <= 0 || !C.safeName(name) || C.kind(member) !== "file") return null;
                    files.push({name : name, ledger : false, path : member, sha : line.slice(tab + 1).toLowerCase(), size : C.size(member)});
                }
                return {files : files, whole : true};
            }
            const name = wanted.names[0];
            if (!C.safeName(name)) return null;
            const files = [];
            const body = folder + "/" + name, table = body + ".blocks";
            if (C.kind(body) === "file") files.push({name : name, ledger : false, path : body, sha : wanted.digest, size : C.size(body)});
            // The block table is optional and checked on its own: a table that is not the one this link names (another
            // link's, under the same name) is left out, and the verified file is still kept.
            if (wanted.blocks && C.kind(table) === "file") {
                const size = C.size(table);
                let bytes = null;
                try {
                    if (size <= bound) bytes = C.readMemory(table, size);  // at the size just admitted
                } catch (error) {}
                if (bytes && await C.sha(bytes) === wanted.blocks)
                    files.push({name : name + ".blocks", ledger : false, path : table, sha : wanted.blocks, size : size, optional : true});
            }
            return files.length ? {files : files, whole : files[0].sha === wanted.digest && !files[0].name.endsWith(".blocks")} : null;
        };
        // The same files under the same names and the same SHA-256 (a table is the one its link names).
        C.sameFiles = (record, files) => record.files.length === files.length &&
            files.every(f => record.files.some(r => r.name === f.name && !!r.ledger === !!f.ledger && r.size === f.size && r.sha === f.sha));
        C.publish = async ({root, entries, bound}) => {
            const epoch = await C.own();
            C.root = root;
            const sessionOnly = [], tooLarge = [];
            if (navigator.storage.persist && !C.persisted) {
                C.persisted = true;
                navigator.storage.persist().catch(() => {});
            }
            for (const wanted of entries) {
                const digest = wanted.digest;
                const plan = await C.plan(root, wanted, bound);
                if (!plan || !C.mine(epoch)) continue;
                const size = plan.files.reduce((sum, f) => sum + f.size, 0);
                // What a reload could not bring back within the tab's full-read bound is not kept.
                if (size + Math.max(...plan.files.map(f => f.size)) > bound) {
                    tooLarge.push(digest);
                    continue;
                }
                const [old, generation] = await C.tx([ "entries", "meta" ], "readonly", t => Promise.all([
                    C.request(t.objectStore("entries").get(digest)), C.generation(t) ]));
                if (old && (C.sameFiles(old, plan.files) || (old.whole && !plan.whole))) continue;
                // A replacement keeps the old folder until the new record has committed: both must fit.
                const estimate = navigator.storage.estimate ? await navigator.storage.estimate().catch(() => null) : null;
                if (estimate && estimate.quota - estimate.usage < (old ? 2 * size : size)) {
                    sessionOnly.push(digest);
                    continue;
                }
                const folder = C.lock + "-" + String(Math.random()).slice(2, 12);
                const record = {digest : digest, folder : folder, generation : generation, whole : plan.whole, files : [],
                                used : Date.now()};
                // One file at a time: read, checked against the link, written, and its bytes dropped.
                let staged = true;
                try {
                    const stage = await (await C.folders(true)).getDirectoryHandle(folder, {create : true});
                    for (let i = 0; i < plan.files.length && staged; ++i) {
                        const f = plan.files[i];
                        let bytes = null;
                        try {
                            bytes = C.readMemory(f.path, f.size);  // at most the admitted size
                        } catch (error) {}
                        if (!bytes || await C.sha(bytes) !== f.sha) {
                            // A block table replaced since planning (another link's) is left out; the file is kept.
                            if (f.optional && record.files.length) continue;
                            staged = false;
                            break;
                        }
                        const handle = await stage.getFileHandle("f" + i, {create : true});
                        const writer = await handle.createWritable();
                        await writer.write(bytes);
                        await writer.close();
                        bytes = null;
                        if ((await handle.getFile()).size !== f.size) throw new Error("short stage");
                        record.files.push({name : f.name, ledger : f.ledger, size : f.size, sha : f.sha, file : "f" + i});
                    }
                } catch (error) {
                    staged = false;
                    sessionOnly.push(digest);
                }
                if (!staged) {
                    await C.discard(folder);
                    continue;
                }
                let committed = false, replaced = null;
                await C.locked("exclusive", async () => {
                    try {
                        // Under the commit lock and in its transaction: the epoch is still this page's, the generation
                        // is the one staged under (a Clear since refuses), and the record is the one seen (one
                        // committed meanwhile stays, unless this entry is whole and that one only a table). The record
                        // replaced is marked for removal in the same transaction.
                        replaced = await C.tx([ "entries", "meta", "garbage" ], "readwrite", async t => {
                            const current = await C.generation(t);
                            const now = await C.request(t.objectStore("entries").get(digest));
                            if (current !== generation) return false;
                            const seen = old ? old.folder : null;
                            if (now && now.folder !== seen && !(plan.whole && !now.whole)) return false;
                            C.guard(epoch);
                            if (now) C.mark(t, [ now.folder ]);
                            t.objectStore("entries").put(record);
                            return now ? now.folder : true;
                        });
                        committed = replaced !== false;
                    } catch (error) {
                        if (C.mine(epoch)) sessionOnly.push(digest);
                    }
                    if (committed && replaced !== true) await C.drop([ replaced ]);
                });
                if (!committed) await C.discard(folder);
            }
            await C.evictIn(epoch).catch(() => {});
            return {sessionOnly : sessionOnly, tooLarge : tooLarge};
        };
        // A restored file stays charged while it is in the memory cache, whoever holds it.
        C.retire = () => {
            for (const [path, size] of C.restored)
                if (C.kind(path) !== "file") {
                    C.reserved -= size;
                    C.restored.delete(path);
                }
        };
        C.restoreOne = async (root, wanted, epoch, bound) => {
            const digest = wanted.digest;
            const target = root + "/data/" + digest;
            const result = await C.locked("shared", async () => {
                if (!C.mine(epoch)) return {stale : true};
                // The one record this restore reads, reserves and checks against: a publisher replacing it waits for
                // this shared lock, and one that committed first is simply the record read here.
                const record = await C.get("entries", digest);
                if (!record) return {miss : true};
                // Where each recorded file goes: a folder's list and members as they are, or the file under every
                // name the link reads it by, with its block table only where that is the table the link names.
                const writes = [];
                if (wanted.folder) {
                    for (const file of record.files)
                        writes.push({from : file, path : file.ledger ? target + ".files" : target + "/" + file.name});
                } else {
                    const body = record.whole ? record.files.find(f => !f.ledger && !f.name.endsWith(".blocks")) : null;
                    const table = record.files.find(f => f.name.endsWith(".blocks") && f.sha === wanted.blocks);
                    for (const name of wanted.names) {
                        if (!C.safeName(name)) continue;
                        if (body) writes.push({from : body, path : target + "/" + name});
                        if (table && wanted.blocks) writes.push({from : table, path : target + "/" + name + ".blocks"});
                    }
                }
                // Charges of files that left the memory cache since are given back before deciding what is absent.
                C.retire();
                const adding = writes.filter(w => !C.kind(w.path));
                if (!adding.length) return {present : true};
                // What stays (the files) and, while it runs, one file's bytes in this page before they are written.
                const kept = adding.reduce((sum, w) => sum + w.from.size, 0);
                const working = Math.max(...adding.map(w => w.from.size));
                if (C.reserved + kept + working > bound) return {tooLarge : true};
                C.reserved += kept + working;
                let release = kept + working;
                const staged = root + "/.restore-" + String(Math.random()).slice(2, 12);
                const installed = [];
                try {
                    const folder = await (await C.folders(true)).getDirectoryHandle(record.folder);
                    FS.mkdirTree(root + "/data");
                    FS.mkdir(staged);
                    // One file at a time, its size proven before it is read and its bytes before they are written.
                    for (let i = 0; i < adding.length; ++i) {
                        const w = adding[i];
                        const file = await (await folder.getFileHandle(w.from.file)).getFile();
                        if (file.size !== w.from.size) return {damaged : true, release : release, record : record};
                        let bytes = new Uint8Array(await file.arrayBuffer());
                        if (bytes.length !== w.from.size || await C.sha(bytes) !== w.from.sha)
                            return {damaged : true, release : release, record : record};
                        C.writeMemory(staged + "/" + i, bytes);
                        bytes = null;
                    }
                    if (!C.mine(epoch)) return {stale : true, release : release};
                    // Installed in place file by file, a folder's list last; only files still absent are installed and
                    // charged, and a failure takes back exactly the files this restore installed.
                    FS.mkdirTree(target);
                    const order = adding.map((w, i) => i).sort((a, b) => !!adding[a].from.ledger - !!adding[b].from.ledger);
                    try {
                        for (const i of order) {
                            const w = adding[i];
                            if (C.kind(w.path)) continue;
                            FS.rename(staged + "/" + i, w.path);
                            installed.push(w);
                        }
                    } catch (error) {
                        for (const w of installed) C.removeMemory(w.path);
                        installed.length = 0;
                        throw error;
                    }
                    for (const w of installed) {
                        // A path charged before and removed since is charged once, as the file now there.
                        if (C.restored.has(w.path)) C.reserved -= C.restored.get(w.path);
                        C.restored.set(w.path, w.from.size);
                    }
                    release = kept + working - installed.reduce((sum, w) => sum + w.from.size, 0);
                    C.tx([ "entries" ], "readwrite", async t => {
                        const now = await C.request(t.objectStore("entries").get(digest));
                        if (now && now.folder === record.folder) { now.used = Date.now(); t.objectStore("entries").put(now); }
                    }).catch(() => {});
                    return {restored : installed.length > 0, present : installed.length === 0, release : release};
                } catch (error) {
                    return {failed : String(error && error.message ? error.message : error), release : release};
                } finally {
                    try { C.removeMemory(staged); } catch (e) {}
                    try { if (C.kind(target) === "dir" && !C.names(target).length && !C.kind(target + ".files")) FS.rmdir(target); } catch (e) {}
                }
            });
            if (result.release) C.reserved -= result.release;
            // A kept entry whose bytes no longer match goes, so the core fetches it again and publishes it anew.
            if (result.damaged) {
                await C.locked("exclusive", async () => {
                    const gone = await C.tx([ "entries", "garbage" ], "readwrite", async t => {
                        const now = await C.request(t.objectStore("entries").get(digest));
                        if (!now || now.folder !== result.record.folder) return false;
                        C.guard(epoch);
                        t.objectStore("entries").delete(digest);
                        C.mark(t, [ now.folder ]);
                        return true;
                    }).catch(() => false);
                    if (gone) await C.drop([ result.record.folder ]);
                }).catch(() => {});
            }
            return result;
        };
        C.restore = async ({root, wanted, bound}) => {
            // Only once this tab's current holds are written: a failed write leaves the page session only.
            await C.holding;
            const epoch = await C.own();
            C.root = root;
            C.retire();
            // Restores of one digest run one after another, each installing only what the ones before left absent.
            const answers = await Promise.all(wanted.map(w => {
                const before = C.pending.get(w.digest) || Promise.resolve();
                const run = before.catch(() => {}).then(() => C.restoreOne(root, w, epoch, bound));
                C.pending.set(w.digest, run);
                run.finally(() => { if (C.pending.get(w.digest) === run) C.pending.delete(w.digest); }).catch(() => {});
                return run.catch(error => ({failed : String(error)}));
            }));
            const pick = key => [...new Set(wanted.filter((w, i) => answers[i][key]).map(w => w.digest))];
            return {restored : pick("restored"), damaged : pick("damaged"), tooLarge : pick("tooLarge")};
        };
        // The digests this tab holds, written for other tabs to see; a failure leaves this page session only. Before
        // the page owns its epoch, the acquisition writes them (and rewrites them while they change).
        C.hold = async ({digests}) => {
            C.held = digests.slice();
            ++C.heldVersion;
            C.retire();
            const epoch = C.epoch;
            C.holding = C.holding.then(() => C.owning === epoch ? C.writeHolds(epoch, C.lock) : undefined).catch(error => {
                C.fail();
                throw error;
            });
            await C.holding;
            return {};
        };
        C.clear = async ({keep}) => {
            const epoch = await C.own();
            await C.locked("exclusive", async () => {
                if (!C.mine(epoch)) return;
                const held = await C.heldLocks();
                const gone = await C.tx([ "entries", "holds", "meta", "garbage" ], "readwrite", async t => {
                    const live = await C.liveHolds(t, held);
                    for (const digest of keep) live.add(digest);
                    const generation = await C.generation(t);
                    const records = await C.request(t.objectStore("entries").getAll());
                    const removed = records.filter(r => !live.has(r.digest));
                    C.guard(epoch);
                    // Raised with the removals: a stage begun before cannot commit after.
                    t.objectStore("meta").put({key : "generation", value : generation + 1});
                    for (const r of removed) t.objectStore("entries").delete(r.digest);
                    C.mark(t, removed.map(r => r.folder));
                    return removed.map(r => r.folder);
                });
                await C.drop(gone);
                await C.sweep(epoch);
            });
            return {};
        };
        // The bytes clear would remove: every kept entry no live tab holds and `keep` does not name.
        C.measure = async ({keep}) => C.locked("shared", async () => {
            const held = await C.heldLocks();
            return C.tx([ "entries", "holds" ], "readonly", async t => {
                const live = await C.liveHolds(t, held);
                for (const digest of keep) live.add(digest);
                const records = await C.request(t.objectStore("entries").getAll());
                return {bytes : records.filter(r => !live.has(r.digest)).reduce((sum, r) => sum + r.files.reduce((s, f) => s + f.size, 0), 0)};
            });
        });
        C.evictIn = epoch => C.locked("exclusive", async () => {
            if (!C.mine(epoch)) return;
            const held = await C.heldLocks();
            if (held === null) return;  // nothing is provably unheld
            const estimate = navigator.storage.estimate ? await navigator.storage.estimate().catch(() => null) : null;
            const limit = estimate && estimate.quota ? Math.min(C.limit, estimate.quota) : C.limit;
            const gone = await C.tx([ "entries", "holds", "garbage" ], "readwrite", async t => {
                const live = await C.liveHolds(t, held);
                const records = (await C.request(t.objectStore("entries").getAll())).sort((a, b) => a.used - b.used);
                C.guard(epoch);
                let total = records.reduce((sum, r) => sum + r.files.reduce((s, f) => s + f.size, 0), 0);
                const removed = [];
                for (const r of records) {
                    if (total <= limit) break;
                    if (live.has(r.digest)) continue;
                    t.objectStore("entries").delete(r.digest);
                    total -= r.files.reduce((s, f) => s + f.size, 0);
                    removed.push(r.folder);
                }
                C.mark(t, removed);
                return removed;
            });
            await C.drop(gone);
        });
        C.evict = async () => {
            await C.evictIn(await C.own());
            return {};
        };
        if (C.enabled) {
            C.acquire().catch(() => C.fail());
            addEventListener("pageshow", event => { if (event.persisted && C.enabled) C.acquire().catch(() => C.fail()); });
        }
    }
    const C = globalThis.ediDataCache;
    const answer = value => Module._edi_data_cache_answered(job, stringToNewUTF8(JSON.stringify(value)));
    // A browser without the storage this needs, or a page that could not take its lock or write its holds, keeps
    // its cache in memory only; every call still answers, so nothing waiting on one hangs.
    const run = !C.enabled ? Promise.resolve({disabled : true}) : Promise.resolve().then(() => C[op](args));
    run.then(value => answer(value || {}), error => answer({disabled : !C.enabled, error : String(error && error.message ? error.message : error)}));
});

// clang-format on

namespace {

std::map<int, std::function<void(const QJsonObject&)>>& jobs() {
    static std::map<int, std::function<void(const QJsonObject&)>> waiting;
    return waiting;
}

void run(const char* op, const QJsonObject& args, std::function<void(const QJsonObject&)> done) {
    static int next = 0;
    const int job = ++next;
    jobs()[job] = std::move(done);
    edi_data_cache_run(job, op, QJsonDocument(args).toJson(QJsonDocument::Compact).constData());
}

QJsonArray strings(const std::vector<std::string>& values) {
    QJsonArray out;
    for (const std::string& value : values) out.append(QString::fromStdString(value));
    return out;
}

QJsonArray entries(const std::vector<edi_app::web_data_cache::Wanted>& wanted) {
    QJsonArray list;
    for (const auto& each : wanted)
        list.append(QJsonObject{{"digest", QString::fromStdString(each.digest).toLower()},
                                {"names", strings(each.names)},
                                {"folder", each.folder},
                                {"blocks", QString::fromStdString(each.blocks).toLower()}});
    return list;
}

}  // namespace

extern "C" EMSCRIPTEN_KEEPALIVE void edi_data_cache_answered(int job, char* json) {
    const QJsonObject answer = QJsonDocument::fromJson(QByteArray(json)).object();
    std::free(json);
    const auto it = jobs().find(job);
    if (it == jobs().end()) return;
    auto done = std::move(it->second);
    jobs().erase(it);
    if (done) done(answer);
}

namespace edi_app::web_data_cache {

void hold(const std::vector<std::string>& digests) { run("hold", {{"digests", strings(digests)}}, nullptr); }

void restore(const std::vector<Wanted>& wanted, const Done& done) {
    run("restore", {{"root", QString::fromStdString(edi::online::cache_root())}, {"wanted", entries(wanted)}, {"bound", static_cast<double>(web_read_bytes)}},
        [done](const QJsonObject& answer) {
            QStringList messages;
            for (const auto& digest : answer.value("damaged").toArray())
                messages.append(QCoreApplication::translate("OnlineSearch", "The kept copy of %1 in this browser was damaged; it is downloaded again")
                                    .arg(digest.toString().left(12)));
            for (const auto& digest : answer.value("tooLarge").toArray())
                messages.append(QCoreApplication::translate("OnlineSearch", "%1 is too large to bring back from this browser's storage now; it is downloaded again")
                                    .arg(digest.toString().left(12)));
            if (done) done(messages);
        });
}

void publish(const std::vector<Wanted>& wanted, const Done& done) {
    run("publish", {{"root", QString::fromStdString(edi::online::cache_root())}, {"entries", entries(wanted)}, {"bound", static_cast<double>(web_read_bytes)}},
        [done](const QJsonObject& answer) {
            QStringList messages;
            for (const auto& digest : answer.value("sessionOnly").toArray())
                messages.append(QCoreApplication::translate("OnlineSearch", "The browser's storage is full: %1 is kept for this session only and is downloaded again next time")
                                    .arg(digest.toString().left(12)));
            for (const auto& digest : answer.value("tooLarge").toArray())
                messages.append(QCoreApplication::translate("OnlineSearch", "%1 is too large to keep in this browser: it is kept for this session only and is downloaded again next time")
                                    .arg(digest.toString().left(12)));
            if (done) done(messages);
        });
}

void clear(const std::vector<std::string>& keep, const std::function<void()>& done) {
    run("clear", {{"keep", strings(keep)}}, [done](const QJsonObject&) {
        if (done) done();
    });
}

void measure(const std::vector<std::string>& keep, const std::function<void(qint64)>& done) {
    run("measure", {{"keep", strings(keep)}}, [done](const QJsonObject& answer) {
        if (done) done(static_cast<qint64>(answer.value("bytes").toDouble(0)));
    });
}

void evict(const std::function<void()>& done) {
    run("evict", {}, [done](const QJsonObject&) {
        if (done) done();
    });
}

}  // namespace edi_app::web_data_cache

#else

namespace edi_app::web_data_cache {

void hold(const std::vector<std::string>&) {}
void restore(const std::vector<Wanted>&, const Done& done) {
    if (done) done({});
}
void publish(const std::vector<Wanted>&, const Done& done) {
    if (done) done({});
}
void clear(const std::vector<std::string>&, const std::function<void()>& done) {
    if (done) done();
}
void measure(const std::vector<std::string>&, const std::function<void(qint64)>& done) {
    if (done) done(0);
}
void evict(const std::function<void()>& done) {
    if (done) done();
}

}  // namespace edi_app::web_data_cache

#endif
