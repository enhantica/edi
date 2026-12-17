# SPDX-License-Identifier: BSD-3-Clause
"""An offline assistant tool call must obey native Save as destination rules."""

import shutil

import pytest

from tests.integration.app.test_assistant_misfit_workflow import replies
from tests.system.py import test_e11_t5_dev_native_integration as native

NOTE = b'These outside notes do not belong to the assistant.\n'


@pytest.fixture(scope='module')
def assistant_saves(request, tmp_path_factory):
    root = tmp_path_factory.mktemp('assistant-save-collisions')
    source = root / 'source'
    shutil.copytree(native.ROOT / 'tests/fixtures/report_context/joint', source)
    (source / 'save-notes').mkdir()
    (source / 'save-notes' / 'notes.txt').write_bytes(NOTE)
    (source / 'save-empty').mkdir()
    lifecycle = native.main_actor.__wrapped__(root)
    create = next(lifecycle)
    try:
        actor = create([])
        actor.connect()
        observed = {}
        for node in request.session.items:
            if node.module is request.module:
                collision = node.callspec.params['collision']
                observed[collision] = exercise_save(actor, source, collision)
        return observed
    finally:
        next(lifecycle, None)


def exercise_save(actor, source, collision):
    destination = source / f'save-{collision}'
    assert actor.command('open', path=str(source))['reply']['opened'], (
        'Each offline tool call starts with the same independently authored source project'
    )
    actor.until(lambda row: not row['ui']['project']['calculating'])
    prior = len(actor.responses())
    actor.append_turn([
        native.tool_call('save_project', collision, destination='fresh', name=destination.name),
    ])
    actor.request('Save the current project under the requested name.')
    actor.until(lambda row: len(actor.responses()) > prior and row['ui']['state'] == 'idle')
    return destination, replies(actor)[collision]


@pytest.mark.parametrize('collision', ['notes', 'empty', 'new'])
def test_assistant_save_as_preserves_an_external_destination(assistant_saves, collision):
    destination, result = assistant_saves[collision]
    project = destination / 'project.edi'
    if collision == 'notes':
        assert (destination / 'notes.txt').read_bytes() == NOTE and not project.exists(), (
            'A refused assistant Save as preserves the existing note and writes no project'
        )
        assert not result['success'] and 'already exists' in result['value']['message'].lower(), (
            'The assistant must report the occupied Save as destination in plain words'
        )
    else:
        assert result['success'] and project.is_file(), (
            'The assistant saves into a new name or empty folder with real project bytes'
        )
