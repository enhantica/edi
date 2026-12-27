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
    project = tmp_path / 'project'
    shutil.copytree(ROOT / 'tests/fixtures/constraint_expressions/project', project)
    for file in project.rglob('*.edi'):
        text = re.sub(r'(?m)^A(?=\s)', name, file.read_text(encoding='utf-8'))
        file.write_text(text.replace('atom_site.A.', f'atom_site.{name}.'), encoding='utf-8')
    actor = main_actor([[]], show_actions=True)
    if width != 1280:
        actor.command('resize', width=width)
    assert actor.command('open', path=str(project))['reply']['opened'], 'The project must open'
    actor.until(lambda row: not row['ui']['project']['calculating'])
    path = next(
        row['path']
        for row in actor.last['ui']['project']['parameters']
        if row['path'].endswith('.occupancy') and name in row['path']
    )
    actor.configure_turns([
        [tool_call('set_parameters', 'one', values=[{'path': path, 'value': 0.77}])]
    ])
    actor.connect()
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
        if (row.get('payload') or {}).get('ediTool') == 'set_parameters'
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
    fallback = not (field[0]['fully_exposed'] and field[0]['input_reachable'])
    assert ('a step was done without showing it' in activity[0]['text']) is fallback, (
        'The chat row must disclose the fallback when the narrow table covers the occupancy cell'
    )
    message = result.get('message', '')
    assert ('ran without the visible click' in message) is fallback, (
        'The answer must disclose whether the edit ran without a visible click'
    )
    if fallback:
        assert 'did not answer within 10 s' in message, (
            'The answer must explain why the occupancy control could not be shown'
        )
