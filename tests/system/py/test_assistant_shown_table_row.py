# SPDX-License-Identifier: BSD-3-Clause
"""The assistant sets an occupancy and reports when the table cannot show the edit."""

import json
import re
import shutil

import pytest

from tests.system.py.test_e11_t5_dev_native_integration import (  # noqa: F401 - pytest fixtures
    ROOT,
    frozen_actor_probe,
    main_actor,
    tool_call,
)

LONG = 'Si_tetrahedral_site_number_1_of_the_lower_layer'


@pytest.mark.parametrize('width', [360, 1280])
@pytest.mark.parametrize('name', ['Si1', 'O1_apical1', LONG], ids=['short', 'ten', 'long'])
def test_a_value_in_a_table_row_is_set_in_view(main_actor, tmp_path, name, width):  # noqa: F811 - the pytest fixture
    narrow = width == 360
    label = f'{LONG}_{name}' if narrow else name
    project = tmp_path / 'project'
    shutil.copytree(ROOT / 'tests/fixtures/constraint_expressions/project', project)
    for file in project.rglob('*.edi'):
        text = re.sub(r'(?m)^A(?=\s)', label, file.read_text(encoding='utf-8'))
        file.write_text(text.replace('atom_site.A.', f'atom_site.{label}.'), encoding='utf-8')
    actor = main_actor([[]], show_actions=True)
    assert actor.command('open', path=str(project))['reply']['opened'], 'The project must open'
    actor.until(lambda row: not row['ui']['project']['calculating'])
    path = next(
        row['path']
        for row in actor.last['ui']['project']['parameters']
        if row['path'].endswith('.occupancy') and label in row['path']
    )
    actor.configure_turns([
        [tool_call('set_parameters', 'one', values=[{'path': path, 'value': 0.77}])]
    ])
    actor.connect()
    if narrow:
        actor.command('resize', width=width)
    actor.command('clear_ui_sequence')
    actor.request('Set the occupancy to 0.77.')
    actor.until(
        lambda row: bool(actor.responses()) and row['ui']['state'] == 'idle',
        visible_progress=True,
        seconds=20,
    )
    reply = actor.responses()[0]['result']
    assert reply['success'], 'The value must be set even if its control cannot be shown'
    result = json.loads(reply['contentItems'][0]['text'])
    ui = actor.command('inspect')['ui']
    value = next(row['value'] for row in ui['project']['parameters'] if row['path'] == path)
    assert value == pytest.approx(0.77), 'The occupancy must be 0.77 in the open project'
    activity = [
        row
        for row in ui['messages']
        if row.get('kind') == 'activity'
        and (row.get('payload') or {}).get('id') == 'one'
        and (row.get('payload') or {}).get('tool') == 'set_parameters'
    ]
    assert len(activity) == 1 and activity[0]['status'] == 'completed', (
        'The chat must show one completed occupancy edit'
    )
    field = [
        item
        for item in ui['controls']
        if item['name'] == 'atomSite.occupancy.0' and item['visible']
    ]
    assert len(field) == 1, 'The edit must leave the original Occupancy cell on the Structure page'
    assert (field[0]['fully_exposed'] and field[0]['input_reachable']) is not narrow, (
        'The wide control is reachable and the narrow fixture keeps its occupancy cell clipped'
    )
    applied = 'app: set atomSite.occupancy.0.popup.value = 0.77'
    native_log = (actor.folder / 'host.stderr').read_text(encoding='utf-8')
    message = result.get('message', '')
    assert (applied in native_log) is not narrow, (
        'Only the wide case commits 0.77 through the real occupancy popup editor'
    )
    if not narrow:
        assert 'Genuine widget input completed' in message and any(
            row['kind'] == 'pointer_pressed' and not row['assistant_visible']
            for row in ui['ui_sequence']
        ), 'The wide edit completes on the native visible pointer route'
    assert ('ran without the visible click' in message) is narrow, (
        'The answer explicitly discloses a fallback in the narrow case'
    )
    if narrow:
        assert 'did not answer within 10 s' in message, (
            'The answer must explain why the occupancy control could not be shown'
        )
    assert ('a step was done without showing it' in activity[0]['text']) is narrow, (
        'The chat row explicitly discloses a fallback in the narrow case'
    )
