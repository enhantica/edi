// Run the shipped storage script in two tabs that save new project folders into one picked folder.
// Usage: node new_folder_controls.mjs <edi checkout> <Chromium> <scenario>
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {createServer} from 'node:http';
import {join} from 'node:path';

const [root, chrome, scenario] = process.argv.slice(2);
const source = await readFile(join(root, 'app/src/web_storage.cpp'), 'utf8');
const bodies = Object.fromEntries([
  'edi_storage_install',
  'edi_storage_new_folder',
  'edi_storage_write',
  'edi_storage_publish_untitled',
  'edi_storage_resume',
].map(name => {
  const match = source.match(new RegExp('EM_JS\\([^,]+,\\s*' + name + ',\\s*\\([^]*?\\), \\{([^]*?)\\n\\}\\);'));
  assert(match, 'The browser must execute the shipped ' + name + ' entry point');
  return [name, match[1]];
}));
const toolchain = process.env.EDI_WASM_TOOLCHAIN || join(process.env.HOME, '.cache/edi-wasm');
const {chromium} = await import(join(toolchain, 'playwright/node_modules/playwright-core/index.mjs'));
const server = createServer((_req, res) => {
  res.setHeader('Content-Type', 'text/html');
  res.end('<!doctype html><title>New project folders</title>');
});
await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
const browser = await chromium.launch({executablePath: chrome, args: ['--no-sandbox'], headless: true});

