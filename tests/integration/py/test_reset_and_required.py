"""Owner-directed reset navigation and the scan-rule required toggle."""

import re

import pytest

from tests.integration.py.test_scan_app_contract import (
    block,
    item,
    javascript,
    property_value,
    source,
)
from tests.integration.py.test_status_columns import children, table_cells


def observe(*expressions):
    return javascript('console.log(JSON.stringify([' + ','.join(expressions) + ']));')


def reset_vector(body):
    return (
        '(()=>{let closed=0,reached=4;const Session={hasProject:true,'
        'closeProject:()=>{closed++;Session.hasProject=false;}};'
        'const AppState={Page:{Home:0,Project:1}};const EaGlobals={Vars:{appBarCurrentIndex:4}};'
        '(' + body + ')();return [Session.hasProject,'
        'EaGlobals.Vars.appBarCurrentIndex,reached,closed];})()'
    )


def reset_handler_vector(handler, guard, *, pending_text=False, settle_text=True):
    return (
        '(()=>{const observations=[];'
        'for(const project of [null,{modified:false},{modified:true}]){'
        'let resets=0,typed=0;const queued=[],questions=[];'
        'const Session={project,projectGeneration:()=>0};'
        'const Qt={callLater:action=>queued.push(action)};const settlements=[];'
        'let textEdit='
        + ('{settleEdit:action=>settlements.push(action)};' if pending_text else 'null;')
        + 'const AppState={reset:()=>resets++};'
        'const changesQuestion=action=>questions.push(action);'
        + 'const beforeChanges=()=>{typed+=1+10*(resets+queued.length+questions.length);};'
        + guard
        + ';AppState.afterChanges=afterChanges;(function(){'
        + handler
        + '})();const before=[resets,queued.length,questions.length];'
        + ('for(const action of settlements){textEdit=null;action();}' if settle_text else '')
        + 'for(const action of questions)Qt.callLater(action);'
        'for(const action of queued)action();'
        'observations.push([...before,resets,typed'
        + (',settlements.length' if pending_text else '')
        + ']);}'
        'return observations;})()'
    )


def test_reset_closes_the_project_and_returns_home():
    main = source('qml/Main.qml')
    handler = property_value(item(main, 'appBar.button.reset'), 'onClicked')
    guard = block(source('qml/Globals/AppState.qml'), 'function afterChanges(')
    body = block(source('qml/Globals/AppState.qml'), 'function reset(')
    damaged = (
        'AppState.reset()',
        'AppState.afterChanges(() => {})',
        'AppState.afterChanges(() => {AppState.reset();AppState.reset();})',
    )
    actual, pending, unsettled, reset, *controls = observe(
        reset_handler_vector(handler, guard),
        reset_handler_vector(handler, guard, pending_text=True),
        reset_handler_vector(handler, guard, pending_text=True, settle_text=False),
        reset_vector(body),
        *(reset_handler_vector(control, guard) for control in damaged),
    )
    expected = [[0, 1, 0, 1, 1], [0, 1, 0, 1, 1], [0, 0, 1, 1, 1]]
    assert actual == expected, (
        'Toolbar reset must first end the typing, wait for the shared unsaved-changes guard, '
        'then invoke the shared reset once after authorization or the queued turn'
    )
    assert all(control != expected for control in controls), (
        'The reset observer must reject guard bypass, a lost reset and duplicate resets'
    )
    assert pending == [[0, 0, 0, 1, 2, 1]] * 3, (
        'Reset waits for each pending Text edit to settle before the project-change guard runs; '
        'the guard starts again once the edit is settled, so the typing is ended a second time, '
        'both times before anything is asked, queued or reset'
    )
    assert unsettled == [[0, 0, 0, 0, 1, 1]] * 3, (
        'An unsettled Text edit prevents every queued or immediate Reset'
    )
    assert reset == [False, 0, 0, 1], (
        'Reset must close the current project once and restore Home as both the current '
        'and furthest reached page'
    )


