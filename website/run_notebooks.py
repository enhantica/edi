# SPDX-License-Identifier: BSD-3-Clause
"""Run the tutorial notebooks and write their outputs into them, for the docs pages.

    python website/run_notebooks.py [CASE ...]        # pixi run notebooks-run
    python website/run_notebooks.py --lessons [ID ...]  # pixi run lessons-run
    python website/run_notebooks.py --verification [CASE ...]  # pixi run verification-run

Each tutorial source becomes its notebook (``prepare_notebooks``) and is run in a fresh folder,
cell by cell; a cell that fails fails the run, naming the notebook. With ``EDI_SOURCE_BUILD`` set
the install cell (tagged ``hide-in-docs``) is skipped, as this checkout's edi is used; the cell
stays in the written notebook. ``EDI_COLLECTION`` points the downloads at another collection.

``--lessons`` runs the learning path's lesson notebooks instead (edi ADR-0119), each written from
its record by ``tools/docs/lesson_pages.py`` into ``build/lessons`` and run there the same way.
``--verification`` runs the Physics > Verification pages of docs/user/verification, each written
into ``build/verification`` by ``render_verification.py`` and run beside the repository's
reference files.
"""

from __future__ import annotations

import argparse
import copy
import json
import os
import subprocess
import sys
import tempfile
import warnings
from functools import partial
from pathlib import Path
from typing import TYPE_CHECKING

import nbformat
from jupyter_client import AsyncKernelManager
from prepare_notebooks import notebook_from_source
from render_notebook_pages import coalesce_streams

# nbclient's import parses a date as Python 3.14 deprecates; the warning says nothing of the run.
with warnings.catch_warnings():
    warnings.simplefilter('ignore', DeprecationWarning)
    from nbclient import NotebookClient
    from nbclient.exceptions import CellExecutionError

if TYPE_CHECKING:
    from collections.abc import Callable

ROOT = Path(__file__).resolve().parents[1]
TUTORIALS = ROOT / 'docs/user/tutorials'
LESSONS = ROOT / 'build/lessons'
HIDDEN = 'hide-in-docs'
TIMEOUT = 900


def run(
    source: Path,
    seed: Callable[[Path], Path | None] | None = None,
    *,
    wheel: dict | None = None,
    keep_failed: bool = False,
) -> Path:
    """Run one tutorial and write its notebook, with the outputs, beside its source.

    A cell that fails raises. With ``keep_failed`` the notebook is written first, with the
    outputs up to the failure, so that its page can show where the run stopped.
    """
    failure = None
    document = notebook_from_source(source, wheel=wheel)
    for cell in document['cells']:
        cell['source'] = ''.join(cell['source'])
    notebook = nbformat.from_dict(document)
    skip = wheel is None and bool(os.environ.get('EDI_SOURCE_BUILD'))
    hidden = [
        index
        for index, cell in enumerate(notebook.cells)
        if skip and HIDDEN in cell.metadata.get('tags', [])
    ]
    runnable = copy.deepcopy(notebook)
    runnable.cells = [cell for index, cell in enumerate(runnable.cells) if index not in hidden]
    with tempfile.TemporaryDirectory(prefix=f'edi-tutorial-{source.stem}-') as folder:
        if seed is not None:
            seed(Path(folder))
        resources = {'metadata': {'path': folder}}
        manager = AsyncKernelManager(kernel_name='python3')
        manager.kernel_spec.argv[0] = sys.executable
        client = NotebookClient(runnable, km=manager, timeout=TIMEOUT, resources=resources)
        try:
            client.execute()
        except CellExecutionError as error:
            if not keep_failed:
                raise
            failure = error
    # Each print is its own stream output; joined, a fit's progress table is one block.
    for cell in runnable.cells:
        if cell.cell_type == 'code':
            cell.outputs = [nbformat.from_dict(o) for o in coalesce_streams(cell.outputs)]
    ran = iter(runnable.cells)
    notebook.cells = [
        cell if index in hidden else next(ran) for index, cell in enumerate(notebook.cells)
    ]
    if source.stem.startswith('lesson-'):
        sys.path.insert(0, str(ROOT / 'tools/docs'))
        import lesson_execution  # noqa: PLC0415 - case notebooks need no lesson declarations

        lesson_execution.check_notebook(source.stem.removeprefix('lesson-'), notebook)
        notebook.metadata['edi_execution'] = wheel or {'mode': 'source'}
    target = source.with_suffix('.ipynb')
    target.write_text(json.dumps(notebook, ensure_ascii=False, indent=1) + '\n', encoding='utf-8')
    if failure is not None:
        raise failure
    return target


