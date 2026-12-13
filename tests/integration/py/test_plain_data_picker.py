"""Execute shipped data-picker handlers and their actual availability bindings."""

from __future__ import annotations

import json
import re

import pytest

from tests.integration.py.test_scan_app_contract import (
    block,
    function_body,
    item,
    javascript,
    property_value,
    require_availability,
    source,
    spans,
)

PATH = 'qml/Pages/Experiment/ExperimentsGroup.qml'


def by_id(text, name):
    match = re.search(r'\bid:\s*' + re.escape(name) + r'\b', text)
    assert match, 'Load data wiring: the actual chooser must exist in its owning component'
    begin, end = min(
        ((a, b) for a, b in spans(text) if a < match.start() < b),
        key=lambda pair: pair[1] - pair[0],
    )
    return text[begin:end]


def picker_format_bindings(marker, existing_scope):
    formats = '{\n' + marker + existing_scope.split('    function chooseData(', 1)[0] + '}'
    data_types = block(formats, 'function dataTypes(')
    return {
        'DATA_FILTER': property_value(formats, 'dataFilter'),
        'WEB_TYPES': property_value(formats, 'webTypes'),
        'REFLECTION_TYPES': property_value(formats, 'reflectionTypes'),
        'PATTERN_TYPES': property_value(formats, 'patternTypes'),
        'DATA_TYPES': data_types[data_types.index('{') :],
    }


