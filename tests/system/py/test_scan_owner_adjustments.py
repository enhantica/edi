"""Effective consumers for the owner's committed 2026-10-06 scan adjustments."""

import re

import pytest

from tests.integration.py.test_scan_app_contract import (
    block,
    evaluate,
    item,
    lexical_mask,
    property_value,
    source,
    spans,
)
from tests.integration.py.test_scan_extended_contract import assert_evolution_axis_animation


def fit_action():
    """The word of the fit's next action, as the model chooses it, for a state of the stand-in."""
    model = source('src/fit_view_model.cpp')
    choice = re.search(
        r'void FitViewModel::syncAction\(\) \{\s*const QString action = ([^;]+);', model
    )
    assert choice, 'One expression of the model chooses what the Fit button does next'
    words = re.sub(r'QStringLiteral\(("\w+")\)', r'\1', choice[1])
    for member, state in {
        'running_': 'running',
        'waiting_for_data_': 'waitingForData',
        'out_of_date_': 'outOfDate',
        'continuable_': 'continuable',
    }.items():
        words = re.sub(rf'\b{member}(?!\w)', f'state.{state}', words)
    return words


def fit_button_states(text):
    properties = set(
        re.findall(r'\bfit\.([A-Za-z_]\w*)\b(?!\s*\()', lexical_mask(text, strings=True))
    )
    result = evaluate(
        '[null,{available:true},{available:true,continuable:true},{},'
        '{running:true,continuable:true,outOfDate:true},{available:true,outOfDate:true},'
        '{available:true,continuable:true,outOfDate:true},'
        '{waitingForData:true},{running:true},{waitingForData:true}]'
        '.map((state,index)=>{const fit=state===null?null:shown({...idle,...state});'
        'const loading=index>=8;const running=('
        + property_value(text, 'running')
        + ');return [fit===null?null:Object.keys(fit),'
        + property_value(text, 'valueText')
        + ','
        + property_value(text, 'clickable')
        + ','
        + property_value(text, 'operation')
        + '];})',
        'const qsTr=s=>s;'
        'const idle={running:false,waitingForData:false,available:false,continuable:false,'
        'outOfDate:false,nothingSelected:false,userFitLocked:false,autoFitOffered:false,'
        'unavailableReason:""};'
        # The button reads the action; what the model makes it from stays in the model.
        'const shown=({running,continuable,outOfDate,...read})=>({...read,action:'
        + re.sub(r'\bstate\.(\w+)', r'(\1)', fit_action()).replace(
            '(waitingForData)', 'read.waitingForData'
        )
        + '});',
    )
    for keys, *_ in result:
        if keys is not None:
            supplied = set(keys)
            assert supplied == properties, (
                'The Fit stand-in must supply exactly the properties the button reads. '
                f'Missing {sorted(properties - supplied)}, extra {sorted(supplied - properties)}'
            )
    assert [row[1:] for row in result] == [
        ['Fit', False, 'fit'],
        ['Fit', True, 'fit'],
        ['Continue', True, 'fit'],
        ['Fit', False, 'fit'],
        ['Stop', True, 'stopFit'],
        ['Refit', True, 'fit'],
        ['Refit', True, 'fit'],
        ['Downloading… Stop', True, 'stopFit'],
        ['Stop', True, 'stopLoad'],
        ['Stop', True, 'stopLoad'],
    ], (
        'Status Fit labels and availability follow absent, idle, partial, '
        'complete, running and outdated fits'
    )