async function install(page) {
  await page.goto('http://127.0.0.1:' + server.address().port);
  await page.evaluate(async bodies => {
    const jobs = new Map();
    const Module = {
      _edi_storage_answered: (job, value) => jobs.get(job)(JSON.parse(value)),
      _edi_storage_serial_finished: () => {},
    };
    function invoke(name, args = {}) {
      new Function('FS', 'Module', 'UTF8ToString', 'stringToNewUTF8', ...Object.keys(args), bodies[name])(
        {mkdirTree() {}, writeFile() {}}, Module, value => value, value => value, ...Object.values(args));
    }
    for (const method of ['queryPermission', 'requestPermission'])
      FileSystemHandle.prototype[method] = async () => 'granted';
    invoke('edi_storage_install');
    const S = globalThis.ediStorage;
    const paths = new Map();
    // Only the app's data marshalling is stood in for; the files, records and locks are the browser's.
    S.policy = (operation, args) => {
      if (operation === 0) return crypto.randomUUID();
      if (operation === 2) return void paths.set(args.key, args.paths);
      if (operation === 3) return paths.get(args.key).filter(path => !args.paths.includes(path));
      if (operation === 5)
        return {key: args.key, kind: args.kind, name: args.name, handle: args.handle, saved: true};
      if (operation === 8) return args.root + '/' + args.name;
      if (operation === 12)
        return {key: args.key, kind: args.kind, name: args.name, handle: args.handle, saved: true};
      if (operation === 15) return args.kind;
      if (operation === 18) return {ok: true, key: args.key};
      if (operation === 21) return verdicts.shift() ?? {outcome: 'go'};
      throw new Error('Unexpected storage marshalling operation ' + operation);
    };
    const parent = await (await navigator.storage.getDirectory()).getDirectoryHandle('picked', {create: true});
    S.handles.set('parent', parent);
    const encoded = text => new TextEncoder().encode(text);
    let nextJob = 0;
    function run(name, args, text) {
      const job = ++nextJob;
      const answer = new Promise(resolve => jobs.set(job, resolve));
      S.staged.set(job, [['project.edi', encoded(text)], ['structures/a.edi', encoded(text)]]);
      invoke(name, {job, ...args});
      invoke('edi_storage_resume', {job});
      return answer;
    }
    const write = (key, name, text) => run('edi_storage_write',
      {key_utf8: key, kind_utf8: 'folder', name_utf8: name, recovery: 0}, text);
    const newFolder = (key, name) => invoke('edi_storage_new_folder',
      {parent_utf8: 'parent', name_utf8: name, key_utf8: key});
    const {put} = IDBObjectStore.prototype;
    const {getDirectoryHandle, getFileHandle} = FileSystemDirectoryHandle.prototype;
    let verdicts = [];
    globalThis.folderTest = {
      write,
      save(key, name, text) {
        newFolder(key, name);
        return write(key, name, text);
      },
      first(key, name, text) {
        newFolder(key, name);
        return run('edi_storage_publish_untitled',
          {untitled_utf8: 'untitled-' + key, op: 1, stage_utf8: key, name_utf8: name}, text);
      },
      async files(name) {
        try {
          const found = {};
          for (const [path, handle] of await S.walk(await parent.getDirectoryHandle(name), '', []))
            found[path] = await (await handle.getFile()).text();
          return found;
        } catch (error) {
          if (error.name === 'NotFoundError') return null;
          throw error;
        }
      },
      async place(name, file, text) {
        const names = file.split('/');
        let folder = await parent.getDirectoryHandle(name, {create: true});
        for (const part of names.slice(0, -1)) folder = await folder.getDirectoryHandle(part, {create: true});
        const stream = await (await getFileHandle.call(folder, names.at(-1), {create: true})).createWritable();
        await stream.write(text);
        await stream.close();
      },
      // As from a cloud: the files come once the name was found free, just before the folder is made.
      placeAfterCheck(name, files) {
        FileSystemDirectoryHandle.prototype.getDirectoryHandle = async function (asked, options) {
          if (asked === name && options?.create) {
            FileSystemDirectoryHandle.prototype.getDirectoryHandle = getDirectoryHandle;
            for (const [file, text] of Object.entries(files)) await folderTest.place(name, file, text);
          }
          return getDirectoryHandle.call(this, asked, options);
        };
      },
      // A file comes at a path the save has still to write: before the save looks there, or after it made its own.
      placeDuringWrite(name, text, late) {
        const prototype = FileSystemDirectoryHandle.prototype;
        const [method, part, original] = late ? ['getFileHandle', 'a.edi', getFileHandle]
                                              : ['getDirectoryHandle', 'structures', getDirectoryHandle];
        prototype[method] = async function (asked, options) {
          const handle = await original.call(this, asked, options);
          if (asked === part && options?.create) {
            prototype[method] = original;
            await folderTest.place(name, 'structures/a.edi', text);
          }
          return handle;
        };
      },
      // Both questions of a first save: before the folder is made, and in the publishing transaction.
      answerFirst(outcome, message) {
        verdicts = [{outcome: 'go'}, {outcome, message}];
      },
      async open(name) {
        return (await S.openFolder(await parent.getDirectoryHandle(name), '/opened')).key;
      },
      refuseRecords(refuse) {
        IDBObjectStore.prototype.put = !refuse ? put : function (record) {
          const request = put.call(this, record);
          if (record.saved) this.transaction.abort();
          return request;
        };
      },
      holdAfterWrite() {
        const writeTo = S.writeTo;
        S.writeTo = async (...args) => {
          await writeTo(...args);
          globalThis.written = true;
          await new Promise(() => {});
        };
      },
    };
  }, bodies);
}

const call = (page, method, ...args) => page.evaluate(([method, args]) => folderTest[method](...args), [method, args]);
const project = text => ({'project.edi': text, 'structures/a.edi': text});
const saved = answer => answer.ok && (answer.outcome ?? 'published') === 'published';

async function together(first, second) {
  for (const [one, other] of [['save', 'save'], ['first', 'save'], ['first', 'first']]) {
    const name = one + '-' + other;
    const answers = await Promise.all([
      call(first, one, 'a-' + name, name, 'First tab'), call(second, other, 'b-' + name, name, 'Second tab')]);
    assert.equal(answers.filter(saved).length, 1, 'One of two saves of the same new folder is kept');
    assert.match(answers.find(answer => !saved(answer)).message, /already exists in picked/);
    assert.deepEqual(await call(first, 'files', name), project(saved(answers[0]) ? 'First tab' : 'Second tab'),
      'The folder holds the files of the save that was kept, and only those');
  }
}

const left = /The folder (\S+) in picked may be incomplete and was left there/;

