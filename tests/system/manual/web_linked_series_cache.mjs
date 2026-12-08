// node tests/system/manual/web_linked_series_cache.mjs <packed site> <output> <chrome>
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {mkdir, readFile, writeFile} from 'node:fs/promises';
import {createServer} from 'node:http';
import {dirname, extname, join, resolve, sep} from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';
import {fileURLToPath} from 'node:url';
import {controlPointer, restoreCanvasViewport, waitControlGeometry} from './web_control_geometry.mjs';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '../../..');
const sourcePath = '/series-fixture/series.h5';
const tablePath = sourcePath + '.blocks';
const fixture = join(root, 'tests/fixtures/online_links/series.h5');
const digest = bytes => createHash('sha256').update(bytes).digest('hex');
// Read independently with h5dump -d /entry/data/I -s 7,0 -c 1,3 on series.h5.
const reference = [569.715, 554.92, 554.352];

const projectFixture = `
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import zipfile
from tests.fixtures.online_links.project import link_experiment, scan_project

archive, url, sha, size, table_sha = sys.argv[1:]
with TemporaryDirectory() as folder:
    project = Path(folder) / 'linked-series'
    scan_project(project, template='00007', pattern='00007')
    link_experiment(project, url=url, digest=sha, bytes=size,
                    member='/entry/data/I', blocks_digest=table_sha)
    with zipfile.ZipFile(archive, 'w', compression=zipfile.ZIP_DEFLATED) as output:
        for path in sorted(project.rglob('*')):
            if path.is_file():
                output.write(path, path.relative_to(project).as_posix())
`;

async function cacheRecord(page, checksum, ready) {
  const request = async ({checksum, files}) => {
    if (!(await indexedDB.databases()).some(db => db.name === 'edi-cache')) return null;
    const db = await new Promise((ok, fail) => {
      const request = indexedDB.open('edi-cache');
      request.onsuccess = () => ok(request.result);
      request.onerror = () => fail(request.error);
    });
    try {
      const record = await new Promise((ok, fail) => {
        const request = db.transaction('entries').objectStore('entries').get(checksum);
        request.onsuccess = () => ok(request.result);
        request.onerror = () => fail(request.error);
      });
      if (!files) return record ?? null;
      return record?.files.some(file => file.name === 'series.h5') ? record : null;
    } finally {
      db.close();
    }
  };
  const args = {checksum, files: ready};
  const deadline = Date.now() + 20000;
  do {
    const record = await page.evaluate(request, args);
    if (record || !ready) return record;
    await delay(100);
  } while (Date.now() < deadline);
  throw new Error('Download must publish a kept record for the linked series');
}