def require_picker(text, browser, scenario='accepted', *, sample_form='powder', grouped=False):
    selected = block(text, 'function chooseDataForSelected(')
    dialog = by_id(text, 'dataDialog')
    entry = (
        item(text, 'experiments.datasets.${row.index}')
        if grouped
        else by_id(text, 'loadDataButton')
    )
    # Keep the old empty-target vectors as refusal controls: Create now owns creation.
    no_target = scenario in {'create-target', 'empty-cancelled', 'empty-failed'}
    _, marker, existing_scope = text.partition('    readonly property string dataFilter:')
    program = """
let calls=[];
const ExperimentViewModel={SingleCrystal:'single crystal'};
const pickedFile=PICKED_URL;
const seriesRequest=73;
const initiator={id:'initiator',canLoadData:true,calculationOnly:true,sampleForm:SAMPLE_FORM};
const datasetsCell={height:24};
const dataMenu={target:null,adding:false,popup:()=>{}};
const other={id:'other',canLoadData:true,calculationOnly:true};
const original={currentExperimentIndex:4,currentExperiment:initiator,
    setDataJoin:target=>calls.push(['join',target?.id ?? null]),
    createExperiment:()=>{
        calls.push(['created']);
        original.currentExperiment=initiator;
        return true;
    },
    countFilePatterns:file=>file==='chosen.nxs' ? seriesRequest : 0,
    loadDataInto:(experiment,file)=>calls.push(['loaded','original',experiment.id,file]),
    loadDataIntoNewExperiment:file=>calls.push(['loaded-new','original',file]),
    loadExperiments:files=>calls.push(['wrong-action',files])};
const foreign={currentExperimentIndex:7,
    loadDataInto:(experiment,file)=>calls.push(['loaded','foreign',experiment.id,file]),
    loadDataIntoNewExperiment:file=>calls.push(['loaded-new','foreign',file])};
const group={project:original,webRequest:0,webRequestProject:null,webDataExperiment:null,
    pickerLife:{alive:true},
    dropWaitingChoice:()=>{},
    askFileSeries:(experiment,file,patterns)=>calls.push(['asked',experiment.id,file,patterns]),
    confirmScanReplacement:proceed=>proceed()};
const Session={get project(){return group.project}};
const qsTr=text=>text;
const DialogFolders={remember:()=>{}};
const WebFiles={available:BROWSER,
    openFiles:(filter,multiple)=>{calls.push(['web',filter,multiple]);return 41;}};
const dataDialog={intent:null,experiment:null,project:null,visible:false,
    selectedFile:pickedFile,selectedFiles:[pickedFile],
    get patterns() { return DIALOG_PATTERNS; },
    open:()=>calls.push(['desktop',dataDialog.experiment.id])};
group.dataFilter=DATA_FILTER;
group.webTypes=WEB_TYPES;
group.reflectionTypes=REFLECTION_TYPES;
group.patternTypes=PATTERN_TYPES;
group.dataTypes=function(experiment) DATA_TYPES;
group.loadDataFile=LOAD_DATA_FILE;
group.chooseData=CHOOSE;
group.chooseDataForSelected=function() { with(group) SELECTED }
group.openDataMenu=function(experiment,anchor,replacing,adding=false) OPEN_MENU
dataMenu.join=function(target) { const {adding}=dataMenu; JOIN }
function click() {
    const row={experiment:original.currentExperiment,datasetCount:DATASET_COUNT};
    if (ENABLED) {
        CLICK;
        with(dataMenu) ACTION
    }
}
function accept() { with(dataDialog) ACCEPTED }
RECEIVED
FAILED
CANCELLED
function deliver(request,files) { onFilesOpened(request,files); }
function fail(request) { onFailed(request); }
function cancel(request) { onCancelled(request); }
function patternsCounted(request, patterns) COUNTED_BODY
BEFORE
click();
const openingCalls=calls.length;
let desktopFilters=FILTERS;
SCENARIO
console.log(JSON.stringify({calls,openingCalls,desktopFilters}));
"""
    route = (
        'deliver(41,[pickedFile]); deliver(41,["duplicate.dat"]);'
        if browser
        else 'accept.call(dataDialog); accept.call(dataDialog);'
    )
    if scenario == 'series':
        route += 'patternsCounted(seriesRequest, 3);'
    prefix = {
        'accepted': '',
        'series': 'original.currentExperiment=other;',
        'foreign-request': 'deliver(42,["foreign.dat"]);',
        'foreign-project': 'group.project=foreign;',
        'closed-project': 'group.project=null;',
        'cancelled': 'cancel(41);',
        'failed': 'fail(41);',
        'foreign-cancel': 'cancel(42);',
        'foreign-failure': 'fail(42);',
        'reindexed': 'original.currentExperimentIndex=9;',
        'retargeted-row': 'original.currentExperiment=other;',
        'create-target': '',
        'empty-cancelled': 'cancel(41);',
        'empty-failed': 'fail(41);',
    }[scenario]

    substitutions = {
        'BROWSER': json.dumps(browser),
        'PICKED_URL': json.dumps('chosen.nxs' if scenario == 'series' else 'chosen.dat'),
        'SAMPLE_FORM': json.dumps(sample_form),
        **picker_format_bindings(marker, existing_scope),
        'DIALOG_PATTERNS': property_value(dialog, 'patterns'),
        'LOAD_DATA_FILE': block(text, 'function loadDataFile('),
        'CHOOSE': block(text, 'function chooseData('),
        'SELECTED': selected[selected.index('{') :],
        'OPEN_MENU': function_body(text, 'openDataMenu'),
        'JOIN': function_body(by_id(text, 'dataMenu'), 'join'),
        'BEFORE': 'original.currentExperiment=null;' if no_target else '',
        'DATASET_COUNT': '2' if grouped else '1',
        'ENABLED': property_value(entry, 'editable' if grouped else 'enabled'),
        'CLICK': (
            property_value(entry, 'onClicked')
            if grouped
            else '(' + property_value(entry, 'onClicked') + ')(datasetsCell)'
        ),
        'ACTION': property_value(item(text, 'experiments.load.dataFile'), 'onTriggered'),
        'ACCEPTED': property_value(dialog, 'onAccepted'),
        'RECEIVED': block(existing_scope, 'function onFilesOpened('),
        'FAILED': block(existing_scope, 'function onFailed('),
        'CANCELLED': block(existing_scope, 'function onCancelled('),
        'COUNTED_BODY': function_body(text, 'onFilePatternsCounted'),
        'FILTERS': property_value(dialog, 'nameFilters'),
        'SCENARIO': prefix + 'try {' + route + '} catch(error) {calls.push(["error"]);}',
    }
    for token, value in substitutions.items():
        program = program.replace(token, value)
    observed = javascript(program)
    calls = [
        call
        for index, call in enumerate(observed['calls'])
        if call[0] != 'join' or index < observed['openingCalls']
    ]
    if no_target:
        assert ['created'] not in calls, (
            'Measured-data input without a selected experiment must never create an experiment'
        )
    if no_target:
        expected = []
    elif browser:
        chooser = next((call for call in calls if call[0] != 'join'), None)
        assert chooser and chooser[0] == 'web', (
            'The real browser click must open its file chooser before routing a result'
        )
        assert (
            {'.xye', '.xy', '.dat', '.txt', '.csv', '.int'}
            | ({'.hkl'} if sample_form == 'single crystal' else set())
        ).issubset(set(chooser[1].split(','))), (
            'The browser picker must admit every supported reflection extension, including hkl'
        )
        expected = [['web', chooser[1], True]]
    else:
        expected = [['desktop', 'initiator']]
    if not no_target:
        expected[:0] = [['join', None], ['join', 'initiator' if grouped else None]]
    if scenario == 'series':
        expected.append(['asked', 'initiator', 'chosen.nxs', 3])
    elif not no_target and scenario not in {
        'foreign-project',
        'closed-project',
        'cancelled',
        'failed',
        'empty-cancelled',
        'empty-failed',
    }:
        expected.append(['loaded', 'original', 'initiator', 'chosen.dat'])
    assert calls == expected, (
        'Load data routing: the real click opens its chooser, targets its initiating row '
        'and project through the retained experiment object after row changes, '
        'and sets the grouped add intent before opening the chooser; '
        'a multi-pattern file asks the initiating row how to load before any load; '
        'foreign, failed, cancelled, duplicate and empty-target results are refused'
    )
    assert (
        len(observed['desktopFilters']) == 2
        and all(
            extension in observed['desktopFilters'][0]
            for extension in (
                ['*.int', '*.hkl', '*.dat', '*.txt']
                if sample_form == 'single crystal' and not browser
                else ['*.xye', '*.xy', '*.dat', '*.txt', '*.csv']
            )
        )
        and '(*)' in observed['desktopFilters'][1]
    ), 'Load data filters: the actual data dialog admits every declared extension and all files'


