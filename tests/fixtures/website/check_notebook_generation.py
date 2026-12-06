# SPDX-License-Identifier: BSD-3-Clause
"""Check retained case sources and the downloads published for the learning path."""

import hashlib
import json
import re
import subprocess
import sys
from pathlib import Path

import pytest
import yaml

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'website'))
import prepare_notebooks  # noqa: E402

SOURCES = sorted((ROOT / 'docs/user/tutorials').glob('*.py'))
LESSONS = ROOT / 'docs/user/lessons'
WHEEL = {
    'mode': 'released-wheel',
    'version': '26.18',
    'commit': 'a' * 40,
    'wheels': {'easydiffraction-26.18-cp312-abi3-linux_x86_64.whl': 'b' * 64},
}


def text(cell):
    return ''.join(cell['source'])


def check_clean(notebook):
    cells = notebook['cells']
    assert [cell['id'] for cell in cells] == [str(i) for i in range(len(cells))]
    for cell in cells:
        if cell['cell_type'] == 'code':
            assert cell['outputs'] == []
            assert cell['execution_count'] is None


@pytest.mark.parametrize('source', SOURCES, ids=lambda path: path.stem)
def test_retained_case_notebook_still_matches_its_source(source):
    generated = prepare_notebooks.notebook_from_source(source)
    committed = json.loads(source.with_suffix('.ipynb').read_text(encoding='utf-8'))

    def teaching_cells(document):
        return [
            (cell['cell_type'], text(cell), cell.get('metadata', {}).get('tags', []), cell['id'])
            for cell in document['cells']
        ]

    assert teaching_cells(committed) == teaching_cells(generated), (
        'Run outputs and kernel metadata preserve every generated teaching cell and tag.'
    )
    assert any(
        'project.display' in text(cell) or 'project.report' in text(cell)
        for cell in generated['cells']
        if cell['cell_type'] == 'code'
    ), 'Every generated notebook includes the report or the shared step displays.'

    check_clean(generated)


def test_release_renderer_publishes_the_lesson_downloads(tmp_path):
    sections = yaml.safe_load((LESSONS / 'sections.yml').read_text(encoding='utf-8'))['sections']
    records = [
        yaml.safe_load((LESSONS / f'records/{name}.yml').read_text(encoding='utf-8'))
        for section in sections
        for name in section['lessons']
    ]
    lessons = {f'lesson-{row["id"]}': row for row in records if 'python' in row['interfaces']}
    published = tmp_path / 'published'
    notebooks = tmp_path / 'executed'
    notebooks.mkdir()
    command = [
        sys.executable,
        str(ROOT / 'website/render_tutorials.py'),
        '--output',
        str(published),
        '--notebooks',
        str(notebooks),
        '--require-receipts',
    ]
    missing = subprocess.run(command, check=False, capture_output=True, text=True)
    assert missing.returncode != 0
    assert f'No released-wheel notebook receipt for {next(iter(lessons))}' in missing.stderr
    for stem in lessons:
        (notebooks / f'{stem}.ipynb').write_text(
            json.dumps({'metadata': {'edi_execution': WHEEL}}), encoding='utf-8'
        )
    subprocess.run(command, check=True, capture_output=True)

    for folder in (published, published / 'lessons'):
        index = json.loads((folder / 'index.json').read_text(encoding='utf-8'))
        assert [row['id'] for row in index['entries']] == list(lessons)
        for row in index['entries']:
            assert [Path(file['path']).suffix for file in row['files']] == ['.ipynb', '.py']
            for file in row['files']:
                data = (folder / file['path']).read_bytes()
                assert file['bytes'] == len(data)
                assert file['sha256'] == hashlib.sha256(data).hexdigest()

    for stem, record in lessons.items():
        notebook = json.loads((published / f'lessons/{stem}.ipynb').read_bytes())
        check_clean(notebook)
        code = [text(cell).strip() for cell in notebook['cells'] if cell['cell_type'] == 'code']
        prose = '\n'.join(
            text(cell) for cell in notebook['cells'] if cell['cell_type'] == 'markdown'
        )
        assert repr(WHEEL['version']) in code[0] and repr(WHEEL['commit']) in code[0]
        assert code[1:] == [
            'import easydiffraction as edi',
            *(step['python'].strip() for step in record['steps'] if step.get('python')),
        ]
        assert re.findall(r'id="(step-\d+)"', prose) == [step['id'] for step in record['steps']]
