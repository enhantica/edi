"""Observe actual saved HTML plot data and layout in an installed browser."""

import argparse
import contextlib
import json
import os
import queue
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from html.parser import HTMLParser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

OBSERVER = r"""<script>
const errors = [];
const contextMessages = [];
const structureDraws = new WeakMap();
const structureClears = new WeakMap();
if (REQUIRE_STRUCTURE) {
  for (const constructor of [window.WebGLRenderingContext, window.WebGL2RenderingContext]) {
    if (!constructor) continue;
    for (const name of ['clearColor', 'drawArrays', 'drawElements',
                        'drawArraysInstanced', 'drawElementsInstanced']) {
      const original = constructor.prototype[name];
      if (typeof original !== 'function') continue;
      constructor.prototype[name] = function(...args) {
        const result = Reflect.apply(original, this, args);
        if (name === 'clearColor') {
          const colours = structureClears.get(this.canvas) || [];
          colours.push(args.slice()); structureClears.set(this.canvas, colours);
        } else structureDraws.set(this.canvas, (structureDraws.get(this.canvas) || 0) + 1);
        return result;
      };
    }
  }
}
const structureFacts = () => [...document.querySelectorAll('.structure-figure')].map(figure => ({
  legend: [...figure.querySelectorAll('.structure-legend > div')].map(row => {
    const mark = row.querySelector('.atom-mark');
    return {text: row.textContent.trim(), color: mark ? getComputedStyle(mark).color : '',
      icon: !!mark?.querySelector('svg')};
  }),
  canvases: [...figure.querySelectorAll('canvas')].map(canvas => ({
    width: canvas.width, height: canvas.height, draws: structureDraws.get(canvas) || 0,
    clearColours: structureClears.get(canvas) || []}))}));
window.addEventListener('error', e => errors.push(String(e.message)));
window.addEventListener('unhandledrejection', e => errors.push(String(e.reason)));
if (COLLECT_CONTEXT_MESSAGES) document.addEventListener('webglcontextcreationerror',
  e => contextMessages.push(e.statusMessage), true);
const observeLoaded = () => {
  const deadline = performance.now() + RENDER_TIMEOUT;
  const report = async ready => {
    const plots = [...document.querySelectorAll('.js-plotly-plot')]
      .filter(plot => plot.closest('.evolution-figure'));
    const result = {selectors: document.querySelectorAll('.evolution-figure select').length,
      viewport: innerWidth, errors, ready, structures: structureFacts(),
      structureInstrumentation: REQUIRE_STRUCTURE,
      patterns: [...document.querySelectorAll('.js-plotly-plot')]
        .filter(plot => plot.closest('.pattern-figure')).map(plot => ({
        traces: (plot.data || []).map(trace => ({
          name: trace.name, line: trace.line, marker: trace.marker,
          mode: trace.mode, x: Array.from(trace.x ?? []), y: Array.from(trace.y ?? []),
          error_x: trace.error_x, error_y: trace.error_y})),
        svgCount: plot.querySelectorAll('svg,canvas').length,
        xTitle: plot.layout?.xaxis?.title?.text, yTitle: plot.layout?.yaxis?.title?.text,
        background: plot._fullLayout?.plot_bgcolor ?? plot.layout?.plot_bgcolor})),
      tables: [...document.querySelectorAll('table')].map(table => ({
        columns: [...table.querySelectorAll('thead th')].map(cell => cell.textContent.trim()),
        rows: [...table.querySelectorAll('tbody tr')].map(row =>
          [...row.querySelectorAll('td')].map(cell => cell.textContent.trim()))})),
      figures: [...document.querySelectorAll('.evolution-figure')].map(f => ({
        className: f.className, text: f.textContent,
        children: [...f.children].map(c => c.className)})), plots: plots.map(plot => {
        const b = plot.getBoundingClientRect();
        return {box: [b.x, b.y, b.width, b.height], traces: plot.data,
          svgCount: plot.querySelectorAll("svg,canvas").length,
          title: plot.layout?.title?.text,
          xTitle: plot.layout?.xaxis?.title?.text, yTitle: plot.layout?.yaxis?.title?.text};
      })};
    if (COLLECT_CONTEXT_MESSAGES) result.contextMessages = contextMessages;
    if (HAS_EXTRA_OBSERVER) {
      try { result.extra = await EXTRA_OBSERVER; }
      catch (error) { errors.push(String(error)); }
    }
    fetch('/proof?case=CASE', {method: 'POST', body: JSON.stringify(result)});
  };
  const inspect = () => {
    const plots = [...document.querySelectorAll('.js-plotly-plot')];
    const figures = [...document.querySelectorAll('.pattern-figure,.evolution-figure')];
    const ready = figures.every(figure => figure.matches('.js-plotly-plot')
      || figure.querySelector('.js-plotly-plot') !== null)
      && plots.every(plot => Array.isArray(plot.data)
        && plot.querySelector('svg,canvas') !== null);
    const structuresReady = !REQUIRE_STRUCTURE || structureFacts().every(figure =>
      figure.canvases.length > 0 && figure.canvases.some(canvas => canvas.draws > 0));
    if ((ready && structuresReady) || performance.now() >= deadline)
      report(ready && structuresReady);
    else setTimeout(inspect, 25);
  };
  inspect();
};
if (document.readyState === 'complete') observeLoaded();
else window.addEventListener('load', observeLoaded, {once: true});
</script>"""


