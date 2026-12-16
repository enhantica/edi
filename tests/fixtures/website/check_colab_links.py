# SPDX-License-Identifier: BSD-3-Clause
"""Every lesson page opens its own notebook, as the site publishes it, in Google Colab."""

import json
import re
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'website'))
import render_lessons  # noqa: E402 - website is put on the path above

SITE = 'https://colab.research.google.com/github/enhantica/edi-sites/blob/deploy-docs/'


@pytest.mark.parametrize(
    ('base_url', 'folder'),
    [
        (None, ''),
        ('https://easydiffraction.org/', ''),
        ('https://easydiffraction.org/dev/', 'dev/'),
        ('http://127.0.0.1:8873/preview/', ''),
    ],
)
def test_every_lesson_page_opens_its_published_notebook(tmp_path, monkeypatch, base_url, folder):
    monkeypatch.delenv('EDI_REQUIRE_RELEASED_LESSONS', raising=False)
    monkeypatch.setenv('EDI_DOCS_TAG', 'v26.20')
    docs, notebooks = tmp_path / 'docs', tmp_path / 'notebooks'
    notebooks.mkdir()
    monkeypatch.setattr(render_lessons, 'DOCS', docs)
    _, records = render_lessons.lp.load()
    lessons = [name for name, record in records.items() if 'python' in record['interfaces']]
    notebook = {'cells': [{'cell_type': 'code', 'source': 'print(1)', 'outputs': []}]}
    for lesson in lessons:
        (notebooks / f'lesson-{lesson}.ipynb').write_text(json.dumps(notebook), encoding='utf-8')

    render_lessons.render_lessons(notebooks, base_url=base_url)

    assert lessons
    for lesson in lessons:
        page = (docs / f'python/tutorials/lessons/{lesson}.md').read_text(encoding='utf-8')
        file = f'assets/tutorials/lessons/lesson-{lesson}.ipynb'
        links = re.findall(r'\[:simple-googlecolab: Open in Google Colab\]\((.*?)\)', page)
        assert links == [f'{SITE}{folder}{file}'], f'lesson {lesson} links {links}'
        assert (docs / file).is_file(), f'the site does not publish {file}'
        assert 'upload it in Colab' not in page
