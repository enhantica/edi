// SPDX-License-Identifier: BSD-3-Clause
// Run the shipped loader in both isolation modes with a small stand-in for the Qt app.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { runInNewContext } from 'node:vm';

const loader = readFileSync(0, 'utf8');
const folder = 'multithread-abc123';
const moduleBytes = Uint8Array.of(0, 97, 115, 109, 1, 0, 0, 0);

async function visit(isolated, storage) {
  const requests = [];
  const scripts = [];
  const registered = [];
  let reloaded = false;
  let qtStarted = false;
  const elements = new Map(
    ['status', 'screen', 'loading', 'splash', 'still'].map(id => [id, { style: {} }]),
  );
  const context = {
    SharedArrayBuffer, URLSearchParams, WebAssembly, console, clearTimeout,
    setTimeout: (callback, delay) => setTimeout(callback, delay).unref(),
    crossOriginIsolated: isolated,
    isSecureContext: true,
    location: { search: '', reload: () => { reloaded = true; } },
    sessionStorage: {
      getItem: key => storage.get(key) ?? null,
      setItem: (key, value) => storage.set(key, value),
      removeItem: key => storage.delete(key),
    },
    navigator: {
      serviceWorker: {
        register: async url => { registered.push(url); },
        ready: Promise.resolve(),
      },
    },
    addEventListener() {},
    document: {
      documentElement: { dataset: {} },
      getElementById: id => elements.get(id),
      createElement: () => ({}),
      body: { appendChild: script => { scripts.push(script.src); script.onload(); } },
    },
    fetch: async url => {
      requests.push(url);
      if (url === 'build.json') return Response.json({ multithread: folder });
      assert.equal(url, `${folder}/edi_app.wasm`);
      return new Response(moduleBytes, { headers: { 'Content-Type': 'application/wasm' } });
    },
    qtLoad: async ({ locateFile, qt }) => {
      assert.ok((await qt.module) instanceof WebAssembly.Module);
      assert.equal(locateFile('edi_app.wasm'), `${folder}/edi_app.wasm`);
      qt.onLoaded();
      qtStarted = true;
    },
  };
  context.self = context.window = context;
  await runInNewContext(loader, context, { filename: 'app/web/index.html' });
  assert.equal(elements.get('status').textContent, undefined);
  return { requests, scripts, registered, reloaded, qtStarted, build: context.ediBuild };
}

const isolated = {
  requests: ['build.json', `${folder}/edi_app.wasm`],
  scripts: [`${folder}/qtloader.js`, `${folder}/edi_app.js`],
  registered: [], reloaded: false, qtStarted: true, build: 'multithread',
};
assert.deepEqual(await visit(true, new Map()), isolated);

const storage = new Map();
assert.deepEqual(await visit(false, storage), {
  requests: ['build.json'], scripts: [], registered: ['coi-serviceworker.js'],
  reloaded: true, qtStarted: false, build: undefined,
});
assert.deepEqual(storage, new Map([['edi.coi-reloaded', folder]]));
assert.deepEqual(await visit(true, storage), isolated);
assert.equal(storage.size, 0);
console.log('WebAssembly startup passed with server isolation and service-worker reload');
