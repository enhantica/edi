// SPDX-License-Identifier: BSD-3-Clause
// The start page's intro (app/web/intro.js), as the owner put it: the sentence appears smoothly in full, then the words
// besides "diffraction" and "easy" smoothly fade out, then those two move.
//
//   node tools/ci/web_intro_check.mjs chrome <chrome-headless-shell>
//   node tools/ci/web_intro_check.mjs firefox <firefox>
//   node tools/ci/web_intro_check.mjs webkit <Playwright's folder>          (wasm_playwright_dir in wasm-env.sh)
//   node tools/ci/web_intro_check.mjs safari <folder> [<an earlier intro.js>]
//     also plays the intro and takes pictures of the Mac's screen: what Safari draws is not always what it computes.
//
// The page is the real one, held before the app: build.json is never answered. Its animations are set to exact times and
// each word's computed opacity and place are read.
import assert from 'node:assert/strict';
import { execFileSync, spawn } from 'node:child_process';
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { createRequire } from 'node:module';
import { tmpdir } from 'node:os';
import { dirname, extname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const [mode, where, earlier] = process.argv.slice(2);
if (!['chrome', 'firefox', 'webkit', 'safari'].includes(mode) || !where) throw new Error('usage: see the top of web_intro_check.mjs');

// When a picture is taken, in ms after the page's start.
const PICTURES = [0, 1750, 4000, 6000, 7100, 7500];

const root = join(dirname(fileURLToPath(import.meta.url)), '../..');
const folders = ['app/web', 'app/qml/Components'];
const types = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.svg': 'image/svg+xml' };
let script = null;
const server = createServer((request, response) => {
  const name = new URL(request.url, 'http://page').pathname.slice(1) || 'index.html';
  if (name === 'build.json') return;
  for (const folder of folders) {
    try {
      const bytes = name === 'intro.js' && script !== null ? script : readFileSync(join(root, folder, name));
      // Isolated, so the page does not reload itself for it.
      response.writeHead(200, { 'Content-Type': types[extname(name)] ?? 'application/octet-stream', 'Cache-Control': 'no-store',
                                'Cross-Origin-Opener-Policy': 'same-origin', 'Cross-Origin-Embedder-Policy': 'require-corp' });
      response.end(bytes);
      return;
    } catch (e) {
      // in the other folder, or nowhere
    }
  }
  response.writeHead(404);
  response.end();
});
await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
const url = `http://127.0.0.1:${server.address().port}/?intro=1`;
const pause = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

// In the page: which properties have more than one animation, and every word at each time.
const READ = `(() => {
  const layer = document.querySelector(".intro");
  const animations = document.getAnimations().filter((animation) => layer.contains(animation.effect.target));
  const seen = new Map();
  for (const animation of animations) {
    const { target } = animation.effect;
    for (const property of new Set(animation.effect.getKeyframes().flatMap(Object.keys))) {
      if (["offset", "computedOffset", "easing", "composite"].includes(property)) continue;
      const key = (target.dataset.word ?? target.className ?? target.tagName) + " " + property;
      seen.set(key, (seen.get(key) ?? 0) + 1);
    }
  }
  const times = [];
  for (let time = 0; time <= 8200; time += time >= 6900 && time < 7300 ? 10 : 50) times.push(time);
  const words = [...layer.querySelectorAll("svg[data-word]")];
  for (const animation of animations) animation.pause();
  const rows = times.map((time) => {
    for (const animation of animations) animation.currentTime = time;
    return { time, words: Object.fromEntries(words.map((word) => {
      const style = getComputedStyle(word);
      const { e, f } = new DOMMatrix(style.transform);
      return [word.dataset.word, { opacity: Number(style.opacity), x: e, y: f }];
    })) };
  });
  return JSON.stringify({ properties: seen.size, twice: [...seen].filter(([, n]) => n > 1).map(([key]) => key), rows });
})()`;

function judge({ properties, twice, rows }) {
  const near = (got, wanted, what) => assert.ok(Math.abs(got - wanted) < 0.001, `${what}: ${got}, not ${wanted}`);
  assert.ok(properties >= 9, `the words' and the mark's animations were found: ${properties}`);
  // Which of two animations wins is nothing a word may depend on.
  assert.deepEqual(twice, [], 'one animation for each property of an element');
  for (const { time, words } of rows) {
    const { making, diffraction, middle, easyBold, easy } = words;
    const easyShown = easyBold.opacity + easy.opacity;
    const at = (word) => `${word} at ${time} ms`;
    // The sentence: nothing for 1 s, then all of it together and evenly until 2.5 s, held until 5 s.
    const sentence = Math.min(1, Math.max(0, (time - 1000) / 1500));
    near(diffraction.opacity, sentence, at('diffraction'));
    near(easyShown, sentence, at('easy'));
    // The other words go evenly and together from 5 s to 7 s.
    const others = time <= 5000 ? sentence : Math.max(0, (7000 - time) / 2000);
    near(making.opacity, others, at('Making'));
    near(middle.opacity, others, at('data analysis'));
    // "easy" is SemiBold until it moves and Regular in the logo.
    if (time <= 7000) near(easy.opacity, 0, at('the Regular easy'));
    if (time >= 7300) near(easy.opacity, 1, at('the Regular easy'));
    // Nothing moves before 7 s.
    for (const [word, { x, y }] of Object.entries(words)) {
      if (time <= 7000 || word === 'making' || word === 'middle') assert.ok(Math.abs(x) < 0.01 && Math.abs(y) < 0.01, `${at(word)} has moved by ${x}, ${y}`);
      else if (time >= 7100) assert.ok(Math.hypot(x, y) > 1, `${at(word)} has not moved`);
    }
    assert.ok(Math.abs(easy.x - easyBold.x) < 0.01 && Math.abs(easy.y - easyBold.y) < 0.01, at('the two forms of easy lie apart'));
  }
  for (const time of PICTURES) console.log(`${time} ms`, Object.entries(rows.find((row) => row.time === time).words).map(([word, { opacity }]) => `${word} ${opacity.toFixed(2)}`).join('  '));
  console.log(`ok - ${mode}: the sentence appears in full, the other words go, then the two move (${rows.length} times)`);
}
async function judged(ask) {
  for (let i = 0; i < 200 && !(await ask('!!document.querySelector(".intro-buttons")').catch(() => false)); ++i) await pause(50);
  assert.equal(await ask('navigator.webdriver'), true, 'a test tool drives the page');
  judge(JSON.parse(await ask(READ)));
}

// A browser spoken to over a WebSocket: Chrome's own protocol, and WebDriver BiDi for Firefox.
async function overSocket(args, said, path, talk) {
  const profile = mkdtempSync(join(process.env.EDI_INTRO_PROFILES || tmpdir(), 'edi-intro-check-'));
  const browser = spawn(where, [...args(profile), '--remote-debugging-port=0', 'about:blank'], { stdio: ['ignore', 'ignore', 'pipe'] });
  const closed = new Promise((resolve) => browser.on('exit', resolve));
  try {
    const address = await new Promise((resolve, reject) => {
      let seen = '';
      browser.stderr.on('data', (chunk) => {
        seen += chunk;
        const found = seen.match(said);
        if (found) resolve(found[1]);
      });
      browser.on('error', reject);
      browser.on('exit', (code) => reject(new Error(`the browser ended with ${code}: ${seen}`)));
    });
    const socket = new WebSocket(address + path);
    await new Promise((resolve, reject) => { socket.addEventListener('open', resolve); socket.addEventListener('error', () => reject(new Error('no connection'))); });
    const replies = new Map();
    socket.addEventListener('message', (event) => {
      const { id, result, error, message } = JSON.parse(event.data);
      const reply = replies.get(id);
      replies.delete(id);
      if (reply) error ? reply.reject(new Error(`${JSON.stringify(error)} ${message ?? ''}`)) : reply.resolve(result);
    });
    let count = 0;
    await talk((method, params = {}, sessionId) => new Promise((resolve, reject) => {
      replies.set(++count, { resolve, reject });
      socket.send(JSON.stringify({ id: count, method, params, sessionId }));
    }));
    socket.close();
  } finally {
    browser.kill();
    await closed;
    rmSync(profile, { recursive: true, force: true, maxRetries: 5 });
  }
}
const inChrome = () => overSocket((profile) => [`--user-data-dir=${profile}`, '--no-first-run', '--enable-automation'], /DevTools listening on (ws:\/\/\S+)/, '', async (send) => {
  const { targetId } = await send('Target.createTarget', { url });
  const { sessionId } = await send('Target.attachToTarget', { targetId, flatten: true });
  await judged(async (expression) => {
    const { result, exceptionDetails } = await send('Runtime.evaluate', { expression, returnByValue: true }, sessionId);
    if (exceptionDetails) throw new Error(exceptionDetails.exception?.description ?? exceptionDetails.text);
    return result.value;
  });
});
const inFirefox = () => overSocket((profile) => ['--headless', '--no-remote', '--profile', profile], /WebDriver BiDi listening on (ws:\/\/\S+)/, '/session', async (send) => {
  await send('session.new', { capabilities: {} });
  const { context } = await send('browsingContext.create', { type: 'tab' });
  await send('browsingContext.navigate', { context, url, wait: 'none' });
  await judged(async (expression) => {
    const answer = await send('script.evaluate', { expression, target: { context }, awaitPromise: false });
    if (answer.type !== 'success') throw new Error(answer.exceptionDetails.text);
    return answer.result.value;
  });
});
async function inWebKit() {
  const { webkit } = createRequire(join(where, 'package.json'))('playwright-core');
  const browser = await webkit.launch();
  try {
    const page = await browser.newPage();
    await page.goto(url, { waitUntil: 'commit' });
    await judged((expression) => page.evaluate(expression));
  } finally {
    await browser.close();
  }
}

async function inSafari() {
  mkdirSync(where, { recursive: true });
  const port = 4445;
  const driver = spawn('safaridriver', ['-p', String(port)], { stdio: 'inherit' });
  const call = async (method, path, body) => {
    const response = await fetch(`http://127.0.0.1:${port}${path}`, { method, body: body && JSON.stringify(body) });
    const { value } = await response.json();
    if (!response.ok) throw new Error(`${path}: ${JSON.stringify(value)}`);
    return value;
  };
  let session = null;
  try {
    for (let i = 0; ; ++i) {
      try {
        session = (await call('POST', '/session', { capabilities: { alwaysMatch: { browserName: 'safari' } } })).sessionId;
        break;
      } catch (e) {
        if (i === 20) throw e;
        await pause(500);
      }
    }
    const ask = (code) => call('POST', `/session/${session}/execute/sync`, { script: code, args: [] });
    const clock = 'const a = document.querySelector(".intro-mark")?.getAnimations()[0]; return a ? Number(a.currentTime) : -1;';
    // A Mac that keeps Reduce Motion on shows no intro: the copies served here then do not ask for it. The page's own
    // file always does.
    await call('POST', `/session/${session}/url`, { url });
    const still = await ask('return matchMedia("(prefers-reduced-motion: reduce)").matches;');
    const REDUCED = '!matchMedia("(prefers-reduced-motion: reduce)").matches && ';
    const played = (text) => {
      if (!still) return text;
      if (!text.includes(REDUCED)) throw new Error('intro.js no longer asks for reduced motion as this check expects');
      return text.replace(REDUCED, '');
    };
    console.log(`Reduce Motion is ${still ? 'on: the copies played here do not ask for it' : 'off'}`);
    const current = readFileSync(join(root, 'app/web/intro.js'), 'utf8');
    const plays = [['now', current]];
    if (earlier) plays.unshift(['earlier', readFileSync(earlier, 'utf8').replace('!navigator.webdriver && ', '')]);
    const taken = [];
    for (const [name, text] of plays) {
      script = played(text);
      await call('POST', `/session/${session}/url`, { url: `${url}&play=${name}` });
      // Every condition intro.js asks before it plays, so that a still page names its reason.
      const asks = await ask('return { "not turned off": localStorage.getItem("edi.introAnimation") !== "off", "asked for with intro=1": new URLSearchParams(location.search).get("intro") === "1", "motion not reduced": !matchMedia("(prefers-reduced-motion: reduce)").matches, "words loaded": window.ediIntroWords !== undefined, "page visible": document.visibilityState === "visible" };');
      console.log(`${name}: ${JSON.stringify(asks)}`);
      const missing = Object.keys(asks).filter((key) => !asks[key] && !(key === 'motion not reduced' && still));
      if (missing.length > 0) throw new Error(`${name}: the intro cannot play: ${missing.join(', ')} is false`);
      // The words are drawn some time after the page has loaded.
      for (let i = 0; i < 100 && (await ask(clock)) < 0; i++) await pause(50);
      if ((await ask(clock)) < 0) throw new Error(`${name}: every condition holds, but the intro did not start in 5 s`);
      for (const time of PICTURES) {
        let before = await ask(clock);
        while (before >= 0 && before < time) {
          await pause(Math.max(5, Math.min(100, time - before - 20)));
          before = await ask(clock);
        }
        // The screen itself, then what the page says of the same moment.
        const picture = `${name}-${String(time).padStart(4, '0')}.png`;
        execFileSync('screencapture', ['-x', join(where, picture)]);
        const after = await ask(clock);
        const computed = await ask('return Object.fromEntries([...document.querySelectorAll(".intro svg")].slice(0, 5).map((word, i) => [["making", "diffraction", "middle", "easyBold", "easy"][i], Number(getComputedStyle(word).opacity)]));');
        taken.push({ picture, wanted: time, before, after, computed });
        console.log(JSON.stringify(taken.at(-1)));
      }
    }
    writeFileSync(join(where, 'times.json'), JSON.stringify(taken, null, 2));
    assert.ok(taken.every(({ before }) => before >= 0), 'the intro played');
    script = played(current);
    await call('POST', `/session/${session}/url`, { url });
    await judged((expression) => ask(`return ${expression};`));
  } finally {
    if (session !== null) await call('DELETE', `/session/${session}`).catch(() => {});
    driver.kill();
  }
}

try {
  await { chrome: inChrome, firefox: inFirefox, webkit: inWebKit, safari: inSafari }[mode]();
} finally {
  server.closeAllConnections();
  server.close();
}
