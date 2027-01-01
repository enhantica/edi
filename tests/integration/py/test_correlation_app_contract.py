"""Declaration checks supplement the app runners while those runners are disabled."""

from __future__ import annotations

import json
import re
from pathlib import Path

import pytest

from tests.fixtures.native_ui_script.runner import run_javascript
from tests.integration.py.test_scan_app_contract import (
    block,
    experiment_column_bindings,
    function_body,
    item,
    object_id,
    property_value,
    spans,
)

ROOT = Path(__file__).resolve().parents[3]
QML = ROOT / 'app/qml'


def text(path):
    return (QML / path).read_text()


def body(source, declaration):
    if declaration.rstrip().endswith(':') and not declaration.lstrip().startswith('component '):
        name = re.search(r'([A-Za-z_]\w*)\s*:$', declaration).group(1)
        at = source.index(declaration)
        begin, end = min(
            (pair for pair in spans(source) if pair[0] < at < pair[1]),
            key=lambda pair: pair[1] - pair[0],
        )
        expression = property_value(source[begin:end], name).strip()
        if expression.startswith('{'):
            return expression[1:-1]
        if re.match(r'(?:\([^)]*\)|[A-Za-z_]\w*)\s*=>', expression):
            return 'return (' + expression + ').apply(this, arguments);'
        return 'return (' + expression + ');'
    observed = block(source, declaration)
    return observed[observed.index('{') + 1 : -1]


def test_correlations_follows_the_existing_analysis_tabs():
    source = text('Components/MainView.qml')
    positions = [
        source.find(f'qsTr("{name}")') for name in ('Pattern', 'Correlations', 'Evolution')
    ]
    assert all(position >= 0 for position in positions), (
        'Analysis must offer Pattern, Evolution and Correlations'
    )
    assert positions == sorted(positions), 'Correlations must sit between Pattern and Evolution'
    assert 'CorrelationChart {' in source, (
        'The Correlations tab must instantiate the production correlation chart'
    )
    assert 'currentExperimentIndex' in source and 'MainAreaBlockSelector {' in source, (
        'Correlations must share Analysis experiment selection with Pattern and Evolution'
    )


@pytest.mark.parametrize(
    ('property_name', 'needs_experiment'),
    [
        ('experimentPageEnabled', False),
        ('analysisPageEnabled', True),
        ('reportPageEnabled', True),
    ],
)
def test_workflow_pages_follow_structure_and_experiment_presence(property_name, needs_experiment):
    source = text('Globals/AppState.qml')
    match = re.search(r'property bool ' + property_name + r':\s*([^\n]+)', source)
    assert match, 'The app must declare an enabled predicate for each dependent workflow page'
    cases = []
    for structures, experiments in ((0, 0), (0, 1), (1, 0), (1, 1)):
        project = {
            'structures': {'count': structures},
            'experiments': {'count': experiments},
            'structureCount': structures,
            'experimentCount': experiments,
        }
        script = 'const Session=' + json.dumps({'hasProject': True, 'project': project}) + ';'
        script += (
            'const AppState={reached:5,Page:{Home:0,Project:1,Structure:2,'
            'Experiment:3,Analysis:4,Report:5}}; const reached=5;'
        )
        definitions = dict(re.findall(r'property bool (\w+):\s*([^\n]+)', source))
        pending = [property_name]
        ordered = []

        def visit(name, definitions=definitions, ordered=ordered):
            if name in ordered:
                return
            for word in re.findall(r'\b\w+\b', definitions[name]):
                if word in definitions:
                    visit(word)
            ordered.append(name)

        visit(pending[0])
        script += ''.join('const ' + name + '=' + definitions[name] + ';' for name in ordered)
        script += 'process.stdout.write(JSON.stringify(Boolean(' + property_name + ')));'
        outcome = run_javascript(script, timeout=3)
        assert outcome.returncode == 0, (
            'The production enabled predicate must evaluate with the declared project counts'
        )
        cases.append(json.loads(outcome.stdout))
    expected = [False, False, not needs_experiment, True]
    assert cases == expected, (
        'Removing the final structure or required experiment must disable the workflow page'
    )