def receive_pages(received, process, deadline, viewports=('wide', 'narrow')):
    results = {}
    while set(results) != set(viewports):
        try:
            name, facts = received.get(timeout=max(0.01, deadline - time.monotonic()))
        except queue.Empty as error:
            missing = sorted(set(viewports) - results.keys())
            message = f'Browser pages did not report: {missing}; exit={process.poll()}'
            raise RuntimeError(message) from error
        if name not in viewports or name in results:
            raise RuntimeError('Browser proof must identify each viewport exactly once')
        results[name] = facts
    return results


class _ObserverHead(HTMLParser):
    def __init__(self, html):
        super().__init__()
        self.head_offset = None
        self.lines = html.splitlines(keepends=True)
        self.feed(html)

    def handle_starttag(self, tag, _attrs):
        if tag != 'head':
            return
        if self.head_offset is not None:
            raise ValueError('Structure observation requires one actual HTML head')
        line, column = self.getpos()
        self.head_offset = (
            sum(map(len, self.lines[: line - 1])) + column + len(self.get_starttag_text())
        )


def _observed_html(
    html, name, timeout_ms, require_structure, extra_observer=None, *, context_messages=False
):
    script = (
        OBSERVER
        .replace('CASE', name)
        .replace('RENDER_TIMEOUT', str(timeout_ms))
        .replace('REQUIRE_STRUCTURE', 'true' if require_structure else 'false')
        .replace('COLLECT_CONTEXT_MESSAGES', 'true' if context_messages else 'false')
        .replace('HAS_EXTRA_OBSERVER', 'true' if extra_observer is not None else 'false')
        .replace('EXTRA_OBSERVER', extra_observer if extra_observer is not None else 'null')
    )
    if not require_structure:
        return html + script
    head = _ObserverHead(html)
    if head.head_offset is None:
        raise ValueError('Native structure observation requires an actual HTML head')
    return html[: head.head_offset] + script + html[head.head_offset :]


def _browser_launch(browser, profile, url, require_structure_rendering):
    # Chromium draws WebGL in software, so a structure needs neither a graphics card nor a display.
    drawing = (
        ['--no-sandbox', '--use-angle=swiftshader', '--enable-unsafe-swiftshader']
        if require_structure_rendering
        else ['--disable-gpu']
    )
    args = (
        [browser, '--headless', '--no-remote', '--profile', str(profile), url]
        if 'firefox' in Path(browser).name
        else [
            browser,
            '--headless',
            *drawing,
            '--no-first-run',
            f'--user-data-dir={profile}',
            url,
        ]
    )
    environment = {**os.environ, 'MOZ_HEADLESS': '1'}
    # The native runner's report-writer fault shim must stay in that runner. Firefox's
    # sandbox also forks processes; loading the writer interposer there can crash them.
    fault_directory = environment.get('EDI_REPORT_ACCEPTANCE_PRELOADED')
    if fault_directory:
        for key in ('LD_PRELOAD', 'DYLD_INSERT_LIBRARIES'):
            libraries = [
                item
                for item in environment.get(key, '').split(':')
                if item and Path(item).parent != Path(fault_directory)
            ]
            if libraries:
                environment[key] = ':'.join(libraries)
            else:
                environment.pop(key, None)
    return args, environment


def _stop_browser(process):
    process.send_signal(signal.SIGTERM)
    try:
        process.wait(timeout=3)
    except subprocess.TimeoutExpired:
        process.send_signal(signal.SIGKILL)
        process.wait(timeout=3)
    if os.name == 'posix':
        # The browser's helpers can outlive it and still write into its profile.
        with contextlib.suppress(ProcessLookupError, PermissionError):
            os.killpg(process.pid, signal.SIGKILL)


def chromium():
    candidates = [
        os.environ.get('BROWSER_EXECUTABLE'),
        shutil.which('chromium'),
        shutil.which('chromium-browser'),
        shutil.which('google-chrome'),
    ]
    candidates += [
        str(path)
        for path in sorted(
            (Path.home() / '.cache/ms-playwright').glob(
                'chromium_headless_shell-*/chrome-headless-shell-*/chrome-headless-shell'
            )
        )
    ]
    candidates += [
        str(path)
        for path in sorted(
            (Path.home() / '.cache/ms-playwright').glob('chromium-*/chrome-linux*/chrome')
        )
    ]
    selected = next((str(path) for path in candidates if path and Path(path).is_file()), None)
    assert selected is not None, 'Gate 9 prerequisite: install Chromium or set BROWSER_EXECUTABLE'
    return selected


