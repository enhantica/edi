"""Execute shipped data-picker handlers and their actual availability bindings."""

from __future__ import annotations

import json
import re

import pytest

from tests.fixtures.load_file_families import POWDER, REFLECTIONS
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


def require_picker(  # noqa: PLR0914 - the observer keeps the source seams explicit.
    text, browser, scenario='accepted', *, sample_form='powder', grouped=False, takes=True
):
    dialog = by_id(text, 'dataDialog')
    replacing = scenario == 'retargeted-row'
    entry = (
        item(text, 'experiments.datasets.${row.index}')
        if grouped or replacing
        else by_id(text, 'loadDataButton')
    )
    # Keep the old empty-target vectors as refusal controls: Create now owns creation.
    no_target = scenario in {'create-target', 'empty-cancelled', 'empty-failed'}
    existing_scope = text.partition('    readonly property string dataFilter:')[2]
    selected = REFLECTIONS[0] if sample_form == 'single crystal' else POWDER[0]
    if scenario == 'series':
        selected = next(row for row in POWDER if row[0] == 'nexus')
    key, label, hints = selected
    extensions = hints.split()
    name_filter = f'{label} ({" ".join("*" + ext for ext in extensions)})'
    family = {'key': key, 'name': label, 'extensions': extensions, 'nameFilter': name_filter}
    menu = by_id(text, 'dataMenu')
    program = """
let calls=[], confirmations=[], proceedWithReplacement;
const ExperimentViewModel={SingleCrystal:'single crystal'};
const pickedFile=PICKED_URL;
const selectedFamily=SELECTED_FAMILY;
const seriesRequest=73;
const initiator={id:'initiator',canLoadData:true,
    calculationOnly:CALCULATION_ONLY,sampleForm:SAMPLE_FORM};
const datasetsCell={height:24};
const dataMenu={target:null,adding:false,drafting:false,opened:false,popup(){this.opened=true}};
const other={id:'other',canLoadData:true,calculationOnly:true};
const original={currentExperimentIndex:4,currentExperiment:initiator,
    takesChanges:()=>PROJECT_TAKES,
    askReplacing:(experiment,proceed)=>{
        if (!original.takesChanges()) return;
        if (experiment.calculationOnly) proceed();
        else {
            confirmations.push(experiment.id);
            proceedWithReplacement=proceed;
        }
    },
    forgetReplacing:()=>{},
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
const foreign={currentExperimentIndex:7,takesChanges:()=>true,
    loadDataInto:(experiment,file)=>calls.push(['loaded','foreign',experiment.id,file]),
    loadDataIntoNewExperiment:file=>calls.push(['loaded-new','foreign',file])};
const group={project:original,scan:false,webRequest:0,webRequestProject:null,
    webDataExperiment:null,webDataJoining:false,countedFile:null,waitingExperiment:null,
    dataFamilies:[], get dataFilter() { return DATA_FILTER; },
    fileTypes:families=>FILE_TYPES,
    typeFilters:families=>TYPE_FILTERS,
    pickerLife:{alive:true},
    dropWaitingChoice:()=>{},
    askFileSeries:(experiment,file,patterns,copy,joining)=>
        calls.push(['asked',experiment.id,file,patterns,joining])};
const Session={get project(){return group.project}};
const qsTr=text=>text;
String.prototype.arg=function(value) { return this.replace('%1',value); };
const DialogFolders={remember:()=>{}};
const WebFiles={available:BROWSER,
    openFiles:(filter,multiple)=>{calls.push(['web',filter,multiple]);return 41;}};
const dataDialog={intent:null,experiment:null,project:null,visible:false,
    selectedNameFilter:{index:0},
    selectedFile:pickedFile,selectedFiles:[pickedFile],
    get families() { return group.dataFamilies; },
    open:()=>calls.push(['desktop',dataDialog.experiment.id])};
group.loadDataFile=LOAD_DATA_FILE;
group.openDataMenu=function(experiment,anchor,replacing,adding=false,drafting=false) OPEN_MENU
group.menuTarget=function(target,drafting) { with(group) MENU_TARGET };
group.confirmDataReplacement=function(experiment,adding,proceed) CONFIRM_REPLACEMENT
group.loadInto=(experiment,joining,start)=>LOAD_INTO;
function click() {
    const row={experiment:original.currentExperiment,datasetCount:DATASET_COUNT};
    if (ENABLED) {
        CLICK;
        if (dataMenu.opened) with(dataMenu) (ACTION)([selectedFamily]);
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
if (proceedWithReplacement) proceedWithReplacement();
let desktopFilters;
with(dataDialog) desktopFilters=FILTERS;
SCENARIO
console.log(JSON.stringify({calls,confirmations,openingCalls,desktopFilters}));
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
        'PROJECT_TAKES': json.dumps(takes),
        'PICKED_URL': json.dumps('chosen.nxs' if scenario == 'series' else 'chosen.dat'),
        'SAMPLE_FORM': json.dumps(sample_form),
        'CALCULATION_ONLY': json.dumps(not (grouped or replacing)),
        'SELECTED_FAMILY': json.dumps(family),
        'DATA_FILTER': property_value(text, 'dataFilter'),
        'LOAD_DATA_FILE': block(text, 'function loadDataFile('),
        'OPEN_MENU': function_body(text, 'openDataMenu'),
        'MENU_TARGET': function_body(text, 'menuTarget'),
        'CONFIRM_REPLACEMENT': function_body(text, 'confirmDataReplacement'),
        'LOAD_INTO': function_body(text, 'loadInto'),
        'TYPE_FILTERS': function_body(text, 'typeFilters'),
        'FILE_TYPES': function_body(text, 'fileTypes'),
        'BEFORE': 'original.currentExperiment=null;' if no_target else '',
        'DATASET_COUNT': '2' if grouped else '1',
        'ENABLED': property_value(entry, 'editable' if grouped or replacing else 'enabled'),
        'CLICK': (
            property_value(entry, 'onClicked')
            if grouped or replacing
            else '(' + property_value(entry, 'onClicked') + ')(datasetsCell)'
        ),
        'ACTION': property_value(menu, 'onFilesChosen'),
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
    calls = observed['calls']
    if not takes:
        assert [calls, observed['confirmations'], observed['openingCalls']] == [[], [], 0], (
            'A project that takes no changes asks nothing, opens no chooser and loads nothing'
        )
        return
    assert observed['confirmations'] == (['initiator'] if replacing else []), (
        'Replacing measured data asks about the initiating row, while first loads and adds proceed'
    )
    if replacing:
        assert observed['openingCalls'] == 0, (
            'The file chooser stays closed until measured-data replacement is accepted'
        )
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
        assert chooser == ['web', ','.join(extensions), True], (
            'The real browser picker accepts exactly the chosen family and permits several files'
        )
        expected = [chooser]
    else:
        expected = [['desktop', 'initiator']]
    if scenario == 'series':
        expected.append(['asked', 'initiator', 'chosen.nxs', 3, grouped])
    elif not no_target and scenario not in {
        'foreign-project',
        'closed-project',
        'cancelled',
        'failed',
        'empty-cancelled',
        'empty-failed',
    }:
        expected.extend((
            ['join', 'initiator' if grouped else None],
            ['loaded', 'original', 'initiator', 'chosen.dat'],
        ))
    assert calls == expected, (
        'Load data routing: the real click opens its chooser, targets its initiating row '
        'and project through the retained experiment object after row changes, '
        'and applies the captured grouped Add intent only when delivering the answer; '
        'a multi-pattern file asks the initiating row how to load before any load; '
        'foreign, failed, cancelled, duplicate and empty-target results are refused'
    )
    if not no_target:
        aggregate = 'All supported files (' + ' '.join('*' + suffix for suffix in extensions) + ')'
        assert observed['desktopFilters'] == [aggregate, name_filter, 'All files (*)'], (
            'The actual data dialog starts with the aggregate even for one applicable family'
        )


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
    # The same click in a project that takes no changes: a first load, an Add and a replacement.
    refused = {
        'create-target': ('accepted', False),
        'reindexed': ('accepted', True),
        'retargeted-row': ('retargeted-row', False),
    }
    if scenario in refused:
        route, grouped = refused[scenario]
        require_picker(source(PATH), browser, route, grouped=grouped, takes=False)


@pytest.mark.parametrize('begins', [True, False], ids=['draft-begun', 'draft-refused'])
def test_create_experiment_menu_loads_into_its_draft(begins):
    text = source(PATH)
    menu = by_id(text, 'dataMenu')
    program = """