def test_create_project_passes_the_chosen_location_to_the_session():
    source = text('Pages/Project/GetStartedGroup.qml')
    accepted = body(source, 'onAccepted:')
    script = """const queued=[],calls=[];
    const Qt={callLater:callback=>queued.push(callback)};
    const EaGlobals={Vars:{showProjectDescriptionDialog:true}};
    const Preferences={newProjectSuRule:'iucr_99',newReportLibraries:'embedded'};
    const AppState={createFailed(){throw Error('creation refused')}};
    let createIntent=null,createOperation=null; const assistantCreate=null;
    const createLife={alive:true};
    const createDialog={projectName:'first',projectDescription:'desc',
      projectLocation:'/chosen/first',
      projectTitle:'title',projectAuthors:'author'};
    const WebFiles={available:false};
    const Session={project:null,projectGeneration:()=>0,createProjectWithOutcome(...args){
      calls.push(args);return {success:true,current:true,error:''}}};
    function chooseCreate(){CHOOSE}
    chooseCreate();
    const group={createLife,createIntent,createOperation,assistantCreate};
    function accept(){BODY}accept.call(createDialog);
    const before=calls.length;
    const flagBeforeCreate=EaGlobals.Vars.showProjectDescriptionDialog;
    createDialog.projectLocation='/other';createDialog.projectName='changed';
    createDialog.projectDescription='changed description';
    createDialog.projectTitle='changed title';createDialog.projectAuthors='changed author';
    queued.splice(0).forEach(callback=>callback());
    process.stdout.write(JSON.stringify({before,calls,flagBeforeCreate,
      flagAfterCreate:EaGlobals.Vars.showProjectDescriptionDialog}));""".replace(
        'BODY', accepted
    ).replace('CHOOSE', body(source, 'function chooseCreate('))
    result = run_javascript(script, timeout=3)
    assert result.returncode == 0, (
        'The actual Create acceptance handler must execute with its captured dialog values: '
        + result.stderr
    )
    observed = json.loads(result.stdout)
    assert [observed['before'], observed['calls']] == [
        0,
        [['first', 'desc', '/chosen/first', 'iucr_99', 'title', 'author', True, '', False]],
    ], 'Create must defer replacement and retain the accepted name, chosen location and metadata'
    assert observed['flagBeforeCreate'] is False, (
        'Create acceptance clears the open-dialog flag before the queued project replacement'
    )
    assert observed['flagAfterCreate'] is False, (
        'The queued project creation keeps the Create dialog flag cleared'
    )


def test_atom_site_position_column_uses_a_choice_with_coordinates():
    source = text('Pages/Structure/AtomSitesGroup.qml')
    assert re.search(r'HeaderLabel\s*\{[^}]*uid:\s*"atom_site.wyckoff_letter"', source), (
        'The atom position column must be labelled WP'
    )
    assert re.search(r'(?:ComboBox|PositionCell)\s*\{', source), (
        'Wyckoff positions must be chosen through a combobox'
    )
    model = (ROOT / 'app/src/structure_view_model.cpp').read_text()
    coordinates = re.search(r'coordinate|position|xyz', model, re.IGNORECASE)
    assert 'multiplicity' in model and coordinates, (
        'Position choices must include multiplicity, letter and catalogue coordinates'
    )


def test_wyckoff_open_list_and_closed_display_have_separate_formats():
    source = text('Pages/Structure/AtomSitesGroup.qml')
    assert (
        'wyckoffLabels' in source
        and 'displayText:' in source
        and 'wyckoffNames[letterIndex]' in source
    ), 'The open WP list must use coordinate labels while the closed display uses only WP names'
    model = (ROOT / 'app/src/structure_view_model.cpp').read_text()
    assert (
        'QStringLiteral(": ")' in model
        and 'wyckoff_coordinates_display(option.coordinates)' in model
    ), 'The open WP choices must join the catalogue name and formatted coordinates with a colon'


