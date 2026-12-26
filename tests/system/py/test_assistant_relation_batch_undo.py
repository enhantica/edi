# SPDX-License-Identifier: BSD-3-Clause
"""Relations the assistant adds in one call are one step of Undo and Redo."""

import json
import shutil

from tests.system.py.test_e11_t5_dev_native_integration import (  # noqa: F401 - pytest fixtures
    ROOT,
    frozen_actor_probe,
    main_actor,
    qml,
    tool_call,
)


def relations(actor):
    actor.command('inspect')
    actor.until(lambda row: not row['ui']['project']['calculating'])
    project = actor.last['ui']['project']
    return project['aliases'], project['constraints']


def add(actor, count, path):
    call = tool_call(
        'add_relations',
        f'relations-{count}',
        aliases=[{'id': 'added_cell', 'path': path}],
        constraints=[
            {'id': 'added_first', 'expression': 'added_cell = a + 5.873', 'enabled': False},
            {'id': 'added_second', 'expression': 'added_cell = a + 6.125', 'enabled': False},
        ],
    )
    if count == 1:
        actor.configure_turns([[call]])
        actor.connect()
    else:
        actor.append_turn([call])
    actor.request('Add these relations.')
    actor.until(lambda row: len(actor.responses()) == count and row['ui']['state'] == 'idle')
    return actor.responses()[-1]['result']


def test_a_batch_of_relations_is_one_step_and_a_repeated_call_adds_none(main_actor, tmp_path):  # noqa: F811 - the pytest fixture
    actor = main_actor([[]], show_actions=False)
    project = tmp_path / 'project'
    shutil.copytree(ROOT / 'tests/fixtures/constraint_expressions/project', project)
    assert actor.command('open', path=str(project))['reply']['opened'], 'The project must open'
    before = relations(actor)
    assert not qml(actor, 'Session.project.canUndo'), 'An opened project has nothing to undo'
    path = next(
        row['path']
        for row in actor.last['ui']['project']['parameters']
        if row['category'] == 'cell' and row['field'] == 'length_a'
    )
    first = add(actor, 1, path)
    assert first['success'], f'The relations must be added: {json.dumps(first)}'
    added = relations(actor)
    assert len(added[1]) == len(before[1]) + 2, 'Both relations of the call must be there'
    add(actor, 2, path)
    assert relations(actor) == added, 'The same call again must change nothing'
    actor.command('undo')
    assert relations(actor) == before, (
        'One Undo must take back the whole batch, so the repeated call made no step'
    )
    assert not qml(actor, 'Session.project.canUndo'), 'The batch must have been the only step'
    qml(actor, '(function(){Session.project.redo();return true;})()')
    assert relations(actor) == added, 'Redo must bring back the name and both relations'
