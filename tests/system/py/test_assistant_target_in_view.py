# SPDX-License-Identifier: BSD-3-Clause
"""The assistant uses a control that came into view by itself, without a scroll."""

import json
import shutil

import pytest

from tests.system.py.test_e11_t5_dev_native_integration import (  # noqa: F401 - pytest fixtures
    ROOT,
    control_expression,
    frozen_actor_probe,
    main_actor,
    native_result,
    qml,
    tool_call,
    wait_positive_tab,
)

WATCH = 'test.scrollWatch'
# The pointer arrives over the sidebar before the wheel turns there. The button is then still below
# the edge, and a taller window brings it into view before the wheel can.
START_WATCH = """(() => {
    const watch = Qt.createQmlObject(
        'import QtQuick; Item { objectName: "WATCH"; visible: false; property var hidden: null;'
        + ' property var scrolls: [] }', window.contentItem);
    Session.assistant.actionPointerMoved.connect(() => {
        const button = watch.hidden ? null : BUTTON;
        if (!button || !button.visible)
            return;
        let list = button.parent;
        while (list && !(Number.isFinite(list.contentY) && Number.isFinite(list.contentHeight)))
            list = list.parent;
        watch.hidden = {bottom: button.mapToItem(list, 0, button.height).y, edge: list.height};
        list.contentYChanged.connect(() => {
            watch.scrolls = watch.scrolls.concat([list.contentY]);
        });
        if (GROW)
            window.height = Screen.desktopAvailableHeight;
    });
    return true;
})()"""


@pytest.mark.parametrize('grow', [True, False], ids=['window grows', 'window stays'])
def test_assistant_scrolls_only_while_the_button_is_out_of_view(
    main_actor,  # noqa: F811
    tmp_path,
    grow,
):
    project = tmp_path / 'project'
    shutil.copytree(ROOT / 'tests/fixtures/constraint_expressions/project', project)
    actor = main_actor([[]], show_actions=True)
    assert actor.command('open', path=str(project))['reply']['opened'], 'The project must open'
    actor.until(lambda row: not row['ui']['project']['calculating'])
    qml(actor, '(() => { window.height = window.minimumHeight; return true; })()')
    wait_positive_tab(actor, 'appBar.tab.experiment')
    actor.command('click', name='appBar.tab.experiment')
    # A pinned group stays open above Background, so the Append button opens below the edge.
    instrument = control_expression('group.instrument')
    actor.until(lambda _row: qml(actor, f'{instrument} !== null'))
    qml(
        actor,
        f"""(() => {{
        const group = {instrument};
        group.togglePin();
        group.collapsed = false;
        return true;
    }})()""",
    )
    actor.until(lambda _row: qml(actor, f'{instrument}.pinned && !{instrument}.collapsed'))
    bank = actor.last['ui']['project']['backgrounds'][0]
    assert [point['id'] for point in bank['points']] == ['left', 'right'], (
        'The project starts with its two background points'
    )
    added = {'id': 'middle', 'position': 60, 'intensity': 6, 'free': False}
    actor.configure_turns([
        [tool_call('edit_background', 'one', experiment=bank['id'], operation='add', **added)]
    ])
    actor.connect()
    start = START_WATCH.replace('WATCH', WATCH).replace('GROW', json.dumps(grow))
    qml(actor, start.replace('BUTTON', control_expression('background.append')))
    actor.request('Add a background point.')
    actor.until(
        lambda row: bool(actor.responses()) and row['ui']['state'] == 'idle',
        visible_progress=True,
        seconds=30,
    )
    watch = control_expression(WATCH)
    seen = qml(actor, f'({{hidden: {watch}.hidden, scrolls: {watch}.scrolls}})')
    assert seen['hidden'] and seen['hidden']['bottom'] > seen['hidden']['edge'], (
        'The button must lie below the edge when the pointer is ready to scroll'
    )
    assert (seen['scrolls'] == []) is grow, (
        'The sidebar scrolls to a button below its edge, and stays still once it is in view'
    )
    result = native_result(actor.responses()[0])
    assert result['complete'], 'The point and its values must all be set'
    # Two turns of the wheel can outlast the assistant's own limit on a slow machine; it then adds
    # the point without the visible press. That may not happen to a button already in view.
    assert not grow or 'ran without the visible click' not in result['message'], (
        'A button that came into view by itself must be pressed where it is'
    )
    points = actor.command('inspect')['ui']['project']['backgrounds'][0]['points']
    after = [(point['id'], point['position'], point['intensity']) for point in points]
    assert after == [('left', 20, 3), ('middle', 60, 6), ('right', 100, 9)], (
        'One press adds one point, and the other two keep their values'
    )