def assert_instrument_file_column(experiments):
    experiment_header = block(experiments, 'header:')
    # Two headings can give way to an icon in a narrow table; their words stay in both forms.
    captions = re.findall(
        r'\btext:\s*(?:drawn \? glyph\.text : )?qsTr\("([^"]+)"\)', experiment_header
    )
    assert captions == ['Fitted', 'Name', 'Type', 'Datasets', 'Instrument file'], (
        'Grouped experiments put Instrument file after Datasets and retain their existing columns'
    )
    for caption in ('Fitted', 'Instrument file'):
        for name in ('fullText', 'Accessible.name'):
            assert f'{name}: qsTr("{caption}")' in experiment_header, (
                f'The {caption} heading keeps its words when it is drawn as an icon'
            )
    instrument = object_id(experiments, 'instrumentCell')
    holds = property_value(instrument, 'holds')
    scopes = """
const powder={holdsInstrument:true}, crystal={holdsInstrument:false};
const cases=[
    [false,false,powder], [false,false,crystal], [true,false,powder],
    [true,true,powder], [true,true,crystal], [false,false,null],
];
return cases.map(([scan,series,experiment])=>{
    const group={holdsInstrument:function(experiment) HOLDS_INSTRUMENT};
    return Boolean(HOLDS);
});
""".replace('HOLDS_INSTRUMENT', function_body(experiments, 'holdsInstrument')).replace(
        'HOLDS', holds
    )
    result = run_javascript('process.stdout.write(JSON.stringify((()=>{' + scopes + '})()));')
    assert result.returncode == 0, 'The Instrument file row binding executes: ' + result.stderr
    assert json.loads(result.stdout) == [True, False, False, True, False, False], (
        'ADR-0135 offers Instrument file for ordinary and series powder rows and leaves '
        'single-crystal, plain scan and missing rows without the control'
    )

    measurements = """
const scan=false, series=false;
const group={project:{experimentGroups:{count:1,item:()=>experiment}},
    holdsInstrument:function(experiment) HOLDS_INSTRUMENT};
const experiment={holdsInstrument:true,instrumentFile:'lab.irf'};
const advance=text=>8*text.length, qsTr=text=>text;
const EaStyle={Sizes:{fontPixelSize:14}}, AppSizes={tableCellMargin:5};
const modelRevision=1, rowsRevision=1;
function instrumentText(experiment) INSTRUMENT_TEXT
function loadWidth(text) LOAD_WIDTH
function widestRole(role,title,extra,cut=false) WIDEST_ROLE
const ordinary=widestRole('instrument','Instrument file',0);
experiment.instrumentFile='abcdefghijklmno.irf';
const longName=instrumentText(experiment);
const wider=widestRole('instrument','Instrument file',0);
return [ordinary,longName,wider];
"""
    for placeholder, name in (
        ('HOLDS_INSTRUMENT', 'holdsInstrument'),
        ('INSTRUMENT_TEXT', 'instrumentText'),
        ('LOAD_WIDTH', 'loadWidth'),
        ('WIDEST_ROLE', 'widestRole'),
    ):
        body = function_body(experiments, name).replace(' as ExperimentViewModel', '')
        body = body.replace('table.loadsData(row)', 'false')
        measurements = measurements.replace(placeholder, body)
    observed = run_javascript(
        'process.stdout.write(JSON.stringify((()=>{' + measurements + '})()));'
    )
    assert observed.returncode == 0, 'Instrument file width bindings execute: ' + observed.stderr
    assert json.loads(observed.stdout) == [130, 'abcdef…no.irf', 137], (
        'Instrument file reserves room for its heading and a shortened filename with its caret'
    )