async function run() {
  const [siteArg, outputArg, chrome] = process.argv.slice(2);
  assert(siteArg && outputArg && chrome, 'Supply a packed production site, output directory and pinned Chrome');
  const site = resolve(siteArg);
  const output = resolve(outputArg);
  const buildInfo = await readFile(join(site, 'BUILD-INFO.txt'), 'utf8');
  const required = process.env.EDI_EXPECT_WASM_HEAD;
  if (required) {
    const build = buildInfo.match(/^edi: (?:.*-)?g?([0-9a-f]{7,40})$/m);
    assert(build && required.startsWith(build[1]), 'The packed site must come from the requested edi commit');
  }
  const body = await readFile(fixture);
  const checksum = digest(body);
  const table = Buffer.from(`edi-blocks/1\n${body.length} ${checksum} 4194304\n${checksum}\n`);
  const tableDigest = digest(table);
  const wrongBody = Buffer.from(body);
  wrongBody[body.length - 1] ^= 1;
  const wrongTable = Buffer.from(table);
  wrongTable[wrongTable.length - 65] = checksum[0] === '0' ? 49 : 48;
  assert.notEqual(digest(wrongBody), checksum, 'The same-length body replacement changes the saved identity');
  assert.notEqual(digest(wrongTable), tableDigest, 'The same-length sidecar replacement changes the saved identity');

  await mkdir(output, {recursive: true});
  const receipts = [];
  let source = 'online';
  const server = createServer(async (req, res) => {
    try {
      const path = new URL(req.url, 'http://localhost').pathname;
      if (path === sourcePath || path === tablePath) {
        const bytes = path === tablePath ? (source === 'wrong-table' ? wrongTable : table)
          : (source === 'wrong-body' ? wrongBody : body);
        const range = req.headers.range ?? null;
        const match = path === sourcePath && /^bytes=(\d+)-(\d+)$/.exec(range ?? '');
        const low = match ? Number(match[1]) : 0;
        const high = match ? Number(match[2]) : bytes.length - 1;
        const response = source.startsWith('offline') ? 503 : low > high || high >= bytes.length ? 416 : match ? 206 : 200;
        receipts.push({source, path, method: req.method, range, status: response});
        const headers = {'Cache-Control': 'no-store', 'Content-Type': 'application/octet-stream'};
        if (response === 206) headers['Content-Range'] = `bytes ${low}-${high}/${bytes.length}`;
        if (response < 400) headers['Content-Length'] = high - low + 1;
        res.writeHead(response, headers);
        return res.end(response < 400 ? bytes.subarray(low, high + 1) : undefined);
      }
      const file = resolve(site, '.' + (path === '/' ? '/index.html' : path));
      assert(file.startsWith(site + sep), 'The HTTP fixture only serves the packed site and its named test data');
      const data = await readFile(file);
      const mime = {'.html': 'text/html', '.js': 'text/javascript', '.json': 'application/json',
        '.css': 'text/css', '.svg': 'image/svg+xml', '.wasm': 'application/wasm'};
      res.writeHead(200, {
        'Cross-Origin-Opener-Policy': 'same-origin',
        'Cross-Origin-Embedder-Policy': 'require-corp',
        'Content-Type': mime[extname(file)] ?? 'application/octet-stream',
      });
      res.end(data);
    } catch {
      res.writeHead(404);
      res.end();
    }
  });
  await new Promise((ok, fail) => {
    server.once('error', fail);
    server.listen(0, '127.0.0.1', ok);
  });
  const origin = `http://127.0.0.1:${server.address().port}`;
  let browser;
  let active;
  try {
    const archive = join(output, 'linked-series.zip');
    execFileSync('python', ['-c', projectFixture, archive, origin + sourcePath,
      checksum, String(body.length), tableDigest], {cwd: root});
    const toolchain = process.env.EDI_WASM_TOOLCHAIN ?? join(process.env.HOME, '.cache/edi-wasm');
    const {chromium} = await import(join(toolchain, 'playwright/node_modules/playwright-core/index.mjs'));
    browser = await chromium.launch({executablePath: chrome, headless: true,
      args: ['--no-sandbox', '--use-angle=swiftshader', '--enable-unsafe-swiftshader']});

    async function openBrowser() {
      const context = await browser.newContext({viewport: {width: 1280, height: 768}, serviceWorkers: 'block'});
      await context.route('**/*', route => new URL(route.request().url()).origin === origin
        ? route.continue() : route.abort());
      await context.addInitScript(() => {
        // Supply the upload through the supported HTML chooser. Keep OPFS, IndexedDB and Web Locks native.
        Object.defineProperty(window, 'showOpenFilePicker', {value: undefined, configurable: true});
      });
      const page = await context.newPage();
      active = page;
      page.setDefaultTimeout(20000);
      page.on('pageerror', error => console.error('Browser error:', error.message));
      return {context, page};
    }

    async function openProject(page, reload = false) {
      if (reload) await page.reload();
      else await page.goto(origin + '/?build=multithread');
      await page.waitForFunction(() => window.ediBuildInfo?.build === 'multithread' &&
        typeof window.ediControlGeometry === 'function', null, {timeout: 90000});
      assert(await page.evaluate(() => crossOriginIsolated && typeof navigator.storage.getDirectory === 'function' &&
        typeof navigator.locks?.request === 'function' && typeof indexedDB.open === 'function'),
      'The real isolated browser must expose the persistence APIs');
      const evaluate = expression => page.evaluate(expression);
      const frame = () => page.evaluate(() => new Promise(ok => requestAnimationFrame(() => ok(true))));
      const wait = (name, options) => waitControlGeometry(evaluate, frame, name,
        {timeoutMs: 15000, waitInViewport: true, ...options});
      const click = async name => {
        await restoreCanvasViewport(evaluate);
        await wait(name);
        const at = await controlPointer(evaluate, name);
        await page.mouse.click(at.x, at.y);
        await frame();
      };
      const read = name => page.evaluate(name => {
        try { return window.ediControlGeometry(name); }
        catch (error) {
          if (/no visible item|no item is named/.test(error.message)) return null;
          throw error;
        }
      }, name);
      await click('home.start');
      await click('appBar.tab.project');
      await click('project.load');
      const chooser = page.waitForEvent('filechooser');
      chooser.catch(() => {});
      await click('project.load.zip');
      await (await chooser).setFiles(archive);
      await click('appBar.tab.experiment');
      console.log('Opened linked ZIP through the Experiment page', source);
      return {read, click, wait, frame};
    }

    async function measuredTemplate(page, ui) {
      await ui.click('sideBar.tab.info');
      const group = await ui.wait('group.data');
      // The title button starts at the group's top left. The rest of the group is not clickable.
      await page.mouse.click(group.x + 16, group.y + 16);
      await page.waitForFunction(expected => {
        let text;
        try { text = window.ediControlGeometry('data.list').text; }
        catch (error) {
          if (/no visible item|no item is named/.test(error.message)) return false;
          throw error;
        }
        const cells = (text ?? '').split('\n').map(cell => Number(cell.trim().replaceAll(',', '')));
        return expected.every(value => cells.some(cell => Math.abs(value - cell) < 0.001));
      }, reference).catch(async error => {
        const table = await ui.read('data.list');
        await writeFile(join(output, source + '-measured.json'), JSON.stringify(table, null, 2));
        throw new Error('The measured table must render the independently read row 00007 of the selected NeXus member',
          {cause: error});
      });
      await page.screenshot({path: join(output, source + '-measured.png')});
    }

    const online = await openBrowser();
    let ui = await openProject(online.page);
    await ui.click('experiments.downloadData');
    const record = await cacheRecord(online.page, checksum, true);
    assert.deepEqual(Object.fromEntries(record.files.map(file => [file.name, [file.size, file.sha]])), {
      'series.h5': [body.length, checksum],
      'series.h5.blocks': [table.length, tableDigest],
    }, 'Download must publish a complete file and its independently hashed sidecar');
    assert(receipts.some(item => item.source === 'online' && item.path === sourcePath && item.method === 'GET') &&
      receipts.some(item => item.source === 'online' && item.path === tablePath && item.method === 'GET'),
    'The first Download must reach both independently served resources');

    source = 'offline';
    const cutoff = receipts.length;
    ui = await openProject(online.page, true);
    if ((await ui.read('experiments.downloadData'))?.enabled) await ui.click('experiments.downloadData');
    await measuredTemplate(online.page, ui);
    assert.deepEqual(receipts.slice(cutoff), [],
      'A reloaded browser must read the linked data without contacting either offline resource');
    console.log('Offline saved-project reload passed');

    // Change the body and its storage checksum together. The saved project still binds the original bytes.
    await online.page.evaluate(async ({record, body, sha}) => navigator.locks.request('edi-cache', async () => {
      const root = await navigator.storage.getDirectory();
      const cache = await root.getDirectoryHandle('edi-cache');
      const folders = await cache.getDirectoryHandle('files');
      const folder = await folders.getDirectoryHandle(record.folder);
      const file = record.files.find(file => file.name === 'series.h5');
      const handle = await folder.getFileHandle(file.file);
      const writer = await handle.createWritable();
      await writer.write(Uint8Array.from(atob(body), byte => byte.charCodeAt(0)));
      await writer.close();
      const db = await new Promise((ok, fail) => {
        const request = indexedDB.open('edi-cache');
        request.onsuccess = () => ok(request.result);
        request.onerror = () => fail(request.error);
      });
      try {
        await new Promise((ok, fail) => {
          const transaction = db.transaction('entries', 'readwrite');
          transaction.oncomplete = ok;
          transaction.onabort = () => fail(transaction.error);
          const store = transaction.objectStore('entries');
          const request = store.get(record.digest);
          request.onsuccess = () => {
            const current = request.result;
            if (current?.folder !== record.folder) return transaction.abort();
            current.files.find(item => item.name === file.name).sha = sha;
            store.put(current);
          };
        });
      } finally {
        db.close();
      }
    }), {record, body: wrongBody.toString('base64'), sha: digest(wrongBody)});
    source = 'offline-damaged';
    ui = await openProject(online.page, true);
    if ((await ui.read('experiments.downloadData'))?.enabled) await ui.click('experiments.downloadData');
    const damagedCache = await ui.wait('refusal.dialog.message', {enabled: false});
    assert.match(damagedCache.text ?? '', /offline|not available|could not|checksum|digest/i,
      'A self-consistent storage record with the wrong body must still be refused by the saved link');
    assert(receipts.some(item => item.source === 'offline-damaged' && item.path === sourcePath && item.status === 503),
      'After refusing the restored bytes, the app must attempt a fresh read of the unavailable source');
    await online.context.close();
    console.log('A wrong kept body was refused even with a matching storage checksum');

    source = 'wrong-body';
    const damaged = await openBrowser();
    ui = await openProject(damaged.page);
    await ui.click('experiments.downloadData');
    const refusal = await ui.wait('refusal.dialog.message', {enabled: false});
    assert.match(refusal.text ?? '', /SHA-256|checksum|digest/i,
      'The refusal must identify the saved link checksum when the body has the wrong bytes');
    assert(receipts.some(item => item.source === 'wrong-body' && item.path === sourcePath && item.method === 'GET'),
      'The browser must actually receive the deliberately mismatched body');
    assert.equal((await cacheRecord(damaged.page, checksum, false))?.files.some(file => file.name === 'series.h5') ?? false,
      false, 'A refused body must not enter the kept cache under the saved identity');
    await damaged.context.close();
    console.log('A wrong body was refused');

    source = 'wrong-table';
    const changed = await openBrowser();
    ui = await openProject(changed.page);
    await ui.click('experiments.downloadData');
    const fallback = await cacheRecord(changed.page, checksum, true);
    const trial = receipts.filter(item => item.source === 'wrong-table' && item.method === 'GET');
    assert(trial.some(item => item.path === tablePath && item.status === 200) &&
      trial.some(item => item.path === sourcePath && item.range === null && item.status === 200) &&
      trial.every(item => item.range === null),
    'The altered sidecar must reach admission and only the checked whole-file fallback can supply data');
    assert.deepEqual(fallback.files.map(file => [file.name, file.sha]), [['series.h5', checksum]],
      'The kept record must contain the verified body and refuse the mismatched sidecar');
    await measuredTemplate(changed.page, ui);
    console.log('A wrong sidecar was refused and the checked whole-file fallback passed');
  } finally {
    await writeFile(join(output, 'http-receipts.json'), JSON.stringify(receipts, null, 2));
    if (active && !active.isClosed()) {
      await active.screenshot({path: join(output, 'final.png'), timeout: 5000})
        .catch(error => console.error('Final browser capture:', error.message));
    }
    await browser?.close();
    server.closeAllConnections();
    await new Promise(ok => server.close(ok));
  }
}

await run();
