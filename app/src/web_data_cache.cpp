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
                   pending : new Map(), held : [], holding : Promise.resolve(), root : ""};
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
            r.onsuccess = () => resolve(r.result);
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
        C.readMemory = path => {
            const size = C.size(path);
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
        C.writeHolds = epoch => C.locked("exclusive", () => {
            if (epoch !== C.epoch) return;
            return C.tx([ "holds" ], "readwrite", t => {
                t.objectStore("holds").put({tab : C.tab, lock : C.lock, digests : C.held.slice()});
            });
        });
        // A page owns an epoch once it holds its tab lock and has written its holds in it. A page restored from the
        // back/forward cache starts a new epoch under a new tab lock, so nothing begun before acts after. A lock or a
        // hold that cannot be had leaves the page with its memory cache only.
        C.acquire = async () => {
            const epoch = ++C.epoch;
            C.owning = -1;
            const name = "edi-tab:" + C.tab + "." + epoch;
            const granted = await new Promise(resolve => {
                navigator.locks.request(name, {mode : "exclusive"}, () => {
                    resolve(true);
                    return new Promise(() => {});
                }).catch(() => resolve(false));
            });
            if (!granted) return C.fail();
            if (C.epoch !== epoch) return;
            C.lock = name;
            try {
                await C.writeHolds(epoch);
            } catch (error) {
                return C.fail();
            }
            if (C.epoch !== epoch || !C.enabled) return;
            C.owning = epoch;
            const waiting = C.waiters;
            C.waiters = [];
            for (const w of waiting) w.resolve(epoch);
            C.locked("exclusive", () => C.mine(epoch) ? C.sweep() : undefined).catch(() => {});
        };
        // Called under the exclusive lock: folders a replacement superseded (listed in "garbage" when it committed),
        // and stages no record names whose writer's tab lock is free (the writer is gone).
        C.sweep = async () => {
            const held = await C.heldLocks();
            const [records, garbage] = await C.tx([ "entries", "garbage" ], "readonly", t => Promise.all([
                C.request(t.objectStore("entries").getAll()), C.request(t.objectStore("garbage").getAll()) ]));
            const named = new Set(records.map(r => r.folder));
            const superseded = new Set(garbage.map(g => g.folder));
            const folders = await C.folders(true);
            const gone = [];
            for await (const [name, handle] of folders.entries()) {
                if (handle.kind !== "directory" || named.has(name)) continue;
                const writer = name.slice(0, name.lastIndexOf("-"));
                if (superseded.has(name) || (held !== null && !held.has(writer))) gone.push(name);
            }
            for (const name of gone) await C.removeFolder(name).catch(() => {});
            const removed = garbage.filter(g => !named.has(g.folder)).map(g => g.folder);
            if (removed.length)
                await C.tx([ "garbage" ], "readwrite", t => { for (const folder of removed) t.objectStore("garbage").delete(folder); });
            // And the holds of tabs that are gone, one record per page load otherwise.
            if (held !== null)
                await C.tx([ "holds" ], "readwrite", async t => {
                    for (const record of await C.request(t.objectStore("holds").getAll()))
                        if (record.tab !== C.tab && !held.has(record.lock)) t.objectStore("holds").delete(record.tab);
                });
        };
        // The entry the core checked for one link, read now and checked again against that link: a file under its
        // name hashing to the link's digest and its block table hashing to the table's digest, or a folder's list
        // hashing to the digest and every member it names hashing to its line. Nothing else in the folder is taken;
        // an entry whose list is not there yet (a folder still downloading) is not complete and is not kept. Answers
        // the checked files with their bytes, or null.
        C.checkedEntry = async (root, wanted) => {
            const folder = root + "/data/" + wanted.digest;
            const files = [];
            const take = async (name, path, sha, ledger) => {
                if (C.kind(path) !== "file") return false;
                const bytes = C.readMemory(path);
                if (await C.sha(bytes) !== sha) return false;
                files.push({name : name, ledger : ledger, bytes : bytes});
                return true;
            };
            if (wanted.folder) {
                if (!await take("", folder + ".files", wanted.digest, true)) return null;
                const lines = new TextDecoder().decode(files[0].bytes).split("\n").filter(line => line.length);
                for (const line of lines) {
                    const tab = line.indexOf("\t");
                    const name = line.slice(0, tab);
                    if (tab <= 0 || name.includes("/") || name.startsWith(".")) return null;
                    if (!await take(name, folder + "/" + name, line.slice(tab + 1), false)) return null;
                }
                return {files : files, whole : true};
            }
            const name = wanted.names[0];
            if (!name || name.includes("/") || name.startsWith(".")) return null;
            const whole = await take(name, folder + "/" + name, wanted.digest, false);
            if (wanted.blocks) await take(name + ".blocks", folder + "/" + name + ".blocks", wanted.blocks, false);
            return files.length ? {files : files, whole : whole} : null;
        };
        C.sameFiles = (record, files) => record.files.length === files.length &&
            files.every(f => record.files.some(r => r.name === f.name && !!r.ledger === !!f.ledger && r.size === f.bytes.length));
        C.publish = async ({root, entries}) => {
            const epoch = await C.own();
            C.root = root;
            const sessionOnly = [];
            if (navigator.storage.persist && !C.persisted) {
                C.persisted = true;
                navigator.storage.persist().catch(() => {});
            }
            for (const wanted of entries) {
                const digest = wanted.digest;
                const entry = await C.checkedEntry(root, wanted);
                if (!entry || !C.mine(epoch)) continue;
                const size = entry.files.reduce((sum, f) => sum + f.bytes.length, 0);
                const [old, generation] = await C.tx([ "entries", "meta" ], "readonly", t => Promise.all([
                    C.request(t.objectStore("entries").get(digest)), C.generation(t) ]));
                if (old && (C.sameFiles(old, entry.files) || (old.whole && !entry.whole))) continue;
                // A replacement keeps the old folder until the new record has committed: both must fit.
                const estimate = navigator.storage.estimate ? await navigator.storage.estimate().catch(() => null) : null;
                if (estimate && estimate.quota - estimate.usage < (old ? 2 * size : size)) {
                    sessionOnly.push(digest);
                    continue;
                }
                const folder = C.lock + "-" + String(Math.random()).slice(2, 12);
                const record = {digest : digest, folder : folder, generation : generation, whole : entry.whole, files : [],
                                used : Date.now()};
                try {
                    const stage = await (await C.folders(true)).getDirectoryHandle(folder, {create : true});
                    for (let i = 0; i < entry.files.length; ++i) {
                        const f = entry.files[i];
                        const handle = await stage.getFileHandle("f" + i, {create : true});
                        const writer = await handle.createWritable();
                        await writer.write(f.bytes);
                        await writer.close();
                        if ((await handle.getFile()).size !== f.bytes.length) throw new Error("short stage");
                        record.files.push({name : f.name, ledger : f.ledger, size : f.bytes.length, sha : await C.sha(f.bytes),
                                           file : "f" + i});
                    }
                } catch (error) {
                    await C.removeFolder(folder).catch(() => {});
                    sessionOnly.push(digest);
                    continue;
                }
                await C.locked("exclusive", async () => {
                    let committed = false;
                    if (C.mine(epoch)) {
                        try {
                            // Under the commit lock, against the record as it is now: the generation it was staged
                            // under (a Clear since refuses), and the record it saw (one committed meanwhile is kept,
                            // unless this entry is whole and that one only a table). The record it replaces is listed
                            // for removal in the same transaction, so the sweep removes it if deleting it now fails.
                            committed = await C.tx([ "entries", "meta", "garbage" ], "readwrite", async t => {
                                if (await C.generation(t) !== generation) return false;
                                const now = await C.request(t.objectStore("entries").get(digest));
                                const seen = old ? old.folder : null;
                                if (now && now.folder !== seen && !(entry.whole && !now.whole)) return false;
                                if (now) t.objectStore("garbage").put({folder : now.folder});
                                t.objectStore("entries").put(record);
                                return now ? now.folder : true;
                            });
                        } catch (error) {
                            committed = false;
                            sessionOnly.push(digest);
                        }
                    }
                    if (!committed) {
                        await C.removeFolder(folder).catch(() => {});
                        return;
                    }
                    if (committed !== true) {
                        try {
                            await C.removeFolder(committed);
                            await C.tx([ "garbage" ], "readwrite", t => { t.objectStore("garbage").delete(committed); });
                        } catch (error) {}
                    }
                });
            }
            await C.evictIn(epoch).catch(() => {});
            return {sessionOnly : sessionOnly};
        };
        // A restored entry stays charged while its files are in the memory cache, whoever holds it.
        C.retire = () => {
            if (!C.root) return;
            for (const [digest, size] of C.restored)
                if (C.kind(C.root + "/data/" + digest) !== "dir") {
                    C.reserved -= size;
                    C.restored.delete(digest);
                }
        };
        C.restoreOne = async (root, wanted, epoch, bound) => {
            const digest = wanted.digest;
            const target = root + "/data/" + digest;
            // Another restore of the same digest goes first; this one adds only its own names after it.
            const joined = C.pending.get(digest);
            if (joined) await joined.catch(() => null);
            const result = await C.locked("shared", async () => {
                if (!C.mine(epoch)) return {stale : true};
                // The one record this restore reads, reserves and checks against: a publisher replacing it waits for
                // this shared lock, and one that committed first is simply the record read here.
                const record = await C.get("entries", digest);
                if (!record) return {miss : true};
                const have = C.kind(target) === "dir" ? new Set(C.names(target)) : null;
                const writes = [];
                for (const file of record.files) {
                    if (have && (file.ledger || have.has(file.name))) continue;
                    writes.push({from : file, name : file.name});
                }
                // A link reading the same bytes under another name gets its own copy (and its block table), as the
                // memory cache keeps a regular file per name.
                const source = record.whole ? record.files.find(f => !f.ledger && !f.name.endsWith(".blocks")) : null;
                for (const name of wanted.names) {
                    if (!source || record.files.some(f => f.name === name) || (have && have.has(name))) continue;
                    writes.push({from : source, name : name});
                    const table = record.files.find(f => f.name === source.name + ".blocks");
                    if (table) writes.push({from : table, name : name + ".blocks"});
                }
                if (!writes.length) return {present : true};
                // What stays (the files) and, while it runs, one file's bytes in this page before they are written.
                const kept = writes.reduce((sum, w) => sum + w.from.size, 0);
                const working = Math.max(...writes.map(w => w.from.size));
                if (C.reserved + kept + working > bound) return {tooLarge : true};
                C.reserved += kept + working;
                const staged = root + "/.restore-" + String(Math.random()).slice(2, 12);
                const ledger = staged + ".files";
                const moved = [];
                let release = kept + working;
                try {
                    const folder = await (await C.folders(true)).getDirectoryHandle(record.folder);
                    FS.mkdirTree(root + "/data");
                    FS.mkdir(staged);
                    // One file at a time, its size proven before it is read and its bytes before they are written.
                    for (const w of writes) {
                        const file = await (await folder.getFileHandle(w.from.file)).getFile();
                        if (file.size !== w.from.size) return {damaged : true, release : release, record : record};
                        let bytes = new Uint8Array(await file.arrayBuffer());
                        if (bytes.length !== w.from.size || await C.sha(bytes) !== w.from.sha)
                            return {damaged : true, release : release, record : record};
                        C.writeMemory(w.from.ledger ? ledger : staged + "/" + w.name, bytes);
                        bytes = null;
                    }
                    if (!C.mine(epoch)) return {stale : true, release : release};
                    // Published together: the folder, then its list; a list that cannot follow takes the folder back.
                    if (!have) {
                        if (C.kind(target)) return {present : true, release : release};
                        FS.rename(staged, target);
                        if (C.kind(ledger) === "file") {
                            try {
                                FS.rename(ledger, target + ".files");
                            } catch (error) {
                                C.removeMemory(target);
                                throw error;
                            }
                        }
                    } else {
                        try {
                            for (const w of writes) {
                                if (w.from.ledger) continue;
                                FS.rename(staged + "/" + w.name, target + "/" + w.name);
                                moved.push(target + "/" + w.name);
                            }
                        } catch (error) {
                            for (const path of moved) C.removeMemory(path);
                            throw error;
                        }
                    }
                    C.restored.set(digest, (C.restored.get(digest) || 0) + kept);
                    release = working;
                    C.tx([ "entries" ], "readwrite", async t => {
                        const now = await C.request(t.objectStore("entries").get(digest));
                        if (now && now.folder === record.folder) { now.used = Date.now(); t.objectStore("entries").put(now); }
                    }).catch(() => {});
                    return {restored : true, release : release};
                } catch (error) {
                    return {failed : String(error && error.message ? error.message : error), release : release};
                } finally {
                    try { C.removeMemory(staged); } catch (e) {}
                    try { C.removeMemory(ledger); } catch (e) {}
                }
            });
            if (result.release) C.reserved -= result.release;
            // A kept entry whose bytes no longer match goes, so the core fetches it again and publishes it anew.
            if (result.damaged) {
                await C.locked("exclusive", async () => {
                    if (!C.mine(epoch)) return;
                    const gone = await C.tx([ "entries" ], "readwrite", async t => {
                        const now = await C.request(t.objectStore("entries").get(digest));
                        if (!now || now.folder !== result.record.folder) return false;
                        t.objectStore("entries").delete(digest);
                        return true;
                    }).catch(() => false);
                    if (gone) await C.removeFolder(result.record.folder).catch(() => {});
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
            const answers = await Promise.all(wanted.map(w => {
                const run = C.restoreOne(root, w, epoch, bound);
                if (!C.pending.has(w.digest)) {
                    C.pending.set(w.digest, run);
                    run.finally(() => { if (C.pending.get(w.digest) === run) C.pending.delete(w.digest); }).catch(() => {});
                }
                return run.catch(error => ({failed : String(error)}));
            }));
            return {
                restored : wanted.filter((w, i) => answers[i].restored).map(w => w.digest),
                damaged : wanted.filter((w, i) => answers[i].damaged).map(w => w.digest),
                tooLarge : wanted.filter((w, i) => answers[i].tooLarge).map(w => w.digest),
            };
        };
        // The digests this tab holds, written for other tabs to see; a failure leaves this page session only.
        C.hold = async ({digests}) => {
            C.held = digests.slice();
            C.retire();
            const epoch = C.epoch;
            C.holding = C.holding.then(() => C.owning === epoch ? C.writeHolds(epoch) : undefined).catch(error => {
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
                const gone = await C.tx([ "entries", "holds", "meta" ], "readwrite", async t => {
                    const live = await C.liveHolds(t, held);
                    for (const digest of keep) live.add(digest);
                    // Raised with the removals: a stage begun before cannot commit after.
                    t.objectStore("meta").put({key : "generation", value : await C.generation(t) + 1});
                    const records = await C.request(t.objectStore("entries").getAll());
                    const removed = records.filter(r => !live.has(r.digest));
                    for (const r of removed) t.objectStore("entries").delete(r.digest);
                    return removed.map(r => r.folder);
                });
                for (const folder of gone) await C.removeFolder(folder).catch(() => {});
                await C.sweep();
            });
            return {};
        };
        C.evictIn = epoch => C.locked("exclusive", async () => {
            if (!C.mine(epoch)) return;
            const held = await C.heldLocks();
            if (held === null) return;  // nothing is provably unheld
            const estimate = navigator.storage.estimate ? await navigator.storage.estimate().catch(() => null) : null;
            const limit = estimate && estimate.quota ? Math.min(C.limit, estimate.quota) : C.limit;
            const gone = await C.tx([ "entries", "holds" ], "readwrite", async t => {
                const live = await C.liveHolds(t, held);
                const records = (await C.request(t.objectStore("entries").getAll())).sort((a, b) => a.used - b.used);
                let total = records.reduce((sum, r) => sum + r.files.reduce((s, f) => s + f.size, 0), 0);
                const removed = [];
                for (const r of records) {
                    if (total <= limit) break;
                    if (live.has(r.digest)) continue;
                    t.objectStore("entries").delete(r.digest);
                    total -= r.files.reduce((s, f) => s + f.size, 0);
                    removed.push(r.folder);
                }
                return removed;
            });
            for (const folder of gone) await C.removeFolder(folder).catch(() => {});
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
            if (done) done(messages);
        });
}

void publish(const std::vector<Wanted>& wanted, const Done& done) {
    run("publish", {{"root", QString::fromStdString(edi::online::cache_root())}, {"entries", entries(wanted)}},
        [done](const QJsonObject& answer) {
            QStringList messages;
            for (const auto& digest : answer.value("sessionOnly").toArray())
                messages.append(QCoreApplication::translate("OnlineSearch", "The browser's storage is full: %1 is kept for this session only and is downloaded again next time")
                                    .arg(digest.toString().left(12)));
            if (done) done(messages);
        });
}

void clear(const std::vector<std::string>& keep) { run("clear", {{"keep", strings(keep)}}, nullptr); }

void evict() { run("evict", {}, nullptr); }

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
void clear(const std::vector<std::string>&) {}
void evict() {}

}  // namespace edi_app::web_data_cache

#endif
