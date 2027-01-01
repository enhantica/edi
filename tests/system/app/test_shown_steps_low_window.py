# SPDX-License-Identifier: BSD-3-Clause
"""The Assistant can show an ordinary sidebar edit at different window sizes."""

import json
import os
import shutil
import sys

import pytest

from tests.system.app import test_visible_staged_fit as shown
from tests.system.py import test_e11_t5_dev_native_integration as native

pytestmark = pytest.mark.skipif(
    sys.platform != 'linux',
    reason='Exact window sizes require the qualified Linux offscreen actor',
)

WATCH_EDIT = r"""
(function () {
    const assistant = Session.assistant;
    const objects = () => testAppObjects.snapshot();
    function parentWith(item, matches) {
        for (let parent = item.parent; parent; parent = parent.parent) {
            if (matches(parent))
                return parent;
        }
        return null;
    }
    const structurePage = item => parentWith(item, parent => parent.pageName === 'structure');
    const loader = objects().find(item =>
        item.objectName === 'sideBar.content.basic' && structurePage(item));
    const sidebar = loader?.item;
    if (!sidebar || sidebar.contentY === undefined)
        return false;
    const page = structurePage(loader);

    const watch = Qt.createQmlObject('import QtQml; QtObject { property var read }', window);
    watch.objectName = 'lowWindowEditObserver';
    const positions = [sidebar.contentY];
    let field = null, point = null, approach = null, pressClear = null, opening = null;
    sidebar.contentYChanged.connect(() => {
        positions.push(sidebar.contentY);
        approach = null;
    });

    function occupancy() {
        return objects().find(item => item.objectName === 'atomSite.occupancy.0'
            && item.visible && item.enabled && parentWith(item, parent => parent === sidebar)
            && sidebar.openGroup?.objectName === 'group.atom_site' && sidebar.openGroup.onScreen);
    }
    const rect = item => item.mapToItem(null, 0, 0, item.width, item.height);
    function view(item) {
        const fieldBox = rect(item);
        const clips = [Qt.rect(0, 0, window.width, window.height)];
        for (let parent = item.parent; parent; parent = parent.parent) {
            if (parent.clip)
                clips.push(rect(parent));
            if (parent.headerItem?.visible) {
                const top = rect(parent.headerItem).bottom;
                clips.push(Qt.rect(0, top, window.width, window.height - top));
            }
        }
        const shades = sidebar.groups.map(group => group.titleShade);
        for (const row of sidebar.openGroup.parent.children) {
            if (['sideBar.lineAbove', 'sideBar.lineBelow'].includes(row.objectName) && row.visible)
                shades.push(row.children.find(child => child.height > 1));
        }
        const titles = shades.filter(shade => shade?.visible).map(rect);
        return {field: fieldBox, clips, titles,
            fullyVisible: clips.every(clip =>
                fieldBox.x >= clip.x - 0.5 && fieldBox.y >= clip.y - 0.5
                && fieldBox.right <= clip.right + 0.5 && fieldBox.bottom <= clip.bottom + 0.5)
                && !titles.some(title =>
                    fieldBox.x < title.right - 0.5 && title.x < fieldBox.right - 0.5
                    && fieldBox.y < title.bottom - 0.5 && title.y < fieldBox.bottom - 0.5)};
    }
    function reaches(item, position) {
        const local = item.mapFromItem(null, position.x, position.y);
        return local.x >= 0 && local.x < item.width && local.y >= 0 && local.y < item.height;
    }
    assistant.actionPointerMoved.connect(position => {
        point = position;
        const current = occupancy();
        if (!current || opening)
            return;
        if (field !== current) {
            field = current;
            approach = pressClear = null;
            current.popupOpenChanged.connect(() => {
                if (!opening && current.popupOpen && occupancy() === current)
                    opening = {approach, pressClear, at: view(current),
                        alone: rect(sidebar).width > rect(page).width / 2,
                        size: [window.width, window.height]};
            });
        }
        if (reaches(current, position))
            approach = view(current);
    });
    assistant.actionPointerHidden.connect(() => { point = null; });
    assistant.actionPointerPressed.connect(() => {
        if (!opening && point && field && occupancy() === field && reaches(field, point))
            pressClear = pressClear !== false
                && Boolean(approach?.fullyVisible && view(field).fullyVisible);
    });
    watch.read = () => {
        const cell = occupancy();
        return {positions, opening, shown: cell && {
            text: cell.displayText, value: cell.item?.value, closed: !cell.popupOpen,
            exposed: view(cell).fullyVisible
                && cell.contentWidth <= cell.width - cell.leftPadding - cell.rightPadding + 0.5,
        }};
    };
    return true;
})()
"""

OBSERVATION = (
    "testAppObjects.snapshot().find(item => item.objectName === 'lowWindowEditObserver').read()"
)