def test_experiment_data_header_and_link_are_declared():
    """The Datasets columns and the experiment's shared input menu keep their roles."""
    source = text('Pages/Experiment/DatasetsGroup.qml')
    assert 'qsTr("Data file")' in source, 'The Datasets table labels its data column Data file'
    file_cell = object_id(source, 'fileCell')
    assert property_value(file_cell, 'horizontalAlignment') == 'Text.AlignLeft', (
        'The Data file cell is left-aligned'
    )
    cell = block(file_cell, 'LoadCellButton {')
    button = object_id(text('Components/LoadCellButton.qml'), 'button')
    assert property_value(button, 'onClicked') == 'cell.clicked(button)', (
        'The caret-bearing file control opens its measured-data menu'
    )
    experiments = text('Pages/Experiment/ExperimentsGroup.qml')
    assert_instrument_file_column(experiments)
    menu = object_id(experiments, 'dataMenu')
    component = text('Components/LoadFileMenu.qml')
    menu_check = """
const observed={file:[],folder:[],web:[],address:[]};
for (const [accepted,adding,scan,takes] of [[false,false,false,true],[true,false,false,true],
                                            [true,true,false,true],[true,true,true,true],
                                            [true,false,false,false],[true,true,false,false],
                                            [true,true,true,false]]) {
    for (const route of Object.keys(observed)) {
        const calls=[];
        const original={id:'original'};
        const dataMenu={target:original,adding,drafting:false};
        let pending;
        const project={id:'owner',
            takesChanges:()=>takes,
            askReplacing:(target,proceed)=>{
                if (!takes) return;
                calls.push(['confirm',target.id]);
                pending=proceed;
            },
            forgetReplacing:()=>calls.push(['forget'])};
        const group={project,scan,
            confirmDataReplacement:function(experiment,adding,proceed) CONFIRM_REPLACEMENT};
        const onlineLoad={
            openFor:(kind,target,joins)=>calls.push(['database',kind,target.id,joins])};
        const webAddress={
            openFor:(kind,target,joins)=>calls.push(['address',kind,target.id,joins])};
        const dataFolderDialog={id:'picker'};
        const families=[{key:'text'},{key:'nexus'}];
        const ApplicationInfo={
            chooseExperimentData:(chosen,types,joins)=>
                calls.push(['choose',chosen.id,types.map(type=>type.key),joins]),
            chooseDatasetFolder:(dialog,owner,chosen,joins)=>
                calls.push(['folder',dialog.id,owner.id,chosen.id,joins])
        };
        with (dataMenu) {
            const handlers={file:FILE,folder:()=>FOLDER,web:()=>WEB,address:()=>ADDRESS};
            handlers[route](families);
        }
        if (pending) {
            dataMenu.target={id:'replacement'};
            dataMenu.adding=!adding;
            if (accepted) pending();
        }
        observed[route].push(calls);
    }
}
return observed;
"""
    menu_check = menu_check.replace(
        'CONFIRM_REPLACEMENT', function_body(experiments, 'confirmDataReplacement')
    )
    for route, signal in (
        ('FILE', 'onFilesChosen'),
        ('FOLDER', 'onFolderChosen'),
        ('WEB', 'onOnlineChosen'),
        ('ADDRESS', 'onAddressChosen'),
    ):
        menu_check = menu_check.replace(route, property_value(menu, signal))
    assert re.search(r'toolTip:.*several', component, re.IGNORECASE), (
        'The shared file action explains that several files invoke the grouping choice'
    )
    assert all(
        f'qsTr("{label}")' in component
        for label in ('From EasyDiffraction database…', 'From web address…')
    ), 'The shared menu labels database search and direct address separately'

    empty_check = (
        'const qsTr=text=>text;const anchor={};const results=[];'
        'for(const [scan,experiment] of [[false,{calculationOnly:false,id:"row"}],'
        '[false,{calculationOnly:true,id:"row"}],[true,{calculationOnly:false,id:"row"}]]){'
        'const calls=[];const group={scan,project:{currentExperiment:{id:"scan"}},'
        'dataMenuRequested:(target,item,replacing,adding)=>'
        'calls.push([target.id,item===anchor,replacing,adding])};'
        'const row={experiment,index:2,fileLabel:scan?".dat":"other.edi",'
        'file:"full file name",name:"shown name"};'
        'String.prototype.arg=function(value){return this.replace("%1",value)};'
        'const fileCell={empty:('
        + property_value(file_cell, 'empty')
        + ')};('
        + property_value(cell, 'onClicked')
        + ')(anchor);results.push([fileCell.empty,('
        + property_value(cell, 'text')
        + '),('
        + property_value(cell, 'toolTip')
        + '),('
        + property_value(cell, 'labelObjectName')
        + '),calls]);}return results;'
    )
    widths = re.search(r'(?m)^\s*columns:\s*(\[[^\n]+\])', source)
    assert widths, 'The Datasets table declares each column through the shared width rule'
    common = text('Components/DataTable.qml')
    filler = block(common, 'readonly property int fillerIndex: {').split('{', 1)[1]
    filler = filler.rsplit('}', 1)[0]
    widths_check = (
        'const observations=[[930,[]],[360,[]],[930,["T","Press","H"]],'
        '[520,["T","Press","H"]]].map(([width,scanColumns])=>{'
        'const group={scan:scanColumns.length>0,scanColumns,'
        'fitColumnWidth:35,startColumnWidth:31};'
        'const numberColumnWidth=20,controlColumnWidth=25,rowPadding=3,contentGap=14;'
        'const AppSizes={tableControlWidth:25,tableCellMargin:5};'
        'const EaStyle={Sizes:{fontPixelSize:14,tableColumnSpacing:4,smallIconPixelSize:12}};'
        'const advance=text=>8*text.length;'
        'const widestText=(role,title,cut)=>role==="name"&&title==="Name"&&cut?110:'
        'role==="file"&&title==="Data file"?(cut?90:140):-999;'
        'const qsTr=value=>value;const naturalTextColumnWidth=(role,title)=>'
        'role==="name"&&title==="Name"?300:-999;'
        + experiment_column_bindings(block(source, 'DataTable {'))
        + 'const columns=('
        + widths[1]
        + ');const equalColumns=false,spreadColumns=[],kindModel=false;'
        'const kindFloors=(' + property_value(common, 'kindFloors') + ');'
        'const surplusColumn=()=>{' + filler + '};'
        'return [columns,surplusColumn(),shares.value,shares.values];});'
        'return observations;'
    )
    result = run_javascript(
        'const menu=()=>{'
        + menu_check
        + '};const empty=()=>{'
        + empty_check
        + '};const widths=()=>{'
        + widths_check
        + '};'
        'process.stdout.write(JSON.stringify([menu(),empty(),widths()]));',
        timeout=5,
    )
    assert result.returncode == 0, (
        'The real dataset menu and Datasets column declarations evaluate: ' + result.stderr
    )
    observations = json.loads(result.stdout)
    assert observations[0] == {
        route: [
            [['confirm', 'original']],
            [['confirm', 'original'], [*destination, False]],
            [['forget'], [*destination, True]],
            [['confirm', 'original'], [*destination, True]],
            [],
            [['forget']],
            [],
        ]
        for route, destination in {
            'file': ['choose', 'original', ['text', 'nexus']],
            'web': ['database', 'data', 'original'],
            'address': ['address', 'data', 'original'],
            'folder': ['folder', 'picker', 'owner', 'original'],
        }.items()
    }, (
        'Every file, folder, database and address action asks the initiating row before '
        'replacement or a scan load, and retains that row and intent after acceptance. '
        'Declining opens nothing and a non-scan add clears old consent and proceeds. '
        'A project that takes no changes asks and opens nothing.'
    )
    assert observations[1] == [
        [False, 'other.edi', 'full file name', 'datasets.file.2', [['row', True, True, False]]],
        [
            True,
            'Load',
            'Without data, edi calculates a pattern',
            '',
            [['row', True, False, False]],
        ],
        [False, '.dat', 'full file name', 'datasets.file.2', [['scan', True, False, False]]],
    ], (
        'A populated file or extension retains the full filename in its tooltip and opens the '
        'row replacement menu or the scan load menu. Empty simulation rows offer Load and '
        'explain that edi calculates a pattern without data.'
    )
    assert observations[2] == [
        [[20, 25, 35, 300, -1, 0.001, 0.001, 25], 4, 0, 0],
        [[20, 25, 35, 139, -1, 0.001, 0.001, 25], 4, 0, 0],
        [[20, 25, 35, 300, 140, 31, -1, 0.001], 6, 40, 158],
        [[20, 25, 35, 131, 90, 31, -1, 0.001], 6, 40, 158],
    ], (
        'Name keeps its natural width when roomy and yields with scan values under pressure. '
        'The scan file stays within the fixture cut and natural widths of 90 and 140, '
        'Start follows it at its own width, and the extracted values are all as wide as the '
        'widest whole text among them, also where there is more room. '
        'On ordinary lists the file remains the filler and Start has no visible column.'
    )