def button_states(text):
    fit_button_states(source('qml/Components/StatusBarFitButton.qml'))
    reset = item(text, 'statusBar.fit.reset')
    enabled = 'clickable' if re.search(r'(?m)^\s*clickable:', reset) else 'enabled'
    shown = 'shown' if re.search(r'(?m)^\s*shown:', reset) else 'visible'
    group = item(text, 'statusBar.fit.buttons')
    group_state = 'const fitButtons={scanMode:(' + property_value(group, 'scanMode') + ')};'
    result = evaluate(
        '[null,{scanMode:false,canReset:false},{scanMode:false,canReset:true},'
        '{scanMode:true,canReset:false},{scanMode:true,canReset:true},'
        '{scanMode:true,canReset:true}].map((fit,index)=>{'
        'const bar={fit,onHome:index===5};'
        + group_state
        + 'return ['
        + property_value(reset, shown)
        + ','
        + property_value(reset, enabled)
        + '];})',
    )
    assert result == [
        [False, False],
        [False, False],
        [False, True],
        [True, False],
        [True, True],
        [False, True],
    ], 'Status Reset is scan-only, hidden on Home, and its availability follows retained results'
    calls = evaluate(
        '(()=>{(' + property_value(reset, 'onClicked') + ');return calls;})()',
        'let calls=[];const bar={fit:{reset:()=>calls.push("reset")}};',
    )
    assert calls == ['reset'], 'Status Reset input clears its own fit model'
    positions = [
        text.index('objectName: "statusBar.fit.' + name + '"')
        for name in ('progress', 'reset', 'follow', 'button')
    ]
    assert positions == sorted(positions), (
        'Status actions follow progress in Reset, Follow, Fit order'
    )


def test_fit_and_reset_buttons_follow_effective_fit_state():
    button_states(source('qml/Components/StatusBar.qml'))


def progress_edge(text):
    area = item(text, 'statusBar.fit')
    right = property_value(area, 'anchors.right')
    neighbours = ''.join(
        f'const {name}=({property_value(area, name)});'
        for name in ('besideAssistant', 'besideTutorial')
    )
    observed = evaluate(
        '[[false,false],[true,false],[false,true],[true,true],[true,true,false],'
        '[true,false,true,false]].map(('
        '[visible,assistant,assistantBeside=true,tutorialBeside=true]) => {'
        'const tutorialStrip={visible,left:70,parent:tutorialBeside?parent:null};'
        'const assistantGroup={visible:assistant,left:40,parent:assistantBeside?parent:null};'
        + neighbours
        + 'return ('
        + right
        + '); })',
        'const parent={left:0,right:100};',
    )
    assert observed == [100, 70, 40, 40, 70, 100], (
        'Fit uses the bar right edge normally and sits just left of the active tutorial strip'
    )
    strip = item(text, 'statusBar.tutorial')
    assert property_value(strip, 'anchors.right') == 'parent.right', (
        'The tutorial strip keeps the rightmost position while its Fit neighbour changes'
    )
    children = [(a, b) for a, b in spans(area) if a > 0]
    direct = [(a, b) for a, b in children if not any(c < a < b < d for c, d in children)]
    button = item(area, 'statusBar.fit.button')
    start = area.index(button)
    assert direct and direct[-1][0] <= start < start + len(button) <= direct[-1][1], (
        'Fit belongs to the last displayed item after progress, Reset and Follow'
    )


def test_progress_remains_at_the_status_bar_far_right():
    progress_edge(source('qml/Components/StatusBar.qml'))


def steady_marker(text, line=None):
    marker = item(text, 'evolution.current')
    line = source('qml/Components/SelectedPatternLine.qml') if line is None else line
    assert 'SelectedPatternLine ' + marker in text, (
        'Evolution uses the shared selected-pattern line whose effective geometry is observed'
    )
    observed = evaluate(
        '[17,17,17,18].map((index,i)=>{chart.project.currentExperimentIndex=index;'
        'chart.evolution.count=[162,0,1,162][i];chart.project.calculating=i===1;'
        'const at=('
        + property_value(marker, 'at')
        + ');const position=('
        + property_value(marker, 'position')
        + '),vertical=('
        + property_value(marker, 'vertical')
        + '),thickness=('
        + property_value(line, 'thickness')
        + '),span=plot.width,start=('
        + property_value(line, 'start')
        + ');return [at,position,('
        + property_value(line, 'visible')
        + '),('
        + property_value(line, 'x')
        + ')];})',
        'const chart={project:{currentExperimentIndex:17,calculating:false},'
        'evolution:{count:162,xMode:0,datasetX:index=>137.25+index}};'
        'const axisX={min:120,max:220},plot={width:500};',
    )
    assert observed == [[154.25, 171.25, True, 169]] * 3 + [[155.25, 176.25, True, 174]], (
        'Evolution marker: the shown dataset stays visible at its own x while results rebuild; '
        'only a changed selection moves its centre, with the shared four-pixel line geometry'
    )


