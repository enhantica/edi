# SPDX-License-Identifier: BSD-3-Clause
"""Check the shipped WebAssembly startup code without configuring or building the app."""

import subprocess
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parents[2]
WEB = ROOT / 'app/web'
SHARED = ROOT / 'app/qml/Components'
INDEX = WEB / 'index.html'
STARTUP_SMOKE = Path(__file__).with_name('wasm_startup_smoke.mjs')


class Scripts(HTMLParser):
    """Collect JavaScript sources and inline blocks from the browser entry point."""

    def __init__(self) -> None:
        super().__init__()
        self.external: list[tuple[str, bool]] = []
        self.inline: list[tuple[int, bool, str]] = []
        self.current: tuple[int, bool, list[str]] | None = None

    def handle_starttag(self, tag: str, attrs: list[tuple[str, str | None]]) -> None:
        values = dict(attrs)
        kind = values.get('type') or 'text/javascript'
        if tag != 'script' or kind not in {'text/javascript', 'application/javascript', 'module'}:
            return
        if src := values.get('src'):
            self.external.append((src, kind == 'module'))
        else:
            self.current = (self.getpos()[0], kind == 'module', [])

    def handle_data(self, data: str) -> None:
        if self.current is not None:
            self.current[2].append(data)

    def handle_endtag(self, tag: str) -> None:
        if tag == 'script' and self.current is not None:
            line, module, body = self.current
            self.inline.append((line, module, ''.join(body)))
            self.current = None


def check(label: str, body: str, *, module: bool = False) -> int:
    """Parse one script and report its source without executing it."""
    kind = 'module' if module else 'commonjs'
    result = subprocess.run(
        ['node', '--check', f'--input-type={kind}'],
        input=body,
        text=True,
        capture_output=True,
        check=False,
        timeout=15,
    )
    if result.returncode:
        print(f'{label}: {result.stderr.strip()}')
    return int(result.returncode != 0)


def main() -> int:
    scripts = Scripts()
    scripts.feed(INDEX.read_text(encoding='utf-8'))
    scripts.close()
    files = dict.fromkeys(WEB.glob('*.js'), False)
    failed = int(scripts.current is not None or not scripts.external or not scripts.inline)
    if failed:
        print('app/web/index.html: expected closed inline and external startup scripts')
    for src, module in scripts.external:
        url = urlsplit(src)
        path = Path(url.path)
        if url.scheme or url.netloc or path.is_absolute() or '..' in path.parts:
            print(f'app/web/index.html: expected a packaged startup script, got {src!r}')
            failed = 1
            continue
        found = next((base / path for base in (WEB, SHARED) if (base / path).is_file()), None)
        if found is None:
            print(f'app/web/index.html: startup script {src!r} has no source')
            failed = 1
        else:
            files[found] = module
    for path, module in sorted(files.items()):
        label = str(path.relative_to(ROOT))
        failed |= check(label, path.read_text(encoding='utf-8'), module=module)
    for line, module, body in scripts.inline:
        failed |= check(f'app/web/index.html:{line}', body, module=module)
    if failed:
        return failed
    print(
        f'Browser syntax passed: {len(files)} files and {len(scripts.inline)} inline blocks',
        flush=True,
    )
    # The final inline script is the entry point that starts the app.
    _, _, loader = scripts.inline[-1]
    result = subprocess.run(
        ['node', str(STARTUP_SMOKE)], input=loader, text=True, check=False, timeout=15
    )
    return result.returncode


if __name__ == '__main__':
    raise SystemExit(main())
