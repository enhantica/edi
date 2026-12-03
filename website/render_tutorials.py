# SPDX-License-Identifier: BSD-3-Clause
"""Publish the lesson downloads and the historical tutorial feed for installed clients."""

import argparse
import hashlib
import json
import re
import sys
import zipfile
from pathlib import Path

import yaml
from prepare_notebooks import notebook_from_source, setup_source

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/docs'))
import lesson_pages as lp  # noqa: E402 - tools/docs is put on the path above

LEGACY_CASES = ROOT / 'docs/user/lessons/case-successors.yml'
STEP_ANCHOR = re.compile(r'id="(step-\d+)"')
DATA_CALL = re.compile(r"edi\.download_data\('([\w.-]+)'")


def tutorial_bundle(
    notebook: Path, output: Path | None, published: Path | None = None
) -> tuple[str, str]:
    """Bundle a notebook and its exact starting project for local execution."""
    document = notebook_from_source(notebook)
    notebook_name = notebook.with_suffix('.ipynb').name
    title = ''
    cases = set()
    cells = []
    for cell in document['cells'][1:]:
        text = ''.join(cell['source'])
        if cell['cell_type'] == 'markdown':
            if not title and text.startswith('# '):
                title = text.splitlines()[0][2:]
            if text.startswith('> This tutorial is not run'):
                continue
        else:
            cases.update(DATA_CALL.findall(text))
            cell['execution_count'] = None
            cell['outputs'] = []
        cell['source'] = text.splitlines(keepends=True)
        cells.append(cell)
    description = next(
        (
            ''.join(cell['source']).strip().split('\n\n')[1]
            for cell in document['cells']
            if cell['cell_type'] == 'markdown'
            and ''.join(cell['source']).startswith('# ')
            and '\n\n' in ''.join(cell['source']).strip()
        ),
        '',
    )
    # A tutorial downloads its own case's entries only: its project, or its structure and data
    # (whose ids begin with the case id, edi ADR-0080).
    if not title or not cases or any(not case.startswith(notebook.stem) for case in cases):
        raise ValueError(f"Tutorial must download its own case's data: {notebook.name}")
    document['cells'] = [
        {
            **document['cells'][0],
            'source': setup_source(notebook.stem).splitlines(keepends=True),
        },
        *cells,
    ]
    for index, cell in enumerate(document['cells']):
        cell['id'] = str(index)
    folder = published
    if folder is None:
        if output is None:
            raise ValueError('Specify a publication folder or a ZIP path')
        folder = output.parent
    folder.mkdir(parents=True, exist_ok=True)
    text = json.dumps(document, ensure_ascii=False, indent=1) + '\n'
    (folder / notebook_name).write_text(text, encoding='utf-8')
    import jupytext  # noqa: PLC0415 - only the site build needs it

    source_text = jupytext.writes(jupytext.reads(text, fmt='ipynb'), fmt='py:percent')
    (folder / notebook.with_suffix('.py').name).write_text(source_text, encoding='utf-8')
    if output is not None:
        case = ROOT / 'docs/user/cli' / notebook.stem
        with zipfile.ZipFile(output, 'w', zipfile.ZIP_DEFLATED) as archive:
            archive.writestr(notebook_name, json.dumps(document, ensure_ascii=False, indent=1))
            archive.write(case / 'PROVENANCE.md', 'PROVENANCE.md')
            for path in sorted((case / 'project').rglob('*')):
                if path.is_file():
                    archive.write(path, path.relative_to(case).as_posix())
    return title, ' '.join(description.split())


def tutorial_entry(folder: Path, stem: str, title: str, description: str, order: int) -> dict:
    """One tutorial in the collection format (ADR-0075): its notebook and Python source."""
    files = []
    for suffix, file_format in (('.ipynb', 'ipynb'), ('.py', 'py')):
        data = (folder / (stem + suffix)).read_bytes()
        files.append({
            'path': stem + suffix,
            'format': file_format,
            'sha256': hashlib.sha256(data).hexdigest(),
            'bytes': len(data),
        })
    return {
        'id': stem,
        'kind': 'tutorial',
        'name': title,
        'description': description,
        'order': order,
        'files': files,
    }


def _index(folder: Path, entries: list[dict]) -> None:
    document = {'schema': 'edi-data-index/1', 'entries': entries}
    (folder / 'index.json').write_text(
        json.dumps(document, ensure_ascii=False, indent=1) + '\n', encoding='utf-8'
    )


def check_tutorial_index(folder: Path, expected: list[str]) -> None:
    """Check the ordered roster and both published files for each entry."""
    document = json.loads((folder / 'index.json').read_text(encoding='utf-8'))
    entries = document['entries']
    if document['schema'] != 'edi-data-index/1' or [entry['id'] for entry in entries] != expected:
        raise ValueError(f'Tutorial index has an incorrect roster: {folder}')
    for order, entry in enumerate(entries, start=1):
        wanted = tutorial_entry(folder, entry['id'], entry['name'], entry['description'], order)
        if entry != wanted:
            raise ValueError(f'Tutorial index does not match the published files: {entry["id"]}')