async function appearing(first) {
  for (const method of ['save', 'first']) {
    // Other files, and the very project being saved, as a cloud's copy of it would be.
    for (const [kind, files] of [['other', {'notes.txt': 'from elsewhere'}], ['same', project('Late')]]) {
      const name = kind + '-' + method;
      await call(first, 'placeAfterCheck', name, files);
      assert.match((await call(first, method, 'late-' + name, name, 'Late')).message, /already exists in picked/);
      assert.deepEqual(await call(first, 'files', name), files,
        'A folder that came after the check is neither written nor removed');
    }
    for (const late of [false, true]) {
      const name = 'during-' + late + '-' + method;
      await call(first, 'placeDuringWrite', name, 'from elsewhere', late);
      const answer = await call(first, method, 'late-' + name, name, 'Mine');
      assert.equal(answer.ok, false, 'A save that meets another file in its folder fails');
      assert.match(answer.message, left);
      assert.deepEqual(await call(first, 'files', name),
        {'project.edi': 'Mine', 'structures/a.edi': 'from elsewhere'}, 'The other file is not overwritten');
    }
  }
}

async function unrecorded(first) {
  for (const method of ['save', 'first']) {
    const name = 'unrecorded-' + method;
    await call(first, 'refuseRecords', true);
    const answer = await call(first, method, 'lost-' + method, name, 'Lost');
    assert.equal(answer.ok, false, 'A save whose record the browser refuses fails');
    assert(!answer.cancelled, 'It does not pass as cancelled');
    assert.match(answer.message, left, 'It says which folder it left');
    assert.deepEqual(await call(first, 'files', name), project('Lost'), 'What it wrote stays');
    await call(first, 'refuseRecords', false);
    assert.match((await call(first, method, 'retry-' + method, name, 'Retry')).message, /already exists in picked/);
    assert.deepEqual(await call(first, 'files', name), project('Lost'), 'The next save leaves it alone too');
    assert(saved(await call(first, method, 'other-' + method, name + '-2', 'Retry')), 'Another name can be saved');
  }
  for (const outcome of ['rejected', 'lost']) {
    await call(first, 'answerFirst', outcome, outcome === 'rejected' ? 'The project changed.' : undefined);
    const answer = await call(first, 'first', 'answer-' + outcome, outcome, 'Written');
    assert.equal(answer.outcome, outcome);
    assert.match(answer.message, left, 'A first save that is not published says which folder it left');
    assert.deepEqual(await call(first, 'files', outcome), project('Written'));
  }
}

async function interrupted(first, second, context) {
  for (const method of ['save', 'first']) {
    for (const reopened of [false, true]) {
      const name = method + '-cut-' + reopened;
      const closing = await context.newPage();
      await install(closing);
      await call(closing, 'holdAfterWrite');
      call(closing, method, 'cut-' + name, name, 'Cut short').catch(() => {});
      await closing.waitForFunction(() => globalThis.written);
      await closing.close();
      const key = reopened && await call(first, 'open', name);
      const answer = await call(second, method, 'next-' + name, name, 'Next');
      assert.match(answer.message, /already exists in picked/);
      assert.deepEqual(await call(second, 'files', name), project('Cut short'),
        'The folder of a save cut short stays: it may be the only copy of the work');
      if (!reopened) continue;
      assert(saved(await call(first, 'write', key, name, 'Saved after reopening')));
      assert.deepEqual(await call(first, 'files', name), project('Saved after reopening'));
    }
  }
}

async function again(first) {
  assert(saved(await call(first, 'save', 'place', 'ordinary', 'Once')));
  assert(saved(await call(first, 'write', 'place', 'ordinary', 'Twice')));
  assert.deepEqual(await call(first, 'files', 'ordinary'), project('Twice'), 'A later Save writes the same folder');
}

const controls = {together, appearing, unrecorded, interrupted, again};
try {
  assert(Object.hasOwn(controls, scenario), 'The browser runs one named control');
  const context = await browser.newContext();
  const first = await context.newPage(), second = await context.newPage();
  await Promise.all([install(first), install(second)]);
  await controls[scenario](first, second, context);
} finally {
  await browser.close();
  server.close();
}
