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
                   pending : new Map(), held : [], holding : Promise.resolve(), queried : true};
        globalThis.ediDataCache = C;
        C.enabled = !!(globalThis.navigator && navigator.locks && navigator.locks.request && navigator.storage &&
                       navigator.storage.getDirectory && globalThis.indexedDB && globalThis.crypto &&
                       crypto.subtle);
        C.tab = (crypto.randomUUID ? crypto.randomUUID() : String(Math.random()).slice(2)).replace(/-/g, "");
        C.limit = 5e9;
        C.mine = epoch => C.owning === epoch && C.epoch === epoch;
        C.own = () => C.owning === C.epoch ? Promise.resolve(C.epoch) : new Promise(resolve => C.waiters.push(resolve));
        C.request = r => new Promise((resolve, reject) => {
            r.onsuccess = () => resolve(r.result);
            r.onerror = () => reject(r.error);
        });
        C.db = () => C.opened || (C.opened = new Promise((resolve, reject) => {
            const r = indexedDB.open("edi-cache", 1);
            r.onupgradeneeded = () => {
                r.result.createObjectStore("entries", {keyPath : "digest"});
                r.result.createObjectStore("holds", {keyPath : "tab"});
                r.result.createObjectStore("meta", {keyPath : "key"});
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
        C.writeHolds = () => C.locked("exclusive", () => C.tx([ "holds" ], "readwrite", t => {
            t.objectStore("holds").put({tab : C.tab, lock : C.lock, digests : C.held.slice()});
        }));
        // A page owns an epoch once it holds its tab lock and has written its holds in it. A page restored from the
        // back/forward cache starts a new epoch under a new tab lock, so nothing begun before acts after.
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
            if (!granted) {
                C.enabled = false;
                return;
            }
            C.lock = name;
            try {
                await C.writeHolds();
            } catch (error) {
                C.enabled = false;
                return;
            }
            if (C.epoch !== epoch) return;
            C.owning = epoch;
            const waiting = C.waiters;
            C.waiters = [];
            for (const resolve of waiting) resolve(epoch);
            C.locked("exclusive", () => C.sweep()).catch(() => {});
        };
        // Stages no record names whose writer's tab lock is free: the writer is gone. Called under the cache lock.
        C.sweep = async () => {
            const held = await C.heldLocks();
            if (held === null) return;
            const named = new Set((await C.tx([ "entries" ], "readonly",
                                              t => C.request(t.objectStore("entries").getAll()))).map(r => r.folder));
            const folders = await C.folders(true);
            const gone = [];
            for await (const [name, handle] of folders.entries()) {
                if (handle.kind !== "directory" || named.has(name)) continue;
                const writer = name.slice(0, name.lastIndexOf("-"));
                if (!held.has(writer)) gone.push(name);
            }
            for (const name of gone) await C.removeFolder(name).catch(() => {});
        };
        // The memory cache's entry of `digest` as it is now: its plain files and, for a folder, its list beside it.
        C.memoryEntry = (root, digest) => {
            const folder = root + "/data/" + digest;
            const files = [];
            try {
                for (const name of FS.readdir(folder)) {
                    if (name.startsWith(".")) continue;  // the staging and sparse copies
                    const stat = FS.stat(folder + "/" + name);
                    if (FS.isFile(stat.mode)) files.push({name : name, path : folder + "/" + name, size : stat.size});
                }
            } catch (error) {
                return [];
            }
            try {
                const stat = FS.stat(folder + ".files");
                if (FS.isFile(stat.mode)) files.push({name : "", ledger : true, path : folder + ".files", size : stat.size});
            } catch (error) {}
            return files;
        };
        C.sameFiles = (record, files) => record.files.length === files.length &&
            files.every(f => record.files.some(r => r.name === f.name && !!r.ledger === !!f.ledger && r.size === f.size));
        C.publish = async ({root, digests}) => {
            const epoch = await C.own();
            const sessionOnly = [];
            if (navigator.storage.persist && !C.persisted) {
                C.persisted = true;
                navigator.storage.persist().catch(() => {});
            }
            for (const digest of digests) {
                const files = C.memoryEntry(root, digest);
                if (!files.length || !C.mine(epoch)) continue;
                const size = files.reduce((sum, f) => sum + f.size, 0);
                const [old, generation] = await C.tx([ "entries", "meta" ], "readonly", t => Promise.all([
                    C.request(t.objectStore("entries").get(digest)), C.generation(t) ]));
                if (old && C.sameFiles(old, files)) continue;
                // A replacement keeps the old folder until the new record has committed: both must fit.
                const estimate = navigator.storage.estimate ? await navigator.storage.estimate().catch(() => null) : null;
                if (estimate && estimate.quota - estimate.usage < (old ? 2 * size : size)) {
                    sessionOnly.push(digest);
                    continue;
                }
                const folder = C.lock + "-" + String(Math.random()).slice(2, 12);
                const record = {digest : digest, folder : folder, generation : generation, files : [], used : Date.now()};
                try {
                    const stage = await (await C.folders(true)).getDirectoryHandle(folder, {create : true});
                    for (let i = 0; i < files.length; ++i) {
                        const bytes = FS.readFile(files[i].path);
                        const handle = await stage.getFileHandle("f" + i, {create : true});
                        const writer = await handle.createWritable();
                        await writer.write(bytes);
                        await writer.close();
                        record.files.push({name : files[i].name, ledger : !!files[i].ledger, size : bytes.length,
                                           sha : await C.sha(bytes), file : "f" + i});
                    }
                } catch (error) {
                    await C.removeFolder(folder).catch(() => {});
                    sessionOnly.push(digest);
                    continue;
                }
                await C.locked("exclusive", async () => {
                    let committed = null;
                    if (C.mine(epoch)) {
                        try {
                            // The record and the generation it was staged under are read and written together: a
                            // Clear since then (a newer generation) refuses the commit.
                            committed = await C.tx([ "entries", "meta" ], "readwrite", async t => {
                                if (await C.generation(t) !== generation) return false;
                                t.objectStore("entries").put(record);
                                return true;
                            });
                        } catch (error) {
                            committed = null;
                            sessionOnly.push(digest);
                        }
                    }
                    if (committed !== true) {
                        await C.removeFolder(folder).catch(() => {});
                        return;
                    }
                    // Committed: the old folder is now named by nothing, and the sweep removes it if this cannot.
                    if (old && old.folder !== folder) await C.removeFolder(old.folder).catch(() => {});
                });
            }
            await C.evict({}).catch(() => {});
            return {sessionOnly : sessionOnly};
        };
        // Writes `bytes` to `path` in the memory file system whole: into a hidden name, then renamed.
        C.writeMemory = (path, bytes) => {
            const part = path.slice(0, path.lastIndexOf("/") + 1) + ".restore-" + path.slice(path.lastIndexOf("/") + 1);
            FS.writeFile(part, bytes);
            FS.rename(part, path);
        };
        C.restoreOne = async (root, wanted, epoch, bound) => {
            const digest = wanted.digest;
            const present = () => { try { return FS.isDir(FS.stat(root + "/data/" + digest).mode); } catch (e) { return false; } };
            // Another restore of the same digest shares its bytes; this one adds only its own names after it.
            const joined = C.pending.get(digest);
            if (joined) await joined.catch(() => null);
            const result = await C.locked("shared", async () => {
                if (!C.mine(epoch)) return {stale : true};
                // The one record this restore reads, reserves and checks against: a publisher replacing it waits for
                // this shared lock, and one that committed first is simply the record read here.
                const record = await C.get("entries", digest);
                if (!record) return {miss : true};
                const have = present() ? new Set(FS.readdir(root + "/data/" + digest)) : null;
                const writes = [];
                for (const file of record.files) {
                    if (have && (file.ledger || have.has(file.name))) continue;
                    writes.push({from : file, name : file.name});
                }
                // A link reading the same bytes under another name gets its own copy (and its block table), as the
                // memory cache keeps a regular file per name.
                const source = record.files.find(f => !f.ledger && !f.name.endsWith(".blocks"));
                for (const name of wanted.names) {
                    if (!source || record.files.some(f => f.name === name) || (have && have.has(name))) continue;
                    writes.push({from : source, name : name});
                    const table = record.files.find(f => f.name === source.name + ".blocks");
                    if (table) writes.push({from : table, name : name + ".blocks"});
                }
                if (!writes.length) return {present : true};
                const size = writes.reduce((sum, w) => sum + w.from.size, 0);
                if (C.reserved + size > bound) return {tooLarge : true};
                C.reserved += size;
                const staged = root + "/.restore-" + String(Math.random()).slice(2, 12);
                try {
                    const folder = await (await C.folders(true)).getDirectoryHandle(record.folder);
                    const read = new Map();
                    for (const w of writes) {
                        if (!read.has(w.from.file)) {
                            const bytes = new Uint8Array(await (await (await folder.getFileHandle(w.from.file)).getFile()).arrayBuffer());
                            if (bytes.length !== w.from.size || await C.sha(bytes) !== w.from.sha) return {damaged : true, release : size, record : record};
                            read.set(w.from.file, bytes);
                        }
                    }
                    if (!C.mine(epoch)) return {stale : true, release : size};
                    FS.mkdirTree(root + "/data");
                    if (!have) {
                        FS.mkdir(staged);
                        for (const w of writes) if (!w.from.ledger) FS.writeFile(staged + "/" + w.name, read.get(w.from.file));
                        if (present()) return {present : true, release : size};
                        const ledger = writes.find(w => w.from.ledger);
                        if (ledger) C.writeMemory(root + "/data/" + digest + ".files", read.get(ledger.from.file));
                        FS.rename(staged, root + "/data/" + digest);
                    } else {
                        for (const w of writes) if (!w.from.ledger) C.writeMemory(root + "/data/" + digest + "/" + w.name, read.get(w.from.file));
                    }
                    C.restored.set(digest, (C.restored.get(digest) || 0) + size);
                    C.tx([ "entries" ], "readwrite", async t => {
                        const now = await C.request(t.objectStore("entries").get(digest));
                        if (now && now.folder === record.folder) { now.used = Date.now(); t.objectStore("entries").put(now); }
                    }).catch(() => {});
                    return {restored : true};
                } catch (error) {
                    return {failed : String(error && error.message ? error.message : error), release : size};
                } finally {
                    try { for (const name of FS.readdir(staged)) if (name !== "." && name !== "..") FS.unlink(staged + "/" + name); FS.rmdir(staged); } catch (e) {}
                }
            });
            if (result.release) C.reserved -= result.release;
            // A kept entry whose bytes no longer match goes, so the core fetches it again and publishes it anew.
            if (result.damaged) {
                await C.locked("exclusive", async () => {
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
            await C.holding.catch(() => {});
            const epoch = await C.own();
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
        // The digests this tab holds; a restored entry no longer held gives its reservation back (it is retired).
        C.hold = async ({digests}) => {
            C.held = digests.slice();
            for (const [digest, size] of C.restored)
                if (!C.held.includes(digest)) {
                    C.reserved -= size;
                    C.restored.delete(digest);
                }
            C.holding = C.holding.catch(() => {}).then(() => C.owning === C.epoch ? C.writeHolds() : undefined);
            await C.holding;
            return {};
        };
        C.clear = async ({keep}) => {
            await C.own();
            await C.locked("exclusive", async () => {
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
        C.evict = async () => {
            await C.locked("exclusive", async () => {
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
            return {};
        };
        if (C.enabled) {
            C.acquire().catch(() => { C.enabled = false; });
            addEventListener("pageshow", event => { if (event.persisted) C.acquire().catch(() => {}); });
        }
    }
    const C = globalThis.ediDataCache;
    const answer = value => Module._edi_data_cache_answered(job, stringToNewUTF8(JSON.stringify(value)));
    // A browser without the storage this needs, or a page that lost its tab lock, keeps its cache in memory only.
    const disabled = () => !C.enabled;
    const run = disabled() ? Promise.resolve({disabled : true}) : C[op](args);
    run.then(value => answer(value || {}), error => answer({error : String(error && error.message ? error.message : error)}));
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
    QJsonArray list;
    for (const Wanted& each : wanted) list.append(QJsonObject{{"digest", QString::fromStdString(each.digest).toLower()}, {"names", strings(each.names)}});
    run("restore", {{"root", QString::fromStdString(edi::online::cache_root())}, {"wanted", list}, {"bound", static_cast<double>(web_read_bytes)}},
        [done](const QJsonObject& answer) {
            QStringList messages;
            for (const auto& digest : answer.value("damaged").toArray())
                messages.append(QCoreApplication::translate("OnlineSearch", "The kept copy of %1 in this browser was damaged; it is downloaded again")
                                    .arg(digest.toString().left(12)));
            if (done) done(messages);
        });
}

void publish(const std::vector<std::string>& digests, const Done& done) {
    run("publish", {{"root", QString::fromStdString(edi::online::cache_root())}, {"digests", strings(digests)}},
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
void publish(const std::vector<std::string>&, const Done& done) {
    if (done) done({});
}
void clear(const std::vector<std::string>&) {}
void evict() {}

}  // namespace edi_app::web_data_cache

#endif
