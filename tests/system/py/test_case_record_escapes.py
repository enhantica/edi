"""Gate 1 refuses each missing record input, including an artefact of the last case."""

import json
import subprocess
import sys

import pytest
import yaml

from tests.fixtures.tutorial_cases.contract import CASES, ROOT, records
from tests.fixtures.tutorial_cases.controls import (
    complete_metadata_tree,
    overlay,
    writable,
    write_json,
)

pytestmark = pytest.mark.live_examples(
    'The release case record checker must refuse corrupted copies of the published records.'
)


@pytest.fixture(scope='module')
def complete_tree(tmp_path_factory):
    return complete_metadata_tree(tmp_path_factory.mktemp('record-controls') / 'complete')


@pytest.mark.parametrize('case', [CASES[0], CASES[-1]])
@pytest.mark.parametrize(
    'missing',
    [
        'project',
        'structure',
        'experiment',
        'outline',
        'pin',
        'pin-commit',
        'pin-reason',
        'python',
        'app',
        'app_docs',
        'cli_docs',
        'tags',
    ],
)
def test_record_checker_names_every_missing_field_and_artefact(
    complete_tree, tmp_path, case, missing
):
    baseline = records(complete_tree, json_output=False)
    assert baseline.returncode == 0, (
        'Gate 1 control: a complete metadata-only tree must pass before one input is removed: '
        + baseline.stdout
        + baseline.stderr
    )
    root = overlay(complete_tree, tmp_path / 'damaged')
    directory = 'docs/user/cli/' + case
    if missing == 'project':
        writable(root, directory + '/project/project.edi').unlink()
    elif missing in {'structure', 'experiment'}:
        category = directory + '/project/' + missing + 's'
        for path in (complete_tree / category).glob('*.edi'):
            writable(root, category + '/' + path.name).unlink()
    elif missing == 'outline':
        relative = 'docs/user/cli/projects.yml'
        doc = yaml.safe_load((root / relative).read_text())
        row = next(row for row in doc['projects'] if row['id'] == case)
        row.pop('diffraction-lib', None)
        row.pop('follows-diffraction-lib', None)
        writable(root, relative).write_text(yaml.safe_dump(doc))
    elif missing.startswith('pin'):
        relative = directory + '/expected.json'
        doc = json.loads((root / relative).read_text())
        if missing == 'pin':
            doc['source'].pop('pins')
        else:
            doc['source']['pins'].pop(missing.removeprefix('pin-'))
        write_json(root, relative, doc)
    elif missing in {'app', 'app_docs'}:
        assert_lesson_successor_is_required(root, case, missing)
        return
    elif missing == 'tags':
        assert_purpose_is_required(tmp_path, case)
        relative = 'app/examples/metadata.json'
        doc = json.loads((root / relative).read_text())
        entry = doc['examples'][case]
        entry['values'].clear()
        write_json(root, relative, doc)
        no_values = records(root, json_output=False)
        assert no_values.returncode != 0 and case in no_values.stdout + no_values.stderr, (
            'Gate 1 must identify a case with no tag values'
        )
        del doc['examples'][case]
        write_json(root, relative, doc)
    else:
        relative = {
            'python': 'docs/user/tutorials/' + case + '.ipynb',
            'cli_docs': directory + '/index.md',
        }[missing]
        writable(root, relative).unlink()
    run = records(root, json_output=False)
    assert run.returncode != 0, (
        'Gate 1: a removed case input must make the public checker fail: ' + case + ' ' + missing
    )
    assert case in run.stdout + run.stderr, (
        'Gate 1: refusal must identify the incomplete case, including one after all earlier cases'
    )


def assert_lesson_successor_is_required(root, case, artefact):
    route = 'docs/user/lessons/case-successors.yml'
    successors = yaml.safe_load((root / route).read_text())
    lesson = f'lesson-{successors["successors"][case]["lesson"]}'
    if artefact == 'app':
        path = writable(root, 'tools/docs/app_builtin_tutorials.py')
        relative = 'app/tutorials/manifest.json'
        command = [sys.executable, path, '--check']
        expected_message = 'manifest.json differs'
    else:
        path = writable(root, 'website/build.py')
        command = [
            sys.executable,
            '-c',
            (
                'import os, runpy, sys; sys.path.insert(0, os.path.dirname(sys.argv[1])); '
                'runpy.run_path(sys.argv[1])["_case_redirects"]()'
            ),
            path,
        ]
        expected_message = case

    def check():
        return subprocess.run(
            command, cwd=root, capture_output=True, text=True, check=False, timeout=30
        )

    control = check()
    assert control.returncode == 0, (
        'The actual lesson successor passes before removal: ' + control.stdout + control.stderr
    )
    if artefact == 'app':
        manifest = json.loads((root / relative).read_text())
        assert any(row['id'] == lesson for row in manifest['tutorials']), (
            'The case has its real numbered successor in the app manifest'
        )
        manifest['tutorials'] = [row for row in manifest['tutorials'] if row['id'] != lesson]
        write_json(root, relative, manifest)
    else:
        del successors['successors'][case]
        writable(root, route).write_text(yaml.safe_dump(successors, sort_keys=False))
    result = check()
    assert result.returncode != 0 and expected_message in result.stdout + result.stderr, (
        'The relevant publisher refuses the missing numbered app entry or website route: ' + case
    )


def assert_purpose_is_required(tmp_path, case):
    root = overlay(ROOT, tmp_path / 'metadata')
    checker = writable(root, 'tools/dev/example_metadata.py')

    def check():
        return subprocess.run(
            [sys.executable, str(checker), '--check'],
            cwd=root,
            capture_output=True,
            text=True,
            check=False,
            timeout=20,
        )

    baseline = check()
    assert baseline.returncode == 0, (
        'The authored app metadata must match its source before a tag is removed: '
        + baseline.stderr
    )
    relative = 'app/examples/metadata.json'
    doc = json.loads((root / relative).read_text())
    doc['examples'][case]['values'].pop('purpose')
    write_json(root, relative, doc)
    damaged = check()
    assert damaged.returncode == 1 and 'Example metadata differs' in damaged.stderr, (
        'Deleting the required purpose tag must fail the derived metadata check'
    )