def render_tutorials(output: Path | None, published: Path) -> None:
    """Publish legacy case IDs in their original order for older installed clients.

    The explicit renderer can still write historical case ZIPs for offline use.
    The public site's compatibility feed needs only the notebooks, scripts and index.
    """
    if output is not None:
        output.mkdir(parents=True, exist_ok=True)
    records = yaml.safe_load(LEGACY_CASES.read_text(encoding='utf-8'))['successors']
    ids = sorted(records)
    entries = []
    for order, case in enumerate(ids, start=1):
        notebook = ROOT / 'docs/user/tutorials' / f'{case}.py'
        archive = None if output is None else output / f'{case}.zip'
        title, description = tutorial_bundle(notebook, archive, published)
        entries.append(tutorial_entry(published, case, title, description, order))
    _index(published, entries)
    check_tutorial_index(published, ids)


def _lesson_setup(stem: str, notebooks: Path | None, *, require_receipts: bool) -> str:
    """Reuse the wheel receipt produced by the executed notebook pipeline."""
    source = notebooks / f'{stem}.ipynb' if notebooks is not None else None
    if source is not None and source.is_file():
        document = json.loads(source.read_text(encoding='utf-8'))
        wheel = document.get('metadata', {}).get('edi_execution', {})
        if wheel.get('mode') == 'released-wheel':
            return setup_source(stem, wheel=wheel)
    if require_receipts:
        raise ValueError(f'No released-wheel notebook receipt for {stem}')
    return setup_source(stem)


def _lesson_notebook(source: str, setup: str) -> dict:
    import jupytext  # noqa: PLC0415 - only the site build needs it

    # Drop the repository module docstring, keeping the lesson's own frame and cells.
    notebook = dict(jupytext.reads(source.split('\n', 1)[1], fmt='py:percent'))
    notebook['cells'].insert(
        0,
        {
            'cell_type': 'code',
            'execution_count': None,
            'metadata': {'tags': ['hide-in-docs']},
            'outputs': [],
            'source': setup,
        },
    )
    for index, cell in enumerate(notebook['cells']):
        cell['id'] = str(index)
        cell['source'] = ''.join(cell['source']).splitlines(keepends=True)
    return notebook


def check_lesson_download(folder: Path, record: dict, records: dict, setup: str) -> None:
    """Check both download formats against the authored lesson rather than the index alone."""
    stem = f'lesson-{record["id"]}'
    source = (folder / f'{stem}.py').read_text(encoding='utf-8')
    notebook = json.loads((folder / f'{stem}.ipynb').read_text(encoding='utf-8'))
    expected_source = lp.notebook(record, records)
    codes = [step['python'].strip() for step in record['steps'] if step.get('python')]
    expected_code = [setup.strip(), 'import easydiffraction as edi', *codes]
    actual_code = [
        ''.join(cell['source']).strip()
        for cell in notebook['cells']
        if cell['cell_type'] == 'code'
    ]
    text = '\n'.join(
        ''.join(cell['source']) for cell in notebook['cells'] if cell['cell_type'] == 'markdown'
    )
    if (
        source != expected_source
        or actual_code != expected_code
        or notebook != _lesson_notebook(expected_source, setup)
        or STEP_ANCHOR.findall(text) != [step['id'] for step in record['steps']]
    ):
        raise ValueError(f'Tutorial downloads do not match lesson {record["id"]}')


def render_lesson_tutorials(
    published: Path, notebooks: Path | None = None, *, require_receipts: bool = False
) -> None:
    """Publish the Python-capable lessons in learning order with reproducible file digests."""
    sections, records = lp.load()
    ids = [
        str(lesson)
        for section in sections
        for lesson in section['lessons']
        if 'python' in records[str(lesson)]['interfaces']
    ]
    published.mkdir(parents=True, exist_ok=True)
    entries = []
    for order, name in enumerate(ids, start=1):
        record = records[name]
        title, stem = lp.lesson_title(record), f'lesson-{name}'
        source = lp.notebook(record, records)
        setup = _lesson_setup(stem, notebooks, require_receipts=require_receipts)
        notebook = _lesson_notebook(source, setup)
        (published / f'{stem}.py').write_text(source, encoding='utf-8')
        (published / f'{stem}.ipynb').write_text(
            json.dumps(notebook, ensure_ascii=False, indent=1) + '\n', encoding='utf-8'
        )
        check_lesson_download(published, record, records, setup)
        entries.append(tutorial_entry(published, stem, title, record.get('summary', ''), order))
    _index(published, entries)
    check_tutorial_index(published, [f'lesson-{name}' for name in ids])


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True, help='folder for the example ZIPs')
    parser.add_argument(
        '--published',
        type=Path,
        default=ROOT / 'website/.tutorials',
        help='folder for the notebooks, their Python sources and index.json',
    )
    args = parser.parse_args()
    render_tutorials(args.output, args.published)


if __name__ == '__main__':
    main()