@pytest.mark.parametrize('damage', ['project-page', 'open-project'])
def test_reset_observer_detects_wrong_destination_and_unclosed_project(damage):
    good = (
        'function reset(){Session.closeProject();reached=AppState.Page.Home;'
        'EaGlobals.Vars.appBarCurrentIndex=AppState.Page.Home;}'
    )
    damaged = (
        good.replace('AppState.Page.Home', 'AppState.Page.Project')
        if damage == 'project-page'
        else good.replace('Session.closeProject();', '')
    )
    clean_observation, damaged_observation = observe(reset_vector(good), reset_vector(damaged))
    assert clean_observation == [False, 0, 0, 1], (
        'The reset control must reach Home with no open project and one close'
    )
    assert damaged_observation != [False, 0, 0, 1], (
        'The reset observer must detect landing on Project or retaining an open project'
    )


def required_toggle_observations(button, component):
    icon = property_value(component, 'fontIcon')
    ink = property_value(component, 'iconColor')
    tooltip = property_value(button, 'ToolTip.text')
    handler = property_value(button, 'onClicked')
    target = re.search(r'(\w+)\.(\w+)\.setRequired', handler)
    assert target, 'The required button reaches the editable rule model'
    root, model = target.groups()
    return javascript(
        'const qsTr=text=>text;const calls=[];'
        'const EaStyle={Colors:{themeAccent:"accent",themeForegroundMinor:"minor",'
        'themeForegroundDisabled:"disabled"}};'
        f'const {root}={{{model}:{{setRequired:(...args)=>calls.push(args)}}}};'
        'const states=[[3,false,true],[5,true,true],[7,true,false]]'
        '.map(([index,required,enabled])=>{'
        'const row={index,model:{required}};'
        f'const on=({property_value(button, "on")});'
        f'if(enabled)(function(){{{handler}}})();'
        f'return [({icon}),({ink}),({tooltip}),'
        f'({property_value(component, "Accessible.checkable")}),'
        f'({property_value(component, "Accessible.checked")})];}});'
        'console.log(JSON.stringify([states,calls]));'
    )


def test_scan_rule_required_is_an_unlabelled_editable_icon_toggle():
    qml = source('qml/Pages/Analysis/SequentialExtractGroup.qml')
    header = block(qml, 'header:')
    toggles = [
        (index, kind, body)
        for index, (kind, body) in enumerate(table_cells(qml))
        if kind
        in {
            'EnableToggle',
            'EaComponents.TableViewButton',
            'EaComponents.ListViewButton',
            'IconCell',
        }
        and 'required' in body
    ]
    assert len(toggles) == 1, 'Each scan rule must have exactly one real required icon toggle'
    index, kind, button = toggles[0]
    assert kind == 'EnableToggle', 'The required column uses the shared enable toggle'
    headings = children(header, header.index('{') + 1, len(header) - 1)
    assert index < len(headings) and not re.search(r'\b(?:text|uid):', headings[index][1]), (
        'The header cell aligned with the required toggle is unlabelled'
    )
    component = block(source('qml/Components/EnableToggle.qml'), 'EaComponents.ListViewButton {')
    assert all(
        property_value(control, 'text', default='""') == '""' for control in (button, component)
    ), 'The required state must use icons without visible yes/no text'
    assert property_value(component, 'checkable') == 'false', (
        'The native click leaves the displayed state controlled by the editable model'
    )
    states, calls = required_toggle_observations(button, component)
    optional = 'Not required: a dataset whose file has no match leaves this column empty'
    required = 'Required: a dataset whose file has no match for this pattern fails'
    assert states == [
        ['ed:disable-an-item', 'minor', optional, True, False],
        ['ed:enable-an-item', 'accent', required, True, True],
        ['ed:enable-an-item', 'disabled', required, True, True],
    ], 'The shared icon, colour, tooltip and accessible state follow the live required value'
    assert calls == [[3, True], [5, False]], (
        'An enabled toggle writes the inverse value to its own editable rule'
    )
