// SPDX-License-Identifier: BSD-3-Clause
// Record the delivered chart's axes at the Plotly boundary.
const fs = require('node:fs');
const vm = require('node:vm');

function element() {
  const handlers = {};
  return {
    children: [], dataset: {}, style: {}, handlers,
    appendChild(child) { this.children.push(child); return child; },
    setAttribute() {},
    addEventListener(event, callback) { handlers[event] = callback; },
  };
}

const comparison = JSON.parse(fs.readFileSync(process.argv[3], 'utf8'));
const figure = Object.assign(element(), {
  clientWidth: 700, clientHeight: 470,
  querySelector: () => ({ getBBox: () => ({ width: 140, height: 44 }) }),
  querySelectorAll: () => [],
  on(event, callback) { (listeners[event] ??= []).push(callback); },
});
figure.dataset = { index: '0', comparison: JSON.stringify(comparison) };
const listeners = {};
const callbacks = {};
const resize = [];
const emit = (event, update) => listeners[event]?.forEach(callback => callback(update));
const model = { experiments: [{ pattern: { x: { title: '2θ (°)' } } }] };
let drawn = [];
const plotly = {
  newPlot(_figure, traces, layout) {
    drawn = traces.map(trace => trace.y.filter(Number.isFinite).length);
    figure._fullLayout = structuredClone(layout);
    figure._fullLayout._size = { h: figure.clientHeight - 64, w: 668, r: 16 };
    figure._fullLayout.yaxis.range ??= [0, 100];
    figure._fullLayout.xaxis.range ??= [comparison.x[0], comparison.x.at(-1)];
    return Promise.resolve(figure);
  },
  relayout(_figure, update) {
    let changed = false;
    for (const [path, value] of Object.entries(update)) {
      const keys = path.replace(/\[(\d+)\]/g, '.$1').split('.');
      const key = keys.pop();
      const object = keys.reduce((part, name) => part[name], figure._fullLayout);
      if (JSON.stringify(object[key]) !== JSON.stringify(value)) {
        object[key] = value;
        changed = true;
      }
    }
    if (changed) {
      emit('plotly_relayout', update);
      emit('plotly_afterplot');
    }
    return Promise.resolve(figure);
  },
};
const sandbox = {
  document: {
    documentElement: {},
    createElement: element,
    getElementById: () => ({ textContent: JSON.stringify(model) }),
    querySelectorAll: selector => selector === '.comparison-figure' ? [figure] : [],
  },
  getComputedStyle: () => ({ fontSize: '16px', getPropertyValue: () => '' }),
  ResizeObserver: class {
    constructor(callback) { resize.push(callback); }
    observe() {}
  },
  window: { Plotly: plotly, addEventListener(event, callback) { callbacks[event] = callback; } },
  console,
};
const program = fs.readFileSync(process.argv[2], 'utf8');
vm.runInNewContext(program, sandbox, { timeout: 1000 });

const record = () => {
  const { yaxis, yaxis3, xaxis, legend, _size } = figure._fullLayout;
  return structuredClone({ main: yaxis, difference: yaxis3, x: xaxis.range, legend, height: _size.h });
};
const flush = () => new Promise(resolve => setImmediate(resolve));

(async () => {
  await flush();
  const first = record();
  if (comparison.initialOnly) {
    process.stdout.write(JSON.stringify({ first, drawn }));
    return;
  }
  figure.clientWidth = 490;
  figure.clientHeight = 660;
  figure._fullLayout._size = { h: 596, w: 458, r: 16 };
  for (const callback of resize) callback([{ target: figure }]);
  callbacks.resize?.();
  emit('plotly_autosize', {});
  emit('plotly_relayout', { autosize: true });
  emit('plotly_afterplot');
  await flush();
  const resized = record();
  const zoom = { 'yaxis.range[0]': 15, 'yaxis.range[1]': 45 };
  if (comparison.zoom) {
    [zoom['xaxis.range[0]'], zoom['xaxis.range[1]']] = comparison.zoom;
  }
  await plotly.relayout(figure, zoom);
  await flush();
  const zoomed = record();
  figure.children.flatMap(child => child.children).find(button => button.title === 'Reset axes')
    .handlers.click();
  await flush();
  const reset = record();
  process.stdout.write(JSON.stringify({ first, resized, zoomed, reset }));
})().catch(error => {
  console.error(error);
  process.exitCode = 1;
});
