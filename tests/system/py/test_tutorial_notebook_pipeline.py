"""Gate 3: execute in fresh kernels, fail on errors, then convert without execution."""

import json
import os
import re
import subprocess
import sys
import tomllib

import pytest
import yaml

from tests.fixtures.tutorial_cases.contract import ROOT, cases_for
from tests.fixtures.tutorial_cases.pipeline import (
    convert,
    lesson_inputs,
    python_lessons,
    run_failing_lesson,
    run_notebooks,
    runner_sources,
    stage,
)
from tests.fixtures.tutorial_cases.presentation import text

CASES = cases_for('python')


@pytest.fixture(scope='module')
def all_run(tmp_path_factory):
    root = stage(tmp_path_factory.mktemp('notebook-task') / 'source')
    runner_sources(root)
    result = run_notebooks(root)
    return root, result


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
def test_run_task_executes_every_case_and_writes_real_outputs(all_run):
    root, result = all_run
    assert result.returncode == 0, (
        'Gate 3: the run task must execute every authored control and write its outputs: '
        + result.stdout
        + result.stderr
    )
    for case in CASES:
        path = root / 'docs/user/tutorials' / (case + '.ipynb')
        assert path.is_file(), (
            'Gate 3: default notebook execution must include every case: ' + case
        )
        cells = json.loads(path.read_text())['cells']
        proof = [
            text({'source': output.get('text', '')})
            for cell in cells
            for output in cell.get('outputs', [])
        ]
        assert any('RUNNER_PROOF ' in output for output in proof), (
            'Gate 3: outputs must come from executing the cell, not from an execution flag'
        )


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
def test_each_notebook_uses_a_fresh_kernel_and_working_folder(all_run):
    root, result = all_run
    assert result.returncode == 0, 'Gate 3: the namespace-isolation control must run successfully'
    proofs = []
    for case in CASES:
        notebook = json.loads((root / 'docs/user/tutorials' / (case + '.ipynb')).read_text())
        source = ''.join(
            text({'source': output.get('text', '')})
            for cell in notebook['cells']
            for output in cell.get('outputs', [])
        )
        match = re.search(r'RUNNER_PROOF (\{[^\n]+\})', source)
        assert match is not None, (
            'Gate 3: each real kernel emits its own process and folder witness'
        )
        proofs.append(json.loads(match[1]))
    assert len({proof['pid'] for proof in proofs}) == len(CASES), (
        'Gate 3: notebooks never reuse another notebook kernel or its global namespace'
    )
    assert len({proof['cwd'] for proof in proofs}) == len(CASES), (
        'Gate 3: each notebook executes in an independent fresh folder'
    )
    assert {proof['prefix'] for proof in proofs} == {sys.prefix}, (
        'Gate 3: fresh kernels use the requested task environment rather than an unrelated Python'
    )


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
def test_a_failing_cell_fails_the_run_task_and_names_the_case(tmp_path):
    root = stage(tmp_path / 'source')
    case = CASES[-1]
    runner_sources(root, failed=case)
    result = run_notebooks(root, [case])
    assert result.returncode != 0 and case in result.stdout + result.stderr, (
        'Gate 3: a failed notebook cell fails notebooks-run and identifies its case'
    )
    assert 'DELIBERATE_NOTEBOOK_CELL_FAILURE' in result.stdout + result.stderr, (
        'Gate 3: failure must reach the actual failing cell rather than a setup error'
    )


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize('invalid', ['unrun', 'error'])
def test_strict_converter_refuses_unrun_or_failed_notebooks(tmp_path, invalid):
    root = stage(tmp_path / 'source')
    lesson = '3.3'
    lesson_inputs(root, unrun=lesson if invalid == 'unrun' else None)
    source = root / f'build/lessons/lesson-{lesson}.ipynb'
    if invalid == 'error':
        run = run_failing_lesson(root, lesson)
        assert run.returncode != 0 and 'DELIBERATE_NOTEBOOK_CELL_FAILURE' in run.stderr, (
            'Gate 3: the lesson runner reaches the failing cell and fails'
        )
        assert not source.exists(), 'Gate 3: a failed lesson leaves no notebook to publish'

        run = run_failing_lesson(root, lesson, keep_failed=True)
        assert run.returncode != 0 and 'DELIBERATE_NOTEBOOK_CELL_FAILURE' in run.stderr, (
            'Gate 3: the retained notebook must come from the failing execution'
        )
        notebook = json.loads(source.read_text())
        cells = notebook['cells']
        failed_cells = [
            (number, cell)
            for number, cell in enumerate(cells, start=1)
            if cell.get('execution_count') is not None
            and any(
                output['output_type'] == 'error'
                and output['evalue'] == 'DELIBERATE_NOTEBOOK_CELL_FAILURE'
                for output in cell['outputs']
            )
        ]
        assert len(failed_cells) == 1, 'Gate 3: the notebook must contain the executed cell error'
        failed_number, failed_cell = failed_cells[0]
        assert any(
            output['output_type'] == 'stream'
            and 'OUTPUT_BEFORE_THE_FAILURE' in text({'source': output['text']})
            for cell in cells[: failed_number - 1]
            for output in cell.get('outputs', [])
        ), 'Gate 3: a successful cell leaves output in the same notebook as the failed cell'
        results = {'visible': convert(root, require_outputs=True)}
        failed_cell['metadata'].setdefault('tags', []).append('hide-in-docs')
        source.write_text(json.dumps(notebook))
        results['hidden'] = convert(root, require_outputs=True)
        published = [location for location, result in results.items() if result.returncode == 0]
        assert not published, (
            f'Gate 3: strict conversion published {source.name} with an executed cell error '
            f'({", ".join(published)}). Check for errors before dropping hidden cells.'
        )
    else:
        results = {'unrun': convert(root, require_outputs=True)}
        assert 'has no outputs' in results['unrun'].stderr, (
            'Gate 3: strict conversion must reach the existing notebook with no outputs'
        )

    for location, result in results.items():
        assert result.returncode != 0 and source.name in result.stderr, (
            f'Gate 3: strict conversion must refuse and name {source.name} ({location})'
        )
        if invalid == 'error':
            assert re.search(rf'\bcell\s+#?{failed_number}\b', result.stderr, re.IGNORECASE), (
                f'Gate 3: the refusal must identify notebook cell {failed_number} ({location})'
            )
            assert 'RuntimeError: DELIBERATE_NOTEBOOK_CELL_FAILURE' in result.stderr, (
                f'Gate 3: the refusal reports the cell error type and text ({location})'
            )
        else:
            assert 'pixi run lessons-run' in result.stderr, (
                'Gate 3: the unrun notebook refusal tells the user to run the notebook task'
            )


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
def test_conversion_preserves_outputs_drops_hidden_cells_and_never_executes(tmp_path):
    root = stage(tmp_path / 'source')
    lesson_inputs(root)
    result = convert(root, require_outputs=True)
    assert result.returncode == 0, (
        'Gate 3: convert-only succeeds despite code that would fail if executed: '
        + result.stdout
        + result.stderr
    )
    folder = root / 'website/surfaces/docs/python/tutorials/lessons'
    pages = [path for path in folder.glob('*.md') if path.name != 'index.md']
    assert {path.stem for path in pages} == set(python_lessons()), (
        'Gate 3: the converter produces one native Markdown page for each Python lesson'
    )
    for path in pages:
        source = path.read_text()
        assert 'CONVERTED_OUTPUT_SENTINEL' in source and '<table>' in source, (
            'Gate 3: native pages preserve actual HTML/table outputs from the run notebook'
        )
        assert 'HIDDEN_INPUT_SENTINEL' not in source and 'HIDDEN_OUTPUT_SENTINEL' not in source, (
            'Gate 3: conversion omits the input and output of every hidden cell'
        )


