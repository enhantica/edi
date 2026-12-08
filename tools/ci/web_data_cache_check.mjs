// SPDX-License-Identifier: BSD-3-Clause
// The browser's persistent data cache (app/src/web_data_cache.cpp, edi ADR-0130) in a real headless Chrome: its
// page code, taken from the C++ source, over the origin private file system, IndexedDB and Web Locks, with a small
// memory file system standing in for Emscripten's. Each tab is a page; a reload is a new page.
//
//   node tools/ci/web_data_cache_check.mjs <chrome-headless-shell>
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { createServer } from 'node:http';
import { mkdtempSync, readFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, dirname } from 'node:path';
import { spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const chrome = process.argv[2];
if (!chrome) throw new Error('usage: web_data_cache_check.mjs <chrome-headless-shell>');

// The page code exactly as the app ships it.
const source = readFileSync(join(dirname(fileURLToPath(import.meta.url)), '../../app/src/web_data_cache.cpp'), 'utf8');
const start = source.indexOf('EM_JS(void, edi_data_cache_run,');
const body = source.slice(source.indexOf('{', start) + 1, source.lastIndexOf('});', source.indexOf('// clang-format on')));
const page = `<!doctype html><script>
const files = new Map(), dirs = new Set(['/']);
globalThis.FS = {
  mkdir(p) { dirs.add(p); },
  mkdirTree(p) { let at = ''; for (const part of p.split('/').filter(Boolean)) { at += '/' + part; dirs.add(at); } },
  readdir(p) {
    if (!dirs.has(p)) throw new Error('ENOENT ' + p);
    const out = new Set(['.', '..']);
    for (const k of [...files.keys(), ...dirs]) if (k.startsWith(p + '/') && !k.slice(p.length + 1).includes('/')) out.add(k.slice(p.length + 1));
    return [...out];
  },
  stat(p) {
    if (files.has(p)) return { mode: 0o100644, size: files.get(p).length };
    if (dirs.has(p)) return { mode: 0o040755, size: 0 };
    throw new Error('ENOENT ' + p);
  },
  isFile: m => (m & 0o170000) === 0o100000,
  isDir: m => (m & 0o170000) === 0o040000,
  readFile(p) { if (!files.has(p)) throw new Error('ENOENT ' + p); return files.get(p).slice(); },
  writeFile(p, b) { files.set(p, new Uint8Array(b)); },
  rename(a, b) {
    if (files.has(a)) { files.set(b, files.get(a)); files.delete(a); return; }
    if (!dirs.has(a) || dirs.has(b)) throw new Error('rename ' + a + ' ' + b);
    for (const k of [...files.keys()]) if (k.startsWith(a + '/')) { files.set(b + k.slice(a.length), files.get(k)); files.delete(k); }
    for (const d of [...dirs]) if (d === a || d.startsWith(a + '/')) { dirs.delete(d); dirs.add(b + d.slice(a.length)); }
  },
  unlink(p) { files.delete(p); },
  rmdir(p) { dirs.delete(p); },
};
globalThis.UTF8ToString = s => s;
globalThis.stringToNewUTF8 = s => s;
const waiting = new Map();
let next = 0;
globalThis.Module = { _edi_data_cache_answered(job, json) { const r = waiting.get(job); waiting.delete(job); r(JSON.parse(json)); } };
function edi_data_cache_run(job, op_utf8, args_utf8) {${body}}
globalThis.call = (op, args) => new Promise(resolve => { const job = ++next; waiting.set(job, resolve); edi_data_cache_run(job, op, JSON.stringify(args)); });
globalThis.put = (p, text) => { FS.mkdirTree(p.slice(0, p.lastIndexOf('/'))); files.set(p, new TextEncoder().encode(text)); };
globalThis.text = p => files.has(p) ? new TextDecoder().decode(files.get(p)) : null;
globalThis.has = p => files.has(p) || dirs.has(p);
globalThis.record = digest => indexedDB.databases().then(() => new Promise((resolve, reject) => {
  const r = indexedDB.open('edi-cache', 1);
  r.onupgradeneeded = () => { r.result.createObjectStore('entries', { keyPath: 'digest' }); r.result.createObjectStore('holds', { keyPath: 'tab' }); r.result.createObjectStore('meta', { keyPath: 'key' }); };
  r.onsuccess = () => { const g = r.result.transaction('entries').objectStore('entries').get(digest); g.onsuccess = () => { resolve(g.result || null); r.result.close(); }; g.onerror = () => reject(g.error); };
  r.onerror = () => reject(r.error);
}));
globalThis.store = (name, mode, act) => new Promise((resolve, reject) => {
  const r = indexedDB.open('edi-cache', 1);
  r.onsuccess = () => { const t = r.result.transaction(name, mode); let v; Promise.resolve(act(t.objectStore(name))).then(x => { v = x; }); t.oncomplete = () => { resolve(v); r.result.close(); }; t.onerror = () => reject(t.error); };
  r.onerror = () => reject(r.error);
});
globalThis.folders = async () => { const root = await navigator.storage.getDirectory(); const c = await root.getDirectoryHandle('edi-cache', { create: true }); return c.getDirectoryHandle('files', { create: true }); };
globalThis.folderNames = async () => { const out = []; for await (const [name] of (await folders()).entries()) out.push(name); return out.sort(); };
globalThis.writeOpfs = async (folder, file, text) => {
  const d = await (await folders()).getDirectoryHandle(folder, { create: true });
  const w = await (await d.getFileHandle(file, { create: true })).createWritable(); await w.write(new TextEncoder().encode(text)); await w.close();
};
globalThis.sha = async text => Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256', new TextEncoder().encode(text)))).map(b => b.toString(16).padStart(2, '0')).join('');
globalThis.owned = async () => { await call('hold', { digests: [] }); await ediDataCache.own(); return ediDataCache.lock; };
</script>`;

const server = createServer((request, response) => {
  response.writeHead(200, { 'Content-Type': 'text/html' });
  response.end(page);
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

async function open() {
  const { targetId } = await send('Target.createTarget', { url });
  const { sessionId } = await send('Target.attachToTarget', { targetId, flatten: true });
  const tab = { targetId, sessionId };
  for (let i = 0; i < 100; ++i) {
    if (await ev(tab, `return typeof call === 'function'`).catch(() => false)) return tab;
    await new Promise(r => setTimeout(r, 50));
  }
  throw new Error('the page did not load');
}
async function ev(tab, code) {
  const result = await send('Runtime.evaluate', { expression: `(async () => { ${code} })()`, awaitPromise: true, returnByValue: true }, tab.sessionId);
  if (result.exceptionDetails) throw new Error(result.exceptionDetails.exception?.description || result.exceptionDetails.text);
  return result.result.value;
}
const close = tab => send('Target.closeTarget', { targetId: tab.targetId });
const digestOf = text => createHash('sha256').update(text).digest('hex');
const passed = [];
async function check(name, run) {
  await run();
  passed.push(name);
  console.log(`ok - ${name}`);
}

const X = 'series bytes '.repeat(100), T = 'block table of X', Y = 'other series '.repeat(90);
const D1 = digestOf(X), D2 = digestOf(Y), D3 = digestOf('folder ledger'), D4 = digestOf('four');
const bound = 50e6;

try {
  await check('a reload restores a file and its block table, never a sparse copy', async () => {
    const a = await open();
    const answer = await ev(a, `await owned();
      put('/c/data/${D1}/a.h5', ${JSON.stringify(X)}); put('/c/data/${D1}/a.h5.blocks', ${JSON.stringify(T)});
      put('/c/data/${D1}/.blocks-a.h5', 'sparse'); put('/c/data/${D2}/c.h5', ${JSON.stringify(Y)});
      await call('hold', { digests: ['${D1}', '${D2}'] });
      return call('publish', { root: '/c', digests: ['${D1}', '${D2}'] });`);
    assert.deepEqual(answer.sessionOnly, []);
    await close(a);
    const b = await open();
    const got = await ev(b, `await owned(); await call('hold', { digests: ['${D1}'] });
      const r = await call('restore', { root: '/c', wanted: [{ digest: '${D1}', names: ['a.h5'] }], bound: ${bound} });
      return { r, file: text('/c/data/${D1}/a.h5'), table: text('/c/data/${D1}/a.h5.blocks'), sparse: has('/c/data/${D1}/.blocks-a.h5') };`);
    assert.deepEqual(got.r.restored, [D1]);
    assert.equal(got.file, X);
    assert.equal(got.table, T);
    assert.equal(got.sparse, false);
    await close(b);
  });

  await check('two links to the same bytes under different names each get their own file, both reserved', async () => {
    const c = await open();
    const got = await ev(c, `await owned(); await call('hold', { digests: ['${D1}'] });
      const r = await call('restore', { root: '/c', wanted: [{ digest: '${D1}', names: ['a.h5'] }, { digest: '${D1}', names: ['b.h5'] }], bound: ${bound} });
      return { r, a: text('/c/data/${D1}/a.h5'), b: text('/c/data/${D1}/b.h5'), bt: text('/c/data/${D1}/b.h5.blocks'), reserved: ediDataCache.reserved };`);
    assert.equal(got.a, X);
    assert.equal(got.b, X);
    assert.equal(got.bt, T);
    assert.equal(got.reserved, 2 * (X.length + T.length));
    // Released when no project of the tab holds it any more.
    assert.equal(await ev(c, `await call('hold', { digests: [] }); return ediDataCache.reserved;`), 0);
    await close(c);
  });

  await check('two restores that fit alone but not together: the first to reserve restores, the other is refused', async () => {
    const d = await open();
    const got = await ev(d, `await owned(); await call('hold', { digests: ['${D1}', '${D2}'] });
      return call('restore', { root: '/c', wanted: [{ digest: '${D1}', names: ['a.h5'] }, { digest: '${D2}', names: ['c.h5'] }], bound: ${X.length + T.length + 10} });`);
    assert.equal(got.restored.length, 1);
    assert.equal(got.tooLarge.length, 1);
    await close(d);
  });

  await check('a byte changed in a kept copy is refused, and the copy goes', async () => {
    const e = await open();
    const got = await ev(e, `await owned(); await call('hold', { digests: ['${D2}'] });
      const before = await record('${D2}');
      await writeOpfs(before.folder, 'f0', ${JSON.stringify('X' + Y.slice(1))});
      const r = await call('restore', { root: '/c', wanted: [{ digest: '${D2}', names: ['c.h5'] }], bound: ${bound} });
      return { r, present: has('/c/data/${D2}'), after: await record('${D2}'), folders: await folderNames(), folder: before.folder };`);
    assert.deepEqual(got.r.damaged, [D2]);
    assert.equal(got.present, false);
    assert.equal(got.after, null);
    assert.equal(got.folders.includes(got.folder), false);
    await close(e);
  });

  await check('a linked folder comes back with every member and its list, or none of it', async () => {
    const f = await open();
    await ev(f, `await owned(); put('/c/data/${D3}/m1.xye', 'one'); put('/c/data/${D3}/m2.xye', 'two'); put('/c/data/${D3}.files', 'list');
      await call('hold', { digests: ['${D3}'] }); return call('publish', { root: '/c', digests: ['${D3}'] });`);
    await close(f);
    const g = await open();
    const got = await ev(g, `await owned(); await call('hold', { digests: ['${D3}'] });
      const r = await call('restore', { root: '/c', wanted: [{ digest: '${D3}', names: [] }], bound: ${bound} });
      return { r, m1: text('/c/data/${D3}/m1.xye'), m2: text('/c/data/${D3}/m2.xye'), list: text('/c/data/${D3}.files') };`);
    assert.deepEqual(got.r.restored, [D3]);
    assert.deepEqual([got.m1, got.m2, got.list], ['one', 'two', 'list']);
    await close(g);
    const h = await open();
    const none = await ev(h, `await owned(); await call('hold', { digests: ['${D3}'] });
      const rec = await record('${D3}'); const m2 = rec.files.find(f => f.name === 'm2.xye');
      await writeOpfs(rec.folder, m2.file, 'tw0');
      const r = await call('restore', { root: '/c', wanted: [{ digest: '${D3}', names: [] }], bound: ${bound} });
      return { r, dir: has('/c/data/${D3}'), m1: has('/c/data/${D3}/m1.xye'), list: has('/c/data/${D3}.files') };`);
    assert.deepEqual(none.r.damaged, [D3]);
    assert.deepEqual([none.dir, none.m1, none.list], [false, false, false]);
    await close(h);
  });

  await check('Clear keeps what another live tab holds; closing that tab releases it', async () => {
    const holder = await open();
    await ev(holder, `await owned(); return call('hold', { digests: ['${D1}'] });`);
    const other = await open();
    await ev(other, `await owned(); return call('clear', { keep: [] });`);
    assert.notEqual(await ev(other, `return record('${D1}');`), null);
    await close(holder);
    // The browser releases a closed tab's locks shortly after it goes; until then its holds stand.
    assert.equal(await ev(other, `for (let i = 0; i < 100; ++i) {
        if (!(await navigator.locks.query()).held.some(l => l.name.startsWith('edi-tab:') && l.name !== ediDataCache.lock)) break;
        await new Promise(r => setTimeout(r, 50)); }
      await call('clear', { keep: [] }); return record('${D1}');`), null);
    await close(other);
  });

  await check('eviction removes the least recently used unheld entry and never a held one', async () => {
    const j = await open();
    const got = await ev(j, `await owned();
      put('/c/data/${D1}/a.h5', ${JSON.stringify(X)}); put('/c/data/${D2}/c.h5', ${JSON.stringify(Y)});
      await call('hold', { digests: ['${D1}', '${D2}'] });
      await call('publish', { root: '/c', digests: ['${D1}'] }); await call('publish', { root: '/c', digests: ['${D2}'] });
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
    await ev(blocker, `globalThis.release = await new Promise(granted => navigator.locks.request('edi-cache', { mode: 'exclusive' }, () => new Promise(r => granted(r))));`);
    await ev(k, `globalThis.publishing = call('publish', { root: '/c', digests: ['${D1}'] });`);
    await ev(blocker, `for (let i = 0; i < 200; ++i) { if ((await folderNames()).some(n => n.startsWith('${lock}-'))) break; await new Promise(r => setTimeout(r, 25)); }
      await store('meta', 'readwrite', s => { const g = s.get('generation'); g.onsuccess = () => s.put({ key: 'generation', value: (g.result ? g.result.value : 0) + 1 }); });
      release();`);
    const got = await ev(k, `await publishing; return { rec: await record('${D1}'), folders: await folderNames() };`);
    assert.equal(got.rec, null);
    assert.equal(got.folders.some(n => n.startsWith(`${lock}-`)), false);
    await close(blocker);
    await close(k);
  });

  await check('a stage of a closed tab is swept at the next start; one of a live tab is not', async () => {
    const m = await open();
    const lock = await ev(m, `const lock = await owned(); await writeOpfs('edi-tab:deadbeef.1-77', 'f0', 'partial'); await writeOpfs(lock + '-88', 'f0', 'live'); return lock;`);
    const n = await open();
    const names = await ev(n, `await owned(); for (let i = 0; i < 100; ++i) { const names = await folderNames(); if (!names.includes('edi-tab:deadbeef.1-77')) return names; await new Promise(r => setTimeout(r, 25)); } return folderNames();`);
    assert.equal(names.includes('edi-tab:deadbeef.1-77'), false);
    assert.equal(names.includes(`${lock}-88`), true);
    await close(n);
    await close(m);
  });

  await check('a full storage keeps the entry for this session only and leaves nothing in it', async () => {
    const o = await open();
    const got = await ev(o, `navigator.storage.estimate = async () => ({ quota: 1000, usage: 999 }); await owned();
      put('/c/data/${D4}/d.h5', 'four'); await call('hold', { digests: ['${D4}'] });
      const r = await call('publish', { root: '/c', digests: ['${D4}'] });
      return { r, rec: await record('${D4}'), stages: (await folderNames()).filter(n => n.startsWith(ediDataCache.lock + '-')) };`);
    assert.deepEqual(got.r.sessionOnly, [D4]);
    assert.equal(got.rec, null);
    assert.deepEqual(got.stages, []);
    await close(o);
  });

  await check('a record replaced while a restore waits for the lock is the one restored and checked', async () => {
    const p = await open();
    await ev(p, `await owned(); put('/c/data/${D1}/a.h5', ${JSON.stringify(X)}); await call('hold', { digests: ['${D1}'] }); return call('publish', { root: '/c', digests: ['${D1}'] });`);
    // The restoring tab owns its epoch and has written its holds before the lock is taken from it.
    const q = await open();
    await ev(q, `await owned(); await call('hold', { digests: ['${D1}'] });`);
    await ev(p, `globalThis.release = await new Promise(granted => navigator.locks.request('edi-cache', { mode: 'exclusive' }, () => new Promise(r => granted(r))));`);
    await ev(q, `globalThis.restoring = call('restore', { root: '/c', wanted: [{ digest: '${D1}', names: ['a.h5'] }], bound: ${bound} });`);
    await ev(p, `await writeOpfs('edi-tab:replacer.1-55', 'f0', ${JSON.stringify(Y)});
      const old = await record('${D1}'); const digest = await sha(${JSON.stringify(Y)});
      await store('entries', 'readwrite', s => s.put({ digest: '${D1}', folder: 'edi-tab:replacer.1-55', generation: old.generation, used: Date.now(),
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
    await ev(r, `await owned(); put('/c/data/${D2}/c.h5', ${JSON.stringify(Y)}); await call('hold', { digests: ['${D2}'] }); return call('publish', { root: '/c', digests: ['${D2}'] });`);
    await send('Page.enable', {}, r.sessionId);
    await send('Page.setWebLifecycleState', { state: 'frozen' }, r.sessionId);
    const s = await open();
    await ev(s, `await owned(); return call('clear', { keep: [] });`);
    assert.notEqual(await ev(s, `return record('${D2}');`), null);
    await send('Page.setWebLifecycleState', { state: 'active' }, r.sessionId);
    await close(s);
    await close(r);
  });

  await check('a page restored from the back/forward cache takes a new tab lock and rewrites its holds before it acts', async () => {
    const t = await open();
    const got = await ev(t, `const first = await owned(); await call('hold', { digests: ['${D2}'] });
      dispatchEvent(new PageTransitionEvent('pageshow', { persisted: true }));
      const epoch = await ediDataCache.own();
      const holds = await store('holds', 'readonly', s => new Promise(r => { const g = s.get(ediDataCache.tab); g.onsuccess = () => r(g.result); }));
      return { first, second: ediDataCache.lock, epoch, holds };`);
    assert.notEqual(got.second, got.first);
    assert.equal(got.epoch, 2);
    assert.equal(got.holds.lock, got.second);
    assert.deepEqual(got.holds.digests, [D2]);
    await close(t);
  });

  await check('a commit that fails before it completes keeps the old record and removes the stage', async () => {
    const u = await open();
    const got = await ev(u, `const lock = await owned(); put('/c/data/${D4}/d.h5', 'four'); await call('hold', { digests: ['${D4}'] });
      const tx = ediDataCache.tx;
      ediDataCache.tx = (stores, mode, body) => mode === 'readwrite' && stores.length === 2 && stores[1] === 'meta' ? Promise.reject(new Error('quota')) : tx(stores, mode, body);
      const r = await call('publish', { root: '/c', digests: ['${D4}'] }); ediDataCache.tx = tx;
      return { r, rec: await record('${D4}'), stages: (await folderNames()).filter(n => n.startsWith(lock + '-')) };`);
    assert.deepEqual(got.r.sessionOnly, [D4]);
    assert.equal(got.rec, null);
    assert.deepEqual(got.stages, []);
    await close(u);
  });

  await check('an old folder that cannot be removed after the commit stays published and is swept later', async () => {
    const v = await open();
    const got = await ev(v, `await owned(); put('/c/data/${D2}/c.h5', ${JSON.stringify(Y + 'more')}); await call('hold', { digests: ['${D2}'] });
      const old = (await record('${D2}')).folder;
      const remove = ediDataCache.removeFolder;
      ediDataCache.removeFolder = name => name === old ? Promise.reject(new Error('busy')) : remove(name);
      await call('publish', { root: '/c', digests: ['${D2}'] }); ediDataCache.removeFolder = remove;
      const now = await record('${D2}'); const kept = (await folderNames()).includes(old);
      await ediDataCache.locked('exclusive', () => ediDataCache.sweep());
      return { old, now: now.folder, size: now.files[0].size, kept, swept: !(await folderNames()).includes(old) };`);
    assert.notEqual(got.now, got.old);
    assert.equal(got.size, Y.length + 4);
    assert.equal(got.kept, true);
    assert.equal(got.swept, true);
    await close(v);
  });

  await check('a browser without Web Locks keeps its cache in memory only', async () => {
    const w = await open();
    const got = await ev(w, `Object.defineProperty(navigator, 'locks', { value: undefined }); return call('publish', { root: '/c', digests: ['${D1}'] });`);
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
}