def test_diagnostics_uses_the_preferences_shared_control_width():
    # Before: the Logging level box supplied the width. After: the dialog's
    # common control column supplies every full-width button and box.
    authored = 'Item {\n component RowButton: Button { width: 37 }\n}'
    assert body(authored, 'component RowButton:').strip() == 'width: 37', (
        'The declaration observer must distinguish an inline component colon '
        'from a property binding'
    )
    source = text('Components/AppPreferencesDialog.qml')
    button = item(source, 'preferences.diagnostics')
    assert property_value(button, 'text') == 'qsTr("Show diagnostics")', (
        'Diagnostics Show remains the actual preferences.diagnostics button'
    )
    assert property_value(button, 'onClicked') == 'diagnostics.open()', (
        'The actual Diagnostics button opens the diagnostics dialog'
    )
    start = source.index(button)
    assert re.search(r'FieldButton\s*$', source[:start]), (
        'Diagnostics uses the shared Preferences field button'
    )
    declaration = body(source, 'component FieldButton:')
    assert re.search(r'\bwidth:\s*dialog\.columnWidth\b', declaration), (
        'The actual Diagnostics button uses the dialog shared control column'
    )
    assert property_value(source, 'columnWidth') == (
        'Math.floor((contentRowWidth - columnSpacing) / 2)'
    ), 'Preferences gives every control the same measured two-column width'