def test_load_data_availability_uses_ownership_after_first_load():
    require_availability(source(PATH))


@pytest.mark.parametrize(
    ('browser', 'scenario'),
    [
        (False, case)
        for case in [
            'accepted',
            'create-target',
            'foreign-project',
            'closed-project',
            'reindexed',
            'retargeted-row',
        ]
    ]
    + [
        (True, case)
        for case in [
            'accepted',
            'create-target',
            'empty-cancelled',
            'empty-failed',
            'foreign-request',
            'foreign-project',
            'closed-project',
            'cancelled',
            'failed',
            'foreign-cancel',
            'foreign-failure',
            'reindexed',
            'retargeted-row',
        ]
    ],
)
def test_load_data_click_and_result_reach_the_initiating_row(browser, scenario):
    require_picker(source(PATH), browser, scenario)
    if scenario == 'accepted':
        require_picker(source(PATH), browser, scenario, grouped=True)


def test_multi_pattern_file_asks_before_loading_into_the_initiating_row():
    require_picker(source(PATH), browser=False, scenario='series')


@pytest.mark.parametrize('damage', ['always-disabled', 'always-enabled', 'simulation-only'])
def test_availability_observer_rejects_retired_or_overbroad_rules(damage):
    text = source(PATH)
    require_availability(text)
    replacement = {
        'simulation-only': (
            'row.experiment !== null && row.experiment.canLoadData '
            '&& row.experiment.calculationOnly'
        ),
        'always-disabled': 'false',
        'always-enabled': 'true',
    }[damage]
    datasets = item(text, 'experiments.datasets.${row.index}')
    controls = [(datasets, 'editable')]
    if damage != 'simulation-only':
        controls.extend([(by_id(text, 'loadDataButton'), 'enabled'), (datasets, 'visible')])
    for control, binding in controls:
        original = property_value(control, binding)
        changed = text.replace(control, control.replace(original, replacement, 1), 1)
        assert changed != text, 'Load data availability escape: change the effective property'
        with pytest.raises(AssertionError, match='Load data availability'):
            require_availability(changed)