def _browser(require_structure_rendering):
    if require_structure_rendering and sys.platform.startswith('linux'):
        return chromium()
    candidates = [shutil.which(name) for name in ('firefox', 'chromium', 'google-chrome')]
    candidates += [
        '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
        '/Applications/Firefox.app/Contents/MacOS/firefox',
    ]
    return next(
        (candidate for candidate in candidates if candidate and Path(candidate).is_file()), None
    )


def observe(
    html,
    *,
    render_timeout_ms=5000,
    require_structure_rendering=False,
    extra_observer=None,
    viewports=('wide', 'narrow'),
    diagnostics=None,
):
    if type(render_timeout_ms) is not int or not 0 < render_timeout_ms <= 5000:
        raise ValueError('The browser drawing deadline must be an integer from 1 to 5000 ms')
    if type(require_structure_rendering) is not bool:
        raise ValueError('Structure readiness must be an explicit boolean')
    if extra_observer is not None and (
        not isinstance(extra_observer, str) or not extra_observer.strip()
    ):
        raise ValueError('Additional browser observation must be a nonempty JavaScript expression')
    if (
        not isinstance(viewports, tuple)
        or not viewports
        or len(set(viewports)) != len(viewports)
        or not set(viewports) <= {'wide', 'narrow'}
    ):
        raise ValueError('Browser viewports must name a nonempty distinct tuple of wide or narrow')
    browser = _browser(require_structure_rendering)
    if not browser:
        raise RuntimeError('The actual HTML layout observer requires Firefox or Chromium')
    documents = {
        '/' + name: (
            _observed_html(
                html,
                name,
                render_timeout_ms,
                require_structure_rendering,
                extra_observer,
                context_messages=require_structure_rendering and diagnostics is not None,
            )
        ).encode()
        for name in viewports
    }
    documents['/'] = (
        '<!doctype html>'
        + ''.join(
            f'<iframe width="{1200 if name == "wide" else 220}" '
            f'height="2400" src="/{name}"></iframe>'
            for name in viewports
        )
    ).encode()
    received = queue.Queue()

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path not in documents:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header('Content-Type', 'text/html; charset=utf-8')
            self.end_headers()
            self.wfile.write(documents[self.path])

        def do_POST(self):
            size = int(self.headers.get('Content-Length', '0'))
            if not 0 < size < 1000000:
                self.send_error(400)
                return
            received.put((self.path.split('case=', 1)[-1], json.loads(self.rfile.read(size))))
            self.send_response(204)
            self.end_headers()

        def log_message(self, *_args):
            pass

    server = ThreadingHTTPServer(('127.0.0.1', 0), Handler)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        # A helper that is still ending can write one more file while the folder is removed. The
        # pages are read by then, so that is no failure of theirs.
        with tempfile.TemporaryDirectory(
            prefix='edi-evolution-browser-', ignore_cleanup_errors=True
        ) as directory:
            profile = Path(directory) / 'profile'
            profile.mkdir()
            url = f'http://127.0.0.1:{server.server_port}/'
            args, environment = _browser_launch(browser, profile, url, require_structure_rendering)
            with (Path(directory) / 'browser.log').open('w+b') as log:
                try:
                    process = subprocess.Popen(
                        args,
                        stdout=log,
                        stderr=log,
                        env=environment,
                        start_new_session=os.name == 'posix',
                    )
                    try:
                        # Allow browser startup and both frames to load on slower CI runners.
                        # Each page still has its own drawing deadline.
                        return receive_pages(received, process, time.monotonic() + 60, viewports)
                    finally:
                        _stop_browser(process)
                finally:
                    if diagnostics is not None:
                        log.seek(0, os.SEEK_END)
                        log.seek(max(0, log.tell() - 8192))
                        diagnostics['browser_log'] = log.read().decode('utf-8', errors='replace')
    finally:
        server.shutdown()
        server.server_close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('html', type=Path)
    parser.add_argument('--structure', action='store_true')
    args = parser.parse_args()
    diagnostics = {}
    try:
        result = observe(
            args.html.read_text(encoding='utf-8'),
            require_structure_rendering=args.structure,
            diagnostics=diagnostics,
        )
    except (OSError, RuntimeError, ValueError, queue.Empty, subprocess.TimeoutExpired) as error:
        result = {'error': type(error).__name__ + ': ' + str(error)}
    print(json.dumps(result | diagnostics))
