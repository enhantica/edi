# SPDX-License-Identifier: BSD-3-Clause
"""Publish the learning path notebooks, source scripts and download indexes."""

import argparse
import hashlib
import json
import re
import sys
from pathlib import Path

from prepare_notebooks import setup_source

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/docs'))
import lesson_pages as lp  # noqa: E402 - tools/docs is put on the path above

STEP_ANCHOR = re.compile(r'id="(step-\d+)"')


def tutorial_entry(
    folder: Path, stem: str, title: str, description: str, order: int, *, prefix: str = ''
) -> dict:
    """One tutorial in the collection format (ADR-0075): its notebook and Python source."""
    files = []
    for suffix, file_format in (('.ipynb', 'ipynb'), ('.py', 'py')):
        path = prefix + stem + suffix
        data = (folder / path).read_bytes()
        files.append({
            'path': path,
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


def check_tutorial_index(folder: Path, expected: list[str], *, prefix: str = '') -> None:
    """Check the ordered roster and both published files for each entry."""
    document = json.loads((folder / 'index.json').read_text(encoding='utf-8'))
    entries = document['entries']
    if document['schema'] != 'edi-data-index/1' or [entry['id'] for entry in entries] != expected:
        raise ValueError(f'Tutorial index has an incorrect roster: {folder}')
    for order, entry in enumerate(entries, start=1):
        wanted = tutorial_entry(
            folder, entry['id'], entry['name'], entry['description'], order, prefix=prefix
        )
        if entry != wanted:
            raise ValueError(f'Tutorial index does not match the published files: {entry["id"]}')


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


def publish_tutorials(
    folder: Path, notebooks: Path | None = None, *, require_receipts: bool = False
) -> None:
    """Expose the current lesson collection at both client endpoints."""
    lessons = folder / 'lessons'
    render_lesson_tutorials(lessons, notebooks, require_receipts=require_receipts)
    entries = json.loads((lessons / 'index.json').read_text(encoding='utf-8'))['entries']
    for entry in entries:
        for file in entry['files']:
            file['path'] = 'lessons/' + file['path']
    _index(folder, entries)
    check_tutorial_index(folder, [entry['id'] for entry in entries], prefix='lessons/')

    # A surfaces-only rebuild reuses its output directory.
    for pattern in ('*.py', '*.ipynb', '*.zip'):
        for old in folder.glob(pattern):
            old.unlink()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True, help='tutorial download directory')
    parser.add_argument('--notebooks', type=Path, help='directory of executed lesson notebooks')
    parser.add_argument(
        '--require-receipts', action='store_true', help='require release wheel receipts'
    )
    args = parser.parse_args()
    publish_tutorials(args.output, args.notebooks, require_receipts=args.require_receipts)


if __name__ == '__main__':
    main()