@pytest.fixture(scope='module')
def picker_control():
    text = source(PATH)
    for browser in (False, True):
        require_picker(text, browser, 'accepted')
    return text


@pytest.mark.parametrize(
    ('old', 'new', 'browser', 'scenario'),
    [
        (
            'group.chooseData(target);',
            'return;',
            True,
            'accepted',
        ),
        ('group.chooseData(target)', 'group.chooseData(other)', False, 'accepted'),
        ('ApplicationInfo.chooseExperimentData(experiment);', 'return;', False, 'accepted'),
        (
            'ApplicationInfo.acceptExperimentDataFile()',
            '{ return; }',
            False,
            'accepted',
        ),
        (
            'ApplicationInfo.acceptExperimentDataFile()',
            'group.project.loadDataInto(other, dataDialog.selectedFile)',
            False,
            'accepted',
        ),
        (
            'ApplicationInfo.formFilesOpened(request, files, true);',
            'return;',
            True,
            'accepted',
        ),
        (
            'ApplicationInfo.formFilesOpened(request, files, true);',
            'group.project.loadDataInto(other, files[0]);',
            True,
            'accepted',
        ),
        (
            'ApplicationInfo.formFilesOpened(request, files, true);',
            'group.project.loadDataInto(group.webDataExperiment, files[0]);',
            True,
            'foreign-request',
        ),
        ('project-identity', '', True, 'foreign-project'),
        (
            'ApplicationInfo.chooseExperimentData(experiment);',
            (
                'group.webRequestProject=group.project;group.webDataExperiment=experiment;'
                'group.webRequest=WebFiles.openFiles(group.dataFilter,false);'
            ),
            True,
            'accepted',
        ),
    ],
    ids=[
        'disconnected-click',
        'wrong-chosen-row',
        'disconnected-desktop-open',
        'disconnected-desktop-accept',
        'wrong-desktop-row',
        'early-browser-return',
        'wrong-browser-row',
        'foreign-request',
        'foreign-project',
        'wrong-multiplicity',
    ],
)
def test_picker_observer_rejects_disconnected_and_wrong_target_handlers(
    picker_control, old, new, browser, scenario
):
    text = picker_control
    if old == 'project-identity':
        # A caller that bypasses the native guard must still red the same
        # foreign-project vector. Do not replace ApplicationInfo with a stub.
        scope = text.partition('    readonly property string dataFilter:')[2]
        callback = block(scope, 'function onFilesOpened(')
        changed_callback = callback.replace(
            'ApplicationInfo.formFilesOpened(request, files, true);',
            'if(request===group.webRequest){group.webRequest=0;'
            'group.project.loadDataInto(group.webDataExperiment,files[0]);}',
        )
        changed = text.replace(callback, changed_callback, 1)
    else:
        changed = text.replace(old, new, 1)
    assert changed != text, 'Load data routing escape: mutate the actual shipped handler'
    with pytest.raises((AssertionError, pytest.fail.Exception)):
        require_picker(changed, browser, scenario)


@pytest.mark.parametrize('browser', [False, True])
def test_single_crystal_picker_retains_int_admission_and_owner_routing(browser):
    require_picker(source(PATH), browser, sample_form='single crystal')
