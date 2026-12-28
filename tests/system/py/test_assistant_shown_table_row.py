# SPDX-License-Identifier: BSD-3-Clause
"""The assistant sets an occupancy and reports when the table cannot show the edit."""

import json
import re
import shutil

import pytest

from tests.system.py.test_e11_t5_dev_native_integration import (  # noqa: F401 - pytest fixtures
    ROOT,
    control_expression,
    frozen_actor_probe,
    main_actor,
    qml,
    tool_call,
    wait_positive_tab,
)

LONG = 'Si_tetrahedral_site_number_1_of_the_lower_layer'
OCCUPANCY = 'atomSite.occupancy.0'


def visible_occupancy(ui):
    return [item for item in ui['controls'] if item['name'] == OCCUPANCY and item['visible']]


def clip_occupancy(actor):
    wait_positive_tab(actor, 'appBar.tab.structure')
    actor.command('click', name='appBar.tab.structure')
    actor.until(
        lambda row: any(
            item['name'] == 'group.atom_site' and item['visible'] for item in row['ui']['controls']
        )
    )
    group = control_expression('group.atom_site')
    qml(actor, f'{group}.collapsed = false')
    actor.until(lambda row: bool(visible_occupancy(row['ui'])))
    # ADR-0103 lets the name give up width. Narrow the actual viewport for the fallback witness.
    table = control_expression('atomSites.list')
    assert qml(
        actor,
        f"""(() => {{
        const table = {table};
        table.clip = true;
        table.width = 1;
        table.forceLayout();
        return table.clip && table.width === 1;
    }})()""",
    ), 'The real table has a deliberately clipped viewport for the fallback case'
    actor.until(
        lambda row: any(
            not (field['fully_exposed'] and field['input_reachable'])
            for field in visible_occupancy(row['ui'])
        )
    )


def open_activity_details(actor, messages, activity):
    index = messages.index(activity)
    view = control_expression('assistant.messages')
    qml(actor, f'{view}.positionViewAtIndex({index}, ListView.Center)')
    opened = actor.command(
        'message_input', row_id=activity['id'], name='assistant.activity.toggle', action='click'
    )['reply']
    assert opened['reached'] and opened['same_row_after'] and opened['same_window_after'], (
        'The completed occupancy row opens through its own disclosure button'
    )
    row_id = json.dumps(activity['id'])
    return qml(
        actor,
        f"""(() => {{
            const details = testAppObjects.snapshot().filter(item => {{
                if (item.objectName !== 'assistant.activity.details' || !item.visible)
                    return false;
                for (let parent = item.parent; parent; parent = parent.parent) {{
                    if (parent.rowId === {row_id})
                        return true;
                }}
                return false;
            }});
            return details.length === 1 ? details[0].text : null;
        }})()""",
    )


def set_occupancy_from_chat(make_actor, tmp_path, label, width, *, clipped=False):
    project = tmp_path / 'project'
    shutil.copytree(ROOT / 'tests/fixtures/constraint_expressions/project', project)
    for file in project.rglob('*.edi'):
        text = re.sub(r'(?m)^A(?=\s)', label, file.read_text(encoding='utf-8'))
        file.write_text(text.replace('atom_site.A.', f'atom_site.{label}.'), encoding='utf-8')
    actor = make_actor([[]], show_actions=True)
    assert actor.command('open', path=str(project))['reply']['opened'], 'The project must open'
    actor.until(lambda row: not row['ui']['project']['calculating'])
    path = f'structure.atom_sites[{label}].occupancy'
    values = {row['path']: row['value'] for row in actor.last['ui']['project']['parameters']}
    assert values.get(path) == pytest.approx(0.7), 'The authored atom starts at occupancy 0.7'
    actor.configure_turns([
        [tool_call('set_parameters', 'one', values=[{'path': path, 'value': 0.77}])]
    ])
    actor.connect()
    assert actor.command('resize', width=width)['ui']['width'] == width, (
        'The viewport is at the authored compact or wide width'
    )
    if clipped:
        clip_occupancy(actor)
    else:
        wait_positive_tab(actor, 'appBar.tab.project')
        assert not visible_occupancy(actor.command('click', name='appBar.tab.project')['ui']), (
            'The assistant starts away from the Occupancy editor and must reveal it'
        )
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
    field = visible_occupancy(ui)
    assert len(field) == 1, 'The edit must leave the original Occupancy cell on the Structure page'
    assert (field[0]['fully_exposed'] and field[0]['input_reachable']) is not clipped, (
        'Ordinary rows are reachable and the forced viewport keeps its occupancy cell clipped'
    )
    applied = 'app: set atomSite.occupancy.0.popup.value = 0.77'
    native_log = (actor.folder / 'host.stderr').read_text(encoding='utf-8')
    message = result.get('message', '')
    assert (applied in native_log) is not clipped, (
        'Only a reachable row commits 0.77 through the real occupancy popup editor'
    )
    if not clipped:
        assert 'Genuine widget input completed' in message and any(
            row['kind'] == 'pointer_pressed' and not row['assistant_visible']
            for row in ui['ui_sequence']
        ), 'The revealed editor completes the edit through native pointer input'
    assert ('ran without the visible click' in message) is clipped, (
        'The answer explicitly discloses a fallback for the clipped control'
    )
    if clipped:
        assert 'did not answer within 10 s' in message, (
            'The answer must explain why the occupancy control could not be shown'
        )
    details = open_activity_details(actor, ui['messages'], activity[0])
    assert isinstance(details, str), 'The opened occupancy row must show its details label'
    if clipped:
        assert (
            'Show actions could not show this click '
            '(atomSite.occupancy.0 did not answer within 10 s), '
            'so it ran without the visible click.'
        ) in details.splitlines(), 'The clipped occupancy details show the complete fallback note'
    else:
        assert 'so it ran without the visible click.' not in details, (
            'The reachable occupancy editor has no fallback note in its details'
        )


@pytest.mark.parametrize('width', [400, 1280], ids=['compact', 'wide'])
@pytest.mark.parametrize('name', ['Si1', 'O1_apical1', LONG], ids=['short', 'ten', 'long'])
def test_assistant_reveals_and_edits_occupancy(main_actor, tmp_path, name, width):  # noqa: F811
    set_occupancy_from_chat(main_actor, tmp_path, name, width)


def test_assistant_discloses_fallback_for_clipped_occupancy(main_actor, tmp_path):  # noqa: F811
    set_occupancy_from_chat(main_actor, tmp_path, LONG, 400, clipped=True)