def task_closure(tasks, name, seen=None):
    seen = set() if seen is None else seen
    if name in seen:
        return seen
    seen.add(name)
    task = tasks.get(name, {})
    dependencies = task.get('depends-on', []) if isinstance(task, dict) else []
    for dependency in dependencies:
        task_closure(tasks, dependency, seen)
    return seen


def runs_task(script, task):
    return re.search(rf'\bpixi run(?: --?\S+)* {task}\b', script) is not None


def step_status(script, folder, *, failing=None):
    """Run a CI step's own script with a `pixi` that fails only at the task named."""
    commands = folder / 'commands'
    commands.mkdir(exist_ok=True)
    pixi = commands / 'pixi'
    pixi.write_text(f'#!/bin/sh\ncase " $* " in *" {failing} "*) exit 1;; esac\n')
    pixi.chmod(0o755)
    # The options of tools/ci/public_log.py, the shell of this job's steps.
    return subprocess.run(
        ['bash', '--noprofile', '--norc', '-eo', 'pipefail', '-c', script],
        env={
            **os.environ,
            'PATH': f'{commands}{os.pathsep}{os.environ["PATH"]}',
            'RUNNER_TEMP': str(folder),
            'EDI_DOCS_TAG': '',
        },
        capture_output=True,
        timeout=30,
        check=False,
    ).returncode


def test_run_and_convert_tasks_are_separate_and_ci_runs_tutorials_before_publishing(tmp_path):
    tasks = tomllib.loads((ROOT / 'pixi.toml').read_text())['tasks']
    assert {'notebooks-run', 'lessons-run', 'site-build', 'site-serve'} <= tasks.keys(), (
        'Gate 3: local and CI workflows expose separate run, convert and preview tasks'
    )
    assert not {'notebooks-run', 'lessons-run'} & task_closure(tasks, 'site-build'), (
        'Gate 3: site-build never starts the notebook run task, directly or by dependency'
    )
    workflow = yaml.safe_load((ROOT / '.github/workflows/pages.yml').read_text())
    jobs = [
        job
        for job in workflow['jobs'].values()
        if any(runs_task(step.get('run', ''), 'site-build') for step in job.get('steps', []))
    ]
    assert jobs, 'Gate 3: the published docs CI job must run the actual site build'
    for job in jobs:
        steps = job['steps']
        build = next(
            index
            for index, step in enumerate(steps)
            if runs_task(step.get('run', ''), 'site-build')
        )
        for task in ('notebooks-run', 'lessons-run'):
            runs = [step for step in steps[:build] if runs_task(step.get('run', ''), task)]
            assert len(runs) == 1 and not runs[0].get('continue-on-error', False), (
                'Gate 3: CI executes all tutorial and lesson notebooks before the site build'
            )
            assert 'if' not in runs[0] or runs[0]['if'] == steps[build].get('if'), (
                'Gate 3: a docs build cannot bypass notebook execution through another condition'
            )
            assert step_status(runs[0]['run'], tmp_path) == 0, (
                'Gate 3: the notebook step passes when every notebook runs'
            )
            assert step_status(runs[0]['run'], tmp_path, failing=task) != 0, (
                'Gate 3: a failing cell fails the CI step that runs its notebook: ' + task
            )