@pytest.mark.parametrize(
    ('folder', 'name', 'expected'),
    [
        ('/chosen///', 'first', '/chosen/first'),
        ('/chosen/', 'renamed', '/chosen/renamed'),
        ('/', 'first', '/first'),
        ('C:\\chosen\\\\', 'first', 'C:\\chosen\\first'),
    ],
)
def test_create_location_joins_folder_and_edited_name_once(folder, name, expected):
    source = text('Base/Gui/Components/ProjectDescriptionDialog.qml')
    separator = '\\' if folder.startswith('C:') else '/'
    script = 'const EaLogic={Utils:{osPathSep:()=>' + json.dumps(separator) + '}};'
    script += 'function joinedPath(folder,name){' + body(source, 'function joinedPath(') + '}'
    script += (
        'process.stdout.write(joinedPath(' + json.dumps(folder) + ',' + json.dumps(name) + '));'
    )
    result = run_javascript(script, timeout=3)
    assert result.returncode == 0, 'The actual create-dialog path join must execute'
    assert result.stdout == expected, (
        'A chosen folder and an edited project name must join with exactly one native separator'
    )


def test_save_asks_once_then_uses_the_existing_location():
    source = text('Main.qml')
    accepted = body(item(source, 'saveAs.choice'), 'onAccepted:')
    picker = body(object_id(source, 'saveZip'), 'onAccepted:')
    replace = body(item(source, 'saveAs.replace'), 'onAccepted:')
    script = (
        """let asks=0,saves=0,assistantSaveIntent="";const typed=[];
    const calls=[],replacement=[];
    let currentRequest=53;
    const saveReplace={request:0,visible:true,
      open(){this.visible=true;
        replacement.push(['question',this.request,this.folder.split(String.fromCharCode(92)).join('/'),
          this.projectName])}};
    const saveAsChoice={
      zip:false,h5:false,copy:false,diskWritable:true,linkedData:false,dataChoice:"copy",
      open(){asks++}};
    const WebFiles={available:false};
    const window={saveProjectAs,assistantSaveIntent:'',
      finishTyping(){typed.push(asks+saves)}};
    const AppState={textEdit:null,
      retirePopup(popup){replacement.push(['retire',popup===saveReplace,popup.visible]);
        popup.visible=false},
      saveAsFinished(saved){replacement.push(['settled',saved])}};
    const DialogFolders={remember(key,path){replacement.push(['remember',key,path])}};
    const saveError={open(){throw Error('save failed')}};
    let tutorial=false;
    const guard=()=>true;
    const tutorialPanel={browserSaveRequest(){
      return tutorial?{ownsSave:guard,downloadName:'lesson.zip'}:null;
    }};
    const Session={project:{path:'/chosen/first'},untitled:false,needsSaveAs:true,
      save(){saves++;return true},
      setNextSaveData(value){if(value!=="")throw Error('Unexpected linked data')},
      downloadWebProject(owner,name){calls.push(['download',owner===guard,name])},
      saveWebProjectAs(format,copy,owner){calls.push(['web',format,copy,owner===guard])},
      saveAsCurrent(request){return request===currentRequest},
      answerSaveAs(request,path,zip,ending){
        replacement.push(['answer',request,path,zip,ending]);return path+'.'+ending},
      finishSaveAs(request){
        replacement.push(['write',request]);currentRequest=0;return true},
      suggestedSaveTarget(zip){return zip?'/chosen/name.zip':'/chosen/name'}};
    const saveZip={request:53,selectedFile:'/chosen/name',ending:'zip',
      openAt(path){calls.push(['zip',path])}};
    const saveFolder={openAt(path){calls.push(['folder',path])}};
    function saveProject(){SAVE_ACTION}
    function saveProjectAs(intent=""){SAVE_AS_ACTION}
    function accept(){with(saveAsChoice){ACCEPT_CHOICE}}
    function acceptArchiveName(){with(saveZip){ACCEPT_ARCHIVE}}
    function acceptReplace(){with(saveReplace){CONFIRM_REPLACE}}
    saveProject();Session.needsSaveAs=false;saveProject();
    for(const browser of [false,true])
    for(const zip of [false,true])for(const copy of [false,true]){
      WebFiles.available=browser;Object.assign(saveAsChoice,{zip,copy});accept();}
    WebFiles.available=true;saveAsChoice.diskWritable=false;accept();
    tutorial=true;accept();saveAsChoice.diskWritable=true;accept();
    tutorial=false;saveAsChoice.h5=true;
    for(const copy of [false,true]){saveAsChoice.copy=copy;accept();}
    WebFiles.available=false;acceptArchiveName();acceptReplace();acceptReplace();
    process.stdout.write(JSON.stringify({lifecycle:[asks,saves],typed,calls,replacement}));"""
        .replace('SAVE_ACTION', body(source, 'function saveProject('))
        .replace('SAVE_AS_ACTION', body(source, 'function saveProjectAs('))
        .replace('ACCEPT_CHOICE', accepted)
        .replace('ACCEPT_ARCHIVE', picker)
        .replace('CONFIRM_REPLACE', replace)
    )
    outcome = run_javascript(script, timeout=3)
    assert outcome.returncode == 0, (
        'The actual Save actions must execute both lifecycle states and all destinations: '
        + outcome.stderr
    )
    observed = json.loads(outcome.stdout)
    assert observed['lifecycle'] == [1, 1], (
        'Save must open the format dialog once and save later changes in '
        'place without another dialog'
    )
    assert observed['typed'] == [0, 1], (
        'Each Save first takes the text still being typed, before it asks or writes'
    )
    assert observed['calls'] == [
        ['folder', '/chosen/name'],
        ['folder', '/chosen/name'],
        ['zip', '/chosen/name.zip'],
        ['zip', '/chosen/name.zip'],
        ['web', 'folder', False, False],
        ['web', 'folder', True, False],
        ['web', 'zip', False, False],
        ['web', 'zip', True, False],
        ['download', False, ''],
        ['download', True, 'lesson.zip'],
        ['web', 'zip', True, True],
        ['web', 'h5', False, False],
        ['web', 'h5', True, False],
    ], (
        'The native Save chooser preserves destinations and flags, routes NeXus, and carries '
        'tutorial ownership across both browser routes'
    )

    assert observed['replacement'] == [
        ['retire', True, True],
        ['remember', 'saveProject', '/chosen/name'],
        ['answer', 53, '/chosen/name', True, 'zip'],
        ['question', 53, '/chosen', 'name.zip'],
        ['write', 53],
        ['settled', True],
    ], (
        'Save As retires an earlier question and writes the confirmed archive once '
        'using the same request the picker supplied'
    )


