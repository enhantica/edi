"""Execute synthetic lessons through the notebook batch entry point."""

import json
import sys
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]


@pytest.fixture(scope='module')
def lesson_batch(tmp_path_factory):
    directory = tmp_path_factory.mktemp('lesson-notebooks')
    for name in ('01-broken', '02-valid'):
        # The runner omits its default example report when a notebook supplies its own display.
        source = (
            'class Project:\n    display = 6 * 7\n\nproject = Project()\nprint(project.display)\n'
        )
        if name == '01-broken':
            source += 'raise ValueError("intentionally broken lesson")\n'
        (directory / f'{name}.py').write_text('# %%\n' + source, encoding='utf-8')

    stderr = StringIO()
    with pytest.MonkeyPatch.context() as patch:
        patch.syspath_prepend(str(ROOT / 'website'))
        from run_notebooks import main  # noqa: PLC0415 - Website scripts use local imports.

        patch.setattr('run_notebooks.TUTORIALS', directory)
        patch.setenv('EDI_SOURCE_BUILD', '1')
        patch.setattr(sys, 'argv', ['run_notebooks.py'])
        with redirect_stdout(StringIO()), redirect_stderr(stderr):
            status = main()
    return status, stderr.getvalue(), directory


@pytest.mark.live_examples('The batch reads the published lessons and their starting projects.')
def test_notebook_batch_executes_each_input_and_fails_on_a_bad_cell(lesson_batch):
    status, stderr, directory = lesson_batch
    assert status == 1, 'A batch with a failing cell must return a failing exit status'
    assert 'FAILED 01-broken' in stderr and 'intentionally broken lesson' in stderr, (
        'A notebook cell failure must identify the lesson and its error'
    )
    notebook = json.loads((directory / '02-valid.ipynb').read_text(encoding='utf-8'))
    outputs = [
        output['text']
        for cell in notebook['cells']
        for output in cell.get('outputs', [])
        if output['output_type'] == 'stream'
    ]
    assert outputs == ['42\n'], 'Each good lesson retains its independent calculation output'
