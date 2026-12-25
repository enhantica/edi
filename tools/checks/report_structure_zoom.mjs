// SPDX-License-Identifier: BSD-3-Clause
// The mouse wheel zooms the report's structure view alike at every browser page zoom. A page zoomed out on a screen
// without scaling has a device pixel ratio below 1. report.js draws a small cell here with the three.js files the
// report carries, on a minimal page without a GPU, and each turn of the wheel is read from the camera it renders with.
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

const root = new URL('../../', import.meta.url);
const read = name => readFileSync(new URL(name, root), 'utf8');
const failures = [];
const expect = (ok, what) => { if (!ok) failures.push(what); };

// The files a report embeds and the web addresses it loads otherwise are the same release.
const source = read('core/src/report_html.cpp');
const addresses = read('core/include/edi/report_html.hpp');
const [, coreFile, release] = source.match(/"(report\/vendor\/three-([\d.]+)\.module\.min\.js)"/);
const [, controlsFile, controlsRelease] = source.match(/"(report\/vendor\/three-([\d.]+)-OrbitControls\.js)"/);
const online = [...addresses.matchAll(/npm\/three@([\d.]+)\//g)].map(([, version]) => version);
expect(online.length === 2 && [controlsRelease, ...online].every(version => version === release),
  `three.js is ${release} and ${controlsRelease} in the bundled files, ${online.join(' and ')} on the web`);

// The modules as data URLs, the controls' import of 'three' resolved as the report's import map does.
const moduleUrl = text => `data:text/javascript;base64,${Buffer.from(text).toString('base64')}`;
const coreUrl = moduleUrl(read(`data/${coreFile}`));
const THREE = await import(coreUrl);
const controlsText = read(`data/${controlsFile}`).replace("from 'three'", `from '${coreUrl}'`);
const { OrbitControls } = await import(moduleUrl(controlsText));

const WIDTH = 800;
const HEIGHT = 600;
const element = () => ({ children: [], dataset: {}, style: {}, classList: { add() {} }, listeners: {},
  clientWidth: WIDTH, clientHeight: HEIGHT,
  append(...items) { this.children.push(...items); }, appendChild(child) { this.children.push(child); },
  replaceChildren() { this.children = []; }, setAttribute() {}, getRootNode: () => page,
  addEventListener(type, handler) { this.listeners[type] = handler; } });
const page = { ...element(), getElementById: () => ({ textContent: '{}' }), querySelectorAll: () => [],
  createElement: element };

// The structure drawn at one device pixel ratio: `turn` sends the canvas a wheel event, `press` clicks a button, and
// `seen` tells how large the camera shows the cell and where a point off its centre lands (-1 to 1 across the view).
async function draw(ratio) {
  const window = { devicePixelRatio: ratio };
  globalThis.window = window;
  globalThis.document = page;
  let canvas;
  let camera;
  class Renderer {
    constructor() { this.domElement = canvas = element(); }
    setPixelRatio() {}
    setClearColor() {}
    setSize() {}
    getSize(size) { return size.set(WIDTH, HEIGHT); }
    render(scene, shown) { scene.updateMatrixWorld(); camera = shown; }
  }
  const context = vm.createContext({ document: page, window, console, THREE: { ...THREE, WebGLRenderer: Renderer },
    OrbitControls, ResizeObserver: class { observe() {} },
    getComputedStyle: () => ({ fontSize: '16px', getPropertyValue: () => '' }) });
  vm.runInContext(read('data/report/report.js'), context);
  const view = { direction: [0, 0, 1], up: [0, 1, 0], magnification: 1 };
  const subset = { spheres: [], shared: { positions: [], normals: [], colours: [], indices: [] }, bonds: [],
    moments: [], legend: [], labels: [] };
  const style = { light: '#ffffff', value: 1 };
  const styles = new Proxy({}, { get: () => style });
  const figure = element();
  await context.drawStructure(figure, { id: 'cell', labels: [], view, along: [view, view, view],
    scene: { frame: { target: [0, 0, 0], half_width: 2, pad: 1 } }, drawing: { fitted_half_height: 2, triad: [] },
    browser: { styles, schemes: [{ token: 'element', name: 'Element' }], variants: { element: { all: subset } },
      cell: [], controls: {} } });
  const toolbar = figure.children.find(child => child.className === 'viewer-toolbar');
  return {
    turn: deltaY => canvas.listeners.wheel({ deltaY, deltaMode: 0, clientX: 0, clientY: 0, preventDefault() {} }),
    press: title => toolbar.children.find(child => child.title === title).listeners.click(),
    seen: () => {
      const size = camera.isPerspectiveCamera ? 1 / camera.position.length() : camera.zoom;
      return { size, x: new THREE.Vector3(1, 0, 0).project(camera).x };
    },
  };
}

// One notch is 100 pixels, and three.js scales the view by 0.95 for it: 1 / 0.95 times larger when turned forward, 0.95
// times when turned back. A touchpad's step of 3 pixels scales it by 0.95 to the power 0.03.
const near = (value, expected) => Math.abs(value - expected) < 1e-9;
for (const ratio of [0.5, 0.67, 0.9, 1, 1.25, 2]) {
  for (const projection of ['parallel', 'perspective']) {
    for (const [deltaY, factor] of [[-100, 1 / 0.95], [100, 0.95], [-3, 0.95 ** -0.03]]) {
      const view = await draw(ratio);
      if (projection === 'perspective') view.press('Parallel (orthographic) view');
      const start = view.seen();
      const where = `pixel ratio ${ratio}, ${projection} view, wheel ${deltaY}`;
      view.turn(deltaY);
      const turned = view.seen();
      expect(near(turned.size / start.size, factor), `${where}: scaled by ${turned.size / start.size}, not ${factor}`);
      expect(Number.isFinite(turned.x) && Math.abs(turned.x) < 1,
        `${where}: the structure left the view (x = ${turned.x})`);
      view.turn(-deltaY);
      expect(near(view.seen().size / start.size, 1), `${where}: turning back does not restore the view`);
    }
  }
}
for (const failure of failures) console.error(`report-structure-zoom: ${failure}`);
if (failures.length) process.exit(1);
console.log('report-structure-zoom: the wheel zooms the structure alike at every pixel ratio');