@pytest.mark.parametrize('kind', ['polynomial', 'chebyshev'])
def test_each_coefficient_background_has_a_table_layout(kind):
    source = text('Pages/Experiment/BackgroundGroup.qml')
    assert re.search(r'"' + kind + r'"\s*:', source), (
        'Polynomial and Chebyshev backgrounds must each select a coefficient layout'
    )
    assert re.search(r'coef|coefficient', source, re.IGNORECASE), (
        'Coefficient backgrounds must expose their coefficient values'
    )
    assert re.search(r'append\(', source) and re.search(r'remove\(', source), (
        'Coefficient tables must offer the same append and remove actions as line-segment points'
    )


def test_background_type_selector_applies_the_choice():
    source = text('Pages/Experiment/BackgroundGroup.qml')
    selector = source[source.index('objectName: "background.type"') :]
    selector = selector[: selector.index('\n    }')]
    assert re.search(r'on(?:Selected|Activated|Chosen|Committed|TokenChanged):', selector), (
        'The background type selector must apply the chosen value'
    )
    header = (ROOT / 'app/src/experiment_view_model.hpp').read_text()
    declaration = re.search(r'Q_PROPERTY\(QString backgroundType[^\n]+', header)
    assert declaration and 'NOTIFY' in declaration[0] and 'CONSTANT' not in declaration[0], (
        'The selected background type must notify the view when it changes'
    )


