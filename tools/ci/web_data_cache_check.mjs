// SPDX-License-Identifier: BSD-3-Clause
// The browser's persistent data cache (app/src/web_data_cache.cpp, edi ADR-0130) in a real headless Chrome. Its page
// code, taken from the C++ source, is compiled with the pinned Emscripten and the app's file system flags (WasmFS), so
// it runs over the real memory file system, the origin private file system, IndexedDB and Web Locks. Each tab is a
// page; a reload is a new page.
//
//   node tools/ci/web_data_cache_check.mjs <chrome-headless-shell>     (em++ on PATH, or EMXX naming it)
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { createServer } from 'node:http';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, dirname } from 'node:path';
import { spawn, execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const chrome = process.argv[2];
if (!chrome) throw new Error('usage: web_data_cache_check.mjs <chrome-headless-shell>');

// The page code exactly as the app ships it, with a small C++ host around it.
const source = readFileSync(join(dirname(fileURLToPath(import.meta.url)), '../../app/src/web_data_cache.cpp'), 'utf8');
const from = source.indexOf('EM_JS_DEPS(edi_web_data_cache');
const to = source.indexOf('// clang-format on');
if (from < 0 || to < from) throw new Error('the page code was not found in web_data_cache.cpp');
const build = mkdtempSync(join(tmpdir(), 'edi-cache-build-'));
writeFileSync(join(build, 'host.cpp'), `#include <emscripten.h>
#include <cstdlib>
${source.slice(from, to)}
// clang-format on
EM_JS(void, edi_host_answer, (int job, const char* json), { globalThis.ediAnswer(job, UTF8ToString(json)); });
extern "C" EMSCRIPTEN_KEEPALIVE void edi_data_cache_answered(int job, char* json) { edi_host_answer(job, json); std::free(json); }
extern "C" EMSCRIPTEN_KEEPALIVE void edi_host_run(int job, const char* op, const char* args) { edi_data_cache_run(job, op, args); }
int main() { return 0; }
`);
// The app's file system flags (app/CMakeLists.txt): WasmFS, with the JavaScript FS kept.
execFileSync(process.env.EMXX || 'em++', [join(build, 'host.cpp'), '-O1', '-sWASMFS', '-sFORCE_FILESYSTEM', '-sEXIT_RUNTIME=0',
  '-sALLOW_MEMORY_GROWTH', '-sEXPORTED_RUNTIME_METHODS=ccall', '-o', join(build, 'host.js')], { stdio: 'inherit' });
const hostJs = readFileSync(join(build, 'host.js'));
const hostWasm = readFileSync(join(build, 'host.wasm'));

const page = `<!doctype html><script>
const waiting = new Map();
let next = 0;
globalThis.ediAnswer = (job, json) => { const r = waiting.get(job); waiting.delete(job); r(JSON.parse(json)); };
globalThis.ready = new Promise(resolve => { globalThis.Module = { onRuntimeInitialized: resolve }; });
globalThis.call = (op, args) => new Promise(resolve => { const job = ++next; waiting.set(job, resolve); Module.ccall('edi_host_run', null, ['number', 'string', 'string'], [job, op, JSON.stringify(args)]); });
globalThis.put = (p, text) => { FS.mkdirTree(p.slice(0, p.lastIndexOf('/'))); FS.writeFile(p, text); };
globalThis.has = p => { try { FS.stat(p); return true; } catch (e) { return false; } };
globalThis.text = p => { try { return (FS.stat(p).mode & 0o170000) === 0o100000 ? new TextDecoder().decode(FS.readFile(p)) : null; } catch (e) { return null; } };
const openDb = () => new Promise((resolve, reject) => {
  const r = indexedDB.open('edi-cache', 2);
  r.onupgradeneeded = () => { for (const [n, k] of [['entries', 'digest'], ['holds', 'tab'], ['meta', 'key'], ['garbage', 'folder']]) if (!r.result.objectStoreNames.contains(n)) r.result.createObjectStore(n, { keyPath: k }); };
  r.onsuccess = () => resolve(r.result); r.onerror = () => reject(r.error);
});
globalThis.store = (name, mode, act) => openDb().then(db => new Promise((resolve, reject) => {
  const t = db.transaction(name, mode); let v; Promise.resolve(act(t.objectStore(name))).then(x => { v = x; });
  t.oncomplete = () => { resolve(v); db.close(); }; t.onerror = () => reject(t.error);
}));
globalThis.record = digest => store('entries', 'readonly', s => new Promise(r => { const g = s.get(digest); g.onsuccess = () => r(g.result || null); }));
globalThis.folders = async () => { const root = await navigator.storage.getDirectory(); const c = await root.getDirectoryHandle('edi-cache', { create: true }); return c.getDirectoryHandle('files', { create: true }); };
globalThis.folderNames = async () => { const out = []; for await (const [name] of (await folders()).entries()) out.push(name); return out.sort(); };
globalThis.writeOpfs = async (folder, file, text) => {
  const d = await (await folders()).getDirectoryHandle(folder, { create: true });
  const w = await (await d.getFileHandle(file, { create: true })).createWritable(); await w.write(new TextEncoder().encode(text)); await w.close();
};
globalThis.sha = async text => Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256', new TextEncoder().encode(text)))).map(b => b.toString(16).padStart(2, '0')).join('');
globalThis.owned = async () => { await call('hold', { digests: [] }); await ediDataCache.own(); return ediDataCache.lock; };
globalThis.gate = () => { let open; const p = new Promise(r => { open = r; }); return { p, open }; };
</script><script src="host.js"></script>`;

const server = createServer((request, response) => {
  if (request.url.startsWith('/host.js')) { response.writeHead(200, { 'Content-Type': 'text/javascript' }); response.end(hostJs); return; }
  if (request.url.startsWith('/host.wasm')) { response.writeHead(200, { 'Content-Type': 'application/wasm' }); response.end(hostWasm); return; }
  response.writeHead(200, { 'Content-Type': 'text/html' });
  response.end(request.url.startsWith('/away') ? '<!doctype html><p>away</p>' : page);
});
await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
const url = `http://127.0.0.1:${server.address().port}/`;

const profile = mkdtempSync(join(tmpdir(), 'edi-cache-check-'));
const browser = spawn(chrome, ['--remote-debugging-port=0', `--user-data-dir=${profile}`, '--no-first-run', 'about:blank'],
                      { stdio: ['ignore', 'ignore', 'pipe'] });
const wsUrl = await new Promise((resolve, reject) => {
  let seen = '';
  browser.stderr.on('data', chunk => {
    seen += chunk;
    const found = seen.match(/DevTools listening on (ws:\/\/\S+)/);
    if (found) resolve(found[1]);
  });
  browser.on('exit', code => reject(new Error(`chrome exited ${code}: ${seen}`)));
});
const socket = new WebSocket(wsUrl);
await new Promise(resolve => socket.addEventListener('open', resolve));
let id = 0;
const replies = new Map();
socket.addEventListener('message', event => {
  const message = JSON.parse(event.data);
  if (message.id && replies.has(message.id)) {
    const { resolve, reject } = replies.get(message.id);
    replies.delete(message.id);
    message.error ? reject(new Error(JSON.stringify(message.error))) : resolve(message.result);
  }
});
const send = (method, params = {}, sessionId) => new Promise((resolve, reject) => {
  const n = ++id;
  replies.set(n, { resolve, reject });
  socket.send(JSON.stringify({ id: n, method, params, sessionId }));
});

async function ev(tab, code) {
  const result = await send('Runtime.evaluate', { expression: `(async () => { ${code} })()`, awaitPromise: true, returnByValue: true }, tab.sessionId);
  if (result.exceptionDetails) throw new Error(result.exceptionDetails.exception?.description || result.exceptionDetails.text);
  return result.result.value;
}
async function loaded(tab) {
  for (let i = 0; i < 200; ++i) {
    if (await ev(tab, `if (typeof ready === 'undefined') return false; await ready; return true;`).catch(() => false)) return tab;
    await new Promise(r => setTimeout(r, 50));
  }
  throw new Error('the page did not load');
}
async function open() {
  const { targetId } = await send('Target.createTarget', { url });
  const { sessionId } = await send('Target.attachToTarget', { targetId, flatten: true });
  return loaded({ targetId, sessionId });
}
const close = tab => send('Target.closeTarget', { targetId: tab.targetId });
const digestOf = text => createHash('sha256').update(text).digest('hex');
const passed = [];
// EDI_CACHE_CHECK_ONLY=<text> runs only the cases whose names contain it (to try one case against older code).
const only = process.env.EDI_CACHE_CHECK_ONLY;
async function check(name, run) {
  if (only && !name.includes(only)) return;
  await run();
  passed.push(name);
  console.log(`ok - ${name}`);
}
// Waits in the page until no tab lock but this page's own is held (a closed tab's locks go shortly after it).
const othersGone = `for (let i = 0; i < 100; ++i) {
    if (!(await navigator.locks.query()).held.some(l => l.name.startsWith('edi-tab:') && l.name !== ediDataCache.lock)) break;
    await new Promise(r => setTimeout(r, 50)); }`;
const waitStage = lock => `for (let i = 0; i < 200; ++i) { if ((await folderNames()).some(n => n.startsWith(${JSON.stringify(lock)} + '-'))) break; await new Promise(r => setTimeout(r, 25)); }`;

// Expected bytes and digests come from literals here and Node's own SHA-256, never from the code under check.
const X = 'series bytes '.repeat(100), T = 'block table of X', Y = 'other series '.repeat(90);
const D1 = digestOf(X), TB = digestOf(T), D2 = digestOf(Y), D4 = digestOf('four');
const LIST = `m1.xye\t${digestOf('one')}\nm2.xye\t${digestOf('two')}\n`, D3 = digestOf(LIST);
const E1 = `{ digest: '${D1}', names: ['a.h5'], blocks: '${TB}' }`, E2 = `{ digest: '${D2}', names: ['c.h5'] }`;
const E3 = `{ digest: '${D3}', names: [], folder: true }`, E4 = `{ digest: '${D4}', names: ['d.h5'] }`;
const bound = 50e6;

try {
  await check('the page runs on the pinned WasmFS file system, which has no legacy isFile or isDir', async () => {
    const a = await open();
    assert.deepEqual(await ev(a, `return [typeof FS.stat, typeof FS.isFile, typeof FS.isDir];`), ['function', 'undefined', 'undefined']);
    await close(a);
  });

  await check('a reload restores a file and its block table, never a sparse copy', async () => {
    const a = await open();
    const answer = await ev(a, `await owned();
      put('/c/data/${D1}/a.h5', ${JSON.stringify(X)}); put('/c/data/${D1}/a.h5.blocks', ${JSON.stringify(T)});
      put('/c/data/${D1}/.blocks-a.h5', 'sparse'); put('/c/data/${D2}/c.h5', ${JSON.stringify(Y)});
      await call('hold', { digests: ['${D1}', '${D2}'] });
      return call('publish', { root: '/c', bound: ${bound}, entries: [${E1}, ${E2}] });`);
    assert.deepEqual(answer.sessionOnly, []);
    await close(a);
    const b = await open();
    const got = await ev(b, `await owned(); await call('hold', { digests: ['${D1}'] });
      const r = await call('restore', { root: '/c', wanted: [${E1}], bound: ${bound} });
      return { r, file: text('/c/data/${D1}/a.h5'), table: text('/c/data/${D1}/a.h5.blocks'), sparse: has('/c/data/${D1}/.blocks-a.h5'),
               files: (await record('${D1}')).files.map(f => f.name).sort() };`);
    assert.deepEqual(got.r.restored, [D1]);
    assert.equal(got.file, X);
    assert.equal(got.table, T);
    assert.equal(got.sparse, false);
    assert.deepEqual(got.files, ['a.h5', 'a.h5.blocks']);
    await close(b);
  });

  await check('a file whose bytes do not hash to its link is not kept', async () => {
    const a = await open();
    const got = await ev(a, `await owned(); put('/c/data/${D4}/d.h5', 'fours'); await call('hold', { digests: ['${D4}'] });
      const r = await call('publish', { root: '/c', bound: ${bound}, entries: [${E4}] }); return { r, rec: await record('${D4}') };`);
    assert.equal(got.rec, null);
    await close(a);
  });

  await check('two links to the same bytes under different names each get their own file, charged while in memory', async () => {
    const c = await open();
    const got = await ev(c, `await owned(); await call('hold', { digests: ['${D1}'] });
      const r = await call('restore', { root: '/c', wanted: [${E1}, { digest: '${D1}', names: ['b.h5'], blocks: '${TB}' }], bound: ${bound} });
      return { r, a: text('/c/data/${D1}/a.h5'), b: text('/c/data/${D1}/b.h5'), bt: text('/c/data/${D1}/b.h5.blocks'), reserved: ediDataCache.reserved };`);
    assert.equal(got.a, X);
    assert.equal(got.b, X);
    assert.equal(got.bt, T);
    assert.equal(got.reserved, 2 * (X.length + T.length));
    // Still in memory: still charged, held or not.
    assert.equal(await ev(c, `await call('hold', { digests: [] }); return ediDataCache.reserved;`), 2 * (X.length + T.length));
    // Gone from memory (the memory cache's upkeep): no longer charged.
    assert.equal(await ev(c, `ediDataCache.removeMemory('/c/data/${D1}'); await call('hold', { digests: [] }); return ediDataCache.reserved;`), 0);
    await close(c);
  });

  await check('two restores that fit alone but not together: the first to reserve restores, the other is refused', async () => {
    const d = await open();
    const got = await ev(d, `await owned(); await call('hold', { digests: ['${D1}', '${D2}'] });
      return call('restore', { root: '/c', wanted: [${E1}, ${E2}], bound: ${2 * X.length + T.length + 10} });`);
    assert.equal(got.restored.length, 1);
    assert.equal(got.tooLarge.length, 1);
    await close(d);
  });

  await check('a byte changed in a kept copy is refused, and the copy goes', async () => {
    const e = await open();
    const got = await ev(e, `await owned(); await call('hold', { digests: ['${D2}'] });
      const before = await record('${D2}');
      await writeOpfs(before.folder, 'f0', ${JSON.stringify('X' + Y.slice(1))});
      const r = await call('restore', { root: '/c', wanted: [${E2}], bound: ${bound} });
      return { r, present: has('/c/data/${D2}'), after: await record('${D2}'), folders: await folderNames(), folder: before.folder };`);
    assert.deepEqual(got.r.damaged, [D2]);
    assert.equal(got.present, false);
    assert.equal(got.after, null);
    assert.equal(got.folders.includes(got.folder), false);
    await close(e);
  });

  await check('a kept file grown past its recorded size is refused before it is read', async () => {
    const e = await open();
    const got = await ev(e, `await owned(); put('/c/data/${D4}/d.h5', 'four'); await call('hold', { digests: ['${D4}'] });
      await call('publish', { root: '/c', bound: ${bound}, entries: [${E4}] });
      ediDataCache.removeMemory('/c/data/${D4}');
      const rec = await record('${D4}');
      await writeOpfs(rec.folder, 'f0', 'four'.repeat(250000));
      let reads = 0; const buffer = File.prototype.arrayBuffer; File.prototype.arrayBuffer = function () { ++reads; return buffer.call(this); };
      const r = await call('restore', { root: '/c', wanted: [${E4}], bound: 100 });
      File.prototype.arrayBuffer = buffer;
      return { r, reads, present: has('/c/data/${D4}'), reserved: ediDataCache.reserved };`);
    assert.deepEqual(got.r.damaged, [D4]);
    assert.equal(got.reads, 0);
    assert.equal(got.present, false);
    assert.equal(got.reserved, 0);
    await close(e);
  });

  await check('a linked folder is kept only with its list, and comes back with every member and its list or none of it', async () => {
    const f = await open();
    const partial = await ev(f, `await owned(); put('/c/data/${D3}/m1.xye', 'one'); put('/c/data/${D3}/m2.xye', 'two'); put('/c/data/${D3}/stray', 'x');
      await call('hold', { digests: ['${D3}'] }); await call('publish', { root: '/c', bound: ${bound}, entries: [${E3}] }); return record('${D3}');`);
    assert.equal(partial, null);
    const rec = await ev(f, `put('/c/data/${D3}.files', ${JSON.stringify(LIST)}); await call('publish', { root: '/c', bound: ${bound}, entries: [${E3}] });
      return (await record('${D3}')).files.map(f => f.name).sort();`);
    assert.deepEqual(rec, ['', 'm1.xye', 'm2.xye']);
    await close(f);
    const g = await open();
    const got = await ev(g, `await owned(); await call('hold', { digests: ['${D3}'] });
      const r = await call('restore', { root: '/c', wanted: [${E3}], bound: ${bound} });
      return { r, m1: text('/c/data/${D3}/m1.xye'), m2: text('/c/data/${D3}/m2.xye'), list: text('/c/data/${D3}.files'), stray: has('/c/data/${D3}/stray') };`);
    assert.deepEqual(got.r.restored, [D3]);
    assert.deepEqual([got.m1, got.m2, got.list, got.stray], ['one', 'two', LIST, false]);
    await close(g);
    const h = await open();
    const none = await ev(h, `await owned(); await call('hold', { digests: ['${D3}'] });
      const rec = await record('${D3}'); const m2 = rec.files.find(f => f.name === 'm2.xye');
      await writeOpfs(rec.folder, m2.file, 'tw0');
      const r = await call('restore', { root: '/c', wanted: [${E3}], bound: ${bound} });
      return { r, dir: has('/c/data/${D3}'), list: has('/c/data/${D3}.files'), reserved: ediDataCache.reserved };`);
    assert.deepEqual(none.r.damaged, [D3]);
    assert.deepEqual([none.dir, none.list, none.reserved], [false, false, 0]);
    await close(h);
  });

  await check('a list that cannot follow its folder takes the folder back, and nothing stays charged', async () => {
    const f = await open();
    await ev(f, `await owned(); put('/c/data/${D3}/m1.xye', 'one'); put('/c/data/${D3}/m2.xye', 'two'); put('/c/data/${D3}.files', ${JSON.stringify(LIST)});
      await call('hold', { digests: ['${D3}'] }); return call('publish', { root: '/c', bound: ${bound}, entries: [${E3}] });`);
    await close(f);
    const g = await open();
    const got = await ev(g, `await owned(); await call('hold', { digests: ['${D3}'] });
      const rename = FS.rename; FS.rename = (a, b) => { if (b.endsWith('.files')) throw new Error('no room'); return rename(a, b); };
      const r = await call('restore', { root: '/c', wanted: [${E3}], bound: ${bound} }); FS.rename = rename;
      return { r, dir: has('/c/data/${D3}'), list: has('/c/data/${D3}.files'), reserved: ediDataCache.reserved, left: FS.readdir('/c').filter(n => n.startsWith('.restore')) };`);
    assert.deepEqual(got.r.restored, []);
    assert.deepEqual([got.dir, got.list, got.reserved, got.left], [false, false, 0, []]);
    await close(g);
  });

  await check('a second name that cannot be added takes back the names added before it', async () => {
    const g = await open();
    const got = await ev(g, `await owned(); await call('hold', { digests: ['${D1}'] });
      put('/c/data/${D1}/a.h5', ${JSON.stringify(X)});
      const rename = FS.rename; FS.rename = (a, b) => { if (b.endsWith('b.h5.blocks')) throw new Error('no room'); return rename(a, b); };
      const r = await call('restore', { root: '/c', wanted: [{ digest: '${D1}', names: ['b.h5'], blocks: '${TB}' }], bound: ${bound} }); FS.rename = rename;
      return { r, a: has('/c/data/${D1}/a.h5'), at: has('/c/data/${D1}/a.h5.blocks'), b: has('/c/data/${D1}/b.h5'), reserved: ediDataCache.reserved };`);
    assert.deepEqual(got.r.restored, []);
    assert.deepEqual([got.a, got.at, got.b, got.reserved], [true, false, false, 0]);
    await close(g);
  });

  await check('Clear keeps what another live tab holds; closing that tab releases it', async () => {
    const holder = await open();
    await ev(holder, `await owned(); return call('hold', { digests: ['${D1}'] });`);
    const other = await open();
    await ev(other, `await owned(); return call('clear', { keep: [] });`);
    assert.notEqual(await ev(other, `return record('${D1}');`), null);
    await close(holder);
    assert.equal(await ev(other, `${othersGone} await call('clear', { keep: [] }); return record('${D1}');`), null);
    await close(other);
  });

  await check('a project closed in a tab that stays open no longer keeps its entry from Clear in another tab', async () => {
    const holder = await open();
    await ev(holder, `await owned(); put('/c/data/${D2}/c.h5', ${JSON.stringify(Y)}); await call('hold', { digests: ['${D2}'] });
      return call('publish', { root: '/c', bound: ${bound}, entries: [${E2}] });`);
    const other = await open();
    await ev(other, `await owned(); return call('clear', { keep: [] });`);
    assert.notEqual(await ev(other, `return record('${D2}');`), null);
    // The project's close publishes the tab's new union of holds, here none.
    await ev(holder, `return call('hold', { digests: [] });`);
    assert.equal(await ev(other, `await call('clear', { keep: [] }); return record('${D2}');`), null);
    await close(other);
    await close(holder);
  });

  await check('eviction removes the least recently used unheld entry and never a held one', async () => {
    const j = await open();
    const got = await ev(j, `await owned();
      put('/c/data/${D1}/a.h5', ${JSON.stringify(X)}); put('/c/data/${D2}/c.h5', ${JSON.stringify(Y)});
      await call('hold', { digests: ['${D1}', '${D2}'] });
      await call('publish', { root: '/c', bound: ${bound}, entries: [${E1}] }); await call('publish', { root: '/c', bound: ${bound}, entries: [${E2}] });
      await call('hold', { digests: ['${D2}'] });
      ediDataCache.limit = ${Y.length + 1};
      await call('evict', {});
      return { d1: await record('${D1}'), d2: await record('${D2}') };`);
    assert.equal(got.d1, null);
    assert.notEqual(got.d2, null);
    await close(j);
  });

  await check('a copy staged before Clear cannot commit after it, and its stage goes', async () => {
    const k = await open();
    const blocker = await open();
    await ev(k, `await owned(); put('/c/data/${D1}/a.h5', ${JSON.stringify(X)}); await call('hold', { digests: ['${D1}'] });`);
    const lock = await ev(k, `return ediDataCache.lock;`);
    await ev(blocker, `await owned(); globalThis.release = await new Promise(granted => navigator.locks.request('edi-cache', { mode: 'exclusive' }, () => new Promise(r => granted(r))));`);
    await ev(k, `globalThis.publishing = call('publish', { root: '/c', bound: ${bound}, entries: [${E1}] });`);
    await ev(blocker, `${waitStage(lock)}
      await store('meta', 'readwrite', s => { const g = s.get('generation'); g.onsuccess = () => s.put({ key: 'generation', value: (g.result ? g.result.value : 0) + 1 }); });
      release();`);
    const got = await ev(k, `await publishing; return { rec: await record('${D1}'), folders: await folderNames() };`);
    assert.equal(got.rec, null);
    assert.equal(got.folders.some(n => n.startsWith(`${lock}-`)), false);
    await close(blocker);
    await close(k);
  });

  await check('a table-only copy that waited cannot replace a whole copy committed meanwhile', async () => {
    const a = await open();
    const b = await open();
    const lock = await ev(a, `return owned();`);
    await ev(a, `put('/c/data/${D1}/a.h5.blocks', ${JSON.stringify(T)}); await call('hold', { digests: ['${D1}'] });
      globalThis.g = gate(); const locked = ediDataCache.locked;
      ediDataCache.locked = (mode, body) => mode === 'exclusive' ? g.p.then(() => locked(mode, body)) : locked(mode, body);
      globalThis.publishing = call('publish', { root: '/c', bound: ${bound}, entries: [${E1}] });
      ${waitStage(lock)}`);
    await ev(b, `await owned(); put('/c/data/${D1}/a.h5', ${JSON.stringify(X)}); put('/c/data/${D1}/a.h5.blocks', ${JSON.stringify(T)});
      await call('hold', { digests: ['${D1}'] }); return call('publish', { root: '/c', bound: ${bound}, entries: [${E1}] });`);
    const whole = await ev(b, `return record('${D1}');`);
    assert.equal(whole.whole, true);
    const got = await ev(a, `g.open(); await publishing; return { rec: await record('${D1}'), stages: (await folderNames()).filter(n => n.startsWith('${lock}-')) };`);
    assert.equal(got.rec.folder, whole.folder);
    assert.equal(got.rec.whole, true);
    assert.deepEqual(got.stages, []);
    await close(b);
    await close(a);
  });

  await check('a whole copy replaces a table-only one; an old folder that cannot be removed then is swept later', async () => {
    const v = await open();
    const got = await ev(v, `await owned(); await call('hold', { digests: ['${D4}'] });
      await store('entries', 'readwrite', s => s.delete('${D4}'));
      const table = { digest: '${D4}', names: ['d.h5'], blocks: await sha('table of four') };
      put('/c/data/${D4}/d.h5.blocks', 'table of four');
      await call('publish', { root: '/c', bound: ${bound}, entries: [table] });
      const old = await record('${D4}');
      put('/c/data/${D4}/d.h5', 'four');
      const remove = ediDataCache.removeFolder;
      ediDataCache.removeFolder = name => name === old.folder ? Promise.reject(new Error('busy')) : remove(name);
      await call('publish', { root: '/c', bound: ${bound}, entries: [table] }); ediDataCache.removeFolder = remove;
      const now = await record('${D4}'); const kept = (await folderNames()).includes(old.folder);
      await ediDataCache.locked('exclusive', () => ediDataCache.sweep(ediDataCache.epoch));
      return { oldWhole: old.whole, old: old.folder, now: now.folder, whole: now.whole, kept, swept: !(await folderNames()).includes(old.folder) };`);
    assert.equal(got.oldWhole, false);
    assert.notEqual(got.now, got.old);
    assert.equal(got.whole, true);
    assert.equal(got.kept, true);
    assert.equal(got.swept, true);
    await close(v);
  });

  await check('a commit that fails before it completes keeps the old record and removes the stage', async () => {
    const u = await open();
    const got = await ev(u, `const lock = await owned(); await call('hold', { digests: ['${D2}'] });
      await store('entries', 'readwrite', s => s.delete('${D2}'));
      const table = { digest: '${D2}', names: ['c.h5'], blocks: await sha('table of Y') };
      put('/c/data/${D2}/c.h5.blocks', 'table of Y'); await call('publish', { root: '/c', bound: ${bound}, entries: [table] });
      const old = await record('${D2}');
      put('/c/data/${D2}/c.h5', ${JSON.stringify(Y)});
      const tx = ediDataCache.tx;
      ediDataCache.tx = (stores, mode, body) => mode === 'readwrite' && stores.includes('garbage') && stores.includes('meta') ? tx(stores, mode, async t => { await body(t); throw new Error('quota'); }) : tx(stores, mode, body);
      const r = await call('publish', { root: '/c', bound: ${bound}, entries: [table] }); ediDataCache.tx = tx;
      return { r, old: old.folder, rec: await record('${D2}'), stages: (await folderNames()).filter(n => n.startsWith(lock + '-') && n !== old.folder) };`);
    assert.deepEqual(got.r.sessionOnly, [D2]);
    assert.equal(got.rec.folder, got.old);
    assert.equal(got.rec.whole, false);
    assert.deepEqual(got.stages, []);
    await close(u);
  });

  await check('a stage and the holds of a closed tab are swept at the next start; those of a live tab are not', async () => {
    const m = await open();
    const lock = await ev(m, `const lock = await owned(); await writeOpfs('edi-tab:deadbeef.1-77', 'f0', 'partial'); await writeOpfs(lock + '-88', 'f0', 'live');
      await store('holds', 'readwrite', s => s.put({ tab: 'deadbeef', lock: 'edi-tab:deadbeef.1', digests: ['${D1}'] })); return lock;`);
    const n = await open();
    const { names, tabs } = await ev(n, `await owned();
      const holdTabs = () => store('holds', 'readonly', s => new Promise(r => { const g = s.getAll(); g.onsuccess = () => r(g.result.map(h => h.tab)); }));
      // The sweep removes folders before committing the stale holds transaction.
      for (let i = 0; i < 100; ++i) {
        if (!(await folderNames()).includes('edi-tab:deadbeef.1-77') && !(await holdTabs()).includes('deadbeef')) break;
        await new Promise(r => setTimeout(r, 25));
      }
      return { names: await folderNames(), tabs: await holdTabs() };`);
    assert.equal(names.includes('edi-tab:deadbeef.1-77'), false);
    assert.equal(names.includes(`${lock}-88`), true);
    assert.equal(tabs.includes('deadbeef'), false);
    assert.equal(tabs.includes(await ev(m, `return ediDataCache.tab;`)), true);
    await close(n);
    await close(m);
  });

  await check('a full storage keeps the entry for this session only and leaves nothing in it', async () => {
    const o = await open();
    const got = await ev(o, `navigator.storage.estimate = async () => ({ quota: 1000, usage: 999 }); await owned();
      put('/c/data/${D4}/d.h5', 'four'); await call('hold', { digests: ['${D4}'] });
      await store('entries', 'readwrite', s => s.delete('${D4}'));
      const r = await call('publish', { root: '/c', bound: ${bound}, entries: [${E4}] });
      return { r, rec: await record('${D4}'), stages: (await folderNames()).filter(n => n.startsWith(ediDataCache.lock + '-')) };`);
    assert.deepEqual(got.r.sessionOnly, [D4]);
    assert.equal(got.rec, null);
    assert.deepEqual(got.stages, []);
    await close(o);
  });

  await check('a record replaced while a restore waits for the lock is the one restored and checked', async () => {
    const p = await open();
    await ev(p, `await owned(); put('/c/data/${D1}/a.h5', ${JSON.stringify(X)}); await call('hold', { digests: ['${D1}'] }); return call('publish', { root: '/c', bound: ${bound}, entries: [${E1}] });`);
    const q = await open();
    await ev(q, `await owned(); await call('hold', { digests: ['${D1}'] });`);
    await ev(p, `globalThis.release = await new Promise(granted => navigator.locks.request('edi-cache', { mode: 'exclusive' }, () => new Promise(r => granted(r))));`);
    await ev(q, `globalThis.restoring = call('restore', { root: '/c', wanted: [${E1}], bound: ${bound} });`);
    // A different record under the same digest stands in for a replacement: the restore must take that one.
    await ev(p, `await writeOpfs('edi-tab:replacer.1-55', 'f0', ${JSON.stringify(Y)});
      const old = await record('${D1}'); const digest = await sha(${JSON.stringify(Y)});
      await store('entries', 'readwrite', s => s.put({ digest: '${D1}', folder: 'edi-tab:replacer.1-55', generation: old.generation, used: Date.now(), whole: true,
        files: [{ name: 'a.h5', ledger: false, size: ${Y.length}, sha: digest, file: 'f0' }] }));
      release();`);
    const got = await ev(q, `const r = await restoring; return { r, file: text('/c/data/${D1}/a.h5') };`);
    assert.deepEqual(got.r.restored, [D1]);
    assert.equal(got.file, Y);
    await close(q);
    await close(p);
  });

  await check('a frozen tab keeps its holds', async () => {
    const r = await open();
    await ev(r, `await owned(); put('/c/data/${D2}/c.h5', ${JSON.stringify(Y)}); await call('hold', { digests: ['${D2}'] }); return call('publish', { root: '/c', bound: ${bound}, entries: [${E2}] });`);
    await send('Page.enable', {}, r.sessionId);
    await send('Page.setWebLifecycleState', { state: 'frozen' }, r.sessionId);
    const s = await open();
    await ev(s, `await owned(); return call('clear', { keep: [] });`);
    assert.notEqual(await ev(s, `return record('${D2}');`), null);
    await send('Page.setWebLifecycleState', { state: 'active' }, r.sessionId);
    await close(s);
    await close(r);
  });

  await check('a page shown again from the back/forward cache takes a new tab lock, and work queued before does not act', async () => {
    const t = await open();
    const blocker = await open();
    await ev(t, `await owned(); put('/c/data/${D4}/d.h5', 'four'); await call('hold', { digests: ['${D4}'] }); return call('publish', { root: '/c', bound: ${bound}, entries: [${E4}] });`);
    await ev(blocker, `globalThis.release = await new Promise(granted => navigator.locks.request('edi-cache', { mode: 'exclusive' }, () => new Promise(r => granted(r))));`);
    const first = await ev(t, `const first = ediDataCache.lock;
      globalThis.clearing = call('clear', { keep: [] }); globalThis.unholding = call('hold', { digests: [] });
      await new Promise(r => setTimeout(r, 100));
      dispatchEvent(new PageTransitionEvent('pageshow', { persisted: true }));
      return first;`);
    await ev(blocker, `release();`);
    const after = await ev(t, `await clearing; await unholding; const epoch = await ediDataCache.own();
      const holds = await store('holds', 'readonly', s => new Promise(r => { const g = s.get(ediDataCache.tab); g.onsuccess = () => r(g.result); }));
      return { second: ediDataCache.lock, epoch, holds, rec: await record('${D4}') };`);
    assert.notEqual(after.second, first);
    assert.equal(after.epoch, 2);
    assert.equal(after.holds.lock, after.second);
    // The Clear queued in the first epoch did not run in the second, so the unheld entry is still kept.
    assert.notEqual(after.rec, null);
    await close(blocker);
    await close(t);
  });

  await check('a real history round trip leaves no hold of the old page standing', async () => {
    const t = await open();
    const other = await open();
    const first = await ev(t, `await owned(); await call('hold', { digests: ['${D4}'] }); return ediDataCache.lock;`);
    await send('Page.enable', {}, t.sessionId);
    await send('Page.navigate', { url: url + 'away' }, t.sessionId);
    await new Promise(r => setTimeout(r, 500));
    const { entries, currentIndex } = await send('Page.getNavigationHistory', {}, t.sessionId);
    await send('Page.navigateToHistoryEntry', { entryId: entries[currentIndex - 1].id }, t.sessionId);
    await new Promise(r => setTimeout(r, 300));
    await loaded(t);
    const state = await ev(t, `return { kept: !!globalThis.ediDataCache, lock: globalThis.ediDataCache ? ediDataCache.lock : null };`);
    const held = await ev(other, `await owned(); ${othersGone.replace("l.name !== ediDataCache.lock", `l.name === ${JSON.stringify(first)}`)} return (await navigator.locks.query()).held.map(l => l.name);`);
    if (state.kept) {
      assert.notEqual(state.lock, first);
      console.log('  (shown from the back/forward cache under a new lock)');
    } else {
      assert.equal(held.includes(first), false);
      console.log('  (loaded anew: the old page and its lock are gone)');
    }
    await close(other);
    await close(t);
  });

  await check('a tab lock that cannot be had answers every waiting call, and the page keeps its cache in memory', async () => {
    const w = await open();
    const got = await ev(w, `const request = navigator.locks.request.bind(navigator.locks);
      navigator.locks.request = (name, ...rest) => name.startsWith('edi-tab:') ? Promise.reject(new Error('refused')) : request(name, ...rest);
      const r = await Promise.race([call('restore', { root: '/c', wanted: [${E4}], bound: ${bound} }), new Promise(r => setTimeout(() => r('hung'), 3000))]);
      const p = await call('publish', { root: '/c', bound: ${bound}, entries: [${E4}] });
      return { r, p };`);
    assert.equal(got.r.disabled, true);
    assert.equal(got.p.disabled, true);
    await close(w);
  });

  await check('a first hold that cannot be written answers every waiting call, and the page keeps its cache in memory', async () => {
    const w = await open();
    const got = await ev(w, `const put = IDBObjectStore.prototype.put;
      IDBObjectStore.prototype.put = function (value) { if (this.name === 'holds') throw new DOMException('full', 'QuotaExceededError'); return put.call(this, value); };
      const r = await Promise.race([call('restore', { root: '/c', wanted: [${E4}], bound: ${bound} }), new Promise(r => setTimeout(() => r('hung'), 3000))]);
      IDBObjectStore.prototype.put = put;
      return { r, h: await call('hold', { digests: ['${D4}'] }) };`);
    assert.equal(got.r.disabled, true);
    assert.equal(got.h.disabled, true);
    await close(w);
  });

  await check('a later hold that cannot be written leaves the page session only, and a restore does not run on the old hold', async () => {
    const w = await open();
    const got = await ev(w, `await owned(); const put = IDBObjectStore.prototype.put;
      IDBObjectStore.prototype.put = function (value) { if (this.name === 'holds') throw new DOMException('full', 'QuotaExceededError'); return put.call(this, value); };
      const h = await call('hold', { digests: ['${D4}'] });
      IDBObjectStore.prototype.put = put;
      const lock = ediDataCache.lock;
      return { h, r: await call('restore', { root: '/c', wanted: [${E4}], bound: ${bound} }), held: (await navigator.locks.query()).held.some(l => l.name === lock) };`);
    assert.equal(got.h.disabled, true);
    assert.equal(got.r.disabled, true);
    // Its holds no longer count for other tabs.
    assert.equal(got.held, false);
    await close(w);
  });

  await check('holds changed while the first holds write runs are written before the page owns its epoch', async () => {
    const w = await open();
    const got = await ev(w, `globalThis.first = call('hold', { digests: [] });
      const C = ediDataCache, tx = C.tx; let once = true;
      C.tx = (stores, mode, body) => {
        if (once && stores.length === 1 && stores[0] === 'holds' && mode === 'readwrite') {
          once = false;
          return tx(stores, mode, t => { body(t); return call('hold', { digests: ['${D4}'] }); });
        }
        return tx(stores, mode, body);
      };
      await first; await C.own(); C.tx = tx;
      return store('holds', 'readonly', s => new Promise(r => { const g = s.get(C.tab); g.onsuccess = () => r(g.result.digests); }));`);
    assert.deepEqual(got, [D4]);
    await close(w);
  });

  await check('a Clear already holding the lock when a back/forward epoch begins changes nothing', async () => {
    const t = await open();
    await ev(t, `await owned(); put('/c/data/${D4}/d.h5', 'four'); await call('hold', { digests: ['${D4}'] });
      await call('publish', { root: '/c', bound: ${bound}, entries: [${E4}] }); await call('hold', { digests: [] });`);
    const got = await ev(t, `const C = ediDataCache, heldLocks = C.heldLocks; globalThis.g = gate(); let entered;
      const inside = new Promise(r => { entered = r; });
      C.heldLocks = async () => { entered(); await g.p; return heldLocks(); };
      const clearing = call('clear', { keep: [] });
      await inside; C.heldLocks = heldLocks;
      dispatchEvent(new PageTransitionEvent('pageshow', { persisted: true }));
      g.open(); const answer = await clearing; await C.own();
      return { answer, rec: await record('${D4}'), epoch: C.epoch };`);
    assert.equal(got.epoch, 2);
    assert.notEqual(got.rec, null);
    await close(t);
  });

  await check('a replaced folder whose removal fails twice keeps its marker until a removal succeeds', async () => {
    const v = await open();
    const got = await ev(v, `await owned(); await call('hold', { digests: ['${D2}'] });
      await store('entries', 'readwrite', s => s.delete('${D2}'));
      ediDataCache.removeMemory('/c/data/${D2}');
      const table = { digest: '${D2}', names: ['c.h5'], blocks: await sha('table two') };
      put('/c/data/${D2}/c.h5.blocks', 'table two'); await call('publish', { root: '/c', bound: ${bound}, entries: [table] });
      const old = (await record('${D2}')).folder;
      put('/c/data/${D2}/c.h5', ${JSON.stringify(Y)});
      const remove = ediDataCache.removeFolder;
      ediDataCache.removeFolder = name => name === old ? Promise.reject(new Error('busy')) : remove(name);
      await call('publish', { root: '/c', bound: ${bound}, entries: [table] });
      await ediDataCache.locked('exclusive', () => ediDataCache.sweep(ediDataCache.epoch));
      const marked = await store('garbage', 'readonly', s => new Promise(r => { const g = s.get(old); g.onsuccess = () => r(!!g.result); }));
      const still = (await folderNames()).includes(old);
      ediDataCache.removeFolder = remove;
      await ediDataCache.locked('exclusive', () => ediDataCache.sweep(ediDataCache.epoch));
      return { marked, still, gone: !(await folderNames()).includes(old),
               cleared: await store('garbage', 'readonly', s => new Promise(r => { const g = s.get(old); g.onsuccess = () => r(!g.result); })) };`);
    assert.deepEqual([got.marked, got.still, got.gone, got.cleared], [true, true, true, true]);
    await close(v);
  });

  await check('an evicted folder whose removal fails is marked and removed by a later sweep', async () => {
    const j = await open();
    const got = await ev(j, `await owned(); put('/c/data/${D4}/d.h5', 'four'); await call('hold', { digests: ['${D4}'] });
      await store('entries', 'readwrite', s => s.delete('${D4}'));
      await call('publish', { root: '/c', bound: ${bound}, entries: [${E4}] }); await call('hold', { digests: [] });
      const folder = (await record('${D4}')).folder;
      const remove = ediDataCache.removeFolder, limit = ediDataCache.limit;
      ediDataCache.removeFolder = name => name === folder ? Promise.reject(new Error('busy')) : remove(name);
      ediDataCache.limit = 0; await call('evict', {}); ediDataCache.limit = limit;
      const kept = (await folderNames()).includes(folder);
      ediDataCache.removeFolder = remove;
      await ediDataCache.locked('exclusive', () => ediDataCache.sweep(ediDataCache.epoch));
      return { rec: await record('${D4}'), kept, gone: !(await folderNames()).includes(folder) };`);
    assert.equal(got.rec, null);
    assert.equal(got.kept, true);
    assert.equal(got.gone, true);
    await close(j);
  });

  await check('a link naming another block table for the same bytes gets the bytes, never the other table', async () => {
    const TA = 'table AAAA', TBB = 'table BBBB';
    const a = await open();
    const got = await ev(a, `await owned(); await call('hold', { digests: ['${D1}'] });
      await store('entries', 'readwrite', s => s.delete('${D1}'));
      ediDataCache.removeMemory('/c/data/${D1}');
      put('/c/data/${D1}/a.h5', ${JSON.stringify(X)}); put('/c/data/${D1}/a.h5.blocks', '${TA}');
      await call('publish', { root: '/c', bound: ${bound}, entries: [{ digest: '${D1}', names: ['a.h5'], blocks: '${digestOf(TA)}' }] });
      ediDataCache.removeMemory('/c/data/${D1}');
      const r = await call('restore', { root: '/c', bound: ${bound}, wanted: [{ digest: '${D1}', names: ['b.h5'], blocks: '${digestOf(TBB)}' }] });
      const restored = { r, body: text('/c/data/${D1}/b.h5'), table: has('/c/data/${D1}/b.h5.blocks') };
      // The same name and size under the other table's digest is another entry, not the one kept.
      ediDataCache.removeMemory('/c/data/${D1}');
      put('/c/data/${D1}/a.h5', ${JSON.stringify(X)}); put('/c/data/${D1}/a.h5.blocks', '${TBB}');
      await call('publish', { root: '/c', bound: ${bound}, entries: [{ digest: '${D1}', names: ['a.h5'], blocks: '${digestOf(TBB)}' }] });
      return { restored, table: (await record('${D1}')).files.find(f => f.name === 'a.h5.blocks').sha };`);
    assert.deepEqual(got.restored.r.restored, [D1]);
    assert.equal(got.restored.body, X);
    assert.equal(got.restored.table, false);
    assert.equal(got.table, digestOf(TBB));
    await close(a);
  });

  await check('three restores of one digest install each file once, charged once', async () => {
    const c = await open();
    const got = await ev(c, `await owned(); await call('hold', { digests: ['${D1}'] });
      ediDataCache.removeMemory('/c/data/${D1}'); ediDataCache.retire();
      const r = await call('restore', { root: '/c', bound: ${bound}, wanted: [
        { digest: '${D1}', names: ['a.h5'] }, { digest: '${D1}', names: ['a.h5'] }, { digest: '${D1}', names: ['e.h5'] }] });
      return { r, names: FS.readdir('/c/data/${D1}').filter(n => n[0] !== '.').sort(), reserved: ediDataCache.reserved };`);
    assert.deepEqual(got.r.restored, [D1]);
    assert.deepEqual(got.names, ['a.h5', 'e.h5']);
    assert.equal(got.reserved, 2 * X.length);
    await close(c);
  });

  await check('an entry a reload could not bring back within the tab bound is not kept, and the page says so', async () => {
    const o = await open();
    const got = await ev(o, `await owned(); put('/c/data/${D2}/c.h5', ${JSON.stringify(Y)}); await call('hold', { digests: ['${D2}'] });
      await store('entries', 'readwrite', s => s.delete('${D2}'));
      const r = await call('publish', { root: '/c', bound: ${2 * Y.length - 1}, entries: [${E2}] });
      return { r, rec: await record('${D2}') };`);
    assert.deepEqual(got.r.tooLarge, [D2]);
    assert.equal(got.rec, null);
    await close(o);
  });

  await check('an epoch that begins while a Clear transaction is reading makes it change nothing', async () => {
    const t = await open();
    const got = await ev(t, `await owned(); put('/c/data/${D4}/d.h5', 'four'); await call('hold', { digests: ['${D4}'] });
      await store('entries', 'readwrite', s => s.delete('${D4}'));
      await call('publish', { root: '/c', bound: ${bound}, entries: [${E4}] }); await call('hold', { digests: [] });
      const generation = () => store('meta', 'readonly', s => new Promise(r => { const g = s.get('generation'); g.onsuccess = () => r(g.result ? g.result.value : 0); }));
      const before = await generation();
      const C = ediDataCache, liveHolds = C.liveHolds;
      C.liveHolds = (tx, held) => { const r = liveHolds(tx, held); C.liveHolds = liveHolds; dispatchEvent(new PageTransitionEvent('pageshow', { persisted: true })); return r; };
      await call('clear', { keep: [] }); await C.own();
      return { rec: await record('${D4}'), same: (await generation()) === before, epoch: C.epoch };`);
    assert.equal(got.epoch, 2);
    assert.notEqual(got.rec, null);
    assert.equal(got.same, true);
    await close(t);
  });

  await check('an epoch that begins while an eviction transaction is reading makes it change nothing', async () => {
    const t = await open();
    const got = await ev(t, `await owned(); await call('hold', { digests: [] });
      const C = ediDataCache, liveHolds = C.liveHolds, limit = C.limit;
      C.liveHolds = (tx, held) => { const r = liveHolds(tx, held); C.liveHolds = liveHolds; dispatchEvent(new PageTransitionEvent('pageshow', { persisted: true })); return r; };
      C.limit = 0; await call('evict', {}); C.limit = limit; await C.own();
      return { rec: await record('${D4}') };`);
    assert.notEqual(got.rec, null);
    await close(t);
  });

  await check('two back/forward epochs in a row leave the newest hold naming a held lock, and only that one held', async () => {
    const t = await open();
    const got = await ev(t, `await owned(); await call('hold', { digests: ['${D4}'] });
      dispatchEvent(new PageTransitionEvent('pageshow', { persisted: true }));
      dispatchEvent(new PageTransitionEvent('pageshow', { persisted: true }));
      const C = ediDataCache; await C.own();
      const holds = await store('holds', 'readonly', s => new Promise(r => { const g = s.get(C.tab); g.onsuccess = () => r(g.result); }));
      for (let i = 0; i < 100; ++i) { if ((await navigator.locks.query()).held.filter(l => l.name.startsWith('edi-tab:' + C.tab)).length === 1) break; await new Promise(r => setTimeout(r, 20)); }
      const mine = (await navigator.locks.query()).held.map(l => l.name).filter(n => n.startsWith('edi-tab:' + C.tab));
      return { epoch: C.epoch, lock: holds.lock, digests: holds.digests, mine };`);
    assert.equal(got.epoch, 3);
    assert.deepEqual(got.mine, [got.lock]);
    assert.deepEqual(got.digests, [D4]);
    await close(t);
  });

  await check('a verified file is kept even when the table under its name is another link’s', async () => {
    const a = await open();
    const got = await ev(a, `await owned(); await call('hold', { digests: ['${D1}'] });
      await store('entries', 'readwrite', s => s.delete('${D1}'));
      ediDataCache.removeMemory('/c/data/${D1}');
      put('/c/data/${D1}/a.h5', ${JSON.stringify(X)}); put('/c/data/${D1}/a.h5.blocks', 'table AAAA');
      const r = await call('publish', { root: '/c', bound: ${bound}, entries: [{ digest: '${D1}', names: ['a.h5'], blocks: '${digestOf('table BBBB')}' }] });
      const rec = await record('${D1}');
      return { r, whole: rec && rec.whole, files: rec ? rec.files.map(f => f.name) : null };`);
    assert.deepEqual(got.r.sessionOnly, []);
    assert.equal(got.whole, true);
    assert.deepEqual(got.files, ['a.h5']);
    await close(a);
  });

  await check('a file that grew after it was admitted is never opened for reading, and nothing is kept', async () => {
    const a = await open();
    const got = await ev(a, `await owned(); await call('hold', { digests: ['${D4}'] });
      await store('entries', 'readwrite', s => s.delete('${D4}'));
      ediDataCache.removeMemory('/c/data/${D4}'); put('/c/data/${D4}/d.h5', 'four');
      const C = ediDataCache, plan = C.plan;
      const fsOpen = FS.open; let opened = 0;
      C.plan = async (...args) => {
        const p = await plan(...args); C.plan = plan; put('/c/data/${D4}/d.h5', 'four'.repeat(250000));
        FS.open = (path, ...rest) => { if (path === '/c/data/${D4}/d.h5') ++opened; return fsOpen(path, ...rest); };
        return p;
      };
      const r = await call('publish', { root: '/c', bound: ${bound}, entries: [${E4}] });
      FS.open = fsOpen;
      return { r, opened, rec: await record('${D4}'), stages: (await folderNames()).filter(n => n.startsWith(C.lock + '-')) };`);
    // Refused at its size, before any read of the grown file.
    assert.equal(got.opened, 0);
    assert.equal(got.rec, null);
    assert.deepEqual(got.stages, []);
    await close(a);
  });

  await check('a stage that can be neither marked nor removed is retried by this page’s next sweep', async () => {
    const a = await open();
    const got = await ev(a, `await owned(); await call('hold', { digests: ['${D4}'] });
      await store('entries', 'readwrite', s => s.delete('${D4}'));
      ediDataCache.removeMemory('/c/data/${D4}'); put('/c/data/${D4}/d.h5', 'fore');
      const C = ediDataCache, tx = C.tx, remove = C.removeFolder;
      C.tx = (stores, mode, body) => stores.length === 1 && stores[0] === 'garbage' && mode === 'readwrite' ? Promise.reject(new Error('full')) : tx(stores, mode, body);
      C.removeFolder = name => name.startsWith(C.lock + '-') ? Promise.reject(new Error('busy')) : remove(name);
      await call('publish', { root: '/c', bound: ${bound}, entries: [${E4}] });
      C.tx = tx; C.removeFolder = remove;
      const left = (await folderNames()).filter(n => n.startsWith(C.lock + '-'));
      await C.locked('exclusive', () => C.sweep(C.epoch));
      return { left, after: (await folderNames()).filter(n => n.startsWith(C.lock + '-')) };`);
    assert.equal(got.left.length, 1);
    assert.deepEqual(got.after, []);
    await close(a);
  });

  await check('a restored file removed from memory inside a queued restore of it is charged once', async () => {
    const c = await open();
    const got = await ev(c, `await owned(); await call('hold', { digests: ['${D2}'] });
      await store('entries', 'readwrite', s => s.delete('${D2}'));
      ediDataCache.removeMemory('/c/data/${D2}'); put('/c/data/${D2}/c.h5', ${JSON.stringify(Y)});
      await call('publish', { root: '/c', bound: ${bound}, entries: [${E2}] });
      ediDataCache.removeMemory('/c/data/${D2}'); ediDataCache.retire();
      const base = ediDataCache.reserved;
      await call('restore', { root: '/c', bound: ${bound}, wanted: [${E2}] });
      // The memory cache's upkeep removes the file after the bridge pass and before the queued restore decides what
      // is absent: inside that restore, as it reads its record.
      const C = ediDataCache, get = C.get;
      C.get = async (...args) => { C.get = get; FS.unlink('/c/data/${D2}/c.h5'); return get(...args); };
      await call('restore', { root: '/c', bound: ${bound}, wanted: [${E2}] });
      C.get = get;
      return { charged: ediDataCache.reserved - base, file: text('/c/data/${D2}/c.h5') };`);
    assert.equal(got.charged, Y.length);
    assert.equal(got.file, Y);
    await close(c);
  });

  await check('a tab lock granted after the page fell back to its memory cache is let go and writes no hold', async () => {
    const t = await open();
    const got = await ev(t, `await owned(); await call('hold', { digests: ['${D4}'] });
      const C = ediDataCache, request = navigator.locks.request.bind(navigator.locks); globalThis.g = gate();
      navigator.locks.request = (name, ...rest) => name.startsWith('edi-tab:') ? g.p.then(() => request(name, ...rest)) : request(name, ...rest);
      dispatchEvent(new PageTransitionEvent('pageshow', { persisted: true }));
      const name = 'edi-tab:' + C.tab + '.' + C.epoch;
      C.fail(); g.open();
      for (let i = 0; i < 50; ++i) await new Promise(r => setTimeout(r, 20));
      const holds = await store('holds', 'readonly', s => new Promise(r => { const q = s.get(C.tab); q.onsuccess = () => r(q.result); }));
      return { held: (await navigator.locks.query()).held.map(l => l.name).filter(n => n.startsWith('edi-tab:' + C.tab)), lock: holds && holds.lock, name };`);
    assert.deepEqual(got.held, []);
    assert.notEqual(got.lock, got.name);
    await close(t);
  });

  await check('a block table replaced by another link’s after planning is left out, and the file is still kept', async () => {
    const a = await open();
    const got = await ev(a, `await owned(); await call('hold', { digests: ['${D1}'] });
      await store('entries', 'readwrite', s => s.delete('${D1}'));
      ediDataCache.removeMemory('/c/data/${D1}');
      put('/c/data/${D1}/a.h5', ${JSON.stringify(X)}); put('/c/data/${D1}/a.h5.blocks', 'table BBBB');
      const C = ediDataCache, plan = C.plan;
      C.plan = async (...args) => { const p = await plan(...args); C.plan = plan; put('/c/data/${D1}/a.h5.blocks', 'table AAAA'); return p; };
      const r = await call('publish', { root: '/c', bound: ${bound}, entries: [{ digest: '${D1}', names: ['a.h5'], blocks: '${digestOf('table BBBB')}' }] });
      const rec = await record('${D1}');
      return { r, whole: rec && rec.whole, files: rec ? rec.files.map(f => f.name) : null };`);
    assert.deepEqual(got.r.sessionOnly, []);
    assert.equal(got.whole, true);
    assert.deepEqual(got.files, ['a.h5']);
    await close(a);
  });

  await check('a block table that grows between its size check and its read is never opened for reading; the file is kept', async () => {
    const a = await open();
    const got = await ev(a, `await owned(); await call('hold', { digests: ['${D1}'] });
      await store('entries', 'readwrite', s => s.delete('${D1}'));
      ediDataCache.removeMemory('/c/data/${D1}');
      put('/c/data/${D1}/a.h5', ${JSON.stringify(X)}); put('/c/data/${D1}/a.h5.blocks', ${JSON.stringify(T)});
      const C = ediDataCache, size = C.size, fsOpen = FS.open; let opened = 0;
      C.size = path => {
        if (!path.endsWith('.blocks')) return size(path);
        C.size = size; const s = size(path); put(path, 'x'.repeat(1000000));
        FS.open = (p, ...rest) => { if (p === path) ++opened; return fsOpen(p, ...rest); };
        return s;
      };
      const r = await call('publish', { root: '/c', bound: ${bound}, entries: [${E1}] });
      C.size = size; FS.open = fsOpen;
      const rec = await record('${D1}');
      return { r, opened, files: rec ? rec.files.map(f => f.name) : null };`);
    // Refused at its size, before any read of the grown table (not read and then refused by its digest).
    assert.equal(got.opened, 0);
    assert.deepEqual(got.files, ['a.h5']);
    await close(a);
  });

  await check('a stage whose removal and existence cannot be confirmed is still retried by this page', async () => {
    const a = await open();
    const got = await ev(a, `await owned(); await call('hold', { digests: ['${D4}'] });
      await store('entries', 'readwrite', s => s.delete('${D4}'));
      ediDataCache.removeMemory('/c/data/${D4}'); put('/c/data/${D4}/d.h5', 'fore');
      const C = ediDataCache, tx = C.tx, remove = C.removeFolder, folders = C.folders; let staged = false;
      C.tx = (stores, mode, body) => stores.length === 1 && stores[0] === 'garbage' && mode === 'readwrite' ? Promise.reject(new Error('full')) : tx(stores, mode, body);
      C.removeFolder = name => { staged = true; return Promise.reject(new Error('busy')); };
      C.folders = create => staged ? Promise.reject(new DOMException('no access', 'InvalidStateError')) : folders(create);
      await call('publish', { root: '/c', bound: ${bound}, entries: [${E4}] });
      C.tx = tx; C.removeFolder = remove; C.folders = folders;
      const left = (await folderNames()).filter(n => n.startsWith(C.lock + '-'));
      const kept = C.leftovers.size;
      await C.locked('exclusive', () => C.sweep(C.epoch));
      return { left, kept, after: (await folderNames()).filter(n => n.startsWith(C.lock + '-')) };`);
    assert.equal(got.left.length, 1);
    assert.equal(got.kept, 1);
    assert.deepEqual(got.after, []);
    await close(a);
  });

  await check('a browser without Web Locks keeps its cache in memory only', async () => {
    const w = await open();
    const got = await ev(w, `Object.defineProperty(navigator, 'locks', { value: undefined }); return call('publish', { root: '/c', bound: ${bound}, entries: [${E1}] });`);
    assert.equal(got.disabled, true);
    await close(w);
  });

  console.log(`web data cache: ${passed.length} cases passed in Chrome`);
} catch (error) {
  console.error(`not ok - after ${passed.length} cases: ${error.stack || error}`);
  process.exitCode = 1;
} finally {
  socket.close();
  const exited = new Promise(resolve => browser.on('exit', resolve));
  browser.kill();
  await exited;
  server.close();
  rmSync(profile, { recursive: true, force: true, maxRetries: 5 });
  rmSync(build, { recursive: true, force: true });
}
