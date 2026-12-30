# SPDX-License-Identifier: BSD-3-Clause
"""The Assistant can show an ordinary sidebar edit at different window sizes."""

import json
import os
import shutil
import sys

import pytest

from tests.system.app import test_visible_staged_fit as shown
from tests.system.py import test_e11_t5_dev_native_integration as native

pytestmark = pytest.mark.skipif(sys.platform != 'linux', reason='Uses the Linux desktop probe')

WATCH_EDIT = r"""
(function () {
    const assistant = Session.assistant;
    const watch = Qt.createQmlObject('import QtQml; QtObject { property var log }', window);
    watch.objectName = 'lowWindowEditObserver';
    watch.log = {wheels: [], openings: [], presses: []};
    const sideBars = [];
    const fields = [];
    let approach = null;

    function bounds(item) {
        const first = item.mapToItem(null, 0, 0);
        const last = item.mapToItem(null, item.width, item.height);
        return [first.x, first.y, last.x, last.y];
    }
    function viewport(item) {
        if (!item)
            return null;
        for (let parent = item.parent; parent; parent = parent.parent) {
            if (parent.groups !== undefined && parent.openGroup !== undefined)
                return parent;
        }
        return null;
    }
    function occupancy() {
        return testAppObjects.snapshot().find(item => {
            if (item.objectName !== 'atomSite.occupancy.0' || !item.visible || !item.enabled)
                return false;
            const sideBar = viewport(item);
            return sideBar && sideBar.openGroup
                && sideBar.openGroup.objectName === 'group.atom_site'
                && sideBar.openGroup.onScreen;
        });
    }
    function overlaps(a, b) {
        return a[0] < b[2] - 0.5 && b[0] < a[2] - 0.5
            && a[1] < b[3] - 0.5 && b[1] < a[3] - 0.5;
    }
    function contained(a, b) {
        return a[0] >= b[0] - 0.5 && a[1] >= b[1] - 0.5
            && a[2] <= b[2] + 0.5 && a[3] <= b[3] + 0.5;
    }
    function view(item) {
        const sideBar = viewport(item);
        const field = bounds(item);
        const clips = [[0, 0, window.width, window.height]];
        let below = null;
        for (let parent = item.parent; parent; parent = parent.parent) {
            if (parent.clip)
                clips.push(bounds(parent));
            if (parent.headerItem && parent.headerItem.visible)
                clips.push([0, bounds(parent.headerItem)[3], window.width, window.height]);
            if (parent.pageName === 'structure' && parent.mainArea)
                below = bounds(sideBar)[1] >= bounds(parent.mainArea)[3] - 0.5;
        }
        const titles = [];
        for (const group of sideBar.groups) {
            if (group.titleShade && group.titleShade.visible)
                titles.push(bounds(group.titleShade));
        }
        for (const line of sideBar.openGroup.parent.children) {
            if ((line.objectName === 'sideBar.lineAbove'
                    || line.objectName === 'sideBar.lineBelow') && line.visible) {
                const background = line.children.find(child => child.height > 1);
                if (background)
                    titles.push(bounds(background));
            }
        }
        return {field, clips, titles, below,
            fullyVisible: clips.every(clip => contained(field, clip))
                && titles.every(title => !overlaps(field, title))};
    }

    let point = null;
    function reaches(field, position) {
        const local = field.mapFromItem(null, position.x, position.y);
        return local.x >= 0 && local.x < field.width && local.y >= 0 && local.y < field.height;
    }
    assistant.actionPointerMoved.connect(position => {
        point = position;
        const field = occupancy();
        if (!field)
            return;
        const sideBar = viewport(field);
        if (!sideBars.includes(sideBar)) {
            sideBars.push(sideBar);
            const wheel = Qt.createQmlObject(
                'import QtQuick; WheelHandler { target: null; blocking: false }', sideBar);
            wheel.wheel.connect(event => {
                if (viewport(occupancy()) !== sideBar || watch.log.openings.length)
                    return;
                approach = null;
                watch.log.wheels.push({
                    delta: event.angleDelta.y || event.pixelDelta.y, contentY: sideBar.contentY,
                });
            });
        }
        if (!fields.includes(field)) {
            fields.push(field);
            field.popupOpenChanged.connect(() => {
                if (field.popupOpen && occupancy() === field)
                    watch.log.openings.push({approach, onOpen: view(field)});
            });
        }
        if (!field.popupOpen && reaches(field, position))
            approach = view(field);
    });
    assistant.actionPointerHidden.connect(() => { point = null; });
    assistant.actionPointerPressed.connect(() => {
        const field = occupancy();
        if (field && point && reaches(field, point))
            watch.log.presses.push({approach, onPress: view(field)});
    });
    return true;
})()
"""

OBSERVATION = (
    "testAppObjects.snapshot().find(item => item.objectName === 'lowWindowEditObserver').log"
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
        assert native.qml(actor, WATCH_EDIT), f'{size}: Observe the real sidebar wheel and press'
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
        (folder / 'sidebar-edit.json').write_text(
            json.dumps({'window': [width, height], 'reply': result, **recorded}, indent=2) + '\n'
        )
        message = f'{size}: {result["value"].get("message")}; wheel {recorded["wheels"]}'
        directions = {wheel['delta'] > 0 for wheel in recorded['wheels'] if wheel['delta']}
        assert len(directions) <= 1, (
            f'{message}: The wheel must not reverse over the occupancy field'
        )
        assert result['success'] and 'Genuine widget input completed' in result['value'].get(
            'message', ''
        ), f'{message}: The shown edit must finish through the visible editor'
        # A shown numeric edit points at its cell, then opens its original editor. Observe
        # the last position before it opens and before any press addressed to the cell.
        openings = recorded['openings']
        assert openings and all(
            opening['approach']
            and opening['approach']['fullyVisible']
            and opening['onOpen']['fullyVisible']
            for opening in openings
        ), f'{size}: The full occupancy field must be clear of the sidebar titles before opening'
        assert all(
            press['approach']
            and press['approach']['fullyVisible']
            and press['onPress']['fullyVisible']
            for press in recorded['presses']
        ), f'{size}: An occupancy field press must follow a fully visible approach'
        assert all(opening['approach']['below'] is (width == 800) for opening in openings), (
            f'{size}: The compact sidebar is below the page, the wide sidebar beside it'
        )
        assert native.qml(
            actor,
            "testAppObjects.snapshot().some(item => item.objectName === 'atomSite.occupancy.0'"
            ' && item.visible && item.item && Math.abs(item.item.value - 0.73) < 1e-9)',
        ), f'{size}: The visible occupancy field must contain the requested value'
    finally:
        actor.close()