def test_background_switch_requires_confirmation_before_discarding_rows():
    source = text('Pages/Experiment/BackgroundGroup.qml')
    match = re.search(
        r'function chooseType\(token(?:: string)?\)\s*\{(.*?)\n    \}', source, re.DOTALL
    )
    assert match, 'Background replacement must distinguish empty models from models holding rows'
    script = (
        'const outcomes=[true,false].map(takes=>{'
        'const Session={project:{takesChanges:()=>takes}};'
        'const experiment={backgroundType:"polynomial"};'
        'const points={count:0}; const terms={count:3};'
        'const typeQuestion={opened:false,open(){this.opened=true}};'
        'function chooseType(token){' + match[1] + '}'
        'chooseType("chebyshev");'
        'return [experiment.backgroundType,'
        'typeQuestion.opened,typeQuestion.token ?? null,typeQuestion.rows ?? null];});'
        'process.stdout.write(JSON.stringify(outcomes));'
    )
    outcome = run_javascript(script, timeout=3)
    assert outcome.returncode == 0, 'The production switch must evaluate before any mutation'
    assert json.loads(outcome.stdout) == [
        ['polynomial', True, 'chebyshev', 3],
        ['polynomial', False, None, None],
    ], (
        'Choosing another type with rows must leave the old model intact pending confirmation, '
        'and a project that takes no changes asks nothing'
    )
    assert 'Dialog.Cancel' in source and 'onAccepted:' in source, (
        'Replacing background rows must permit cancellation and require explicit acceptance'
    )
    assert re.search(r'qsTr\("[^"\n]*(?:empty|removed)', source), (
        'The switch question must tell the user that the old rows are removed'
    )


def test_coefficient_editing_and_constants_have_writable_controls():
    source = text('Pages/Experiment/BackgroundGroup.qml')
    for identity in ('origin', 'xMin', 'xMax', 'order', 'coef'):
        assert re.search(r'background\.' + identity + r'(?:\.\$\{[^}]+\})?["`]', source), (
            'Coefficient backgrounds must expose editable constants, order and coefficients'
        )
    assert 'setOrder(' in source and 'ParameterCell {' in source, (
        'Order must commit to the model and coefficient must retain parameter editing parity'
    )


@pytest.mark.parametrize(
    ('kind', 'page', 'method'),
    [
        ('experiment', 'Experiment/ExperimentsGroup.qml', 'duplicateExperiment'),
        ('structure', 'Structure/StructuresGroup.qml', 'duplicateStructure'),
    ],
)
def test_duplicate_group_action_is_reachable(kind, page, method):
    source = text('Pages/' + page)
    marker = f'objectName: "{kind}s.duplicate"'
    assert marker in source, 'The group must expose its independent Duplicate action'
    start = source.rfind('EaElements.SideBarButton {', 0, source.index(marker))
    action = body(source[start:], 'EaElements.SideBarButton')
    assert f'qsTr("Duplicate {kind}")' in action, (
        'The group Duplicate action must name its block kind'
    )
    assert 'group.project.' + method + '()' in action, (
        'The Duplicate action must dispatch the production project operation'
    )
    header = (ROOT / 'app/src/project_view_model.hpp').read_text()
    assert 'Q_INVOKABLE bool ' + method + '();' in header, (
        'The project must expose the Duplicate operation to the actual app'
    )
    if kind == 'experiment':
        assert 'canCreateExperiment' in action, (
            'Scan admission must disable experiment duplication'
        )
