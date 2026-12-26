# SPDX-License-Identifier: BSD-3-Clause
"""An offline assistant tool call must obey native Save as destination rules."""

import re
import shutil

import pytest

from tests.integration.app.test_assistant_misfit_workflow import replies
from tests.integration.app.test_desktop_save_collision import snapshot
from tests.system.py import test_e11_t5_dev_native_integration as native

frozen_actor_probe = native.frozen_actor_probe

NOTE = b'These outside notes do not belong to the assistant.\n'


@pytest.fixture(scope='module')
def assistant_saves(request, tmp_path_factory, frozen_actor_probe):
    root = tmp_path_factory.mktemp('assistant-save-collisions')
    source = root / 'source'
    shutil.copytree(native.ROOT / 'tests/fixtures/report_context/joint', source)
    (source / 'save-notes').mkdir()
    (source / 'save-notes' / 'notes.txt').write_bytes(NOTE)
    (source / 'save-empty').mkdir(mode=0o750)
    lifecycle = native.main_actor.__wrapped__(root, frozen_actor_probe)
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
    before = snapshot(destination)
    prior = len(actor.responses())
    actor.append_turn([
        native.tool_call('save_project', collision, destination='fresh', name=destination.name),
    ])
    actor.request('Save the current project under the requested name.')
    actor.until(lambda row: len(actor.responses()) > prior and row['ui']['state'] == 'idle')
    return destination, before, replies(actor)[collision]


@pytest.mark.parametrize('collision', ['notes', 'empty', 'new'])
def test_assistant_save_as_preserves_an_external_destination(assistant_saves, collision):
    destination, before, result = assistant_saves[collision]
    project = destination / 'project.edi'
    if collision != 'new':
        assert snapshot(destination) == before and not project.exists(), (
            'A refused assistant Save as preserves the same directory, permissions and files'
        )
        assert not result['success'] and re.search(
            r'(choose|pick|supply|try|use).*(another|different|fresh|new) name',
            result['value']['message'],
            re.IGNORECASE,
        ), 'The assistant must refuse an occupied destination and ask for another name'
    else:
        assert result['success'] and project.is_file(), (
            'The assistant saves into a new name with real project bytes'
        )
