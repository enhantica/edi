// independent browser acceptance. Run separately for each shipped thread mode.
// node tests/system/manual/e04_t11_browser.mjs <site-dir> <multithread|shim> <output-dir> [chrome]
// No delay is a readiness predicate: CDP events, animation frames, AX state and completed downloads are.
import { spawn, spawnSync } from 'node:child_process';
import { createServer } from 'node:http';
import { readFile, writeFile, mkdir, mkdtemp, rm, truncate } from 'node:fs/promises';
import { resolve, extname, join, sep } from 'node:path';
import { tmpdir } from 'node:os';
import { fileURLToPath } from 'node:url';
import assert from 'node:assert/strict';
import { inflateSync } from 'node:zlib';
import { isDeepStrictEqual } from 'node:util';
import { inspectDevelopDiagnostics } from './web_develop_diagnostics.mjs';
import { nativePickerOptionChecks } from './browser_picker_options.mjs';
import { multithreadStartupRefusals } from './browser_multithread_refusal.mjs';
import { installNativePickerTransport, assertNativePickerCapture, nativePickerTransportControls } from './browser_native_picker.mjs';
import { checkDesktopOnlyAssistant } from './web_assistant_desktop_only.mjs';
import { statusActionLifetimeChecks } from './web_status_action_lifetime.mjs';
import { beginFitProgress, endFitProgress, advancesLiveFitProgress, observesOrderedFitProgress, observesShortFitProgress } from './web_fit_progress.mjs';
import { controlPointer, restoreCanvasViewport, waitControlGeometry } from './web_control_geometry.mjs';
import {projectDialogExpression,waitForSaveSettled,projectFailureRecorder} from './web_project_save.mjs';
import { assertSavedProject, assertSavedNativeChi } from './web_saved_fit.mjs';
import { checkProjectOpenClick } from './web_project_open_click.mjs';
import { checkProjectReplacement } from './web_project_replacement.mjs';
import { FIT_STEP, fittingObservationKind, hasRunningProgress } from '../../fixtures/e04_t11_wasm/browser_observations.mjs';

nativePickerTransportControls();

const [siteArg, mode, outputArg, chromeArg, ...options] = process.argv.slice(2);
const ciTimingOnly = options.includes('--ci-timing-only');
const projectOpenClickOnly = process.argv.includes('--project-open-click-only');
const saveRouteOnly = process.argv.includes('--save-route-only');
const exampleOnly = process.argv.includes('--example-only');
const statusActionLifetimeOnly = process.argv.includes('--status-action-lifetime-only');
const fileRequestsOnly = saveRouteOnly || process.argv.includes('--file-requests-only');
const fitCase = process.argv.find(arg => arg.startsWith('--fit-case='))?.split('=')[1] ||
  (mode === 'multithread' || fileRequestsOnly ? 'lbco' : 'ncaf');
assert(['lbco', 'ncaf'].includes(fitCase), 'browser fit case must name a committed native reference');
const engineWorkers=process.argv.find(arg=>arg.startsWith('--engine-workers='))?.split('=')[1] || 'auto';
assert(['auto','1'].includes(engineWorkers),'The shared-kit speed comparison selects actual Auto or one-worker preferences');
const fileRequestCase = process.argv.find(arg => arg.startsWith('--file-request-case='))?.split('=')[1] || 'all';
assert(['all','none','overlap','replacement','cancel-structure','cancel-experiment','load-data','native-picker','dataset-folder-cancel','data-size-bound','web-import'].includes(fileRequestCase),
  'each scoped request case must be declared explicitly');
const reopenControl = process.argv.find(arg => arg.startsWith('--reopen-control='))?.split('=')[1];
assert(!fileRequestsOnly || !reopenControl, 'request-only checks cannot impersonate a reopen control');
assert(!reopenControl || ['noop', 'refuse'].includes(reopenControl),
  'reopen counterfactual must be the explicit no-op or refused-open case');
assert(!exampleOnly || (!fileRequestsOnly && !reopenControl && fileRequestCase === 'none'),
  'The example-only scope must omit file requests, save-only and reopen controls');
assert(!statusActionLifetimeOnly || (!fileRequestsOnly && !exampleOnly && !reopenControl && fileRequestCase==='none' &&
  !process.argv.includes('--startup-only') && !process.argv.includes('--diagnostics-only')),
  'The focused action-lifetime scope is explicit, without save/request/example/reopen counterfactual scope aliases');
assert(!ciTimingOnly || (mode === 'multithread' && fitCase === 'ncaf' &&
  options.includes(`--engine-workers=${engineWorkers}`) &&
  options.every(arg => ['--ci-timing-only', '--fit-case=ncaf', `--engine-workers=${engineWorkers}`].includes(arg))),
  'The timing leg requires the direct multithread NCAF route and an explicit worker selection');
// A written-domain counterpart is ephemeral and RAW-qualified; it never replaces
// the committed live/native physics reference or its conditioning capture.
const writtenReference = process.argv.find(arg => arg.startsWith('--written-reference='))?.slice('--written-reference='.length);
const writtenRequired = !ciTimingOnly && !fileRequestsOnly && !exampleOnly && !statusActionLifetimeOnly && !projectOpenClickOnly &&
  !process.argv.includes('--startup-only') && !process.argv.includes('--diagnostics-only');
const sourceRoot = fileURLToPath(new URL('../../../', import.meta.url));
let currentNative;
if (writtenRequired) {
  assert(writtenReference, 'Full browser fitting requires the explicitly owned ordinary-native-written reference directory');
  const admitted = spawnSync('python', ['-m','tests.fixtures.e04_t11_wasm.written','admit',
    '--root',sourceRoot,'--case',fitCase,'--reference',join(resolve(writtenReference),fitCase)],
    {encoding:'utf8',timeout:10000});
  assert.equal(admitted.status,0,'Written reference custody, raw anchors and reopen captures must qualify before browser actions: '+admitted.stderr);
  currentNative=JSON.parse(await readFile(join(resolve(writtenReference),fitCase,'raw.json')));
}
console.log(`browser ${mode}: starting`);
assert(siteArg && outputArg && ['multithread', 'shim'].includes(mode),
  'requires the produced site, an explicit thread case and a persistent output directory');
const site = resolve(siteArg), output = resolve(outputArg);
await readFile(join(site, 'index.html')); // A missing product fails before the browser is launched.
await mkdir(output, { recursive: true });
if (!ciTimingOnly && !projectOpenClickOnly) {
  await nativePickerOptionChecks(chromeArg || process.env.CHROME_HEADLESS_SHELL, output);
  await multithreadStartupRefusals(chromeArg || process.env.CHROME_HEADLESS_SHELL,site,output);
}
const scratch = await mkdtemp(join(tmpdir(), 'e04-browser-'));
const chrome = chromeArg || process.env.CHROME_HEADLESS_SHELL;
assert(chrome, 'CHROME_HEADLESS_SHELL must identify the pinned headless Chrome executable');
if (writtenRequired && mode === 'multithread') {
  const toolchain = process.env.EDI_WASM_TOOLCHAIN || join(process.env.HOME, '.cache/edi-wasm');
  const driver = join(toolchain, 'playwright/node_modules/playwright-core/index.mjs');
  const ownerCheck = fileURLToPath(new URL('./web_owner_tab.mjs', import.meta.url));
  const owner = spawnSync(process.execPath, [ownerCheck, chrome, driver, join(site, 'index.html')], {
    encoding: 'utf8', timeout: 30000,
  });
  assert.equal(owner.status, 0, 'The shipped page must grant a single tab ownership: ' +
    (owner.error?.message || owner.stderr));
}

const headers = mode === 'multithread' ? {
  'Cross-Origin-Opener-Policy': 'same-origin', 'Cross-Origin-Embedder-Policy': 'require-corp',
} : {};
const mime = { '.wasm': 'application/wasm', '.js': 'text/javascript', '.html': 'text/html',
  '.json': 'application/json', '.svg': 'image/svg+xml' };