def test_evolution_marker_survives_point_rebuild_and_pending_projection():
    steady_marker(source('qml/Components/EvolutionChart.qml'))


def gesture_results(text):
    pointer = item(text, 'evolution.pointer')
    functions = ''
    for name in ('xAt', 'yAt', 'moved'):
        match = re.search(r'function ' + name + r'\((.*?)\)(?:\s*:\s*\w+)?\s*\{', pointer)
        assert match, 'Evolution gestures: the active pointer resolves its coordinate operations'
        arguments = re.sub(r':\s*\w+', '', match.group(1))
        functions += (
            'function ' + name + '(' + arguments + ')' + block(pointer[match.end() - 1 :], '{')
        )
    context = (
        'const Qt={LeftButton:1,RightButton:2};const width=200,height=100;'
        'const axisX={min:2,max:12},axisY={min:10,max:30};const chart={em:10,zoom:[]};'
        'let pressX=0,pressY=0,picking=true;' + functions
    )
    return evaluate(
        '(()=>{let results=[];('
        + property_value(pointer, 'onPressed')
        + ')({x:40,y:25,button:1});('
        + property_value(pointer, 'onReleased')
        + ')({x:160,y:75,button:1});'
        'results.push([...chart.zoom]);('
        + property_value(pointer, 'onReleased')
        + ')({x:160,y:75,button:2});'
        'results.push([...chart.zoom]);'
        'for(const delta of [120,-120,0]){chart.zoom=[];('
        + property_value(pointer, 'onWheel')
        + ')({x:40,y:25,angleDelta:{y:delta}});'
        'results.push([...chart.zoom]);}return results;})()',
        context,
    )


def zoom_consumers(text):
    assert gesture_results(text) == [
        [4, 10, 15, 25],
        [],
        [2.4, 10.4, 10, 30],
        [1.5, 14, 10, 30],
        [],
    ], (
        'Evolution gestures: box drag zooms both axes, right click resets, and mouse/touchpad '
        'wheel zooms around its pointer as the pattern chart does'
    )
    assert_evolution_axis_animation(text)


def test_evolution_gestures_change_the_displayed_axes_and_reset():
    zoom_consumers(source('qml/Components/EvolutionChart.qml'))


def repeat_buttons(text):
    context = (
        'let selected=[];const row={blockIndex:2,blockActivated:i=>selected.push(i)};'
        'const selector={count:5};'
    )
    step = block(text, 'function step(')
    context += 'row.step=' + step + ';'
    controls = []
    for name in ('up', 'down'):
        position = text.index('id: ' + name)
        a, b = min(
            ((a, b) for a, b in spans(text) if a < position < b),
            key=lambda span: span[1] - span[0],
        )
        controls.append(text[a:b])
    for control, want in zip(controls, (1, 3), strict=True):
        result = evaluate(
            '(()=>{selected=[];('
            + property_value(control, 'onClicked')
            + ');return [selected,('
            + property_value(control, 'autoRepeat')
            + ')];})()',
            context,
        )
        assert result == [[want], True], (
            'Dataset navigation: held previous/next buttons repeat their own '
            'bounded selection step'
        )


def test_previous_and_next_repeat_the_effective_selection_step():
    repeat_buttons(source('qml/Components/BlockSelector.qml'))


