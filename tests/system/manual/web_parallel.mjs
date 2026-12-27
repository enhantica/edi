// Execute the shipped browser routes and measure the owner's workload on one runner.
import { spawnSync } from 'node:child_process';
import { readFile, mkdir, writeFile } from 'node:fs/promises';
import { resolve, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import assert from 'node:assert/strict';
const [site, outputArg, chrome, ...options] = process.argv.slice(2);
assert(site && outputArg && chrome, 'web performance acceptance requires the shipped site, persistent evidence directory and pinned browser');
const functionalOnly = options.includes('--ci-functional-only');
const oneWorkerOnly = options.includes('--ci-one-worker-only');
const timingOnly = options.includes('--ci-timing-only');
assert([functionalOnly, oneWorkerOnly, timingOnly].filter(Boolean).length <= 1,
  'The browser matrix accepts only one CI phase per run');
const reference = options.find(arg=>arg.startsWith('--written-reference='));
assert(timingOnly ? !reference : reference,
  'The full matrix requires independently raw-qualified ordinary native Save counterparts and the timing phase uses only the shipped project');
const phase = functionalOnly ? 'functional' : oneWorkerOnly ? 'one-worker' : timingOnly ? 'timing' : null;
if (phase) console.log(`wasm parallel: ci-${phase}-only`);
const output = resolve(outputArg);
await mkdir(output, {recursive:true});
const contract = JSON.parse(await readFile(new URL('../../fixtures/web_parallel/contract.json',import.meta.url)));
const driver = fileURLToPath(new URL('./e04_t11_browser.mjs',import.meta.url));
async function runCase(fitCase, name) {
  const mode = name === 'oneworker' ? 'multithread' : name;
  const workers = name === 'oneworker' ? '1' : 'auto';
  const dir = join(output, fitCase, name);
  // The standalone one-worker workflow also opens and calculates projects during file routing.
  // On CI's runner LBCO took 6.5 and 6.8 minutes a route. NCAF was nine tenths through after 8:
  // its fit, its saves and its opening take 12 to 15 seconds longer each, for it has more data.
  const timeout = !timingOnly && name === 'oneworker' ? 1_200_000 : fitCase === 'ncaf' ? 900_000 : 480_000;
  const args = ['--experimental-websocket', driver, resolve(site), mode, dir, chrome,
    `--fit-case=${fitCase}`, `--engine-workers=${workers}`, timingOnly ? '--ci-timing-only' : reference];
  const run = spawnSync(process.execPath, args, {stdio:'inherit',timeout});
  const label = `${fitCase}/${name}`;
  if (run.error?.code === 'ETIMEDOUT') throw new Error(`${label} exceeded its ${timeout} ms case deadline`, {cause:run.error});
  if (run.error) throw run.error;
  assert.equal(run.status,0,`${label} must complete through its shipped browser route (signal: ${run.signal ?? 'none'})`);
  const measurement = JSON.parse(await readFile(join(dir,`${mode}-${fitCase}-measurement.json`)));
  const route = contract.routes[mode];
  assert.equal(measurement.kit,route.kit,'observed wasm requests must select the shipped route kit');
  assert.equal(measurement.isolated,route.isolated,'the browser must observe the route isolation state');
  assert.equal(measurement.sharedArrayBuffer,route.shared_array_buffer,'the browser must observe SharedArrayBuffer availability for the route');
  if (!timingOnly) {
    assert.equal(measurement.nativeNumerics,true,'every route must compare fitted parameters and arrays to the independent native capture');
  }
  assert.equal(measurement.engineWorkers,workers,'The measured fit retains its real UI worker selection');
  return measurement;
}

const observations = {};
const fitCases = timingOnly ? ['ncaf'] : ['lbco', 'ncaf'];
const routes = timingOnly ? ['oneworker', 'multithread'] :
  functionalOnly ? ['multithread', 'shim'] : oneWorkerOnly ? ['oneworker'] : ['oneworker', 'multithread', 'shim'];
for (const fitCase of fitCases) {
  observations[fitCase] = {};
  for (const name of routes) {
    observations[fitCase][name] = await runCase(fitCase, name);
  }
}
if (!timingOnly && !oneWorkerOnly) {
  const webkitDriver=fileURLToPath(new URL('./web_parallel_routes.mjs',import.meta.url));
  const webkitArgs=[webkitDriver,resolve(site),join(output,'webkit-routes')];
  if(process.env.WEB_PARALLEL_PLAYWRIGHT)webkitArgs.push(process.env.WEB_PARALLEL_PLAYWRIGHT);
  const webkitRun=spawnSync(process.execPath,webkitArgs,{stdio:'inherit',timeout:600000});
  assert.equal(webkitRun.status,0,'The shipped WebKit routes must pass reload and second navigation with COEP require-corp');
}
if (functionalOnly || oneWorkerOnly) {
  await writeFile(join(output,`web-${phase}.json`),JSON.stringify({chrome,observations},null,2));
} else {
  const st = observations.ncaf.oneworker, mt = observations.ncaf.multithread;
  assert(st.coreCount >= contract.speed.minimum_core_count && mt.coreCount === st.coreCount,
    'the measured browser runner must expose at least four cores consistently across worker selections on one kit');
  assert.deepEqual(st.wasm,mt.wasm,'One-worker and parallel measurements execute the exact same served multithread module');
  assert.equal(st.iterations,mt.iterations,'The timed fits must perform the same number of NCAF iterations');
  const ratio = st.fitElapsedMs / mt.fitElapsedMs;
  const evidence = {chrome,coreCount:mt.coreCount,ratio,observations};
  await writeFile(join(output,'web-performance.json'),JSON.stringify(evidence,null,2));
  console.log(JSON.stringify({coreCount:mt.coreCount,ratio,oneWorkerMs:st.fitElapsedMs,multithreadMs:mt.fitElapsedMs}));
  assert(ratio >= contract.speed.minimum_ratio,'the parallel five-bank fit must be at least 1.4 times faster than one worker on the same kit on the same browser runner');
}
