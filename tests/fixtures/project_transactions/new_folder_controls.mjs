// Run the shipped storage script in two tabs that share a picked folder.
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
  'edi_storage_load',
  'edi_storage_pick_file',
  'edi_storage_pick_open',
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
    const restored = new Map();
    const fs = {
      mkdirTree() {},
      writeFile(path, bytes) { restored.set(path, new TextDecoder().decode(bytes)); },
    };
    const Module = {
      _edi_storage_answered: (job, value) => jobs.get(job)(JSON.parse(value)),
      _edi_storage_serial_finished: () => {},
    };
    function invoke(name, args = {}) {
      new Function('FS', 'Module', 'UTF8ToString', 'stringToNewUTF8', ...Object.keys(args), bodies[name])(
        fs, Module, value => value, value => value, ...Object.values(args));
    }
    for (const method of ['queryPermission', 'requestPermission'])
      FileSystemHandle.prototype[method] = async () => 'granted';
    invoke('edi_storage_install');
    const S = globalThis.ediStorage;
    const paths = new Map();
    const excludedFromCopy = path => path.split('/').some(part => part.startsWith('.') || part === 'build');
    // Only the app's data marshalling is stood in for; the files, records and locks are the browser's.
    S.policy = (operation, args) => {
      if (operation === 0) return crypto.randomUUID();
      if (operation === 2) return void paths.set(args.key, args.paths);
      if (operation === 3)
        return (paths.get(args.key) ?? []).filter(path => !args.paths.includes(path) && !excludedFromCopy(path));
      if (operation === 5)
        return {...args.record, key: args.key, kind: args.kind, name: args.name, saved: true,
                ...(args.handle ? {handle: args.handle} : {})};
      if (operation === 8) return args.root + '/' + args.name;
      if (operation === 12)
        return {key: args.key, kind: args.kind, name: args.name, handle: args.handle, saved: true};
      if (operation === 4) return [];
      if (operation === 6) return !!args.recovery;
      if (operation === 7) return ['edi', 'recovery', args.key];
      if (operation === 15) return args.recovery ? 'browser' : args.kind;
      if (operation === 16) return args.record.kind === 'folder';
      if (operation === 17) return {ok: true};
      if (operation === 18)
        return {ok: true, key: args.key, name: args.handle.name, path: args.root + '/' + args.handle.name};
      if (operation === 22) return excludedFromCopy(args.path);
      // An archive here is its text; it names the files it holds beside its project itself.
      if (operation === 23) return new TextDecoder().decode(args.data).match(/^beside: (.*)$/m)?.[1] ?? '';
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
      const files = typeof text === 'string' ? {'project.edi': text, 'structures/a.edi': text} : text;
      S.staged.set(job, Object.entries(files).map(([path, body]) => [path, encoded(body)]));
      invoke(name, {job, ...args});
      invoke('edi_storage_resume', {job});
      return answer;
    }
    const write = (key, name, text) => run('edi_storage_write',
      {key_utf8: key, kind_utf8: 'folder', name_utf8: name, recovery: 0}, text);
    const answered = (name, args) => {
      const job = ++nextJob;
      const answer = new Promise(resolve => jobs.set(job, resolve));
      invoke(name, {job, ...args});
      return answer;
    };
    const newFolder = (key, name) => invoke('edi_storage_new_folder',
      {parent_utf8: 'parent', name_utf8: name, key_utf8: key});
    const {put} = IDBObjectStore.prototype;
    const {getDirectoryHandle, getFileHandle} = FileSystemDirectoryHandle.prototype;
    async function entry(path) {
      const parts = path.split('/');
      const leaf = parts.pop();
      let folder = parent;
      for (const part of parts) folder = await getDirectoryHandle.call(folder, part);
      return [folder, leaf];
    }
    let verdicts = [];
    globalThis.folderTest = {
      write,
      async writeObserved(key, name, files) {
        const prototype = FileSystemFileHandle.prototype;
        const {createWritable} = prototype;
        const writes = [];
        prototype.createWritable = function (...args) {
          writes.push(this.name);
          return createWritable.apply(this, args);
        };
        try {
          return {answer: await write(key, name, files), writes};
        } finally {
          prototype.createWritable = createWritable;
        }
      },
      keep: (key, name, text) => run('edi_storage_write',
        {key_utf8: key, kind_utf8: name.endsWith('.zip') ? 'zip' : 'folder', name_utf8: name, recovery: 1}, text),
      load: (key, recovery) => answered('edi_storage_load', {key_utf8: key, recovery, root_utf8: '/opened'}),
      async pickArchive(name) {
        return (await folderTest.pickSave(name, '')).key;
      },
      // As Chrome's own chooser does, the file picked is emptied before the page gets it.
      async pickSave(name, start) {
        window.showSaveFilePicker = async () => {
          const handle = await getFileHandle.call(parent, name, {create: true});
          await (await handle.createWritable()).close();
          return handle;
        };
        return answered('edi_storage_pick_file', {suggested_utf8: name, start_utf8: start});
      },
      // The permission a reload took away, and whether the user gives it again.
      permission(allowed) {
        let state = 'prompt';
        FileSystemHandle.prototype.queryPermission = async () => state;
        FileSystemHandle.prototype.requestPermission = async () => (state = allowed ? 'granted' : 'denied');
      },
      // What an earlier version kept says nothing about the other files.
      async forgetOthers(key) {
        const record = await S.record(key);
        delete record.others;
        await S.put(record);
      },
      // The next file picked cannot be written again after the chooser emptied it.
      failRestore() {
        const {createWritable} = FileSystemFileHandle.prototype;
        let calls = 0;
        FileSystemFileHandle.prototype.createWritable = function(...args) {
          if (++calls === 2) throw new DOMException('The disk is full', 'QuotaExceededError');
          return createWritable.apply(this, args);
        };
      },
      async openArchive(name) {
        window.showOpenFilePicker = async () => [await getFileHandle.call(parent, name)];
        return answered('edi_storage_pick_open', {kind_utf8: 'zip', root_utf8: '/opened'});
      },
      archive: (key, name, text) => run('edi_storage_write',
        {key_utf8: key, kind_utf8: 'zip', name_utf8: name, recovery: 0}, {[name]: text}),
      async placeFile(name, text) {
        const stream = await (await getFileHandle.call(parent, name)).createWritable();
        await stream.write(text);
        await stream.close();
      },
      text: async name => (await (await getFileHandle.call(parent, name)).getFile()).text(),
      async drop(path) {
        const [folder, leaf] = await entry(path);
        await folder.removeEntry(leaf);
      },
      async observeFile(path) {
        try {
          const [folder, leaf] = await entry(path);
          const file = await (await getFileHandle.call(folder, leaf)).getFile();
          return {size: file.size, time: file.lastModified, text: await file.text()};
        } catch (error) {
          if (error.name === 'NotFoundError') return null;
          throw error;
        }
      },
      restoredFiles: name => Object.fromEntries([...restored]
        .filter(([path]) => path.startsWith('/opened/' + name + '/'))
        .map(([path, text]) => [path.slice(('/opened/' + name + '/').length), text])),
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
      async pickFolder(name) {
        window.showDirectoryPicker = async () => getDirectoryHandle.call(parent, name);
        return answered('edi_storage_pick_open', {kind_utf8: 'folder', root_utf8: '/opened'});
      },
      records: () => S.store('readonly', store => store.count()),
      // The kept changes of a version that took the picked folder for the project's own.
      forgetInside(key, seen) {
        S.inside.delete(key);
        S.seen.set(key, new Map(seen));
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
      assert.match(answer.details, left);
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
    assert.match(answer.details, left, 'It says which folder it left');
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
    if (outcome === 'rejected') {
      assert.equal(answer.message, 'The project changed.');
      assert.match(answer.details, left, 'The rejected first save explains which folder it left in Details');
    } else {
      assert.match(answer.message, left, 'The lost first save uses the abandoned folder as its summary');
    }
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

async function again(first, second) {
  assert(saved(await call(first, 'save', 'place', 'ordinary', 'Once')));
  assert(saved(await call(first, 'write', 'place', 'ordinary', 'Twice')));
  assert.deepEqual(await call(first, 'files', 'ordinary'), project('Twice'), 'A later Save writes the same folder');

  const changed = /has changed on the disk/;
  const kept = /was kept and nothing was saved/;
  const verifyStaleSave = answer => {
    assert.match(answer.message, changed);
    assert.match(answer.details, kept);
  };
  // Another tab opens the new project and saves it; the first tab's copy is then out of date.
  const other = await call(second, 'open', 'ordinary');
  assert(saved(await call(second, 'write', other, 'ordinary', 'Second tab')));
  for (const round of [1, 2])
    verifyStaleSave(await call(first, 'write', 'place', 'ordinary', 'First tab ' + round));
  assert.deepEqual(await call(first, 'files', 'ordinary'), project('Second tab'), 'The other tab\'s save is not lost');
  const reopened = await call(first, 'open', 'ordinary');
  assert(saved(await call(first, 'write', reopened, 'ordinary', 'After reopening')));
  const turns = await Promise.all([call(first, 'write', reopened, 'ordinary', 'At once, first'),
    call(second, 'write', await call(second, 'open', 'ordinary'), 'ordinary', 'At once, second')]);
  assert(turns.some(saved), 'Two saves of one folder take turns');

  // Files the project only carries: an edit made outside stays, whatever the app has read.
  const full = {...project('Full'), 'notes.txt': 'as read', 'structures/b.edi': 'B'};
  for (const [file, text] of Object.entries(full)) await call(first, 'place', 'carried', file, text);
  const carried = await call(first, 'open', 'carried');
  await call(first, 'place', 'carried', 'notes.txt', 'edited outside');
  const answer = await call(first, 'write', carried, 'carried', {...full, 'project.edi': 'Saved'});
  assert(saved(answer));
  assert.match(answer.message, /left as they are there: notes\.txt/, 'The user is told which file was left');
  assert.deepEqual(await call(first, 'files', 'carried'),
    {...full, 'project.edi': 'Saved', 'notes.txt': 'edited outside'});
  // A file this save would remove or replace, changed outside: nothing is touched.
  await call(first, 'place', 'carried', 'structures/b.edi', 'B edited outside');
  const before = await call(first, 'files', 'carried');
  const {'structures/b.edi': _, ...without} = full;
  for (const files of [without, {...full, 'structures/b.edi': 'B edited here'}, {...full, 'project.edi': 'Again'}])
    verifyStaleSave(await call(first, 'write', carried, 'carried', files));
  assert.deepEqual(await call(first, 'files', 'carried'), before);
  const current = await call(first, 'open', 'carried');
  assert(saved(await call(first, 'write', current, 'carried', without)));
  assert.equal((await call(first, 'files', 'carried'))['structures/b.edi'], undefined,
    'An unchanged file the project gave up is removed');

  // Changes kept over a reload still know what they were made from.
  for (const outside of [false, true]) {
    const name = 'kept-' + outside;
    assert(saved(await call(first, 'save', 'key-' + name, name, 'Saved')));
    assert(saved(await call(first, 'keep', 'key-' + name, name, 'Unsaved')));
    if (outside) await call(second, 'place', name, 'project.edi', 'edited outside');
    await install(first);
    assert((await call(first, 'load', 'key-' + name, 1)).ok);
    const answer = await call(first, 'write', 'key-' + name, name, 'Continued');
    assert.equal(saved(answer), !outside, answer.message);
    assert.deepEqual(await call(first, 'files', name),
      outside ? {...project('Saved'), 'project.edi': 'edited outside'} : project('Continued'));
  }

  const archive = await call(first, 'pickArchive', 'project.zip');
  assert(saved(await call(first, 'archive', archive, 'project.zip', 'One')));
  assert(saved(await call(first, 'archive', archive, 'project.zip', 'Two')));
  await call(second, 'placeFile', 'project.zip', 'Synced');
  verifyStaleSave(await call(first, 'archive', archive, 'project.zip', 'Three'));
  assert.equal(await call(first, 'text', 'project.zip'), 'Synced', 'A changed archive is not replaced');
}

async function staleTab(first, second) {
  const name = 'shared-project';
  const original = {'project.edi': 'Original project title', 'structures/a.edi': 'Original phase'};
  assert(saved(await call(first, 'save', 'created-here', name, original)), 'The first tab creates the project');

  const other = await call(second, 'open', name);
  const newer = {...original, 'structures/a.edi': 'Phase updated in the second tab'};
  assert(saved(await call(second, 'write', other, name, newer)), 'The second tab completes its Save');
  assert.deepEqual(await call(first, 'files', name), newer, 'The second tab put its exact bytes on disk');

  const stale = {...original, 'project.edi': 'Unrelated title edit in the first tab'};
  const refused = await call(first, 'write', 'created-here', name, stale);
  assert.equal(refused.ok, false, 'An unrelated edit in a stale tab must not discard a completed save');
  assert.match(refused.details, /structures\/a\.edi/, 'The refusal identifies the conflicting member');
  assert.deepEqual(await call(first, 'files', name), newer, 'Neither member changes on a refused Save');
}

async function outsideMember(first, second, change) {
  const name = 'outside-' + change;
  const original = {'project.edi': 'Original title', 'structures/a.edi': 'Original phase'};
  for (const [path, body] of Object.entries(original)) await call(second, 'place', name, path, body);
  const opened = await call(first, 'open', name);
  const external = 'Phase edited outside the app after Open';
  await call(second, 'place', name, 'structures/a.edi', external);

  const staged = {'project.edi': 'Local title edit'};
  if (change === 'replace') staged['structures/a.edi'] = 'Local phase edit';
  const refused = await call(first, 'write', opened, name, staged);
  assert.equal(refused.ok, false, 'Save must refuse to ' + change + ' a phase edited since Open');
  assert.match(refused.details, /structures\/a\.edi/, 'The refusal identifies the externally edited phase');
  assert.deepEqual(await call(first, 'files', name), {...original, 'structures/a.edi': external},
    'The outside edit survives and the unrelated title edit is not written');
}

async function carriedMember(first, second) {
  const name = 'outside-notes';
  const original = {'project.edi': 'Original title', 'notes.txt': 'Original notes'};
  for (const [path, body] of Object.entries(original)) await call(second, 'place', name, path, body);
  const opened = await call(first, 'open', name);
  const external = 'Notes edited outside the app after Open';
  await call(second, 'place', name, 'notes.txt', external);

  const staged = {...original, 'project.edi': 'New title'};
  const answer = await call(first, 'write', opened, name, staged);
  assert(saved(answer), 'A changed file carried through from Open must not block a project edit');
  assert.deepEqual(await call(first, 'files', name), {...staged, 'notes.txt': external},
    'Save writes the new project title and preserves the exact external notes');
  assert.match(answer.message, /notes\.txt/, 'The user is told which file was left on disk');
}

async function staleArchive(first, second) {
  const name = 'existing-project.zip';
  const picked = await call(second, 'pickArchive', name);
  assert(saved(await call(second, 'archive', picked, name, 'Initial archived project')),
    'The archive exists before the other tab opens it');
  const opened = await call(first, 'openArchive', name);
  assert(opened.ok && opened.kind === 'zip' && opened.key, 'Open binds the archive as a writable disk target');

  const external = 'Different archived project from disk sync';
  await call(second, 'placeFile', name, external);
  const refused = await call(first, 'archive', opened.key, name, 'Archived project edited in the app');
  assert.equal(refused.ok, false, 'Ordinary Save must refuse to replace a changed archive');
  assert.match(refused.message, /existing-project\.zip/, 'The refusal identifies the changed archive');
  assert.equal(await call(first, 'text', name), external, 'The changed archive retains its exact disk bytes');
}

async function overlappingSaves(first, second) {
  const name = 'overlapping-project';
  assert(saved(await call(first, 'save', 'first-place', name, 'Original project')), 'The first tab creates the project');
  const other = await call(second, 'open', name);
  const contenders = [project('First tab updated the project'), project('Second tab changes')];
  const answers = await Promise.all([
    call(first, 'write', 'first-place', name, contenders[0]),
    call(second, 'write', other, name, contenders[1]),
  ]);
  assert.equal(answers.filter(saved).length, 1, 'Only one overlapping Save from the same project version succeeds');
  const refused = answers.find(answer => !saved(answer));
  assert.match(refused.message, /has changed on the disk/, 'The other Save must report the stale disk version');
  assert.deepEqual(await call(first, 'files', name), contenders[answers.findIndex(saved)],
    'The folder contains the whole project from the Save that won');
}

async function openProject(first, second, name, files) {
  for (const [path, body] of Object.entries(files)) await call(second, 'place', name, path, body);
  const key = await call(first, 'open', name);
  assert(key, 'The first tab opens the already populated project folder');
  return key;
}

async function checkFolderRefusal(first, key, name, staged, disk, conflict) {
  const result = await call(first, 'write', key, name, staged);
  assert.deepEqual({saved: result.ok, files: await call(first, 'files', name)}, {saved: false, files: disk},
    'Save must refuse the conflict and preserve every disk member: ' + conflict);
  assert(result.details?.includes(conflict), 'The refusal identifies the conflicting member: ' + conflict);
}

async function holdFileTimestamp(first) {
  // Model a sync that preserves timestamps while replacing file contents.
  await first.evaluate(() => {
    Object.defineProperty(File.prototype, 'lastModified', {get: () => Date.UTC(2026, 0, 1)});
  });
}

async function sameFileMetadata(first, second) {
  const name = 'same-file-metadata';
  const path = 'structures/a.edi';
  const original = {'project.edi': 'Original title', [path]: '_cell.length_a 4.12\n'};
  await holdFileTimestamp(first);
  const key = await openProject(first, second, name, original);
  const before = await call(first, 'observeFile', name + '/' + path);
  const changed = '_cell.length_a 4.18\n';
  await call(second, 'place', name, path, changed);
  assert.deepEqual(await call(first, 'observeFile', name + '/' + path), {...before, text: changed},
    'The replacement changes the member bytes while preserving its visible size and timestamp');
  await checkFolderRefusal(first, key, name, {...original, 'project.edi': 'Local title'},
    {...original, [path]: changed}, path);
}

async function sameArchiveMetadata(first, second) {
  const name = 'same-archive-metadata.zip';
  const key = await call(second, 'pickArchive', name);
  assert(saved(await call(second, 'archive', key, name, 'Archive revision 1')), 'The archive exists before Open');
  await holdFileTimestamp(first);
  const opened = await call(first, 'openArchive', name);
  assert(opened.ok && opened.key, 'The first tab opens the original archive');
  const before = await call(first, 'observeFile', name);
  const changed = 'Archive revision 2';
  await call(second, 'placeFile', name, changed);
  assert.deepEqual(await call(first, 'observeFile', name), {...before, text: changed},
    'The replacement changes the archive bytes while preserving its visible size and timestamp');
  const result = await call(first, 'archive', opened.key, name, 'Local project edit');
  assert.deepEqual({saved: result.ok, text: await call(first, 'text', name)}, {saved: false, text: changed},
    'A Save must refuse the changed archive and preserve its exact bytes');
}

async function missingMember(first, second) {
  const name = 'missing-member';
  const path = 'structures/b.edi';
  const remaining = {'project.edi': 'Original title', 'structures/a.edi': 'Phase A'};
  const original = {...remaining, [path]: 'Phase B'};
  const key = await openProject(first, second, name, original);
  await call(second, 'drop', name + '/' + path);
  await checkFolderRefusal(first, key, name, {...original, 'project.edi': 'Local title'}, remaining, path);

  const staged = {...remaining, 'project.edi': 'Local title'};
  assert(saved(await call(first, 'write', key, name, staged)), 'Save succeeds when the tab also removed the member');
  assert.deepEqual(await call(first, 'files', name), staged, 'The removed member stays absent after a successful Save');
}

async function missingArchive(first, second) {
  const name = 'missing-archive.zip';
  const key = await call(second, 'pickArchive', name);
  assert(saved(await call(second, 'archive', key, name, 'Original archive')), 'The archive exists before Open');
  const opened = await call(first, 'openArchive', name);
  assert(opened.ok && opened.key, 'The first tab opens the original archive');
  await call(second, 'drop', name);
  const result = await call(first, 'archive', opened.key, name, 'Local project edit');
  assert.equal(result.ok, false, 'Save must refuse a deleted archive');
  assert.equal(await call(first, 'observeFile', name), null, 'Save must leave a deleted archive absent');
  assert(result.message?.includes(name), 'Save explains which archive was removed');
}

async function recoveredRemoval(first, second) {
  const name = 'recovered-removal';
  const staged = {'project.edi': 'Original title', 'structures/a.edi': 'Phase A'};
  const original = {...staged, 'structures/b.edi': 'Phase B'};
  const key = await openProject(first, second, name, original);
  assert(saved(await call(first, 'keep', key, name, staged)), 'The tab keeps its local removal for recovery');
  assert.deepEqual(await call(first, 'files', name), original, 'Keeping the working copy leaves the disk project intact');
  await install(first);
  assert((await call(first, 'load', key, 1)).ok, 'A reloaded tab continues the locally kept project');
  assert.deepEqual(await call(first, 'restoredFiles', name), staged, 'The restored working copy still omits Phase B');
  assert(saved(await call(first, 'write', key, name, staged)), 'The recovered tab can publish the removal');
  assert.deepEqual(await call(first, 'files', name), staged, 'Save after recovery removes the correct file on disk');
}

const shared = 'The project and more\nbeside: README.txt, a.xye';

async function sharedArchive(first, second) {
  await call(second, 'pickArchive', 'sent.zip');
  await call(second, 'placeFile', 'sent.zip', shared);
  const opened = await call(first, 'openArchive', 'sent.zip');
  assert(opened.ok && opened.kind === 'zip', 'The archive opens as a place on the disk');
  return opened.key;
}

// Changes kept before a reload go on, but never into an archive whose other files a save would remove.
async function recoveredShared(first, second) {
  const key = await sharedArchive(first, second);
  for (const earlier of [false, true]) {
    assert(saved(await call(first, 'keep', key, 'sent.zip', 'Edited')), 'The changes are kept');
    if (earlier) await call(first, 'forgetOthers', key);
    await install(first);
    assert((await call(first, 'load', key, 1)).ok, 'A reloaded tab continues the kept project');
    const refused = await call(first, 'archive', key, 'sent.zip', 'Edited');
    assert.equal(await call(first, 'text', 'sent.zip'), shared, 'The archive keeps its other files');
    assert.equal(refused.ok, false, 'Save is refused');
    assert.match(refused.message, /sent\.zip also holds files beside the project.*README\.txt, a\.xye/);
    assert.deepEqual(await call(first, 'restoredFiles', 'sent.zip'), project('Edited'), 'The kept changes are still there');
  }
  // Without the others known, as with them, another name takes the project.
  const other = await call(first, 'pickSave', 'mine.zip', key);
  assert(other.ok && saved(await call(first, 'archive', other.key, 'mine.zip', 'Edited')), 'Another name is saved');
  assert(saved(await call(first, 'archive', other.key, 'mine.zip', 'Edited again')), 'And saved again');
  assert.equal(await call(first, 'text', 'sent.zip'), shared, 'The first archive stays as it was');
}

// The archive picked again in the save chooser, which empties it, gets its bytes back.
async function pickedShared(first, second) {
  const key = await sharedArchive(first, second);
  const refused = await call(first, 'pickSave', 'sent.zip', key);
  assert.equal(await call(first, 'text', 'sent.zip'), shared, 'The picked archive holds what it held');
  assert.equal(refused.ok, false, 'Save project as is refused');
  assert.match(refused.message, /sent\.zip also holds files beside the project.*README\.txt, a\.xye/);
  assert.equal((await call(first, 'archive', key, 'sent.zip', 'Edited')).ok, false, 'Save is refused as before');

  // After a reload the browser asks again: a no stops before the chooser, so nothing is emptied.
  assert(saved(await call(first, 'keep', key, 'sent.zip', 'Edited')), 'The changes are kept');
  await install(first);
  assert((await call(first, 'load', key, 1)).ok, 'A reloaded tab continues the kept project');
  await call(first, 'permission', false);
  const denied = await call(first, 'pickSave', 'sent.zip', key);
  assert.equal(denied.ok, false, 'Nothing is picked without a look at the archive');
  assert.match(denied.message, /not allowed to read sent\.zip/);
  assert.equal(await call(first, 'text', 'sent.zip'), shared, 'The archive is not emptied');
}

// Changes kept by an earlier version do not say what else the archive holds: the save chooser looks first, too.
async function pickedEarlier(first, second) {
  await call(second, 'pickArchive', 'own.zip');
  await call(second, 'placeFile', 'own.zip', 'Only the project');
  const own = (await call(first, 'openArchive', 'own.zip')).key;
  const key = await sharedArchive(first, second);
  for (const [place, name] of [[own, 'own.zip'], [key, 'sent.zip']]) {
    assert(saved(await call(first, 'keep', place, name, 'Edited')), 'The changes are kept');
    await call(first, 'forgetOthers', place);
  }
  await install(first);
  for (const place of [own, key]) assert((await call(first, 'load', place, 1)).ok, 'A reloaded tab continues');
  const picked = await call(first, 'pickSave', 'own.zip', own);
  assert(picked.ok && saved(await call(first, 'archive', picked.key, 'own.zip', 'Edited')), 'An ordinary archive is saved');
  const refused = await call(first, 'pickSave', 'sent.zip', key);
  assert.equal(await call(first, 'text', 'sent.zip'), shared, 'The picked archive holds what it held');
  assert.equal(refused.ok, false, 'Save project as is refused');
  assert.match(refused.message, /sent\.zip also holds files beside the project.*README\.txt, a\.xye/);

  // Bytes that cannot be put back are not lost without a word.
  await call(first, 'failRestore');
  const emptied = await call(first, 'pickSave', 'sent.zip', key);
  assert.equal(emptied.ok, false, 'The save is refused');
  assert.match(emptied.message, /sent\.zip is empty now/);
  assert.match(emptied.details, /README\.txt, a\.xye/);
}

// An archive with nothing beside its project is picked and saved again as before.
async function pickedOwn(first, second) {
  await call(second, 'pickArchive', 'own.zip');
  await call(second, 'placeFile', 'own.zip', 'Only the project');
  const {key} = await call(first, 'openArchive', 'own.zip');
  assert(saved(await call(first, 'archive', key, 'own.zip', 'Edited')), 'Save writes the archive');
  const picked = await call(first, 'pickSave', 'own.zip', key);
  assert(picked.ok && saved(await call(first, 'archive', picked.key, 'own.zip', 'Edited again')), 'Save project as too');
  assert.equal(await call(first, 'text', 'own.zip'), 'Edited again');
}

async function addedMember(first, second, path, body) {
  const name = 'added-member';
  const original = {'project.edi': 'Original title', 'structures/a.edi': 'Phase A'};
  const key = await openProject(first, second, name, original);
  await call(second, 'place', name, path, body);
  await checkFolderRefusal(first, key, name, {...original, 'project.edi': 'Local title'},
    {...original, [path]: body}, path);
}

async function changedMeasurement(first, second, member, declaration) {
  const name = 'changed-measurement';
  const path = 'observations/frame.xye';
  const original = {'project.edi': 'Original title', [member]: declaration, [path]: '1 120 11\n2 90 9\n'};
  const key = await openProject(first, second, name, original);
  const changed = '1 143.5 12\n2 98 10\n';
  await call(second, 'place', name, path, changed);
  await checkFolderRefusal(first, key, name, {...original, 'project.edi': 'Local title'},
    {...original, [path]: changed}, path);
}

// A project in the one folder of the picked folder, with the user's own files beside it.
const beside = {'README.txt': 'About the sample', 'measured.xye': '1 120 11\n', '.git/HEAD': 'ref: refs/heads/main\n'};
const below = files => Object.fromEntries(Object.entries(files).map(([path, text]) => ['proj/' + path, text]));

async function projectBelow(first, second) {
  const name = 'lif';
  const original = {'project.edi': 'As read', 'structures/a.edi': 'Phase A', 'structures/b.edi': 'Phase B',
                    'notes.txt': 'Notes in the project'};
  for (const [path, body] of Object.entries({...beside, ...below(original)})) await call(second, 'place', name, path, body);
  const {'structures/b.edi': _, ...kept} = original;
  const check = async (title, message) => assert.deepEqual(await call(second, 'files', name),
    {...beside, ...below({...kept, 'project.edi': title})}, message);

  const opened = await call(first, 'pickFolder', name);
  assert.deepEqual(await call(first, 'restoredFiles', name), {...beside, ...below(original)},
    'What the project may link beside its folder is read too');
  assert(saved(await call(first, 'write', opened.key, 'proj', {...kept, 'project.edi': 'First'})));
  await check('First', 'A save writes and removes in the project\'s own folder only');
  assert.deepEqual([opened.name, opened.path], ['proj', '/opened/lif/proj'], 'The place is the project\'s own folder');

  // Reopened from the browser's record, then continued from the changes kept over a reload.
  await install(first);
  assert.equal((await call(first, 'load', opened.key, 0)).path, '/opened/lif/proj');
  assert(saved(await call(first, 'write', opened.key, 'proj', {...kept, 'project.edi': 'Second'})));
  await check('Second', 'So does a save after opening it from Recent projects');
  assert(saved(await call(first, 'keep', opened.key, 'proj', {...kept, 'project.edi': 'Kept'})));
  await install(first);
  assert((await call(first, 'load', opened.key, 1)).ok);
  assert(saved(await call(first, 'write', opened.key, 'proj', {...kept, 'project.edi': 'Third'})));
  await check('Third', 'So does a save of the changes kept over a reload');

  await call(first, 'forgetInside', opened.key, Object.keys({...beside, ...below(kept)}).map(path => [path, 'as read']));
  const refused = await call(first, 'write', opened.key, name, {...kept, 'project.edi': 'Lost'});
  assert.match(refused.message, /nothing was saved there/, 'Paths that name the folder above save nothing');
  await check('Third', 'And touch no file');
}

async function unclearFolder(first, second) {
  for (const [name, files, choice] of [
    ['several', {'one/project.edi': 'One', 'two/project.edi': 'Two', 'notes.txt': 'Mine'}, /own folder inside it: (one, two|two, one)\./],
    ['among-others', {'proj/project.edi': 'One', 'data/1.xye': '1 2 3'}, /own folder inside it: proj\./],
    ['deeper', {'a/b/project.edi': 'One'}, /the folder that holds project\.edi/],
    ['no-project', {'notes.txt': 'Mine'}, /the folder that holds project\.edi/],
    ['hidden', {'.trash/project.edi': 'Old'}, /the folder that holds project\.edi/],
  ]) {
    for (const [path, body] of Object.entries(files)) await call(second, 'place', name, path, body);
    const answer = await call(first, 'pickFolder', name);
    assert.equal(answer.ok, false, 'A folder that does not say which project it holds is refused: ' + name);
    assert.equal(answer.message, 'The folder ' + name + ' has no project.edi in it.');
    assert.match(answer.details, choice, 'The refusal says what to choose');
    assert.deepEqual(await call(second, 'files', name), files, 'And leaves the folder alone');
  }
  assert.equal(await call(first, 'records'), 0, 'A refused folder is not listed as a project');
}

const scan = folder => ({
  'analysis/analysis.edi': 'data_analysis\n_sequential_fit.data_dir ' + folder + '\n_sequential_fit.file_pattern *.dat\n',
});
const sequentialBanks = {
  'analysis/analysis.edi': "data_analysis\n_sequential_fit.data_dir 'My Scans/d20'\nloop_\n_sequential_fit_experiment.id\n"
    + '_sequential_fit_experiment.file_pattern\nbank1 *_1.dat\nbank2 *_2.dat\n',
};
const linked = {'experiments/linked.edi': "data_linked\n_data_source.file_name 'data/Late.xye'\n"};
const frame = '1 120 11\n2 90 9\n';
const arrivedCases = {
  'arrived-scan': {declared: scan('experiments/d20_scan'), conflict: 'experiments/d20_scan/4.dat'},
  'arrived-scan-beside': {declared: scan('./data/'), conflict: 'data/4.dat'},
  'arrived-scan-whole': {declared: scan('.'), conflict: '4.dat'},
  'arrived-joint': {declared: sequentialBanks, conflict: 'My Scans/d20/4_2.dat'},
  'arrived-linked': {declared: linked, conflict: 'data/Late.xye'},
  'arrived-results': {conflict: 'analysis/results.csv', content: 'frame,value\n4,0.12\n'},
  'arrived-report-settings': {conflict: 'reports/report.edi', content: 'data_report\n_report.title New\n'},
  'arrived-scan-note': {declared: scan('data'), extra: {'notes.txt': 'New notes in the project root'}},
  'arrived-like-scan': {declared: scan('data'), extra: {'data-old/4.dat': frame}},
  'arrived-unused-files': {extra: {'downloads/other.cif': 'data_download\n', 'notes.txt': 'New project notes'}},
  'arrived-history': {declared: scan('data'), extra: {'.git/index': 'New Git index'}},
  'arrived-finder': {declared: scan('experiments/d20_scan'), extra: {'experiments/.DS_Store': 'New Finder metadata'}},
};

async function arrived(first, second, name, {declared, conflict, content = frame, extra}) {
  const original = {...project('Opened bytes'), ...declared};
  const key = await openProject(first, second, name, original);
  const added = conflict ? {[conflict]: content} : extra;
  for (const [path, bytes] of Object.entries(added)) await call(second, 'place', name, path, bytes);
  const staged = {...original, ...project('Edited bytes')};
  const {answer, writes} = await call(first, 'writeObserved', key, name, staged);
  const files = await call(second, 'files', name);
  if (conflict) {
    assert.deepEqual({saved: answer.ok, writes, files}, {saved: false, writes: [], files: {...original, ...added}},
      'Save refuses before opening any member for writing and preserves all disk bytes: ' + conflict);
    assert(answer.details?.includes(conflict), 'The refusal identifies the arriving project input: ' + conflict);
  } else {
    assert(saved(answer), 'Save can publish past an unrelated arrival: ' + answer.message);
    assert.deepEqual(files, {...staged, ...added}, 'Save publishes the staged edits and preserves the unrelated bytes');
  }
}

const buildScan = scan('build/scan');
const scanFrame = 'build/scan/1.dat';
const linkedFrame = 'build/Data/x.xye';
const buildLink = {'experiments/linked.edi': "data_linked\n_data_source.file_name './build/Data/x.xye'\n"};
const metadata = {'experiments/metadata.edi': "data_metadata\n_note 'The Git config is maintained separately'\n"};
const omittedCases = {
  'omitted-scan-added': {declared: buildScan, present: scanFrame, path: 'build/scan/4.dat', refuse: true},
  'omitted-scan-edited': {
    declared: scan("'./build/other/../scan/'"), present: scanFrame, path: scanFrame, refuse: true,
  },
  'omitted-scan-removed': {declared: buildScan, present: scanFrame, path: scanFrame, remove: true, refuse: true},
  'omitted-hidden-scan-added': {
    declared: scan('.scans'), present: '.scans/1.dat', path: '.scans/2.dat', refuse: true,
  },
  'omitted-link-added': {declared: buildLink, present: scanFrame, path: linkedFrame, refuse: true},
  'omitted-link-edited': {declared: buildLink, present: linkedFrame, path: linkedFrame, refuse: true},
  'omitted-link-removed': {declared: buildLink, present: linkedFrame, path: linkedFrame, remove: true, refuse: true},
  'omitted-notes-added': {declared: buildScan, present: scanFrame, path: 'notes.txt', content: 'New notes'},
  'omitted-neighbor-added': {declared: buildScan, present: scanFrame, path: 'build/other/4.dat'},
  'omitted-neighbor-edited': {declared: scan('data'), present: scanFrame, path: scanFrame},
  'omitted-neighbor-removed': {present: scanFrame, path: scanFrame, remove: true},
  'omitted-git-config-edited': {
    declared: {...scan('.'), ...metadata}, present: '.git/config', path: '.git/config', content: 'New Git config',
  },
  'omitted-git-index-added': {declared: metadata, present: '.git/HEAD', path: '.git/index', content: 'New Git index'},
  'omitted-finder-added': {
    declared: buildScan, present: scanFrame, path: 'build/scan/.DS_Store', content: 'New Finder metadata',
  },
};

async function omitted(first, second, name, {declared, present, path, remove, refuse, content = '1 144 12\n2 97 10\n'}) {
  const members = {...project('Opened bytes'), ...declared};
  const disk = {...members, [present]: frame};
  const key = await openProject(first, second, name, disk);
  if (remove) {
    await call(second, 'drop', name + '/' + path);
    delete disk[path];
  } else {
    await call(second, 'place', name, path, content);
    disk[path] = content;
  }
  // The stored copy omits the build or hidden member that was on disk at Open.
  const staged = {...members, ...project('Edited bytes')};
  const {answer, writes} = await call(first, 'writeObserved', key, name, staged);
  const files = await call(second, 'files', name);
  if (refuse) {
    assert.deepEqual({saved: answer.ok, writes, files}, {saved: false, writes: [], files: disk},
      'Save refuses the changed input omitted from the stored copy before opening any member for writing: ' + path);
    assert(answer.details?.includes(path), 'The refusal identifies the omitted input that changed on disk: ' + path);
  } else {
    assert(saved(answer), 'Save succeeds when the change is outside the project inputs: ' + answer.message);
    assert.deepEqual(files, {...disk, ...staged}, 'Save preserves the external change while publishing the staged edits');
    const next = {...members, ...project('Edited again')};
    assert(saved(await call(first, 'write', key, name, next)), 'A subsequent Save still accepts the external change');
    assert.deepEqual(await call(second, 'files', name), {...disk, ...next},
      'A subsequent Save still preserves the external change');
  }
}

const controls = {
  together, appearing, unrecorded, interrupted, again,
  'stale-tab': staleTab,
  'outside-replacement': (first, second) => outsideMember(first, second, 'replace'),
  'outside-removal': (first, second) => outsideMember(first, second, 'remove'),
  'carried-member': carriedMember,
  'stale-archive': staleArchive,
  'overlapping-saves': overlappingSaves,
  'same-file-metadata': sameFileMetadata,
  'same-archive-metadata': sameArchiveMetadata,
  'missing-member': missingMember,
  'project-below': projectBelow,
  'unclear-folder': unclearFolder,
  'missing-archive': missingArchive,
  'recovered-shared-archive': recoveredShared,
  'picked-shared-archive': pickedShared,
  'picked-earlier-archive': pickedEarlier,
  'picked-own-archive': pickedOwn,
  'recovered-removal': recoveredRemoval,
  'added-structure': (first, second) => addedMember(first, second, 'structures/extra.CIF', 'data_extra\n'),
  'added-experiment': (first, second) => addedMember(first, second, 'experiments/extra.edi', 'data_extra\n'),
  'changed-linked-measurement': (first, second) => changedMeasurement(first, second, 'experiments/linked.edi',
    "data_linked\n_data_source.file_name 'observations/frame.xye'\n"),
  'changed-scan-measurement': (first, second) => changedMeasurement(first, second, 'analysis/analysis.edi',
    'data_analysis\n_sequential_fit.data_dir observations\n_sequential_fit.file_pattern *.xye\n'),
};
try {
  const arrival = Object.hasOwn(arrivedCases, scenario) ? arrivedCases[scenario] : null;
  const omission = Object.hasOwn(omittedCases, scenario) ? omittedCases[scenario] : null;
  assert(arrival || omission || Object.hasOwn(controls, scenario), 'The browser runs one named control');
  const context = await browser.newContext();
  const first = await context.newPage(), second = await context.newPage();
  await Promise.all([install(first), install(second)]);
  if (arrival) await arrived(first, second, scenario, arrival);
  else if (omission) await omitted(first, second, scenario, omission);
  else await controls[scenario](first, second, context);
} finally {
  await browser.close();
  server.close();
}
