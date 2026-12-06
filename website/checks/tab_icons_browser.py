# SPDX-License-Identifier: BSD-3-Clause
"""Check icon spacing in built documentation tabs and navigation."""

from __future__ import annotations

import argparse
import functools
import http.server
import json
import threading
from operator import itemgetter
from pathlib import Path

from network_browser import ROOT, Browser, QuietHandler, require

MEASURE = """
return [...document.querySelectorAll('.tabbed-labels .gui-fa, .tabbed-labels .twemoji')]
.filter(icon => icon.getBoundingClientRect().width > 0)
.map(icon => {
  const parent = icon.closest('.tabbed-labels > label > a, .tabbed-labels > label');
  const walker = document.createTreeWalker(parent, NodeFilter.SHOW_TEXT);
  let node;
  while ((node = walker.nextNode())) {
    if (!node.textContent.trim() || icon.contains(node) || \
node.parentElement.closest('.gui-sr-only')) continue;
    const range = document.createRange(); range.selectNodeContents(node);
    const text = range.getBoundingClientRect(), box = icon.getBoundingClientRect();
    return {label: parent.textContent.trim(), gap: text.left - box.right,
      display: getComputedStyle(parent).display, align: getComputedStyle(parent).alignItems};
  }
  return {error: 'No adjacent tab label'};
});
"""


SIDEBAR_MEASURE = """
return [...document.querySelectorAll('.md-nav--primary .md-nav__link')].flatMap(row => {
  const title = row.querySelector(':scope > .md-ellipsis');
  const box = row.getBoundingClientRect();
  if (!title || row.closest('.md-nav--secondary') || box.left < 0 ||
      !box.width || getComputedStyle(row).visibility === 'hidden') return [];

  const slot = row.querySelector(':scope > .ed-nav-leading-icon');
  return [{
    label: title.textContent.trim(),
    path: row.pathname ?? null,
    width: slot?.getBoundingClientRect().width ?? 0,
    indent: title.getBoundingClientRect().left - box.left,
    kind: slot?.querySelector('svg') ? 'svg' : slot?.firstElementChild ? 'font' : 'empty',
  }];
});
"""


def check_sidebar(browser: Browser, base: str, width: int, output: Path) -> None:
    for route, expected in (
        ('application/', {'/application/': 'empty', '/application/browser/': 'svg'}),
        (
            'application/experiment/background/',
            {'/application/experiment/': 'svg', '/application/experiment/background/': 'font'},
        ),
    ):
        browser.goto(base + route)
        if width < 600:
            browser.execute("document.querySelector('#__drawer').click();")
            browser.until(
                "document.querySelector('.md-nav--primary').getBoundingClientRect().left >= 0"
            )
        rows = browser.execute(SIDEBAR_MEASURE)
        for path, kind in expected.items():
            require(any(row['path'] == path and row['kind'] == kind for row in rows), (path, kind))
        for key in ('width', 'indent'):
            values = [row[key] for row in rows]
            require(
                min(values) > 0 and max(values) - min(values) < 0.1,
                (key, min(rows, key=itemgetter(key)), max(rows, key=itemgetter(key))),
            )
        slug = route.strip('/').replace('/', '-')
        browser.shot(output / f'nav-icons-{browser.kind}-{width}-{slug}.png')


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--browser', choices=['chromium', 'safari'], default='chromium')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    server = http.server.ThreadingHTTPServer(
        ('127.0.0.1', 0), functools.partial(QuietHandler, directory=str(ROOT / '_build'))
    )
    threading.Thread(target=server.serve_forever, daemon=True).start()
    browser = Browser(args.browser)
    base = f'http://127.0.0.1:{server.server_port}/'
    results = []
    try:
        browser.goto(base + 'application/analysis-workflow/')
        require(
            browser.execute("""
const next = document.querySelector('.md-footer__link--next');
return [next.querySelector('.md-ellipsis').textContent.trim(), next.getAttribute('aria-label')];
""")
            == ['Project', 'Next: Project'],
            'Workflow footer exposes an icon character as text',
        )
        for width in (1440, 390):
            browser.viewport(width, 1000)
            check_sidebar(browser, base, width, args.output)
            for route in ('analysis', 'workspace'):
                browser.goto(f'{base}application/{route}/')
                measured = browser.execute(MEASURE)
                require(measured, (width, route, 'No tab icons'))
                for item in measured:
                    require('error' not in item and 3 <= item['gap'] <= 8, (width, route, item))
                    require(item['display'] == 'flex' and item['align'] == 'center', item)
                results.append({'width': width, 'route': route, 'tabs': measured})
                if route == 'refine':
                    browser.execute(
                        "document.querySelector('.tabbed-labels').scrollIntoView({block:'center'});"
                    )
                    browser.shot(args.output / f'tab-spacing-{width}.png')
        require(not browser.errors, browser.errors)
        report = {'status': 'PASS', 'browser': browser.kind, 'checks': results}
        (args.output / f'tab-icons-{browser.kind}.json').write_text(
            json.dumps(report, indent=2) + '\n'
        )
        print(json.dumps({'status': 'PASS', 'browser': browser.kind, 'widths': [1440, 390]}))
    finally:
        browser.close()
        server.shutdown()


if __name__ == '__main__':
    main()