const server = createServer(async (req, res) => {
  try {
    const rawPath = decodeURIComponent(new URL(req.url, 'http://localhost').pathname);
    const pathname = rawPath.startsWith('/webapp/') ? rawPath.slice('/webapp'.length) : rawPath;
    const path = resolve(site, '.' + pathname + (pathname.endsWith('/') ? 'index.html' : ''));
    assert(path.startsWith(site + sep), 'browser server must stay inside the published site');
    const bytes = await readFile(path);
    res.writeHead(200, { ...headers, 'Content-Type': mime[extname(path)] || 'application/octet-stream' });
    res.end(bytes);
  } catch { res.writeHead(404); res.end(); }
});
await new Promise(r => server.listen(0, '127.0.0.1', r));
const origin = `http://127.0.0.1:${server.address().port}`;
const child = spawn(chrome, ['--no-sandbox', '--use-angle=swiftshader', '--enable-unsafe-swiftshader',
  '--disable-blink-features=FileSystemAccessLocal', '--window-size=1280,768', '--remote-debugging-port=0', `--user-data-dir=${scratch}`, 'about:blank'],
{ stdio: ['ignore', 'ignore', 'pipe'] });
let ws, send, recordFailure;
const transcript = [], network = [], errors = [];
try {
  const endpoint = await new Promise((ok, fail) => {
    let stderr = '';
    const timer = setTimeout(() => fail(Error('Chrome did not publish its CDP endpoint')), 10000);
    child.once('error', fail);
    child.once('exit', code => fail(Error(`Chrome exited early: ${code}`)));
    child.stderr.on('data', bytes => {
      stderr += bytes;
      const found = stderr.match(/DevTools listening on (ws:\/\/[^\s]+)/);
      if (found) { clearTimeout(timer); ok(found[1]); }
    });
  });
  ws = new WebSocket(endpoint);
  await new Promise((ok, fail) => { ws.onopen = ok; ws.onerror = fail; });
  let id = 0, session, activeAction = 'startup';
  const pending = new Map(), listeners = new Map(), lastEvents = new Map();
  ws.onmessage = message => {
    const item = JSON.parse(message.data);
    if (item.id) {
      const waiter = pending.get(item.id);
      if (!waiter) return;
      pending.delete(item.id); clearTimeout(waiter.timer);
      item.error ? waiter.fail(Error(JSON.stringify(item.error))) : waiter.ok(item.result);
    } else {
      lastEvents.set(item.method, item.params);
      for (const fn of listeners.get(item.method) || []) fn(item.params);
      if (item.method === 'Network.requestWillBeSent') network.push(item.params.request.url);
      if (item.method === 'Runtime.exceptionThrown') {
        errors.push({...item.params.exceptionDetails,observerAction:activeAction});
        console.error(`browser ${mode}: exception during ${activeAction}: ${item.params.exceptionDetails.exception?.description || item.params.exceptionDetails.text}`);
      }
      if (item.method === 'Runtime.consoleAPICalled') transcript.push(item.params.args.map(a => a.value ?? a.description));
    }
  };
  send = (method, params = {}, browser = false, diagnostic = false, timeoutMs = 45000) => new Promise((ok, fail) => {
    const number = ++id;
    const timer = setTimeout(() => {
      pending.delete(number);
      const error=Error(`CDP deadline: ${method}`);
      if(!diagnostic)recordFailure(error);
      fail(error);
    }, diagnostic ? 2000 : timeoutMs);
    pending.set(number, { ok, fail, timer });
    ws.send(JSON.stringify({ id: number, method, params, ...(!browser && session ? { sessionId: session } : {}) }));
  });
  recordFailure=projectFailureRecorder({send:(method,params)=>send(method,params,false,true),output,mode});
  const event = (name, predicate = () => true) => {
    const result=new Promise((ok, fail) => {
    const current = lastEvents.get(name);
    if (current && predicate(current)) { ok(current); return; }
    const functions = listeners.get(name) || new Set(); listeners.set(name, functions);
    const timer = setTimeout(() => {
      functions.delete(onEvent);
      const error=Error(`event deadline: ${name}`);
      recordFailure(error);
      fail(error);
    }, 45000);
    const onEvent = value => { if (predicate(value)) { clearTimeout(timer); functions.delete(onEvent); ok(value); } };
    functions.add(onEvent);
    });
    result.catch(()=>{}); // Preserve rejection until its owner awaits it during a pending UI action.
    return result;
  };
  const created = await send('Target.createTarget', { url: 'about:blank' }, true);
  session = (await send('Target.attachToTarget', { targetId: created.targetId, flatten: true }, true)).sessionId;
  for (const method of ['Page.enable', 'Runtime.enable', 'Network.enable', 'Accessibility.enable']) await send(method);
  await send('Browser.setDownloadBehavior', { behavior: 'allowAndName', downloadPath: output, eventsEnabled: true }, true);
  await send('Page.setInterceptFileChooserDialog', { enabled: true });
  const evaluate = async (expression, timeoutMs) => {
    const result = await send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true },
      false, false, timeoutMs);
    if (result.exceptionDetails) {
      await writeFile(join(output, `${mode}-evaluation-error.json`), JSON.stringify({
        expression, exceptionDetails:result.exceptionDetails,
      }, null, 2));
    }
    assert(!result.exceptionDetails, 'page evaluation must execute without a browser exception: ' +
      (result.exceptionDetails?.exception?.description || result.exceptionDetails?.text || ''));
    return result.result.value;
  };
  const frame = async timeoutMs => {
    try { return await evaluate('new Promise(resolve => requestAnimationFrame(() => resolve(true)))', timeoutMs); }
    catch (error) {
      if (!/navigated|context was destroyed|Cannot find context/.test(error.message)) throw error;
      return false; // A service-worker reload is an observable navigation, not a readiness failure.
    }
  };
  const waitAX = async (regex, enabled = true, role) => {
    const deadline = Date.now() + 45000;
    do {
      const tree = await send('Accessibility.getFullAXTree');
      const matches = tree.nodes.filter(n => !n.ignored && (!role || n.role?.value === role) && regex.test(n.name?.value || '') &&
        (!enabled || !(n.properties || []).some(p => p.name === 'disabled' && p.value.value)));
      for (const found of matches) {
        if (!found.backendDOMNodeId) continue;
        try {
          const model = await send('DOM.getBoxModel', {backendNodeId:found.backendDOMNodeId});
          const q = model.model.content;
          const rawX = (q[0]+q[2]+q[4]+q[6])/4;
          const x = ((rawX % 1280) + 1280) % 1280, y = (q[1]+q[3]+q[5]+q[7])/4;
          if (model.model.width > 0 && model.model.height > 0 && x >= 0 && x < 1280 && y >= 0 && y < 768) return found;
        } catch (error) {
          if (!/Could not|No node|not found|does not belong|Cannot find/.test(error.message)) throw error;
        }
      }
      await frame();
    } while (Date.now() < deadline);
    throw Error(`UI never exposed an enabled accessible control/state matching ${regex}`);
  };
  const waitForProjectOpening = async tab => {
    const deadline = Date.now() + 180000;
    const remaining = () => Math.max(1, deadline - Date.now());
    do {
      const ready = await evaluate(`(() => {
        const visibleControl = name => {
          try { return window.ediControlGeometry(name); }
          catch(error) {
            if (error.message === \`ediControlGeometry: no item is named '\${name}'\` ||
                error.message === \`ediControlGeometry: no visible item is named '\${name}'\`) return null;
            throw error;
          }
        };
        // The indicator can be absent before the upload finishes. Also require
        // the requested native tab so the initial empty page cannot pass.
        return !visibleControl('statusBar.opening') &&
          visibleControl(${JSON.stringify(tab)})?.enabled === true;
      })()`, remaining());
      if (ready) return;
      await frame(remaining());
    } while (Date.now() < deadline);
    throw Error('Project opening must finish and enable the requested tab '+tab);
  };
  const waitForOpenedAnalysis = async () => {
    await waitForProjectOpening('appBar.tab.analysis');
    return waitAX(/^Analysis$/, true, 'tab');
  };
  const settleRenderedPage = async () => {
    const deadline = Date.now() + 15000;
    let previous, stable = 0;
    do {
      await frame();
      const current = (await send('Page.captureScreenshot', {format:'png'})).data;
      stable = current === previous ? stable + 1 : 0;
      previous = current;
      if (stable >= 2) return;
    } while (Date.now() < deadline);
    throw Error('page navigation must finish rendering before the next pointer action');
  };
  const waitNative = async objectName => {
    await waitControlGeometry(evaluate,frame,objectName);
    return controlPointer(evaluate,objectName);
  };
  const windowButtons = async label => (await send('Accessibility.getFullAXTree')).nodes.filter(n =>
    !n.ignored && n.role?.value === 'button' && n.name?.value === label);
  // The browser's accessibility list must hold the button by its name, role and enabled state. The press goes
  // where the app draws it, as for every named control, once the opening window has come to rest.
  const pressInWindow = async (objectName, label) => {
    activeAction = `press ${objectName}`;
    await restoreCanvasViewport(evaluate);
    const deadline = Date.now() + 15000;
    let at = await waitNative(objectName), before = at;
    for (let still = 0; still < 3;) {
      if (Date.now() >= deadline)
        throw Error(`The button ${objectName} must come to rest before it is pressed; its last two places are ` +
          `${before.x},${before.y} and ${at.x},${at.y}`);
      await frame();
      before = at;
      at = await waitNative(objectName);
      still = at.x === before.x && at.y === before.y ? still + 1 : 0;
    }
    const button = await waitControlGeometry(evaluate, frame, objectName);
    assert.equal(button.text, label, `The button ${objectName} must show its label before it is pressed`);
    const off = node => (node.properties || []).some(p => p.name === 'disabled' && p.value.value);
    const toldBy = Date.now() + 15000;
    let told = await windowButtons(label);
    while ((told.length !== 1 || off(told[0])) && Date.now() < toldBy) {
      await frame();
      told = await windowButtons(label);
    }
    assert.equal(told.length, 1, `The browser's accessibility list must hold one button ${label} while its window is open`);
    assert(!off(told[0]), `The browser's accessibility list must hold the button ${label} as enabled`);
    console.log(`browser ${mode}: press ${objectName} ${at.x},${at.y}`);
    await send('Input.dispatchMouseEvent', {type:'mouseMoved',...at});
    for (const type of ['mousePressed','mouseReleased']) {
      await send('Input.dispatchMouseEvent', {type,...at,button:'left',clickCount:1});
      await frame();
    }
  };
  const closeWindowWith = async (objectName, label) => {
    await pressInWindow(objectName, label);
    const deadline = Date.now() + 15000;
    while ((await windowButtons(label)).length) {
      if (Date.now() >= deadline)
        throw Error(`The browser's accessibility list must not hold the button ${label} once its window is closed`);
      await frame();
    }
  };
  const waitStatusBarFit = async () => {
    const control = await waitControlGeometry(evaluate,frame,'statusBar.fit.button');
    const node = await waitAX(/^(?:Fit|Continue|Refit)$/,true,'button');
    assert.equal(node.description?.value,'Fit the free parameters',
      'The idle fitting action must expose the status-bar Fit button description');
    assert.equal(control.text?.trim().split(/\r?\n/).at(-1),node.name?.value,
      'The accessible fit action must match the actual named status-bar button label');
    return node;
  };
  const click = async (regex, role, nativeObjectName, containerName, waitReady) => {
    activeAction = `click ${regex.source}`;
    await restoreCanvasViewport(evaluate);
    const projectAction=/Save project as/.test(regex.source)?'project.saveAs':
      /Load project/.test(regex.source)?'project.load':/Create a new project/.test(regex.source)?'project.create':null;
    if(projectAction) {
      const shown=await evaluate(`(() => {const group=window.ediControlGeometry('group.getStarted');
        const item=window.ediControlGeometry(${JSON.stringify(projectAction)});
        return item.x>=group.x && item.y>=group.y && item.x+item.width<=group.x+group.width && item.y+item.height<=group.y+group.height;})()`);
      if(!shown)await click(/^Project$/,'button');
      nativeObjectName=projectAction;containerName='group.getStarted';
    }
    const node = await waitAX(regex, true, role);
    console.log(`browser ${mode}: click ${node.name?.value}`);
    assert(node.backendDOMNodeId, 'UI actions require a real browser-backed accessible control');
    if (node.role?.value === 'tab' && /^(Home|Project|Structure|Experiment|Analysis|Report)$/.test(node.name?.value || ''))
      nativeObjectName ||= `appBar.tab.${node.name.value.toLowerCase()}`;
    const names={'Load project':'project.load','Save project as':'project.saveAs'};
    nativeObjectName ||= names[node.name?.value];
    let x, y;
    const groupName=/(?:^| )Examples$/.test(node.name?.value||'')?'group.examples':
      node.role?.value==='button' && node.name?.value==='Project'?'group.getStarted':
      /Recent projects$/.test(node.name?.value||'')?'group.recentProjects':null;
    if (groupName) {
      const rect=await evaluate(`window.ediControlGeometry(${JSON.stringify(groupName)})`);
      const model=await send('DOM.getBoxModel',{backendNodeId:node.backendDOMNodeId});
      assert(rect?.objectName===groupName&&rect.visible===true&&rect.enabled===true&&
        [rect.x,rect.y,rect.width,rect.height,model.model.width,model.model.height].every(Number.isFinite)&&
        rect.width>0&&rect.height>0&&model.model.width>0&&model.model.height>0,
        'The group header pointer must use its fresh native group origin and real button extent');
      x=rect.x+Math.min(rect.width,model.model.width)/2;
      y=rect.y+Math.min(rect.height,model.model.height)/2;
      assert(x>=0&&x<1280&&y>=0&&y<768,
        'The real group header pointer must lie inside the fixed browser viewport');
    } else if (nativeObjectName) {
      await waitControlGeometry(evaluate,frame,nativeObjectName);
      ({x,y} = await controlPointer(evaluate,nativeObjectName,containerName));
    }
    else {
      const model = await send('DOM.getBoxModel', { backendNodeId: node.backendDOMNodeId });
      const q = model.model.content;
      const rawX = (q[0]+q[2]+q[4]+q[6])/4;
      x = ((rawX % 1280) + 1280) % 1280; y = (q[1]+q[3]+q[5]+q[7])/4;
    }
    console.log(`browser ${mode}: pointer ${x},${y}`);
    await send('Input.dispatchMouseEvent', {type:'mouseMoved',x,y});
    for (const type of ['mousePressed', 'mouseReleased']) {
      await send('Input.dispatchMouseEvent', {type,x,y,button:'left',clickCount:1});
      await frame();
    }
    await frame();
    if(projectAction==='project.create')
      await waitGuardedDialog('createProject.name');
    if (node.role?.value === 'tab' && /^(?:Home|Project|Structure|Experiment|Analysis|Report)$/.test(node.name?.value || '')) {
      const deadline=Date.now()+45000;
      let selected=false;
      do {
        // Pinned Qt/WASM does not publish PageTab aria-selected. Observe the
        // actual named native tab; a matching label in a retained page is insufficient.
        const tab=await evaluate(`window.ediControlGeometry(${JSON.stringify(nativeObjectName)})`);
        selected=tab?.objectName===nativeObjectName && tab.checked===true &&
          tab.visible===true && tab.enabled===true;
        if (!selected) await frame();
      } while (!selected && Date.now()<deadline);
      assert(selected,'page navigation must select the requested tab, not reuse labels from a hidden page');
    }
    if (waitReady) await waitReady();
    else if (/^(?:Home|Project|Structure|Experiment|Analysis|Start)$/.test(node.name?.value || '') || /Examples$/.test(node.name?.value || '')) await settleRenderedPage();

  };
  const closePreferences = async () => {
    await settleRenderedPage();
    const read = () => evaluate('window.ediDevelopDiagnostics("read")');
    assert.equal((await read()).preferencesVisible, true,
      'The actual Preferences dialog must be open before Escape');
    for (const type of ['keyDown', 'keyUp'])
      await send('Input.dispatchKeyEvent', {type,key:'Escape',code:'Escape',windowsVirtualKeyCode:27});
    const deadline = Date.now() + 10000;
    do {
      if ((await read()).preferencesVisible === false) return;
      await frame();
    } while (Date.now() < deadline);
    assert.fail('Escape must close the real Preferences dialog after the control interaction');
  };
  const discardUnsavedChanges = async () => {
    await restoreCanvasViewport(evaluate);
    const title = await waitControlGeometry(evaluate, frame, 'unsavedChanges.title', {enabled:false});
    assert.equal(title.text, 'Save the changes?',
      'The actual unsaved-changes prompt must expose its native title before Discard');
    await waitControlGeometry(evaluate, frame, 'unsavedChanges.discard');
    // The existing geometry helper refuses missing/ambiguous/nonpositive/outside-viewport controls.
    const point = await controlPointer(evaluate, 'unsavedChanges.discard');
    console.log(`browser ${mode}: real unsaved Discard pointer ${point.x},${point.y}`);
    await send('Input.dispatchMouseEvent', {type:'mouseMoved', ...point});
    for (const type of ['mousePressed','mouseReleased']) {
      await send('Input.dispatchMouseEvent', {type, ...point, button:'left', clickCount:1});
      await frame();
    }
    await frame();
  };
  const requireUnsavedChangesClosed = async () => {
    for (const name of ['unsavedChanges.title','unsavedChanges.discard']) {
      const exposed = await evaluate(`(() => {
        const name=${JSON.stringify(name)};
        try { window.ediControlGeometry(name); return true; }
        catch(error) {
          const message=error?.message;
          if(message===\`ediControlGeometry: no item is named '\${name}'\` ||
             message===\`ediControlGeometry: no visible item is named '\${name}'\`) return false;
          throw error;
        }
      })()`);
      assert.equal(exposed, false,
        'The actual unsaved-changes control must retire after Discard: '+name);
    }
  };
  const waitGuardedDialog = async objectName => {
    const deadline=Date.now()+45000;
    do {
      const state=await evaluate(`(() => {
        const read=name=>{
          try {const item=window.ediControlGeometry(name); return item.visible===true && item.enabled===true;}
          catch(error) {
            if(error.message===\`ediControlGeometry: no item is named '\${name}'\` ||
               error.message===\`ediControlGeometry: no visible item is named '\${name}'\`) return false;
            throw error;
          }
        };
        return read('unsavedChanges.discard') ? 'guard' : read(${JSON.stringify(objectName)}) ? 'dialog' : null;
      })()`);
      if(state==='guard') {await discardUnsavedChanges(); await requireUnsavedChangesClosed();}
      else if(state==='dialog') {await waitControlGeometry(evaluate,frame,objectName);return;}
      await frame();
    } while(Date.now()<deadline);
    throw Error('The guarded project action must expose its rendered dialog '+objectName);
  };
  const openExampleRow = async (exampleId, exampleName) => {
    // Filter through real keyboard input so the requested row is materialised and unclipped.
    // Qt's recycled AX name remains a witness; fresh native geometry locates the actual input.
    await restoreCanvasViewport(evaluate);
    const search = await waitNative('examples.search');
    for (const type of ['mousePressed', 'mouseReleased'])
      await send('Input.dispatchMouseEvent', {type, ...search, button:'left', clickCount:1});
    for (const type of ['keyDown','keyUp'])
      await send('Input.dispatchKeyEvent', {type,key:'a',code:'KeyA',modifiers:2,windowsVirtualKeyCode:65});
    await send('Input.insertText', {text:exampleId});
    await settleRenderedPage();
    const viewport = await restoreCanvasViewport(evaluate);
    await writeFile(join(output, `${mode}-${exampleId}-viewport.json`), JSON.stringify(viewport,null,2));
    await writeFile(join(output, `${mode}-${exampleId}-target.json`), JSON.stringify({
      exampleId, row:await evaluate(`window.ediControlGeometry(${JSON.stringify(`examples.open.${exampleId}`)})`),
      list:await evaluate('window.ediControlGeometry("examples.list")'),
    }, null, 2));
    const row = await evaluate(`window.ediControlGeometry(${JSON.stringify(`examples.open.${exampleId}`)})`);
    assert(row && row.visible && row.enabled, `Example precondition: requested bundled row exists and is actionable: ${exampleId}`);
    await click(exampleName, 'button', `examples.open.${exampleId}`, 'examples.list');
  };
  // The colours of the page's pixels at the given points, by row from the top.
  const samplePixels = async points => {
    const data = Buffer.from((await send('Page.captureScreenshot', {format:'png'})).data, 'base64');
    const width = data.readUInt32BE(16), height = data.readUInt32BE(20);
    const channels = data[25] === 2 ? 3 : data[25] === 6 ? 4 : 0;
    assert(channels && data[24] === 8 && data[28] === 0,
      'modal inspection requires real non-interlaced RGB/RGBA browser pixels');
    const compressed = [];
    for (let offset = 8; offset < data.length;) {
      const size = data.readUInt32BE(offset);
      if (data.toString('ascii',offset+4,offset+8) === 'IDAT') compressed.push(data.subarray(offset+8,offset+8+size));
      offset += size + 12;
    }
    const raw = inflateSync(Buffer.concat(compressed)), stride = width * channels;
    assert.equal(raw.length, (stride+1)*height, 'screenshot rows must be complete');
    assert(points.every(([x,y]) => x >= 0 && x < width && y >= 0 && y < height),
      'the sampled points must lie inside the actual screenshot');
    let previous = Buffer.alloc(stride);
    const samples = [];
    for (let y = 0; y <= Math.max(...points.map(point => point[1])); ++y) {
      const filter = raw[y*(stride+1)], row = Buffer.alloc(stride);
      assert(filter <= 4, 'browser PNG row filters must be supported');
      for (let x = 0; x < stride; ++x) {
        const a = x >= channels ? row[x-channels] : 0, b = previous[x], c = x >= channels ? previous[x-channels] : 0;
        const p = a+b-c, pa = Math.abs(p-a), pb = Math.abs(p-b), pc = Math.abs(p-c);
        const predictor = filter === 0 ? 0 : filter === 1 ? a : filter === 2 ? b : filter === 3 ? Math.floor((a+b)/2) : pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
        row[x] = (raw[y*(stride+1)+x+1] + predictor) & 255;
      }
      for (const [px,py] of points) {
        if (py === y) samples.push([...row.subarray(px*channels,px*channels+3)]);
      }
      previous = row;
    }
    return samples;
  };
  const isDialogBackground = rgb => rgb.every(value => Math.abs(value-244) <= 2);
  const modalIsDrawn = async () => {
    // The summary table belongs to the results popup. Use its native rectangle
    // to sample the surrounding dialog padding; agreement tables may grow below it.
    const table = await evaluate(`(() => {
      try { return window.ediControlGeometry('fit.results.list'); }
      catch (error) {
        if (String(error).includes('no visible item')) return null;
        throw error;
      }
    })()`);
    if (table === null) return false;
    assert(table.visible && table.width > 0 && table.height > 0,
      'results modal samples require the actually visible summary table');
    const points = [.25,.75].flatMap(y => [table.x-12,table.x+table.width+12].map(x =>
      [Math.round(x),Math.round(table.y+table.height*y)]));
    // gui-components v0.9.1 Colors.qml: dialogBackground = contentBackground = #f4f4f4 in the light theme.
    // Sample outside both summary-table edges, independent of table height and column layout.
    // A visible native summary alone is insufficient: these opaque dialog pixels must also exist.
    const samples = await samplePixels(points);
    return samples.length === 4 && samples.every(isDialogBackground);
  };
  const waitModal = async shown => {
    const deadline = Date.now()+45000;
    do { if (await modalIsDrawn() === shown) return; await frame(); } while (Date.now()<deadline);
    throw Error(`rendered results modal must be ${shown ? 'visible' : 'closed'}`);
  };
  const shot = async name => {
    await frame();
    const png = await send('Page.captureScreenshot', { format: 'png' });
    await writeFile(join(output, `${mode}-${name}.png`), Buffer.from(png.data, 'base64'));
  };
  await send('Page.addScriptToEvaluateOnNewDocument', { source: `
    // The download gate explicitly exercises the browser capability fallback.
    for (const name of ['showDirectoryPicker','showOpenFilePicker','showSaveFilePicker'])
      Object.defineProperty(window,name,{value:undefined,configurable:true});
    window.__e04FolderCompleted = [];
    let pickerSequence = 0;
    window.__e04PickerAttempts = [];
    const nativeListen = EventTarget.prototype.addEventListener;
    EventTarget.prototype.addEventListener = function(type, listener, options) {
      if (this instanceof HTMLInputElement && this.type === 'file' && ['edi-open-folder','edi-open-project'].includes(this.id) && type === 'change') {
        const original = listener;
        listener = async function(event) {
          try { await original.call(this,event); }
          finally { window.__e04FolderCompleted.push(this.__e04Picker); }
        };
      }
      return nativeListen.call(this,type,listener,options);
    };
    const nativeInputClick = HTMLInputElement.prototype.click;
    HTMLInputElement.prototype.click = function() {
      if (this.type === 'file') {
        this.__e04Picker = ++pickerSequence; window.__e04FileInput = this;
        window.__e04PickerAttempts.push({sequence:pickerSequence, active:navigator.userActivation.isActive,
          time:performance.now(), multiple:this.multiple, accept:this.accept});
      }
      return nativeInputClick.call(this);
    };
    const nativeFocus = HTMLElement.prototype.focus;
    HTMLElement.prototype.focus = function(options) {
      nativeFocus.call(this, { ...options, preventScroll: true });
    };
  ` });
  await send('Page.navigate', { url: origin + '/webapp/' + (mode === 'shim' ? '' : '?build=' + mode) });
  let ready = false;
  const readyDeadline = Date.now() + 90000;
  while (!ready && Date.now() < readyDeadline) {
    try {
      ready = await evaluate(`(() => {
        const roots = [document];
        for (let i = 0; i < roots.length; ++i) {
          for (const element of roots[i].querySelectorAll('*')) {
            if (element.shadowRoot) roots.push(element.shadowRoot);
            if (element.tagName === 'CANVAS' && element.width > 100 && element.height > 100 &&
                element.getBoundingClientRect().width > 100 &&
                document.getElementById('screen')?.style.display === 'block') return true;
          }
        }
        return false;
      })()`);
      if (!ready) await frame();
    } catch (error) {
      if (!/navigated|context was destroyed|Cannot find context/.test(error.message)) throw error;
    }
  }
  assert(ready, 'Qt must initialize and expose a rendered application canvas');
  await shot('startup');

  assert.equal(await evaluate('typeof self.showOpenFilePicker'), 'undefined',
    'this browser case exercises the real zip-download fallback without native filesystem pickers');
  const isolated = await evaluate('self.crossOriginIsolated');
  const sharedArrayBuffer = await evaluate('typeof SharedArrayBuffer !== "undefined"');
  const coreCount = await evaluate('navigator.hardwareConcurrency');
  assert.equal(sharedArrayBuffer, true, 'each shipped route must prove SharedArrayBuffer availability');
  assert.equal(isolated, true, 'the browser itself must prove the selected isolation case');
  const wasm = network.filter(url => url.endsWith('.wasm'));
  const expected = 'multithread';
  assert(wasm.length && wasm.some(url => url.replace(/[-_]/g, '').includes(expected)),
    'automatic start-page selection must load the thread kit the browser can actually run');
  assert(!wasm.some(url => url.replace(/[-_]/g, '').includes('singlethread')),
    'automatic selection must not launch an incompatible second kit');
  await writeFile(join(output, `${mode}-startup.json`), JSON.stringify({ isolated, sharedArrayBuffer, coreCount, wasm, errors, transcript }, null, 2));
  assert.equal(errors.length, 0, 'startup must have no uncaught browser exception');
  if (process.argv.includes('--startup-only')) {
    console.log(`${mode}: real canvas, browser isolation and automatic kit selection passed`);
  } else {
  // Qt's documented native activation control populates its browser accessibility shadow tree.
  const activationTree = await send('Accessibility.getFullAXTree');
  const activation = activationTree.nodes.find(n => /(?:activate|enable) screen reader/i.test(n.name?.value || '') && n.role?.value === 'button');
  assert(activation?.backendDOMNodeId, 'Qt exposes its real screen-reader activation button');
  const node = await send('DOM.resolveNode', { backendNodeId: activation.backendDOMNodeId });
  await send('Runtime.callFunctionOn', { objectId: node.object.objectId,
    functionDeclaration: 'function() { this.click(); }' });
  await waitAX(/^(?:Project|Home)$/);
  if (projectOpenClickOnly) {
    const inputs = join(scratch, 'routing');
    const generator = spawnSync('python', [fileURLToPath(new URL('../../fixtures/e04_t11_wasm/routing.py', import.meta.url)), inputs, '--replacement'],
      { encoding: 'utf8', timeout: 10000 });
    assert.equal(generator.status, 0, 'The timed clicks need distinct project folders from the committed native inputs');
    await click(/^Start$/);
    await click(/^Project$/, 'tab');
    const chooseProject = async (name, pointer) => {
      if (pointer) await pointer(await waitControlGeometry(evaluate, frame, 'project.load'));
      else await click(/^Load project$/, 'button', 'project.load');
      lastEvents.delete('Page.fileChooserOpened');
      const chooser = event('Page.fileChooserOpened');
      if (pointer) await pointer(await waitControlGeometry(evaluate, frame, 'project.load.folder'));
      else await click(/^Open project folder(?:…|\.\.\.)?$/, 'menuitem', 'project.load.folder');
      const opened = await chooser;
      assert(opened.backendNodeId, 'The project folder must be selected with the real browser chooser');
      return () => send('DOM.setFileInputFiles', { backendNodeId: opened.backendNodeId, files: [join(inputs, name)] });
    };
    const checks = { send, evaluate, frame, output, mode, chooseProject, inputs };
    const outcomes = [];
    for (const check of [checkProjectOpenClick, checkProjectReplacement]) {
      try { await check(checks); }
      catch (error) { outcomes.push(error); }
    }
    if (outcomes.length) throw new AggregateError(outcomes, 'The project opening browser checks failed');
    assert.equal(errors.length, 0, 'The early project click must complete without browser exceptions');
  } else {
  if (!ciTimingOnly) await checkDesktopOnlyAssistant({send, evaluate, frame, click, closePreferences, output, mode});
  if (process.argv.some(arg=>arg.startsWith('--engine-workers='))) {
    await click(/^Application preferences$/,'button','appBar.button.preferences');
    for (const name of ['preferences.tab.performance','preferences.engineThreads']) {
      await restoreCanvasViewport(evaluate);
      await settleRenderedPage();
      const point=await waitNative(name);
      await send('Input.dispatchMouseEvent',{type:'mouseMoved',...point});
      for(const type of ['mousePressed','mouseReleased']) {
        await send('Input.dispatchMouseEvent',{type,...point,button:'left',clickCount:1});
        await frame();
      }
    }
    await settleRenderedPage();
    for(const key of engineWorkers==='1'?['Home','ArrowDown','Enter']:['Home','Enter']) {
      const code=key==='ArrowDown'?40:key==='Home'?36:13;
      for(const type of ['keyDown','keyUp'])
        await send('Input.dispatchKeyEvent',{type,key,code:key,windowsVirtualKeyCode:code});
    }
    await frame();
    await closePreferences();
  }
  await inspectDevelopDiagnostics(evaluate, frame, mode,
    snapshot => writeFile(join(output, `${mode}-diagnostics.json`), JSON.stringify(snapshot, null, 2)),
    () => shot('develop-diagnostics'), engineWorkers==='1');
  if (process.argv.includes('--diagnostics-only')) {
    console.log(`${mode}: actual Develop-view diagnostics passed`);
  } else {
  await shot('home');
  await click(/^Start$/);
  await click(/^Project$/);
  const statusActions=statusActionLifetimeOnly ? statusActionLifetimeChecks({send,evaluate,frame,output,mode}) : null;
  if(statusActionLifetimeOnly)await statusActions.noActions('initial-empty-project');
  const beforeExample=await send('Accessibility.getFullAXTree');
  assert(beforeExample.nodes.some(n=> !n.ignored && n.role?.value==='tab' && n.name?.value==='Analysis' &&
    (n.properties || []).some(p=>p.name==='disabled' && p.value.value)),
    'example opening must start without a live project or enabled Analysis tab');
  await click(/Examples$/, 'button');
  const exampleName = fitCase === 'ncaf' ? /ncaf.*wish/i : /lbco.*hrpt/i;
  const exampleId = fitCase === 'ncaf' ? 'pd-neut-tof_ncaf-wish' : 'pd-neut-cwl_lbco-hrpt';
  await openExampleRow(exampleId, exampleName);
  await waitForOpenedAnalysis();
  const runFit = async () => {
    const fitStarted = await evaluate('performance.now()');
    await click(/^(?:Fit|Continue|Refit)$/,'button','statusBar.fit.button');
    // Qt wasm exposes the rendered native summary outside the dialog DOM.
    const outcome=await waitControlGeometry(evaluate,frame,'fit.results.value.0',{enabled:false});
    assert.equal(outcome.text,'Success',
      'The actual rendered fit-results Overall status must report successful fitting');
    const fitElapsedMs = (await evaluate('performance.now()')) - fitStarted;
    assert(Number.isFinite(fitElapsedMs) && fitElapsedMs > 0, 'fit measurement must span the actual browser fitting action');
    return {outcome, fitElapsedMs};
  };
  const completedIterations = async () => {
    // The results table owns the terminal count, even when the last bar caption is Finishing.
    const row = await evaluate(`(() => {
      for (let i = 0; i < 6; ++i) {
        try {
          if (window.ediControlGeometry('fit.results.metric.' + i).text === 'Iterations') return i;
        } catch (error) {
          if (!/no visible item|no item is named/.test(error.message)) throw error;
        }
      }
      return -1;
    })()`);
    assert(row >= 0, 'The rendered fit results must contain the Iterations metric');
    const value = await waitControlGeometry(evaluate, frame, `fit.results.value.${row}`, {enabled:false});
    const iterations = Number(value.text);
    assert(Number.isSafeInteger(iterations) && iterations > 0,
      'The actual completed fit results must report a positive iteration count');
    return iterations;
  };
  if (ciTimingOnly) {
    await click(/^Analysis$/);
    await waitModal(false);
    await waitStatusBarFit();
    const {fitElapsedMs} = await runFit();
    const progress = await evaluate('window.ediFitProgress()');
    const iterations = await completedIterations();
    assert(progress.running === false,
      'The timed NCAF fit must complete and expose its performed iteration count');
    assert.equal(errors.length, 0, 'The timed browser fit must complete without runtime exceptions');
    await writeFile(join(output, `${mode}-${fitCase}-measurement.json`), JSON.stringify({
      mode, fitCase, coreCount, fitElapsedMs, isolated, sharedArrayBuffer, kit: expected,
      wasm:wasm.map(url=>new URL(url).pathname), iterations, engineWorkers,
    }, null, 2));
  } else {
  await waitAX(/^Save project as/, true, 'button');
  await click(/^Structure$/); await waitAX(/Cell|Space group/i); await shot('structure');
  await click(/^Experiment$/); await waitAX(/HRPT|Measured/i); await shot('pattern');
  let saveSequence=0;
  // Writing a large project can outlast the time a browser lets a click count. The app then opens its Ready window in
  // the middle of the page and starts the download on OK, which Enter presses. The window is not in the accessibility
  // tree, so it is seen by the line between the page's two panes (x = 640): the window covers its upper part and leaves
  // the lower one as it was before the save. After Enter the whole line must be back.
  // Returns whether the window came.
  const paneLine = () => samplePixels([[640,360],[640,400],[640,600]]);
  const answerReadyWindow = async (download,lineBefore) => {
    let ended=false;
    download.then(()=>{ended=true;},()=>{ended=true;});
    const lineSeen=!lineBefore.some(isDialogBackground);
    while (!ended) {
      const [upper,lower,line]=await paneLine();
      if (lineSeen && isDialogBackground(upper) && isDialogBackground(lower) && isDeepStrictEqual(line,lineBefore[2])) {
        await settleRenderedPage();
        await shot('save-ready');
        for (const type of ['keyDown','keyUp'])
          await send('Input.dispatchKeyEvent', {type,key:'Enter',code:'Enter',windowsVirtualKeyCode:13,...(type==='keyDown'?{text:'\r'}:{})});
        const deadline=Date.now()+45000;
        while (!isDeepStrictEqual(await paneLine(),lineBefore)) {
          assert(Date.now()<deadline, 'The window over the page must close on Enter and show the line between the panes again');
          await frame();
        }
        return true;
      }
      await frame();
    }
    return false;
  };
  const saveArchive = async () => {
    const before=(await evaluate(projectDialogExpression)).controls['appBar.button.save'].item;
    // A completed event from the first save cannot satisfy the second save.
    lastEvents.delete('Browser.downloadProgress');
    const download = event('Browser.downloadProgress', item => item.state === 'completed');
    download.catch(()=>{});
    const lineBefore=await paneLine();
    await click(/^Save project as/);
    await click(/^As project zip(?:…|\.\.\.)?$/, 'menuitem', 'project.saveAs.zip');
    const clickNeeded=await answerReadyWindow(download,lineBefore);
    const completed=await download;
    const state=await waitForSaveSettled(evaluate,frame,before);
    await settleRenderedPage();
    await writeFile(join(output,`${mode}-save-${++saveSequence}-settled.json`),JSON.stringify({download:completed,clickNeeded,lineBefore,before,state},null,2));
    return join(output,completed.guid);
  };
  const inspectArchive = archive => {
    const result = spawnSync('python', ['-c', `import hashlib, json, pathlib, re, sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as archive:
    files = {name: archive.read(name) for name in archive.namelist() if not name.endswith('/')}
roots = [name[:-len('project.edi')] for name in files if name == 'project.edi' or name.endswith('/project.edi')]
if len(roots) != 1:
    raise SystemExit('saved zip must contain one project root')
root = roots[0]
project = files[root + 'project.edi'].decode()
name = re.search(r'^_metadata.name\\s+(.+)$', project, re.M).group(1)
analysis = files[root + 'analysis/analysis.edi'].decode()
# Prior saved-tree invariant: normalize only the named wall-clock field, keep every other byte.
pattern = r'(?m)^(_metadata\\.last_modified[ \\t]+).+$'
if len(re.findall(pattern, project)) != 1:
    raise SystemExit('saved project needs exactly one last-modified field')
files[root + 'project.edi'] = re.sub(pattern, r'\\1<NORMALIZED-WALL-CLOCK>', project).encode()
scientific = {name[len(root):]: hashlib.sha256(data).hexdigest() for name, data in files.items()
              if name.startswith(root)}
print(json.dumps(dict(name=name, analysis=analysis, scientific=scientific)))`, archive],
      {encoding:'utf8',timeout:10000,maxBuffer:32*1024*1024});
    assert.equal(result.status, 0, 'each browser save must produce a readable scientific project archive');
    return JSON.parse(result.stdout);
  };
  if (statusActionLifetimeOnly) {
    // New finite scope: genuine public project lifetime, entirely BEFORE fitting/Save.
    await click(/^Analysis$/);
    const first=await statusActions.live('first-fit');
    await shot('status-action-first-focus');
    // Same original toolbar Reset route as the full workflow, no native setter.
    await click(/^Clear: close the project and start again$/);
    await settleRenderedPage();
    await click(/^Start$/); await click(/^Project$/);
    const empty=await send('Accessibility.getFullAXTree');
    assert(['Structure','Experiment','Analysis'].every(name=>empty.nodes.some(node=>
      !node.ignored&&node.role?.value==='tab'&&node.name?.value===name&&
      (node.properties||[]).some(p=>p.name==='disabled'&&p.value.value===true))),
      'The public Reset really retires the project before any cached action is assessed');
    await statusActions.retired('project-closed',first);
    await click(/Examples$/, 'button');
    await openExampleRow(exampleId,exampleName);
    await waitForOpenedAnalysis();
    await click(/^Analysis$/);
    const recreated=await statusActions.live('recreated-fit',{oldBackendDOMNodeId:first.backendDOMNodeId});
    assert.notEqual(recreated.nodeId,first.nodeId,'The recreated active AX node is not its retired predecessor');
    await shot('status-action-recreated-focus');
  } else {
  if (saveRouteOnly) {
    await click(/^Project$/);
    const archive = await saveArchive();
    const state = inspectArchive(archive);
    assert(Object.keys(state.scientific).includes('project.edi') && Object.keys(state.scientific).includes('analysis/analysis.edi'),
      'Fallback Save project as must download the complete scientific project');
    assert.equal(await evaluate('typeof window.showSaveFilePicker'), 'undefined',
      'The download gate must actually exercise the browser capability fallback');
    await writeFile(join(output, `${mode}-save-route.json`), JSON.stringify({completed:true, archive, state},null,2));
    console.log(`${mode}: actual fallback Save project as download passed`);
  } else {
  if (!fileRequestsOnly && !exampleOnly) {
  await click(/^Analysis$/);
  await waitModal(false);
  const fitButtonAX = await waitStatusBarFit();
  const fitButtonDOM = await send('DOM.resolveNode',{backendNodeId:fitButtonAX.backendDOMNodeId});
  assert(fitButtonDOM.object?.objectId,
    'The real status-bar fit action must resolve to its browser accessibility element');
  const pinnedFitButton = await send('Runtime.callFunctionOn',{
    objectId:fitButtonDOM.object.objectId,
    functionDeclaration:'function() { window.__e04FitControl = this; return this.isConnected; }',
    returnByValue:true,
  });
  assert(!pinnedFitButton.exceptionDetails && pinnedFitButton.result?.value === true,
    'The progress observer must bind the actual connected status-bar fit control');
  await send('Runtime.releaseObject',{objectId:fitButtonDOM.object.objectId});
  await evaluate(`(() => {
    window.__e04Progress = [];
    // The serialized accessibility classifier resolves its grammar inside the page.
    const FIT_STEP = ${FIT_STEP};
    const progressKind = (${fittingObservationKind.toString()});
    const roots = [document];
    for (let i=0;i<roots.length;++i) for (const element of roots[i].querySelectorAll('*')) if (element.shadowRoot) roots.push(element.shadowRoot);
    const observeValue = (node, value) => {
      if (progressKind(value)) {
        window.__e04Progress.push(value);
        return;
      }
      if (typeof value !== 'string' || !/^(?:stop-circle\\s*)?Stop$/i.test(value.trim())) return;
      const element = node.nodeType === Node.ELEMENT_NODE ? node : node.parentElement;
      const button = element?.closest('button');
      if (!button || !button.isConnected) return;
      const fromFitControl = button === window.__e04FitControl || window.__e04FitControl.contains(button);
      if (!fromFitControl) return;
      // Existing read-only Qt hooks, never a native writer or caption selector.
      const state = window.ediFitProgress();
      if (state.running !== true) return;
      const owner = window.ediControlGeometry('statusBar.fit.button');
      const action = window.ediControlGeometry('statusBar.fit.button.accessibleAction');
      const box = button.getBoundingClientRect(), style = getComputedStyle(button);
      const observed = {text:value,control:owner.objectName,action:action.objectName,
        role:button.tagName.toLowerCase(),running:state.running,visible:owner.visible,
        enabled:owner.enabled,actionVisible:action.visible,actionEnabled:action.enabled,
        connected:button.isConnected,
        domVisible:style.display !== 'none' && style.visibility !== 'hidden' && button.getClientRects().length > 0,
        nativeRect:{x:owner.x,y:owner.y,width:owner.width,height:owner.height},
        actionRect:{x:action.x,y:action.y,width:action.width,height:action.height},
        domRect:{x:box.x,y:box.y,width:box.width,height:box.height}};
      if (progressKind(observed) === 'control') window.__e04Progress.push(observed);
    };
    const observer = new MutationObserver(records => {
      for (const record of records) {
        // Same original candidate reads/order, retaining each actual DOM owner.
        const values = [[record.target,record.oldValue],
          [record.target,record.target.getAttribute?.('aria-label')],
          [record.target,record.target.textContent]];
        for (const node of record.addedNodes || []) {
          values.push([node,node.getAttribute?.('aria-label')], [node,node.textContent]);
          for (const child of node.querySelectorAll?.('[aria-label]') || []) values.push([child,child.getAttribute('aria-label')]);
        }
        for (const [node,value] of values) observeValue(node,value);
      }
    });
    for (const root of roots) observer.observe(root,{subtree:true,attributes:true,attributeOldValue:true,characterData:true,characterDataOldValue:true,childList:true});
    window.__e04ProgressObserver = observer;
  })()`);
  const progressBefore = await beginFitProgress(evaluate);
  const {outcome, fitElapsedMs} = await runFit();
  await writeFile(join(output,`${mode}-fit-outcome.json`),JSON.stringify(outcome,null,2));
  await waitModal(true); await shot('fit-results');
  const progress = await evaluate('window.__e04Progress');
  const nativeProgress = await endFitProgress(evaluate);
  const progressAfter = await evaluate('window.ediFitProgress()');
  const finalIteration = await completedIterations();
  // NCAF is the sustained frame-liveness vehicle. The catalogue LBCO fit can
  // finish its remaining iterations within one frame; frame sampling cannot
  // establish which individual callbacks that frame coalesced (record 0275560a4).
  const frameLivenessRequired = fitCase === 'ncaf';
  await writeFile(join(output, `${mode}-progress.json`), JSON.stringify({accessibility:progress,
    native:nativeProgress,before:progressBefore,after:progressAfter,fitCase,finalIteration,fitElapsedMs,
    frameLivenessRequired,frameAdvancementObserved:advancesLiveFitProgress(nativeProgress,finalIteration)},null,2));
  const runningJointProgress = (values,states,final) => values.some(value => fittingObservationKind(value) === 'control') &&
    advancesLiveFitProgress(states,final);
  // Authored protocol control; actual browser evidence remains in progress above.
  const ownedStop = {text:'Stop',control:'statusBar.fit.button',
    action:'statusBar.fit.button.accessibleAction',role:'button',running:true,
    visible:true,enabled:true,actionVisible:true,actionEnabled:true,connected:true,domVisible:true,
    nativeRect:{x:10,y:20,width:30,height:10},
    actionRect:{x:10,y:20,width:30,height:10},
    domRect:{x:10,y:20,width:30,height:10}};
  assert(hasRunningProgress([ownedStop, 'Iteration 2']),
    'the current named Stop control and live iteration grammar must satisfy the progress oracle');
  assert(!hasRunningProgress(['Maximum iterations 400','Success','Iterations', 'it 20 · 2 s']) &&
    !hasRunningProgress([ownedStop, 'Success', 'Iterations 20']) &&
    !hasRunningProgress(['Fit', 'Iteration 2']),
    'settings, completed results and either running observation alone cannot impersonate live fitting progress');
  const stagedProgress = ['Preparing', 'Fitting', 'Iteration 1 · Derivatives 2/5', 'Iteration 3 · Trying a step', 'Finishing'].map(text => ({running:true,visible:true,text}));
  assert(runningJointProgress([ownedStop],stagedProgress,5),
    'The shipped running control and staged live counters must satisfy the joint progress witness');
  assert(!runningJointProgress([ownedStop],stagedProgress.map(state => ({...state,running:false})),5) &&
    !runningJointProgress([ownedStop],stagedProgress.map(state => ({...state,text:'Success · it 3'})),5),
    'Stale or completed captions cannot impersonate live joint fitting progress');
  assert(progress.some(value => fittingObservationKind(value) === 'control'),
    'Fitting must expose its actual running Stop control');
  if (frameLivenessRequired) {
    assert(observesOrderedFitProgress(nativeProgress,finalIteration) &&
      runningJointProgress(progress,nativeProgress,finalIteration),
      'The sustained five-bank NCAF fit must expose ordered counters and advance through intermediate frame samples');
  } else {
    assert(observesShortFitProgress(nativeProgress,finalIteration),
      'The short LBCO fit must show live native progress and preserve the order of any sampled counters');
  }
  assert.equal(progressAfter.running,false,
    'The native fit must stop running when the actual successful results popup is displayed');
  await evaluate('window.__e04ProgressObserver.disconnect()');
  const fitAX = await send('Accessibility.getFullAXTree');
  await writeFile(join(output, `${mode}-fit-accessibility.json`), JSON.stringify(fitAX, null, 2));
  // The results popup, browser download and reopening all cross the real UI boundary.
  for (const type of ['keyDown','keyUp']) await send('Input.dispatchKeyEvent', {type,key:'Escape',code:'Escape',windowsVirtualKeyCode:27});
  await waitModal(false);
  await click(/^Project$/);
  const saved = await saveArchive();
  const before = inspectArchive(saved);
  assertSavedProject(before.name, fitCase);
  const nativeOracle = JSON.parse(await readFile(new URL('../../fixtures/e04_t11_wasm/catalogue-native.json', import.meta.url)))[fitCase];
  assert(/_fit_result.success\s+true/.test(before.analysis) &&
    /_fit_result.iterations\s+[1-9]\d*/.test(before.analysis),
    'the saved project must contain a successful performed fit, not only the unfitted example');
  const chi = Number(before.analysis.match(/^_fit_result.reduced_chi_square\s+(\S+)/m)?.[1]);
  const referenceChi = nativeOracle.reduced_chi_square;
  const chiTolerance = fitCase === 'ncaf' ? 0.005 : 1e-11 + 1e-9*Math.abs(referenceChi);
  const writtenReferenceChi = assertSavedNativeChi(chi, referenceChi, chiTolerance);
  await writeFile(join(output, `${mode}-saved-fit.json`), JSON.stringify({
    project:before.name, chi, referenceChi, writtenReferenceChi, chiTolerance,engineWorkers,
  }, null, 2));

  const iterations = Number(before.analysis.match(/^_fit_result.iterations\s+(\S+)/m)?.[1]);
  assert.equal(iterations,finalIteration,
    'The successful saved fit must confirm the rendered results table\'s actual final iteration');
  assert.equal(iterations,currentNative.iterations,
    'Both catalogue cases must retain the exact independently traced current native continuation count');
  assert.equal(before.analysis.match(/^_fit_result.descent\s+(\S+)/m)?.[1],
    currentNative.iteration_domain.conditions.descent,
    'The saved browser fit must confirm the same declared current descent as native');
  const rwp = Number(before.analysis.match(/^_fit_result.prof_wr_factor\s+(\S+)/m)?.[1]);
  if (fitCase === 'ncaf') {
    assert(Number.isFinite(rwp) && Math.abs(rwp-nativeOracle.rwp)*100 <= 0.005,
      'the five-bank browser fit must retain its unchanged historical Rwp pin and separately traced current count');
  }

  // The public reset action closes the model. Observe all four actual left toolbar buttons
  // by their accessible names and rendered rectangles, including the disabled Redo button.
  const toolbarNames = ['Save the project', 'Undo the last change',
    'Redo the last undone change', 'Clear: close the project and start again'];
  const tree = await send('Accessibility.getFullAXTree');
  const toolbar = [];
  for (const item of tree.nodes.filter(n => !n.ignored && n.role?.value === 'button' && n.backendDOMNodeId)) {
    const {model} = await send('DOM.getBoxModel', {backendNodeId:item.backendDOMNodeId});
    const q = model.content, x=(q[0]+q[2]+q[4]+q[6])/4, y=(q[1]+q[3]+q[5]+q[7])/4;
    if (x>0 && x<200 && y>0 && y<70) toolbar.push({x,y,name:item.name?.value || ''});
  }
  toolbar.sort((a,b) => a.x-b.x);
  assert.equal(toolbar.length,4,'reset must address the real four-button left app toolbar');
  assert.deepEqual(toolbar.map(button=>button.name),toolbarNames,
    'The actual left app toolbar must name Save, Undo, Redo and Clear in its displayed order');
  await click(/^Clear: close the project and start again$/);
  await discardUnsavedChanges();
  await settleRenderedPage();
  await requireUnsavedChangesClosed();
  await click(/^Start$/); await click(/^Project$/);
  await waitAX(/^Save project as/, false, 'button');
  const emptyTree = await send('Accessibility.getFullAXTree');
  const disabled = regex => emptyTree.nodes.some(n => !n.ignored && regex.test(n.name?.value || '') &&
    (n.properties || []).some(p => p.name==='disabled' && p.value.value));
  assert(disabled(/^Structure$/) && disabled(/^Experiment$/) && disabled(/^Analysis$/),
    'before reopening, reset must remove the old live project and disable its fitting/save actions');
  await shot('empty-before-reopen');
  lastEvents.delete('Page.fileChooserOpened');
  const chooser = event('Page.fileChooserOpened');
  await click(/^Load project$/, 'button', 'project.load');
  await click(/^Open project folder(?:…|\.\.\.)?$/, 'menuitem', 'project.load.folder');
  const opened = await chooser;
  await writeFile(join(output, `${mode}-reopen-picker.json`), JSON.stringify(opened,null,2));
  const picked = await send('Runtime.evaluate', {expression:'window.__e04FileInput'});
  const picker = {objectId:picked.result.objectId};
  assert(picker.objectId, 'reopen must use the actual browser file input that opened the chooser');
  const reopened = join(output, 'saved-project');
  const unpack = spawnSync('python', ['-c', `import pathlib, sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as archive:
    archive.extractall(sys.argv[2])
markers = list(pathlib.Path(sys.argv[2]).rglob('project.edi'))
if len(markers) != 1:
    raise SystemExit('saved zip must contain one project root')
if sys.argv[3] == 'refuse':
    markers[0].write_text('_edi.schema_version invalid\\n')
print(markers[0].parent)`, saved, reopened, reopenControl || 'normal'], { encoding: 'utf8', timeout: 10000 });
  assert.equal(unpack.status, 0, 'browser save must produce a real reopenable project archive');
  const numerical = spawnSync('python', ['-m','tests.fixtures.e04_t11_wasm.written','compare',
    '--root',sourceRoot,'--case',fitCase,'--reference',join(resolve(writtenReference),fitCase),
    '--archive',saved,'--output',join(output, `${mode}-${fitCase}-scientific.json`)],
    {encoding:'utf8',timeout:30000});
  assert.equal(numerical.status, 0, 'browser written parameters, SUs, bank fields and pattern arrays must agree with the independently raw-qualified ordinary native Save: ' + (numerical.error?.message ?? numerical.stderr));
  await writeFile(join(output, `${mode}-${fitCase}-measurement.json`), JSON.stringify({
    mode, fitCase, coreCount, fitElapsedMs, isolated, sharedArrayBuffer, kit: expected,wasm:wasm.map(url=>new URL(url).pathname),
    chiSquare: chi, iterations, rwp, nativeNumerics: true,engineWorkers
  }, null, 2));

  if (reopenControl === 'noop') {
    await send('Runtime.callFunctionOn', {...picker,
      functionDeclaration: "function() { this.addEventListener('change', e => e.stopImmediatePropagation(), {capture:true,once:true}); }"});
  }
  await send('DOM.setFileInputFiles', { ...picker,
    files: [unpack.stdout.trim()] });
  // Neither a no-op upload nor Session.openProject's refusal can enable this from the proved empty state.
  await waitForOpenedAnalysis();
  const reopenedArchive = await saveArchive();
  const after = inspectArchive(reopenedArchive);
  const roundtrip = spawnSync('python', ['-m', 'tests.fixtures.e04_t11_wasm.reopen', saved, reopenedArchive],
    {encoding:'utf8',timeout:10000,maxBuffer:32*1024*1024});
  assert.equal(roundtrip.status, 0,
    'reopened project must retain every saved value(s.u.) and fit byte, with derived fields equal to the native written-model calculation: ' + roundtrip.stderr);
  await writeFile(join(output, `${mode}-reopen-roundtrip.json`), JSON.stringify({before,after},null,2));
  await click(/^Analysis$/); await waitStatusBarFit(); await shot('reopened');
  }
  if (!exampleOnly && !reopenControl && fileRequestCase !== 'none') {
    const inputs = join(scratch,'routing');
    const generator = spawnSync('python', [fileURLToPath(new URL('../../fixtures/e04_t11_wasm/routing.py', import.meta.url)),inputs],
      {encoding:'utf8',timeout:10000});
    assert.equal(generator.status,0,'routing inputs must materialize from committed native inputs');
    const waitBrowser = async (expression, obligation) => {
      const deadline=Date.now()+45000;
      do { if (await evaluate(expression)) return; await frame(); } while (Date.now()<deadline);
      const observed=await evaluate('window.__e04NativeReads || []');
      throw Error(`${obligation}; actual native reads ${JSON.stringify(observed)}`);
    };
    const waitName = async name => {
      const deadline=Date.now()+45000;
      do {
        const tree=await send('Accessibility.getFullAXTree');
        if (tree.nodes.some(n=> !n.ignored && (n.value?.value===name || n.name?.value===name))) return;
        await frame();
      } while (Date.now()<deadline);
      throw Error(`requested project identity must become ${name}`);
    };
    const accessiblePress = async (regex, role='button') => {
      const found = await waitAX(regex,true,role);
      const node = await send('DOM.resolveNode',{backendNodeId:found.backendDOMNodeId});
      await send('Runtime.callFunctionOn',{objectId:node.object.objectId,
        functionDeclaration:'function() { this.click(); }',userGesture:true});
      await frame(); await settleRenderedPage();
    };
    const beginPicker = async (regex, menu, action, {menuLabel = /^Load\b/} = {}) => {
      lastEvents.delete('Page.fileChooserOpened');
      const opened=event('Page.fileChooserOpened');
      if (/Open project folder/.test(regex.source)) {
        await click(/^Load project$/, 'button', 'project.load');
        await click(regex, 'menuitem', 'project.load.folder');
      } else {
        if (menu) await click(menuLabel, 'button', menu);
        await click(regex, menu ? 'menuitem' : 'button', action);
      }
      const chooser = await opened;
      await writeFile(join(output, `${mode}-request-picker.json`), JSON.stringify(chooser,null,2));
      assert(chooser.backendNodeId,'each request must expose its actual browser file input');
      const result=await send('DOM.resolveNode',{backendNodeId:chooser.backendNodeId});
      const picker={objectId:result.object.objectId};
      const actual=await send('Runtime.callFunctionOn',{...picker,returnByValue:true,
        functionDeclaration:'function() { return this === window.__e04FileInput && this instanceof HTMLInputElement && this.type === "file"; }'});
      assert(actual.result.value,'each request must cross the actual browser picker, not reuse an earlier input');
      return picker;
    };
    const beginExperimentDataPicker = async (regex, action) => {
      // The instrument cell of the same row says Load too, so the data button's own text is read.
      const load = await waitControlGeometry(evaluate, frame, 'experiments.loadData.0');
      assert.equal(load.text, 'Load', 'The data button of an experiment without data must say Load');
      return beginPicker(regex, 'experiments.loadData.0', action, {menuLabel: /^Load$/});
    };
    const projectPage = async () => {
      const tab = await waitControlGeometry(evaluate, frame, 'appBar.tab.project');
      if (!tab.checked) await click(/^Project$/, 'tab');
      await waitBrowser(`(() => {const tab=window.ediControlGeometry('appBar.tab.project');
        const group=window.ediControlGeometry('group.getStarted');
        return tab.checked===true && group.visible===true && group.enabled===true &&
          ['x','y','width','height'].every(key=>Number.isFinite(group[key])) &&
          group.width>0 && group.height>0 && group.x>=0 && group.y>=0 &&
          group.x+group.width<=1280 && group.y+group.height<=768;})()`,
        'The selected Project page must finish moving into the real viewport before input');
    };
    const openFolder = async (name, {discardChanges = false} = {}) => {
      await projectPage();
      const openName = async () =>
        (await waitControlGeometry(evaluate, frame, 'project.name', {enabled:false})).text;
      const before = discardChanges ? await openName() : null;
      const input=await beginPicker(/^Open project folder(?:…|\.\.\.)?$/);
      await send('DOM.setFileInputFiles',{...input,files:[join(inputs,name)]});
      // The browser picks the folder on the click; the question about unsaved changes follows.
      if (discardChanges) {
        await waitControlGeometry(evaluate, frame, 'unsavedChanges.title', {enabled:false});
        await settleRenderedPage();
        assert.equal(await openName(), before,
          'The project with unsaved changes must stay open until the question about them is answered');
        await discardUnsavedChanges();
        await requireUnsavedChangesClosed();
      }
      await waitName(name);
      await waitForOpenedAnalysis();
      await settleRenderedPage();
    };
    const snapshot = async () => {
      await projectPage();
      await waitForOpenedAnalysis();
      return inspectArchive(await saveArchive());
    };
    const createEmpty = async name => {
      await projectPage(); await click(/^Create a new project$/, 'button', 'project.create');
      const beforeInput = await restoreCanvasViewport(evaluate);
      await writeFile(join(output, `${mode}-create-${name}-before-input.json`), JSON.stringify(beforeInput,null,2));
      await shot(`create-${name}-before-input`);
      const namePointer = await waitNative('createProject.name');
      for (const type of ['mousePressed','mouseReleased']) await send('Input.dispatchMouseEvent',
        {type,...namePointer,button:'left',clickCount:1});
      for (const type of ['keyDown','keyUp']) await send('Input.dispatchKeyEvent',
        {type,key:'a',code:'KeyA',modifiers:2,windowsVirtualKeyCode:65});
      for (const key of name) {
        await send('Input.dispatchKeyEvent', {type:'keyDown',key,text:key});
        await send('Input.dispatchKeyEvent', {type:'keyUp',key});
      }
      const editor = await waitControlGeometry(evaluate, frame, 'createProject.name');
      assert.equal(editor.text, name, 'The real Create project editor receives the requested short name');
      await closeWindowWith('createProject.accept', 'OK');
      await waitBrowser(`(() => {
        const find = objectName => {
          try { return window.ediControlGeometry(objectName); }
          catch (error) {
            if (/no visible item is named|no item is named/.test(error.message)) return null;
            throw error;
          }
        };
        const editor = find('createProject.name');
        const project = find('project.name');
        return editor?.visible !== true && project?.visible === true &&
          project.text === ${JSON.stringify(name)};
      })()`, 'The Create dialog must close and the Project page must show the newly created name');
      const viewport = await restoreCanvasViewport(evaluate);
      await writeFile(join(output, `${mode}-create-${name}-viewport.json`), JSON.stringify(viewport,null,2));
    };
    const openEmptyStructure = async () => {
      await waitForProjectOpening('appBar.tab.structure');
      await click(/^Structure$/, 'tab', 'appBar.tab.structure', undefined, async () => {
        await waitAX(/Structures \(0\)/);
        // AX can expose the incoming page before the native slide has brought its controls inside the canvas.
        await waitControlGeometry(evaluate, frame, 'structures.create', {waitInViewport:true});
      });
    };
    const createWithStructure = async name => {
      await createEmpty(name);
      await openEmptyStructure();
      const structure=await beginPicker(/^From file…$/, 'structures.load', 'structures.load.file');
      await send('DOM.setFileInputFiles',{...structure,files:[join(inputs,'blocks/structure.edi')]});
      await waitAX(/Structures \(1\)/);
    };
    // Capture the browser's actual reads, hold promises, and release on explicit observable states.
    await evaluate(`(() => {
      window.__e04NativeReads=[];
      const readNative=FileReader.prototype.readAsArrayBuffer;
      FileReader.prototype.readAsArrayBuffer=function(blob) {
        const record={bytes:blob.size,done:false}; window.__e04NativeReads.push(record);
        this.addEventListener('loadend',()=>{record.done=true;record.error=!!this.error;},{once:true});
        return readNative.call(this,blob);
      };
      const read=Blob.prototype.arrayBuffer;
      window.__e04Reads=[]; window.__e04HoldReads=false;
      Blob.prototype.arrayBuffer=async function() {
        if (window.__e04HoldReads) {
          const record={released:false}; window.__e04Reads.push(record);
          await new Promise(resolve=>record.release=()=>{record.released=true;resolve();});
        }
        return read.call(this);
      };
    })()`);
    const armReads = async () => evaluate('window.__e04Reads=[]; window.__e04HoldReads=true; true');
    const releaseRead = async index => evaluate(`window.__e04Reads[${index}].release(); true`);
    const completedPicker = async id => waitBrowser(`window.__e04FolderCompleted.includes(${id})`,
      'the actual folder handler must finish before checking its destination');

    if (['all','native-picker'].includes(fileRequestCase)) {
      await createEmpty('routing_native_picker');
      await openEmptyStructure();
      const bytes=await readFile(join(inputs,'blocks/structure.edi'));
      const transport=await installNativePickerTransport(evaluate,bytes,'native_structure.edi');
      try {
        await click(/^Load\b/,'button','structures.load');
        await click(/^From file…$/,'menuitem','structures.load.file');
        await waitBrowser('window.__e04NativePickerTransport.calls.length===1 && window.__e04NativePickerTransport.reads===1',
          'The real Qt Load action must call the native API and read its returned File handle');
        const capture=await transport.snapshot();
        assertNativePickerCapture(capture,['.cif','.mcif','.edi'],false);
        await waitAX(/Structures \(1\)/);
        await writeFile(join(output,`${mode}-qt-native-picker.json`),JSON.stringify({
          capture,loadedStructures:1,inputBytes:bytes.length,
          scope:'Actual Qt options and File-handle read/import; OS chooser transport intercepted; not Windows OS-dialog qualification',
        },null,2));
      } finally { await transport.restore(); }
      assert.equal(await evaluate('typeof window.showOpenFilePicker'),'undefined',
        'The native transport observer is removed before all retained HTML fallback and cancellation cases');
    }

    if (['all','dataset-folder-cancel'].includes(fileRequestCase)) {
      await createWithStructure('routing_dataset_folder');
      await click(/^Experiment$/); await waitAX(/Experiments \(0\)/);
      await click(/^Create experiment$/,'button','experiments.create');
      await closeWindowWith('experiments.createDialog.create', 'Create');
      await waitAX(/Experiments \(1\)/);
      await beginExperimentDataPicker(/^From a folder on this computer…$/, 'experiments.load.dataFolder');
      const picker=await evaluate(`(() => {const input=window.__e04FileInput;
        return {id:input.id,directory:input.webkitdirectory,multiple:input.multiple,
          connected:input.isConnected,request:input.__e04Picker};})()`);
      assert.equal(picker.id,'edi-open-folder',
        'The actual unsaved-project folder action reaches the owned browser directory input');
      assert(picker.directory===true && picker.multiple===true && picker.connected===true,
        'Dataset folders use a connected real directory input with multiple files enabled');
      await evaluate(`(() => {const input=window.__e04FileInput;
        input.__e04Cancelled=false;
        input.addEventListener('cancel',()=>{input.__e04Cancelled=true;},{once:true});
        input.dispatchEvent(new Event('cancel'));return true;})()`);
      await waitBrowser('window.__e04FileInput.__e04Cancelled===true && !window.__e04FileInput.isConnected && document.getElementById("edi-open-folder")===null',
        'The actual folder cancellation terminates and removes its browser picker');
      await frame(); await settleRenderedPage();
      await waitAX(/Experiments \(1\)/); await waitName('routing_dataset_folder');
      await click(/^Undo the last change$/,'button','appBar.button.undo');
      await waitAX(/Experiments \(0\)/);
      await click(/^Structure$/); await waitAX(/Structures \(1\)/);
      await waitName('routing_dataset_folder');
      await writeFile(join(output,`${mode}-dataset-folder-cancel.json`),JSON.stringify({
        picker,cancelled:true,experimentCountAfterCancel:1,experimentCountAfterUndo:0,
        structureCount:1,project:'routing_dataset_folder',
        scope:'Actual unsaved-project Qt folder start and browser cancellation; no upload, Save or scientific baseline mutation',
      },null,2));
    }

    if (['all','overlap'].includes(fileRequestCase)) {
    for (const newerFirst of [false,true]) {
    // The preceding folder-cancel case leaves a new project with an unsaved structure.
    await openFolder('routing_initial', {discardChanges: fileRequestCase === 'all' && !newerFirst});
    await projectPage(); await armReads();
    const first=await beginPicker(/^Open project folder(?:…|\.\.\.)?$/);
    const firstId=await evaluate('window.__e04FileInput.__e04Picker');
    await send('DOM.setFileInputFiles',{...first,files:[join(inputs,'routing_a')]});
    await waitBrowser('window.__e04Reads.length===1','first folder read must be pending');
    const second=await beginPicker(/^Open project folder(?:…|\.\.\.)?$/);
    const secondId=await evaluate('window.__e04FileInput.__e04Picker');
    await send('DOM.setFileInputFiles',{...second,files:[join(inputs,'routing_b')]});
    await waitBrowser('window.__e04Reads.length===2','both folder requests must overlap before either completion');
    await evaluate('window.__e04HoldReads=false; true');
    const order=newerFirst?[1,0]:[0,1];
    const ids=[firstId,secondId];
    for(const index of order) {
      await releaseRead(index);await completedPicker(ids[index]);
      const observed=await snapshot();
      const expected=newerFirst||index===1?'routing_b':'routing_initial';
      assert.equal(observed.name,expected,
        'Only the newest Open intent may publish, even before the other read completes');
    }
    await waitName('routing_b');
    const overlap=await snapshot();
    assert.equal(overlap.name,'routing_b','a stale completion must not discard or replace the later folder');
    }

    }
    if (['all','replacement'].includes(fileRequestCase)) {
    if (fileRequestCase !== 'all') await openFolder('routing_b');
    // A folder read started for B must not replace a project opened while that read is pending.
    await armReads();
    const obsolete=await beginPicker(/^Open project folder(?:…|\.\.\.)?$/);
    const obsoleteId=await evaluate('window.__e04FileInput.__e04Picker');
    await send('DOM.setFileInputFiles',{...obsolete,files:[join(inputs,'routing_a')]});
    await waitBrowser('window.__e04Reads.length===1','replacement exercise must reach a pending upload');
    await click(/^Project$/, 'button');
    await accessiblePress(/Examples$/);
    await openExampleRow('pd-neut-cwl_cosio-d20', /cosio.*d20/i);
    await waitName('pd-neut-cwl_cosio-d20');
    await waitForOpenedAnalysis();
    await settleRenderedPage();
    const replacementBefore=await snapshot();
    assert.notEqual(replacementBefore.name,'routing_b','the replacement control must actually replace the old live project');
    await evaluate('window.__e04HoldReads=false; true');
    await releaseRead(0); await completedPicker(obsoleteId); await settleRenderedPage();
    assert.deepEqual(await snapshot(),replacementBefore,
      'a late upload must not act on a replacement project');

    }
    if (['all','cancel-structure'].includes(fileRequestCase)) {
    // The shipped groups start open (edi ADR-0017 section 3); preserve that state
    // rather than toggling them closed before the real pointer action.
    // Real cancel events route through Qt. The source seam gate independently checks that no
    // stale receiver makes an unrelated refused call (a refusal can leave archive bytes unchanged).
    // Experiment needs a structure (ADR-0017); seed it before testing cancellation.
    await createWithStructure('routing_empty_c');
    await beginPicker(/^From file…$/, 'structures.load', 'structures.load.file');
    assert.equal(await evaluate('window.__e04FileInput.multiple'),false,
      'Structure must preserve the standalone single-file chooser contract');
    await evaluate("window.__e04FileInput.dispatchEvent(new Event('cancel')); true"); await frame();
    await click(/^Experiment$/); await waitAX(/Experiments \(0\)/);
    const experiment=await beginPicker(/^From file…$/, 'experiments.load', 'experiments.load.experimentFile');
    assert.equal(await evaluate('window.__e04FileInput.multiple'),true,
      'Experiment must retain its batch chooser contract');
    await send('DOM.setFileInputFiles',{...experiment,files:[join(inputs,'blocks/experiment-1.edi'),join(inputs,'blocks/experiment-2.edi')]});
    await waitAX(/Experiments \(2\)/);
    await click(/^Structure$/); await waitAX(/Structures \(1\)/);
    }
    if (['all','cancel-experiment'].includes(fileRequestCase)) {
    await createWithStructure('routing_empty_d');
    await click(/^Experiment$/); await waitAX(/Experiments \(0\)/);
    await beginPicker(/^From file…$/, 'experiments.load', 'experiments.load.experimentFile');
    await evaluate("window.__e04FileInput.dispatchEvent(new Event('cancel')); true"); await frame();
    await click(/^Structure$/); await waitAX(/Structures \(1\)/);
    const structure=await beginPicker(/^From file…$/, 'structures.load', 'structures.load.file');
    assert.equal(await evaluate('window.__e04FileInput.multiple'),false,
      'Structure must keep a single-file chooser after Experiment cancellation');
    await send('DOM.setFileInputFiles',{...structure,files:[join(inputs,'blocks/structure-2.edi')]});
    await waitAX(/Structures \(2\)/);
    await click(/^Experiment$/); await waitAX(/Experiments \(0\)/);
    }
    if (['all','load-data'].includes(fileRequestCase)) {
    await createWithStructure('routing_empty_data');
    await click(/^Experiment$/); await waitAX(/Experiments \(0\)/);
    await click(/^Create experiment$/, 'button', 'experiments.create');
    await closeWindowWith('experiments.createDialog.create', 'Create');
    await waitAX(/Experiments \(1\)/);
    // The local-files source replaces the Text columns action for the same upload picker.
    await beginExperimentDataPicker(/^From files on this computer…$/, 'experiments.load.dataFiles');
    assert.equal(await evaluate('window.__e04FileInput.multiple'),true,
      'The local-files source must open a real multiple-file browser chooser for the selected experiment');
    await evaluate("window.__e04FileInput.dispatchEvent(new Event('cancel')); true"); await frame();
    await waitAX(/Experiments \(1\)/);
    }
    if (['all', 'data-size-bound'].includes(fileRequestCase)) {
      await createWithStructure('routing_oversize_data');
      await click(/^Experiment$/);
      await waitAX(/Experiments \(0\)/);
      await click(/^Create experiment$/, 'button', 'experiments.create');
      await closeWindowWith('experiments.createDialog.create', 'Create');
      await waitAX(/Experiments \(1\)/);
      const bound = 50_000_000;
      const bytes = bound + 1;
      const over = join(inputs, 'data-bound');
      await mkdir(over);
      const selected = join(over, 'over-limit.xye');
      await writeFile(selected, '21.5 17.25 0.75\n');
      await truncate(selected, bytes);
      await evaluate(`(() => {
        window.__ediBoundReads = 0;
        const slices = new WeakSet();
        const selectedFile = blob => slices.has(blob) ||
          (blob instanceof File && blob.name === 'over-limit.xye' && blob.size === ${bytes});
        const slice = Blob.prototype.slice;
        const read = FileReader.prototype.readAsArrayBuffer;
        const arrayBuffer = Blob.prototype.arrayBuffer;
        Blob.prototype.slice = function(...range) {
          const part = slice.apply(this, range);
          if (selectedFile(this)) slices.add(part);
          return part;
        };
        FileReader.prototype.readAsArrayBuffer = function(blob) {
          if (selectedFile(blob)) window.__ediBoundReads++;
          return read.call(this, blob);
        };
        Blob.prototype.arrayBuffer = function() {
          if (selectedFile(this)) window.__ediBoundReads++;
          return arrayBuffer.call(this);
        };
        return true;
      })()`);
      for (const {label, action, path, message} of [
        {label: /^From files on this computer…$/, action: 'experiments.load.dataFiles', path: selected, message: 'This file is'},
        {label: /^From a folder on this computer…$/, action: 'experiments.load.dataFolder', path: over,
         message: 'over-limit.xye in the chosen folder is'},
      ]) {
        const picker = await beginExperimentDataPicker(label, action);
        await send('Runtime.callFunctionOn', {...picker, functionDeclaration: `function() {
          this.addEventListener('change', () => {
            this.__ediBoundSelection = Array.from(this.files, ({name, size}) => ({name, size}));
          }, {capture: true, once: true});
        }`});
        await send('DOM.setFileInputFiles', {...picker, files: [path]});
        // Chrome can acknowledge folder selection before dispatching change. The refusal follows that event.
        const refusal = await waitControlGeometry(evaluate, frame, 'webFiles.error.message');
        const selection = await send('Runtime.callFunctionOn', {...picker, returnByValue: true,
          functionDeclaration: 'function() { return this.__ediBoundSelection; }'});
        assert.deepEqual(selection.result.value, [{name: 'over-limit.xye', size: bytes}],
          `${action} must deliver the oversized file to the app's browser input`);
        // One sentence for every file the app cannot open, and the reason under Details (ADR-0017).
        assert.equal(refusal.text, 'EasyDiffraction could not read it.',
          `${action} must say in one sentence that this selected file was not read`);
        await pressInWindow('webFiles.error.details', 'Details');
        const details = await waitControlGeometry(evaluate, frame, 'webFiles.error.detailsText');
        assert.equal(details.text,
          `${message} 50 MB. The web app opens data files up to 50 MB; open it in the desktop app.`,
          `${action} must show the size limit and the desktop alternative when Details is opened`);
        assert.equal(await evaluate('window.__ediBoundReads'), 0,
          `${action} must check the selected size before the browser reads any bytes`);
        // The size-limit dialog closes on an outside press. Use the already-selected tab.
        await click(/^Experiment$/, 'tab', 'appBar.tab.experiment');
        await waitBrowser(`(() => {
          try {
            return window.ediControlGeometry('webFiles.error.message').visible !== true;
          } catch (error) {
            if (/no visible item is named|no item is named/.test(error.message)) return true;
            throw error;
          }
        })()`, 'The file-size dialog must close before the next picker can open');
        await waitAX(/Experiments \(1\)/);
      }
    }
    if (['all', 'web-import'].includes(fileRequestCase)) {
      await openFolder('routing_initial', {discardChanges: fileRequestCase === 'all'});
      const projectFixtures = join(sourceRoot, 'tests/fixtures/project_imports');
      const fullProf = join(sourceRoot, 'knowledge/verification/fullprof/pd-neut-cwl_pbso4_basic');
      const imports = [
        [/^Import cryspy…$/, 'cryspy', 'cryspy-pbso4', [join(projectFixtures, 'cryspy-pbso4.rcif')]],
        [/^Import GSAS-II…$/, 'gsas', 'metadata', [join(projectFixtures, 'metadata.gsas.json')]],
        [/^Import FullProf…$/, 'fullProf', 'pbso4', [join(fullProf, 'pbso4.dat'), join(fullProf, 'pbso4.pcr')]],
      ];
      for (const [label, key, name, files] of imports) {
        await projectPage();
        const picker = await beginPicker(label, 'project.load', `project.import.${key}`,
          {menuLabel: /^Load project$/});
        assert.equal(await evaluate('window.__e04FileInput.multiple'), files.length > 1,
          'The project importer must allow the project and any required companion files to be selected together');
        await send('DOM.setFileInputFiles', {...picker, files});
        await waitName(name);
        await waitForOpenedAnalysis();
        await click(/^Experiment$/, 'tab');
        await waitAX(/Experiments \(1\)/);
      }
    }
    await writeFile(join(output,`${mode}-file-requests.json`),JSON.stringify({case:fileRequestCase,completed:true},null,2));
  }
  } // The original fit/save/reopen/request workflow above is unchanged in its ordinary scope.
  if(statusActionLifetimeOnly) {
    assert.equal(errors.length,0,'The focused actual action-lifetime workflow has no browser exception');
    await writeFile(join(output,`${mode}-status-action-only.json`),JSON.stringify({mode,fitCase,completed:true,
      scope:'Actual empty/open/focus/close/reopen action lifetime only; no fit, Save, provider or scientific pass'},null,2));
    console.log(`${mode}: focused status-action lifetime/focus passed; original fit/save/science scope not run`);
  } else {
  assert.equal(errors.length, 0, 'both browser workflows must complete without runtime exceptions');
  await writeFile(join(output, `${mode}-browser.json`), JSON.stringify({ isolated, wasm, errors, transcript, fileRequestsOnly, fileRequestCase, exampleOnly }, null, 2));
  if (exampleOnly) console.log(`${mode}: example-only opening passed; fit/save/reopen checks not run`);
  else if (fileRequestsOnly) console.log(`${mode}: request-only ${fileRequestCase} passed; full browser checks not run`);
  else console.log(`${mode}: workflow and saved-fit roundtrip passed; file requests ${fileRequestCase}`);
  }
  }
  }
  }
  }
  }
} catch (error) {
  await writeFile(join(output, `${mode}-failure.json`), JSON.stringify({ message: error.message, network, errors, transcript }, null, 2));
  if(recordFailure)await recordFailure(error).catch(()=>{});
  throw error;
} finally {
  ws?.close(); child.kill(); server.closeAllConnections(); server.close();
  await new Promise(ok => { if (child.pid === undefined || child.exitCode !== null || child.signalCode !== null) ok(); else child.once('exit', ok); });
  await rm(join(output, 'saved-project'), { recursive: true, force: true });
  await rm(scratch, { recursive: true, force: true, maxRetries:5, retryDelay:100 });
}