def reverses(positions):
    # Compare against extrema so several small steps back still count as a reversal.
    low = high = positions[0]
    rose = fell = False
    for y in positions:
        rose |= y > low + 0.5
        fell |= y < high - 0.5
        low, high = min(low, y), max(high, y)
    return rose and fell


def clear_at_input(receipt):
    return (
        receipt
        and (receipt['approach'] or {}).get('fullyVisible')
        and receipt['at']['fullyVisible']
    )


@pytest.mark.parametrize(
    ('width', 'height'),
    [(800, 640), (800, 765), (800, 800), (800, 845), (1400, 1000)],
    ids=['800x640', '800x765', '800x800', '800x845', '1400x1000'],
)
def test_shown_sidebar_edit_is_reached_without_wheel_reversal(tmp_path, width, height):
    # One atom with no experiment gives the sidebar geometry before the measured data is loaded.
    project = tmp_path / 'project'
    shutil.copytree(
        native.ROOT / 'tests/fixtures/background_estimate/projects/hrpt',
        project,
        ignore=shutil.ignore_patterns('analysis', 'experiments'),
    )
    folder = tmp_path / 'actor'
    folder.mkdir()
    call_id = 'shown-atom-occupancy'
    call = native.tool_call(
        'set_parameters',
        call_id,
        values=[{'path': 'structure.atom_sites[Si].occupancy', 'value': 0.73}],
    )
    actor = native.MainActor(
        os.environ.get('EDI_ASSISTANT_UI_PROBE', str(shown.PROBE)),
        folder,
        {'turns': [[call]], 'final_text': native.FINAL},
        True,
    )
    try:
        size = f'{width}x{height}'
        assert native.qml(
            actor,
            f'(() => {{ window.width = {width}; window.height = {height}; return true; }})()',
        ), f'{size}: Set the original window dimensions'
        assert actor.command('open', path=str(project))['reply']['opened'], (
            f'{size}: Open the ordinary fixture with one editable atom'
        )
        actor.connect()
        assert native.qml(actor, '[window.width, window.height]') == [width, height], (
            f'{size}: The original window must have the requested dimensions'
        )
        assert native.qml(
            actor,
            "testAppObjects.snapshot().some(item => item.objectName === 'assistant.showActions'"
            ' && item.visible && item.checked)',
        ), f'{size}: Show actions must be on in the actual Assistant'
        assert native.qml(actor, WATCH_EDIT), (
            f'{size}: Observe the real sidebar position before the shown request'
        )
        actor.request('Set the Si atom occupancy to 0.73.')
        result = shown.await_playback(
            actor,
            lambda host: (
                shown.replies(host).get(call_id)
                if host.trace.with_suffix('.sent.jsonl').exists()
                else None
            ),
            seconds=45,
        )
        recorded = native.qml(actor, OBSERVATION)
        if result['success'] and recorded['shown'] and not recorded['shown']['closed']:
            # The edit is committed. Dismiss its popup to read the cell the user returns to.
            actor.command('manual_key', key='escape')
            actor.until(lambda _row: native.qml(actor, OBSERVATION + '.shown?.closed'))
            recorded['shown'] = native.qml(actor, OBSERVATION + '.shown')
        (folder / 'sidebar-edit.json').write_text(
            json.dumps({'window': [width, height], 'reply': result, **recorded}, indent=2) + '\n'
        )
        message = f'{size}: {result["value"].get("message")}; sidebar {recorded["positions"]}'
        assert recorded['positions'] and not reverses(recorded['positions']), (
            f'{message}: The sidebar position must not reverse during the shown edit'
        )
        assert result['success'] and 'Genuine widget input completed' in result['value'].get(
            'message', ''
        ), f'{message}: The shown edit must finish through the visible editor'
        opening = recorded['opening']
        assert clear_at_input(opening), (
            f'{size}: The full occupancy field must be clear of the sidebar titles before opening'
        )
        assert opening['pressClear'] is not False, (
            f'{size}: An occupancy field press must follow a fully visible approach'
        )
        # ADR-0103: a narrow window shows the sidebar over the whole page (W7); beside the main view
        # it takes at most half of it (W3).
        assert opening['size'] == [width, height] and opening['alone'] is (width == 800), (
            f'{size}: The editor opens at the requested size, the sidebar alone in a narrow window'
        )
        displayed = recorded['shown']
        assert displayed and displayed['value'] == pytest.approx(0.73, abs=1e-9, rel=0), (
            f'{size}: The model stores the requested occupancy after the shown edit'
        )
        assert displayed['closed'] and displayed['exposed'] and displayed['text'] == '0.73', (
            f'{size}: The exposed, closed occupancy field displays 0.73, got {displayed}'
        )
    finally:
        actor.close()
