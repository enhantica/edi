"""Isolated orchestration inputs: authored notebook controls, never diffraction references."""

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import yaml

from tests.fixtures.tutorial_cases.contract import ROOT, cases_for

CASES = cases_for('python')


def stage(destination, root=ROOT):
    destination.mkdir()
    shutil.copytree(
        root / 'website',
        destination / 'website',
        ignore=shutil.ignore_patterns(
            '_build',
            '__pycache__',
            '.cache',
            '.tutorials',
            'node_modules',
        ),
    )
    for relative in ('app', 'cli', 'data', 'docs/user/lessons', 'docs/user/verification', 'tools'):
        shutil.copytree(
            root / relative,
            destination / relative,
            ignore=shutil.ignore_patterns('.pixi', '__pycache__'),
        )
    # The renderer stages the notebook's committed reference inputs and archives.
    (destination / 'knowledge').symlink_to(root / 'knowledge', target_is_directory=True)
    metadata = subprocess.check_output(
        ['git', '-C', str(root), 'rev-parse', '--absolute-git-dir'], text=True
    ).strip()
    (destination / '.git').write_text(f'gitdir: {metadata}\n')
    (destination / 'docs/user/tutorials').mkdir(parents=True)
    Path(destination / 'docs/user/cli').symlink_to(
        root / 'docs/user/cli', target_is_directory=True
    )
    return destination


def runner_sources(root, *, failed=None):
    folder = root / 'docs/user/tutorials'
    for case in CASES:
        body = [
            '# %% [markdown]',
            '# # Authored runner control',
            '# %%',
            'import builtins, json, os, sys',
            "assert not hasattr(builtins, '_tutorial_control_seen'), 'kernel namespace leaked'",
            'builtins._tutorial_control_seen = True',
            (
                "print('RUNNER_PROOF ' + json.dumps({'pid': os.getpid(), "
                "'cwd': os.getcwd(), 'prefix': sys.prefix}))"
            ),
            'from types import SimpleNamespace',
            "project = SimpleNamespace(display='orchestration control; no physics')",
            'project.display',
        ]
        if case == failed:
            body.append("raise RuntimeError('DELIBERATE_NOTEBOOK_CELL_FAILURE')")
        (folder / (case + '.py')).write_text('\n'.join(body) + '\n')


def run_notebooks(root, cases=()):
    return subprocess.run(
        [sys.executable, str(root / 'website/run_notebooks.py'), *cases],
        cwd=root,
        env={
            **os.environ,
            'EDI_SOURCE_BUILD': '1',
            'PIP_NO_INDEX': '1',
            'PIP_DISABLE_PIP_VERSION_CHECK': '1',
            'JUPYTER_PLATFORM_DIRS': '1',
        },
        capture_output=True,
        text=True,
        timeout=240,
        check=False,
    )


def control_notebook(*, run=True):
    """A notebook with authored outputs, to test conversion only; no scientific execution claim."""
    cells = [
        {'cell_type': 'markdown', 'metadata': {}, 'source': '# Authored conversion control'},
        {
            'cell_type': 'code',
            'metadata': {'tags': ['hide-in-docs']},
            'source': "print('HIDDEN_INPUT_SENTINEL')",
            'execution_count': 1,
            'outputs': [
                {'output_type': 'stream', 'name': 'stdout', 'text': 'HIDDEN_OUTPUT_SENTINEL'}
            ],
        },
        {
            'cell_type': 'code',
            'metadata': {},
            'source': "raise RuntimeError('CONVERSION_MUST_NOT_EXECUTE')",
            'execution_count': 2,
            'outputs': [
                {
                    'output_type': 'display_data',
                    'metadata': {},
                    'data': {
                        'text/html': (
                            '<div id="opaque-report-output"><table><tr><td>'
                            'CONVERTED_OUTPUT_SENTINEL</td></tr></table></div>'
                        ),
                    },
                }
            ],
        },
    ]
    if not run:
        for cell in cells:
            if cell['cell_type'] == 'code':
                cell.update(execution_count=None, outputs=[])
    return json.dumps({'nbformat': 4, 'nbformat_minor': 5, 'metadata': {}, 'cells': cells})


def executed_inputs(root, *, unrun=None):
    for case in CASES:
        path = root / 'docs/user/tutorials' / (case + '.ipynb')
        path.write_text(control_notebook(run=case != unrun))


def python_lessons():
    """The steps of each lesson that has a Python page, from the lessons' own records."""
    folder = ROOT / 'docs/user/lessons/records'
    records = (yaml.safe_load(path.read_text()) for path in sorted(folder.glob('*.yml')))
    return {
        record['id']: record['steps'] for record in records if 'python' in record['interfaces']
    }


def lesson_inputs(root, *, unrun=None):
    """The control notebook for each Python lesson, where `lessons-run` leaves the real ones."""
    folder = root / 'build/lessons'
    folder.mkdir(parents=True)
    for lesson in python_lessons():
        (folder / f'lesson-{lesson}.ipynb').write_text(control_notebook(run=lesson != unrun))


def run_failing_lesson(root, lesson, *, keep_failed=False):
    """Run a deliberate cell failure and optionally stage its retained notebook for conversion."""
    target = root / 'build/lessons' / f'lesson-{lesson}.ipynb'
    if keep_failed:
        # The runner can retain failed verification notebooks. Use its generic path so lesson
        # Result validation cannot discard the failed input before the converter reads it.
        source = target.with_name('failed-conversion-control.py')
    else:
        source = target.with_suffix('.py')
        target.unlink()
    source.write_text(
        '# %% [markdown]\n# # Authored failure control\n'
        "# %%\nprint('OUTPUT_BEFORE_THE_FAILURE')\n"
        "# %%\nraise RuntimeError('DELIBERATE_NOTEBOOK_CELL_FAILURE')\n"
    )
    script = (
        "import sys; from pathlib import Path; sys.path.insert(0, 'website'); "
        'import run_notebooks; '
        'run_notebooks.run(Path(sys.argv[1]), keep_failed=sys.argv[2] == "keep")'
    )
    result = subprocess.run(
        [sys.executable, '-c', script, str(source), 'keep' if keep_failed else 'discard'],
        cwd=root,
        env={**os.environ, 'EDI_SOURCE_BUILD': '1', 'JUPYTER_PLATFORM_DIRS': '1'},
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
    )
    if keep_failed:
        source.with_suffix('.ipynb').replace(target)
    return result


CONVERT = """import pathlib, sys
root = pathlib.Path(sys.argv[1])
sys.path.insert(0, str(root / 'website'))
from render_lessons import render_lessons
render_lessons(root / 'build/lessons', require_outputs='--require-outputs' in sys.argv[2:])
"""


def convert(root, *, require_outputs=False):
    return subprocess.run(
        [
            sys.executable,
            '-c',
            CONVERT,
            str(root),
            *(['--require-outputs'] if require_outputs else []),
        ],
        cwd=root,
        env={**os.environ, 'EDI_REQUIRE_RELEASED_LESSONS': '0'},
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )


def render_lesson_pages(root):
    return subprocess.run(
        [
            sys.executable,
            '-c',
            (
                "import sys; from pathlib import Path; sys.path.insert(0, 'website'); "
                'from render_lessons import render_lessons; '
                "render_lessons(Path('docs/user/tutorials'))"
            ),
        ],
        cwd=root,
        env={**os.environ, 'EDI_DOCS_REF': 'main'},
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