def shortened_names(text):
    shown = property_value(text, 'shown')
    # Before: a comma-separated bounded run. The owner's new contract is one
    # line per item, with exactly first five / ellipsis / last five above eleven.
    counts = (0, 3, 11, 12, 162, 100000)
    rows = evaluate(
        str(list(counts)) + '.map(count=>(' + shown + '))',
        '',
    )
    for count, indices in zip(counts, rows, strict=True):
        expected = list(range(count)) if count <= 11 else [*range(5), -1, *range(count - 5, count)]
        assert indices == expected, (
            'Project names show every short-list item and exactly first five, '
            'ellipsis, last five above eleven'
        )
    repeat = block(text, 'Repeater {')
    assert property_value(repeat, 'model') == 'names.shown', (
        'Project names: the actual displayed list consumes the shortened selection'
    )
    delegate = block(repeat, 'delegate: IconLine {')
    segments = evaluate(
        delegate.split('segments:', 1)[1].rstrip()[:-1].strip(),
        'const entry={modelData:-1};',
    )
    assert segments == [{'text': '…'}], (
        'Project names: the displayed omitted middle reads as an ellipsis'
    )


def test_project_page_displays_bounded_names_and_the_middle_ellipsis():
    shortened_names(source('qml/Pages/Project/BlockNames.qml'))


@pytest.mark.parametrize(
    'channel',
    ['button', 'reset', 'progress', 'marker', 'wheel', 'drag', 'axis', 'repeat', 'names'],
)
def test_owner_observers_reject_live_disconnected_or_constant_consumers(channel):
    path, observer, old, new = {
        'button': (
            'qml/Components/StatusBarFitButton.qml',
            fit_button_states,
            'fit.action === "continue"',
            'false',
        ),
        'reset': (
            'qml/Components/StatusBar.qml',
            button_states,
            'fit.reset()',
            'fit.canReset',
        ),
        'progress': (
            'qml/Components/StatusBar.qml',
            progress_edge,
            'tutorialStrip.left : parent.right',
            'tutorialStrip.left : parent.left',
        ),
        'marker': (
            'qml/Components/EvolutionChart.qml',
            steady_marker,
            'chart.evolution.datasetX(chart.project.currentExperimentIndex)',
            '137.25',
        ),
        'wheel': (
            'qml/Components/EvolutionChart.qml',
            zoom_consumers,
            'ApplicationInfo.evolutionPointer(wheel, 4)',
            'ApplicationInfo.evolutionPointer(wheel, 2)',
        ),
        'drag': (
            'qml/Components/EvolutionChart.qml',
            zoom_consumers,
            'ApplicationInfo.evolutionPointer(mouse, 2)',
            'ApplicationInfo.evolutionPointer(mouse, 1)',
        ),
        'axis': (
            'qml/Components/EvolutionChart.qml',
            zoom_consumers,
            'min: viewRanges.ranges[0]',
            'min: 4',
        ),
        'repeat': (
            'qml/Components/BlockSelector.qml',
            repeat_buttons,
            'autoRepeat: true',
            'autoRepeat: false',
        ),
        'names': (
            'qml/Pages/Project/BlockNames.qml',
            shortened_names,
            'model: names.shown',
            'model: names.count',
        ),
    }[channel]
    good = source(path)
    observer(good)
    changed = good.replace(old, new)
    assert changed != good, (
        'Owner scan adjustments: each escape changes its actual effective consumer'
    )
    with pytest.raises(AssertionError):
        observer(changed)
    if channel == 'marker':
        line = source('qml/Components/SelectedPatternLine.qml')
        for old, new in [
            ('visible: !isNaN(position)', 'visible: false'),
            ('x: vertical ? start : 0', 'x: 0'),
        ]:
            changed = line.replace(old, new)
            assert changed != line, 'The shared marker escape reaches its effective component'
            with pytest.raises(AssertionError):
                steady_marker(good, changed)