const observed={};
const AppSizes={inputSpacing:6};
for (const route of ['files','folder','online','address']) {
    const calls=[];
    const dataMenu={target:null,adding:false,drafting:false,
        popup:(anchor,x,y)=>calls.push(['menu',y])};
    const dataFolderDialog={};
    const project={draftExperiment:null,
        beginExperimentDraft:()=>{
            calls.push(['begin']);
            if (BEGINS) project.draftExperiment={id:'draft'};
            return BEGINS;
        }};
    const group={project,
        confirmDataReplacement:(experiment,adding,proceed)=>{
            calls.push(['confirm',experiment.id,adding]);
            proceed();
        }};
    group.menuTarget=function(target,drafting) { with(group) MENU_TARGET };
    group.openDataMenu=function(experiment,anchor,replacing,adding=false,drafting=false) OPEN_MENU
    const ApplicationInfo={
        chooseExperimentData:(experiment,families,joining)=>calls.push([experiment.id,joining]),
        chooseDatasetFolder:(dialog,owner,experiment,joining)=>calls.push([experiment.id,joining])};
    const onlineLoad={openFor:(kind,experiment,joining)=>calls.push([experiment.id,joining])};
    const webAddress={openFor:(kind,experiment,joining)=>calls.push([experiment.id,joining])};
    group.openDataMenu(null,{height:24},false,false,true);
    with (dataMenu) {
        const handlers={files:FILES,folder:()=>FOLDER,online:()=>ONLINE,address:()=>ADDRESS};
        handlers[route]([]);
    }
    observed[route]=calls;
}
console.log(JSON.stringify(observed));
"""
    for token, value in {
        'BEGINS': json.dumps(begins),
        'MENU_TARGET': function_body(text, 'menuTarget'),
        'OPEN_MENU': function_body(text, 'openDataMenu'),
        'FILES': property_value(menu, 'onFilesChosen'),
        'FOLDER': property_value(menu, 'onFolderChosen'),
        'ONLINE': property_value(menu, 'onOnlineChosen'),
        'ADDRESS': property_value(menu, 'onAddressChosen'),
    }.items():
        program = program.replace(token, value)
    chosen = [['confirm', 'draft', False], ['draft', False]] if begins else []
    expected = [['menu', 30], ['begin'], *chosen]
    assert javascript(program) == dict.fromkeys(
        ('files', 'folder', 'online', 'address'), expected
    ), (
        'Each source of Create experiment begins the draft and loads into it, '
        'and a draft that cannot begin opens no chooser'
    )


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
            'ApplicationInfo.chooseExperimentData(experiment, families, joining)',
            'undefined',
            True,
            'accepted',
        ),
        (
            'ApplicationInfo.chooseExperimentData(experiment, families, joining)',
            'ApplicationInfo.chooseExperimentData(other, families, joining)',
            False,
            'accepted',
        ),
        (
            'ApplicationInfo.chooseExperimentData(experiment, families, joining)',
            'undefined',
            False,
            'accepted',
        ),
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
            'ApplicationInfo.chooseExperimentData(experiment, families, joining)',
            (
                'group.webRequestProject=group.project;group.webDataExperiment=experiment;'
                'group.webRequest=WebFiles.openFiles(families[0].extensions.join(","),false);'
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
