"""The production app reports the same fit identity before and after Save."""

import json
import os
import shutil
import subprocess
from pathlib import Path

import pytest

from tests.integration.app.test_e04_t1_projects import runner
from tests.system.py.test_fit_input_identity import (
    CASES,
    ROOT,
    WEIGHTS,
    admitted_pair,
    bank_of,
    edit_on_disk,
    exclude_on_disk,
    experiment_file,
    first_fit,
    fit_files,
    identity,
    make_project,
    ordinary_save,
    select_weight,
    weights_for,
    without_identity,
)


def app_case(work, root, action, **data):
    work.mkdir()
    actor = Path(__file__).with_name('FitInputIdentity.qml')
    shutil.copyfile(actor, work / actor.name)
    wrapper = work / 'tst_fit_input_identity.qml'
    wrapper.write_text(
        'import QtQuick\nFitInputIdentity { scenario: ('
        + json.dumps({'root': str(root), 'action': action, **data})
        + ') }\n'
    )
    result = subprocess.run(
        [str(runner()), '-input', str(wrapper), '-o', '-,txt'],
        cwd=ROOT,
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
        env={
            **os.environ,
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
            'XDG_CONFIG_HOME': str(work / 'config'),
            'XDG_CACHE_HOME': str(work / 'cache'),
            'XDG_DATA_HOME': str(work / 'data'),
        },
    )
    assert result.returncode == 0, (
        'The production app must show the recorded fit state through open and Save:\n'
        + result.stdout
        + result.stderr
    )


@pytest.mark.parametrize(('mode', 'edit'), [case for case in CASES if case[1] != 'sigma'])
def test_app_save_preserves_the_previous_fit(tmp_path, mode, edit):
    root = make_project(tmp_path / 'project', mode)
    bank = bank_of(mode, edit)
    initial, changed = admitted_pair(root, mode, edit) if edit == 'points' else (None, None)
    if initial is not None:
        exclude_on_disk(experiment_file(root, bank), mode, initial)
    app_case(
        tmp_path / 'ui',
        root,
        'edit',
        before=str(tmp_path / 'first-fit'),
        after=str(tmp_path / 'after-edit'),
        mode=mode,
        edit=edit,
        bank=bank,
        index=int(mode in {'joint', 'independent'} and bank == 'lab'),
        initial=initial,
        changed=changed,
    )
    assert fit_files(tmp_path / 'after-edit') == fit_files(tmp_path / 'first-fit'), (
        'The app must preserve the record and both CSVs while the edit is still in effect'
    )
    assert fit_files(root) == fit_files(tmp_path / 'first-fit'), (
        'Every app Save must keep the original fit record and both CSVs byte for byte'
    )


@pytest.mark.parametrize(
    ('route', 'mode', 'edit'),
    [(route, *case) for route in ('python', 'cli') for case in CASES]
    + [('app', mode, edit) for mode, edit in CASES if edit == 'sigma'],
)
def test_app_reopens_fit_after_each_save_route(tmp_path, route, mode, edit):
    root = make_project(tmp_path / 'project', mode)
    if edit == 'points':
        initial, changed = admitted_pair(root, mode, edit)
        exclude_on_disk(experiment_file(root, bank_of(mode, edit)), mode, initial)
    else:
        changed = None
    if route == 'app':
        app_case(tmp_path / 'fit', root, 'fit')
    else:
        first_fit(root, route)
    captured = fit_files(root)
    edit_on_disk(root, mode, edit, changed)
    if route == 'app':
        app_case(tmp_path / 'save', root, 'save', outdated=edit != 'settings')
    else:
        ordinary_save(root, route)
        app_case(tmp_path / 'open', root, 'open', outdated=edit != 'settings')
    assert fit_files(root) == captured, (
        'The reopened result must retain the original fit record and both published tables'
    )
    if edit == 'weight':
        select_weight(root, WEIGHTS['lab'])
        app_case(tmp_path / 'restored', root, 'open', outdated=False)


@pytest.mark.parametrize('mode', ['single', 'joint', 'independent'])
def test_app_opens_legacy_record_and_refit_adds_identity(tmp_path, mode):
    root = make_project(tmp_path / 'project', mode)
    app_case(tmp_path / 'first-fit', root, 'fit')
    without_identity(root)
    if mode == 'joint':
        select_weight(root, 3.25)
    before = fit_files(root)
    app_case(tmp_path / 'legacy', root, 'legacy')
    assert fit_files(root) == before, 'The app must preserve the figures of a legacy fit on Save'
    app_case(tmp_path / 'next-fit', root, 'fit')
    expected = weights_for(mode)
    if mode == 'joint':
        expected['lab'] = 3.25
    identity(root, expected)