def lesson_sources(ids: list[str]) -> list[tuple[Path, Callable[[Path], Path | None]]]:
    """The lesson notebooks, written afresh from their records; the named ones, else every one."""
    sys.path.insert(0, str(ROOT / 'tools/docs'))
    import lesson_pages  # noqa: PLC0415 - a tool script beside the site's, loaded when asked for

    _, records = lesson_pages.load()
    if ids:
        missing = [lesson for lesson in ids if lesson not in records]
        if missing:
            raise SystemExit(f'no lesson {", ".join(missing)}')
    # Only the lessons asked for are written, so runs of different lessons can share the folder.
    selected = ids or list(records)
    for lesson in selected:
        for old in LESSONS.glob(f'lesson-{lesson}.*'):
            old.unlink()
    lesson_pages.write_notebooks(records, LESSONS, selected)
    return sorted(
        (
            (LESSONS / f'lesson-{lesson}.py', partial(lesson_pages.prepare_start, records[lesson]))
            for lesson in selected
            if (LESSONS / f'lesson-{lesson}.py').is_file()
        ),
        key=lambda source: lesson_key(source[0].stem),
    )


def case_sources(paths: list[Path]) -> list[tuple[Path, Callable[[Path], Path | None] | None]]:
    """The case notebooks; one that opens a lesson's saved starting project gets it first."""
    sys.path.insert(0, str(ROOT / 'tools/docs'))
    import lesson_pages  # noqa: PLC0415 - a tool script beside the site's, loaded when asked for

    _, records = lesson_pages.load()
    sources = []
    for path in paths:
        text = path.read_text(encoding='utf-8')
        seed = next(
            (
                partial(lesson_pages.prepare_start, record)
                for record in records.values()
                if (name := record['start'].get('prepared'))
                and f"Project.load('{name}')" in text
                and path.stem in {case['case'] for case in record['start'].get('cases', [])}
            ),
            None,
        )
        sources.append((path, seed))
    return sources


def lesson_key(stem: str) -> tuple[int, ...]:
    return tuple(int(part) for part in stem.removeprefix('lesson-').split('.'))


def verify_wheel(wheel: dict) -> None:
    """Confirm this venv and the selected package, before spawning its Jupyter kernel."""
    from importlib.metadata import version  # noqa: PLC0415
    from importlib.util import find_spec  # noqa: PLC0415

    import easydiffraction  # noqa: PLC0415

    head = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
    native = find_spec('edi._edi')
    if (
        sys.prefix == sys.base_prefix
        or native is None
        or not native.origin
        or not Path(native.origin).resolve().is_relative_to(Path(sys.prefix).resolve())
    ):
        raise RuntimeError('The notebook kernel needs the native module installed in its venv')
    expected = (head, version('easydiffraction'), easydiffraction.__build_commit__)
    if (
        wheel['mode'] not in {'candidate-wheel', 'released-wheel'}
        or (wheel['lesson_commit'], wheel['version'], wheel['commit']) != expected
    ):
        raise RuntimeError('The installed wheel or notebook source does not match its receipt')


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n', 1)[0])
    parser.add_argument('cases', nargs='*', help='case or lesson ids; all of them without any')
    parser.add_argument('--lessons', action='store_true', help="the lessons' notebooks")
    parser.add_argument(
        '--verification', action='store_true', help='the Verification cases of the Physics pages'
    )
    parser.add_argument(
        '--wheel-receipt', type=Path, help='validated wheel selected by notebook_wheel'
    )
    args = parser.parse_args()
    wheel = None
    if args.wheel_receipt:
        if not args.lessons or args.cases:
            parser.error('--wheel-receipt requires the complete lesson notebook run')
        wheel = json.loads(args.wheel_receipt.read_text(encoding='utf-8'))
        verify_wheel(wheel)
    if args.lessons:
        sources = lesson_sources(args.cases)
    elif args.verification:
        from render_verification import seed, write_sources  # noqa: PLC0415 - only this mode

        sources = [(path, seed) for path in write_sources(args.cases)]
    else:
        paths = [TUTORIALS / f'{case}.py' for case in args.cases]
        sources = case_sources(paths or sorted(TUTORIALS.glob('*.py')))
    failed = []
    for source, seed in sources:
        try:
            target = run(source, seed, wheel=wheel, keep_failed=args.verification)
            print(f'ran {target}', flush=True)
        except Exception as error:  # noqa: BLE001 - every notebook is run and every failure named
            failed.append(source.stem)
            print(f'FAILED {source.stem}: {error}', file=sys.stderr, flush=True)
    if failed:
        print(f'{len(failed)} notebook(s) failed: {", ".join(failed)}', file=sys.stderr)
    if not failed and wheel:
        summary = {**wheel, 'lessons': [source.stem for source, _ in sources]}
        (LESSONS / 'wheel-run.json').write_text(
            json.dumps(summary, indent=2) + '\n', encoding='utf-8'
        )
        print(
            f'Lesson notebooks: {wheel["mode"]} {wheel["version"]} at {wheel["commit"]}',
            flush=True,
        )
    return 1 if failed else 0


if __name__ == '__main__':
    raise SystemExit(main())
