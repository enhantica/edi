"""Scan integration seams from the saved-file contract and owner records."""

from __future__ import annotations

import fnmatch
import hashlib
import json
import os
import re
import shlex
import shutil
import subprocess
import tempfile
from pathlib import Path

import pytest
import yaml

from tests.fixtures.native_process import native_executable
from tests.integration.py.test_scan_app_contract import (
    APP,
    ROOT,
    block,
    evaluate,
    experiment_column_bindings,
    item,
    javascript,
    number_label_display,
    object_id,
    property_value,
    require,
    source,
    spans,
)


def test_scan_worker_routes_both_modes_to_existing_driver(tmp_path):
    text = re.sub(
        r'//[^\n]*|/\*.*?\*/', '', (ROOT / 'core/src/fit_job.cpp').read_text(), flags=re.DOTALL
    )
    actual = [row.split(':') for row in worker_dispatch(text, tmp_path)]
    assert [row[:1] + row[3:] for row in actual] == [
        ['sequential', '33', '55', '44', '66'],
        ['independent', '33', '55', '44', '66'],
        ['joint scan', '33', '55', '44', '66', '77'],
        ['joint', '33'],
    ], (
        'Scan worker wiring: each scan mode reaches its own driver with cancellation, '
        'scan-start, per-file completion and fitted-project subscribers'
    )
    assert all(row[1] in {'0', '11'} and row[2] in {'0', '22'} for row in actual), (
        'Scan worker wiring: optional iteration and fit-preamble callbacks may be absent; '
        'when forwarded they keep their subscriber identities'
    )


def test_scan_availability_and_joint_mode_follow_scan_declaration(tmp_path):
    model = source('src/analysis_view_model.cpp')
    # Observe the option producer consumed by the actual mode selector.
    require(
        source('qml/Pages/Analysis/FittingModeGroup.qml'),
        r'options:\s*row\.analysis\s*\?\s*row\.analysis\.fittingModeOptions',
        'Scan mode wiring: the actual picker uses the guarded options model',
    )
    assert joint_options(model, tmp_path) == ['1', '1', '1'], (
        'Scan mode wiring: the consumed picker offers Joint for several experiments '
        'and for a declared scan, including after returning to the experiment view'
    )


def test_scan_stop_continue_and_follow_have_model_state(tmp_path):
    selection = selection_follow(source('src/project_view_model.cpp'), tmp_path, program_only=True)
    states = fit_state(
        source('src/fit_view_model.hpp'),
        source('src/fit_view_model.cpp'),
        tmp_path,
        program_only=True,
    )
    program = (
        selection.replace('int main()', 'void selection_observation()')
        + '\n'
        + states.replace('int main()', 'void state_observation()')
        + '\nint main(){selection_observation();state_observation();}'
    )
    observed = cpp_probe(program, tmp_path)
    assert observed[0] == '0:2', (
        'Follow wiring: a changed valid manual dataset selection disables Follow '
        'and keeps the chosen dataset selected'
    )
    assert observed[3:-3] == [
        '2:0:marking=0@1:publish=0@2',
        '-1:0:marking=0@1:publish=0@-1',
        '1:1',
        '1:1',
        '1:1',
        '2:0:publish=0@2',
    ], (
        'Experiment selection stops active peak marking on the old bank before publishing '
        'a changed bank or no selection, and leaves marking alone for unchanged or invalid '
        'indices and when it is already stopped'
    )
    assert observed[-3:] == ['0:0', '1:0', '0:1'], (
        'Scan state wiring: the consumed getters distinguish idle, '
        'running scan and stopped continuation'
    )


def structure_selector_script(text):
    selector = block(text, 'MainAreaBlockSelector {')
    expressions = {
        name: property_value(selector, name)
        for name in ('blocks', 'blockIndex', 'blockKind', 'onBlockActivated')
    }
    return (
        '(()=>{const project={structures:{tag:"structures"},experimentGroups:{tag:"groups"},'
        'currentStructureIndex:2,currentExperimentGroup:5,'
        'selectExperimentGroup(index){this.currentExperimentGroup=index}};const seen=[];'
        'const keys=["structure","pattern","meascalc","correlations","stacked","map","evolution"];'
        'for(const currentKey of keys){'
        'project.currentStructureIndex=2;project.currentExperimentGroup=5;'
        'const view={project,currentKey};'
        'view.structureShown=(' + property_value(text, 'structureShown') + ');'
        'const experiments=(' + property_value(selector, 'experiments') + ');'
        'seen.push([('
        + expressions['blocks']
        + ').tag,('
        + expressions['blockIndex']
        + '),('
        + expressions['blockKind']
        + ')]);'
        '(' + expressions['onBlockActivated'] + ')(7);'
        'seen.push([project.currentStructureIndex,project.currentExperimentGroup]);}'
        'const absent=[false,true].map(experiments=>{const view={project:null};return ['
        + expressions['blocks']
        + ','
        + expressions['blockIndex']
        + '];});return [seen,absent];})()'
    )


def assert_structure_selector(text):
    assert javascript('console.log(JSON.stringify(' + structure_selector_script(text) + '));') == (
        STRUCTURE_SELECTION
    ), 'The shared selector isolates the active collection on every tab and hides a closed project'


STRUCTURE_SELECTION = [
    [
        ['structures', 2, 'structure'],
        [7, 5],
        *[['groups', 5, 'experiment'], [2, 7]] * 6,
    ],
    [[None, -1], [None, -1]],
]


def test_empty_selectors_are_hidden_on_experiment_and_structure_pages():
    main = source('qml/Components/MainView.qml')
    selector = block(main, 'MainAreaBlockSelector {')
    visible = property_value(selector, 'visible')
    placement = source('qml/Components/MainAreaBlockSelector.qml')
    datasets = object_id(placement, 'datasetSelector')
    shown = '[null,{count:0},{count:3}].map(blocks=>(' + visible + '))'
    dataset_shown = (
        '["structure","experiment"].map(blockKind=>'
        '[null,{count:0},{count:1},{count:2}].map(datasets=>{'
        'const placement={showsDatasets:('
        + property_value(placement, 'showsDatasets')
        + ')};return ('
        + property_value(datasets, 'visible')
        + ');}))'
    )
    scripts = [structure_selector_script(main)]
    for original, replacement in (
        ('!view.structureShown', 'view.structureShown'),
        ('currentKey === "structure"', 'currentKey === "pattern"'),
        (
            'view.project.currentExperimentGroup : view.project.currentStructureIndex',
            'view.project.currentStructureIndex : view.project.currentExperimentGroup',
        ),
        ('view.project.selectExperimentGroup(index)', 'view.project.selectExperimentGroup(0)'),
    ):
        changed = main.replace(original, replacement)
        assert changed != main, 'A selector escape control changes its intended binding'
        scripts.append(structure_selector_script(changed))
    observed = javascript(
        'console.log(JSON.stringify(['
        + shown
        + ','
        + dataset_shown
        + ','
        + ','.join(scripts)
        + ']));'
    )
    assert observed[:2] == [[False, False, True], [[False] * 4, [False, False, False, True]]], (
        'Hide empty or absent collections and show the dataset selector for multiple datasets'
    )
    assert observed[2] == STRUCTURE_SELECTION, (
        'The Structure tab selects a structure and every other tab selects an experiment group '
        'without changing the other selection'
    )
    assert all(result != STRUCTURE_SELECTION for result in observed[3:]), (
        'Every changed selector binding must violate the observed routing'
    )


def dataset_selector_script(selector):
    index = property_value(selector, 'datasetIndex')
    selection = '(function()' + index + ')()' if index.startswith('{') else '(' + index + ')'
    return (
        '(()=>{const datasetModel={count:2,text:(i,key)=>key==="block"?[42,19][i]:null};'
        'const scan={scan:true,currentDatasetIndex:42,currentExperimentIndex:42,'
        'datasets:datasetModel};'
        'const banked={scan:false,currentDatasetIndex:0,currentExperimentIndex:43,'
        'datasets:datasetModel};'
        'return [[true,scan,1],[true,banked,1],[false,banked,null],[true,null,null]]'
        '.map(([experiments,project,pick])=>{const view={project};'
        'const selected='
        + selection
        + ';if(pick!==null) ('
        + property_value(selector, 'onDatasetActivated')
        + ')(pick);return [selected,project?.currentExperimentIndex??null];});})()'
    )


def test_selector_moves_to_main_tab_bar_once():
    main = source('qml/Components/MainView.qml')
    assert main.count('MainAreaBlockSelector {') == 1, (
        'The shared main view owns exactly one selector row'
    )
    for page in ('Experiment', 'Structure', 'Analysis'):
        text = source(f'qml/Pages/{page}/{page}Page.qml')
        assert not re.search(r'\b(?:BlockSelector|MainAreaBlockSelector)\s*\{', text), (
            'The browsing pages use the common selector row'
        )
    placement = source('qml/Components/MainAreaBlockSelector.qml')
    assert len(re.findall(r'(?m)^\s*BlockSelector\s*\{', placement)) == 2, (
        'One selector row contains exactly one main selector and one dataset selector'
    )
    assert len(re.findall(r'(?m)^\s*SeriesSelectors\s*\{', placement)) == 1, (
        'The same row owns the bank selector for a multi-bank measurement'
    )
    primary = object_id(placement, 'selector')
    datasets = object_id(placement, 'datasetSelector')
    for selector in (primary, datasets):
        assert property_value(selector, 'width') == 'placement.selectorWidth', (
            'Both selectors receive their share of the same adaptive row width'
        )
    for name in ('blocks', 'blockIndex', 'blocksTextRole'):
        require(
            placement,
            r'property alias ' + name + r': selector\.' + name + r'\s*(?:\n|$)',
            'The selector row forwards the model, text role and index to its main picker',
        )
    assert property_value(primary, 'onBlockActivated') == (
        'index => placement.blockActivated(index)'
    ), 'Activating the main picker preserves the original selected row'
    assert (
        property_value(datasets, 'blocks')
        == ('placement.showsDatasets ? placement.datasets : null')
        and property_value(datasets, 'blockIndex') == 'placement.datasetIndex'
    ), 'The dataset picker consumes the dataset collection and index of the current experiment'
    assert property_value(datasets, 'onBlockActivated') == (
        'index => placement.datasetActivated(index)'
    ), 'Activating the dataset picker forwards the index through its distinct signal'
    picker = block(source('qml/Components/BlockSelector.qml'), 'SearchableComboBox {')
    assert property_value(picker, 'model') == 'blocks' and (
        property_value(picker, 'currentIndex') == 'blockIndex'
    ), 'The shared picker displays the forwarded collection and selected row'
    handler = property_value(picker, 'onActivated')
    activation = (
        '(()=>{const Qt={binding:f=>f()};let picked=[];const '
        'row={blockActivated:i=>picked.push(i)};const '
        'selector={blockIndex:3,currentIndex:0};('
        + handler
        + ')(17);return [picked,selector.currentIndex];})()'
    )
    selector = block(main, 'MainAreaBlockSelector {')
    damaged = selector.replace(
        'view.project.currentDatasetIndex', 'view.project.currentExperimentIndex'
    )
    assert damaged != selector, 'The regression control reaches the dataset selection binding'
    picked, blocks, wrong_index, routed = javascript(
        'console.log(JSON.stringify(['
        + activation
        + ','
        + dataset_selector_script(selector)
        + ','
        + dataset_selector_script(damaged)
        + ','
        + structure_selector_script(main)
        + ']));'
    )
    assert picked == [[17], 3], (
        'Picker activation forwards the source index and restores the shared selection binding'
    )
    assert blocks == [[42, 1], [0, 19], [-1, 19], [-1, None]], (
        'The selector reads the current dataset even on a non-first bank, activates a scan '
        'row or an ordinary dataset block, and clears on Structure or without a project'
    )
    assert wrong_index != blocks, (
        'Reading the selected bank block as a dataset row must fail the selector witness'
    )
    assert routed == STRUCTURE_SELECTION, (
        'The selector line still routes by the active structure or experiment tab'
    )


def assert_scan_start_header(qml, header):
    labels = []
    declaration = 'EaComponents.ListViewLabel {'
    for match in re.finditer(re.escape(declaration), header):
        label = block(header[match.start() :], declaration)
        caption = re.search(r'text:\s*qsTr\("([^\"]+)"\)', label)
        if caption:
            visible = (
                property_value(label, 'visible')
                if re.search(r'(?m)^\s*visible:', label)
                else 'true'
            )
            labels.append(f'[{json.dumps(caption[1])},({visible})]')
    assert len([label for label in labels if '"Start"' in label]) == 1, (
        'One declared header owns the Start label'
    )
    start_radio = property_value(item(qml, 'datasets.start.${row.index}'), 'visible')
    visible_labels = f'[{",".join(labels)}].filter(([,shown])=>shown).map(([label])=>label)'
    observed_start = javascript(
        'const states=[{scan:false,series:false},{scan:true,series:false},'
        '{scan:true,series:true}];console.log(JSON.stringify(states.map(group=>['
        + visible_labels
        + ','
        + start_radio
        + '])));'
    )
    assert observed_start == [
        [['Fitted', 'Name', 'Data file'], False],
        [['Fitted', 'Name', 'Data file', 'Start'], True],
        [['Fitted', 'Name', 'Data file'], False],
    ], (
        'Visible Datasets headers keep their order and the Start header and row radio appear '
        'together only for a sequential scan template'
    )


def test_scan_explorer_header_has_declared_columns_in_order():
    qml = source('qml/Pages/Experiment/DatasetsGroup.qml')
    header = block(qml, 'header:')
    assert_scan_start_header(qml, header)
    assert 'text:' not in block(header, 'EaComponents.ListViewLabel {'), (
        'Dataset list labels: the first number column stays present with an empty header'
    )
    repeater = block(header, 'Repeater {')
    table = block(qml, 'DataTable {')
    common = source('qml/Components/DataTable.qml')
    table_id = property_value(table, 'id')
    context = (
        'const project={datasets:{columns:["temperature (K)","field '
        '(T)"],rowCount:()=>29,extractColumns:["temperature (K)","field (T)"]}};'
        'const group={project};const '
        + table_id
        + '={sourceModel:('
        + property_value(table, 'sourceModel')
        + ')};const sourceModel='
        + table_id
        + '.sourceModel;const mirrorsRows=('
        + property_value(common, 'mirrorsRows')
        + ');table.mirrorsRows=mirrorsRows;const rowsMirror={source:('
        + property_value(block(common, 'ListModelMirror {'), 'source')
        + ')};'
        + table_id
        + '.model=('
        + property_value(common, 'model')
        + ');'
    )
    model = property_value(repeater, 'model')
    refresh = 'group.scanColumns=(' + property_value(qml, 'scanColumns') + ');'
    label = block(repeater, 'NumberLabel {')
    label_display = number_label_display(property_value(label, 'number'))
    program = (
        context
        + 'Object.assign(group,{scan:true,series:false,startColumnWidth:31,fitColumnWidth:24});'
        'const AppSizes={tableControlWidth:25,tableCellMargin:5};'
        'const EaStyle={Sizes:{fontPixelSize:14,tableColumnSpacing:4}};const width=930;'
        'const count=29;const boldMetrics={advanceWidth:s=>s==="29"?12.25:99};'
        + block(common, 'function numberColumnWidthFor(')
        .replace('rows: int', 'rows')
        .replace('): real', ')')
        + 'const numberColumnWidth=('
        + property_value(common, 'numberColumnWidth')
        + ');'
        'const naturalTextColumnWidth=()=>90,widestText=()=>90,qsTr=s=>s;'
        'const rowPadding=3,contentGap=14,controlColumnWidth=25,advance=s=>8*s.length;'
        'const column={modelData:"field (T)"};const modelData=column.modelData;'
        + refresh
        + experiment_column_bindings(table)
        + 'const observed={connected:('
        + table_id
        + '.model===rowsMirror && rowsMirror.source===project.datasets),'
        'width:(' + property_value(table, 'columns') + ')[0],'
        'columns:(' + model + '),label:(' + label_display + ')};'
        'project.datasets.columns=["pressure (bar)"];'
        'project.datasets.extractColumns=["pressure (bar)"];'
        + refresh
        + 'observed.changed=('
        + model
        + ');'
        'console.log(JSON.stringify(observed));'
    )
    observed = javascript(program)
    assert observed['connected'], (
        'Dataset list wiring: displayed extract headers belong to the dataset '
        'source actually mirrored'
    )
    assert observed['width'] == 23, (
        'The empty number header retains the measured row-number width and both shared margins'
    )
    assert observed['columns'] == ['temperature (K)', 'field (T)'], (
        'Dataset list wiring: the displayed header uses every extract rule '
        'label and unit in model order'
    )
    wide, narrow = observed['label']
    assert wide == ['field (T)', 14, 'field (T)', False], (
        'Dataset list wiring: each repeated extract header displays its own label and unit'
    )
    assert narrow == wide, (
        'A narrow extract header keeps its label and unit at the same size: words lose no digits'
    )
    assert observed['changed'] == ['pressure (bar)'], (
        'Dataset list wiring: changing the selected table model changes its '
        'displayed extract headers'
    )


def evolution_component():
    page = source('qml/Components/MainView.qml')
    items = re.search(r'items:\s*\[([\s\S]*?)\n\s*\]', page)
    assert items, 'Evolution wiring: the analysis main view declares its tab content'
    components = re.findall(r'(?m)^\s*(\w+)\s*\{', items.group(1))
    assert components.count('EvolutionChart') == 1, (
        'Evolution wiring: the main view mounts exactly one evolution chart beside correlations'
    )
    paths = list((APP / 'qml').rglob('EvolutionChart.qml'))
    assert len(paths) == 1, 'Evolution wiring: the mounted evolution chart resolves uniquely'
    return source(paths[0].relative_to(APP))


def assert_evolution_axis_animation(qml):
    layer = item(qml, 'evolution.points')
    ranges = block(qml, 'RangeAnimation {')
    assert property_value(ranges, 'id') == 'viewRanges', (
        'Evolution wiring: the ranges consumed by both axes belong to the shared animation'
    )
    axis_context = (
        'const evolution={};const chart={};'
        'const viewRanges={};const EaStyle={Times:{chartAnimation:250}};'
        'chart.reportRange=[-9,20,11,70];'
    )
    for name in ('axisX', 'axisY'):
        axis = block(qml, name + ': ValueAxis {')
        axis_context += (
            'const ' + name + '={get min(){return (' + property_value(axis, 'min') + ');},'
            'get max(){return (' + property_value(axis, 'max') + ');}};'
        )
    axis_outputs = ['axisX.min', 'axisX.max', 'axisY.min', 'axisY.max'] + [
        property_value(layer, prop) for prop in ('xMin', 'xMax', 'yMin', 'yMax')
    ]
    animation_inputs = [
        property_value(ranges, prop) for prop in ('fitted', 'zoom', 'duration', 'active')
    ]
    # Feed distinct rendered frames at the animation's output boundary.
    axes = evaluate(
        '['
        '[true,false,true,[2,12,10,30],[],[2,12,10,30]],'
        '[true,false,true,[-3,17,-0.5,93],[1,7,12,20],[0,8,11,23]],'
        '[true,false,true,[-3,17,-0.5,93],[],[-2,13,2,75]],'
        '[false,true,true,[2,12,10,30],[],[-9,20,11,70]],'
        '[false,false,false,[2,12,10,30],[],[0,1,0,1]]'
        '].map(([hasModel,fromReport,shown,[xMin,xMax,yMin,yMax],zoom,frame])=>{'
        'Object.assign(evolution,{xMin,xMax,yMin,yMax});'
        'Object.assign(chart,{evolution:hasModel?evolution:null,fromReport,shown,zoom});'
        'viewRanges.ranges=frame;return [['
        + ','.join(animation_inputs)
        + '],['
        + ','.join(axis_outputs)
        + ']];})',
        axis_context,
    )
    assert [inputs for inputs, _ in axes] == [
        [[2, 12, 10, 30], [], 250, True],
        [[-3, 17, -0.5, 93], [1, 7, 12, 20], 250, True],
        [[-3, 17, -0.5, 93], [], 250, True],
        [[-9, 20, 11, 70], [], 250, True],
        [[0, 1, 0, 1], [], 250, False],
    ], (
        'Evolution wiring: the shared animation receives each fitted bounds source, '
        'zoom or reset, and the shared chart duration and visibility'
    )
    assert [outputs for _, outputs in axes] == [
        [2, 12, 10, 30] * 2,
        [0, 8, 11, 23] * 2,
        [-2, 13, 2, 75] * 2,
        [-9, 20, 11, 70] * 2,
        [0, 1, 0, 1] * 2,
    ], (
        'Evolution wiring: the displayed axes and rendered points follow the same frame, '
        'including intermediate zoom and reset ranges distinct from fitted bounds'
    )


def assert_scene_evolution(qml):
    layer = item(qml, 'evolution.points')
    layer_id = property_value(layer, 'id')
    binding = next(
        qml[a:b]
        for a, b in spans(qml)
        if qml[a:b].startswith('{') and re.search(r'property:\s*"layer"', qml[a:b])
    )
    model_context = (
        'const evolution={xMin:2,xMax:12,yMin:10,yMax:30};'
        'const project={evolution};const chart={project,evolution,shown:true};'
        'const other={evolution:{xMin:6,xMax:9,yMin:11,yMax:13}};'
    )
    handler = property_value(item(qml, 'evolution.pointer'), 'onClicked')
    click_context = (
        'let picked=[],hit=17;const width=200,height=100;'
        'const axisX={min:2,max:12},axisY={min:10,max:30};'
        'const Qt={LeftButton:1};const bankLegend={visible:false};const pointer={};'
        'const chart={em:10,evolution:{datasetAt:(...args)=>{picked.push(args);return hit;}},'
        'project:{currentExperimentIndex:3}};'
    )
    bindings, values = evaluate(
        '[(()=>{'
        + model_context
        + 'const layer={tag:17};return [('
        + property_value(binding, 'target')
        + ') === evolution,('
        + property_value(binding, 'value')
        + ')];})(),(()=>{'
        + click_context
        + 'return [17,-1].map(dataset=>{picked=[];hit=dataset;'
        'chart.project.currentExperimentIndex=3;('
        + handler
        + ')({x:40,y:25,button:Qt.LeftButton});'
        'return [picked,chart.project.currentExperimentIndex];});'
        '})()]'
    )
    assert bindings[0], 'Evolution wiring: the results model fills the visible chart layer'
    assert bindings[1] == {'tag': 17}, (
        'Evolution wiring: the active tab supplies its actual visible point '
        'layer to the results model'
    )
    assert layer_id == 'layer', (
        'Evolution wiring: the bound target resolves to the actual plotted point item'
    )
    assert values == [[[[4, 25, 0.3, 1.2]], 17], [[[4, 25, 0.3, 1.2]], 3]], (
        'Evolution wiring: a plotted point click passes data coordinates and pixel tolerance '
        'to hit testing, then selects that dataset; empty space keeps the selection'
    )
    assert_evolution_axis_animation(qml)
    draw = block(source('src/evolution_view_model.cpp'), 'void EvolutionViewModel::draw(')
    with tempfile.TemporaryDirectory() as scratch:
        actual = cpp_probe(
            r"""#include <cstdio>
#include <optional>
#include <vector>
#include <cmath>
struct Project { std::optional<bool> evolution_error_bars; };
struct QPointF{double x,y;QPointF(double a,double b):x(a),y(b){}};
template<class T>struct QList:std::vector<T>{void append(T x){this->push_back(x);}};
struct Layer{void setData(QList<QPointF> p,QList<double> low,QList<double> high){for(unsigned i=0;
i<p.size();
++i)std::printf("%.17g:%.17g:%.17g:%.17g\n",p[i].x,p[i].y,low[i],high[i]);
}};

template<class T>using QPointer=T*;
using MeasuredLayer=Layer;
struct EvolutionViewModel{struct Point{double x,y,error;
int dataset;int bank;
};
std::vector<Point> points_{{3,17,.4,8,0},{7,23,.7,17,1}};
QList<QPointer<MeasuredLayer>> bank_layers_;
bool allBanks() const {return false;}
Layer layer;
Layer* layer_=&layer;
Project project;
Project* project_=&project;
void draw();
};

BODY
int main(){EvolutionViewModel model;model.draw();}
""".replace('BODY', block(source('src/evolution_view_model.cpp'), 'double bar_of(') + '\n' + draw),
            Path(scratch),
        )
    assert [list(map(float, row.split(':'))) for row in actual] == [
        [3, 17, 16.6, 17.4],
        [7, 23, 22.3, 23.7],
    ], (
        'Evolution wiring: the actual renderer receives every point value and '
        'both uncertainty endpoints'
    )


def assert_evolution_bindings(qml):
    if 'MeasuredLayer {' in qml:
        assert_scene_evolution(qml)
        return
    candidates = []
    for begin, end in spans(qml):
        child = qml[begin:end]
        try:
            error = next(
                property_value(child, name)
                for name in ('errors', 'uncertainty', 'errorBars')
                if re.search(r'(?m)^\s*' + name + ':', child)
            )
            coordinates = next(
                property_value(child, name)
                for name in ('xValues', 'xAxis', 'axisMode')
                if re.search(r'(?m)^\s*' + name + ':', child)
            )
            handler = next(
                property_value(child, name)
                for name in ('onPointActivated', 'onClicked')
                if re.search(r'(?m)^\s*' + name + ':', child)
            )
            model = property_value(child, 'model')
        except (StopIteration, pytest.fail.Exception):
            continue
        candidates.append((child, error, coordinates, handler, model))
    assert len(candidates) == 1, (
        'Evolution wiring: one actual plotting consumer binds rows, '
        'errors, coordinates and its point event'
    )
    error, coordinates, handler, model = candidates[0][1:]
    require(
        model,
        r'^\w+\.\w+\.(?:points|series|rows)$',
        'Evolution wiring: the rendered series consumes the resolved result rows',
    )
    container = model.rsplit('.', 1)[0]
    assert coordinates.startswith(container + '.'), (
        'Evolution wiring: coordinates come from the same results object as the point series'
    )
    require(
        error,
        r'^(?:model|points|series)\.(?:uncertainty|errors)$',
        'Evolution wiring: errors read the rendered point uncertainty role',
    )
    require(
        handler,
        r'^(?:index|point)\s*=>\s*'
        + re.escape(container)
        + r'\.selectDataset\((?:index|point\.index)\)$',
        'Evolution wiring: the rendered point event selects its own result index',
    )
    root, field = container.split('.')
    context = (
        'let calls=[];const '
        + root
        + '={'
        + field
        + ':{xValues:[2,4,6],xAxis:[2,4,6],axisMode:"temperature",selec'
        'tDataset:i=>calls.push(i)}};const '
        'model={uncertainty:0.37,errors:0.37};const points=model;const '
        'series=model;'
    )
    argument = '{index:17}' if handler.startswith('point') else '17'
    program = (
        context
        + ';('
        + handler
        + ')('
        + argument
        + ');console.log(JSON.stringify(['
        + error
        + ','
        + coordinates
        + ',calls]));'
    )
    rendered_error, rendered_axis, selection = javascript(program)
    assert rendered_error == 0.37, (
        'Evolution wiring: effective point uncertainty reaches the error binding'
    )
    assert rendered_axis in ([2, 4, 6], 'temperature'), (
        'Evolution wiring: effective coordinates read the switchable result axis'
    )
    assert selection == [17], (
        'Evolution wiring: the effective series event forwards the clicked point index'
    )


def test_parameter_evolution_connects_rendered_errors_axis_and_point_selection():
    assert_evolution_bindings(evolution_component())


def assert_stale_marker(consumer, results=None):
    # Comments may contain apostrophes; they cannot open string literals.
    consumer = re.sub(r'//[^\n]*|/\*.*?\*/', '', consumer, flags=re.DOTALL)
    if results is None:
        model = re.search(r'(?m)^\s*model:\s*(\w+\.\w+)\.(?:points|series|rows)\s*$', consumer)
        results = (
            model.group(1)
            if model
            else ('chart.evolution' if 'MeasuredLayer {' in consumer else 'bar.fit')
        )
    root, field = results.split('.')
    markers = []
    for begin, end in spans(consumer):
        child = consumer[begin:end]
        try:
            text = property_value(child, 'text')
            if not re.search(r'out of date', text, re.IGNORECASE):
                continue
            markers.append((text, property_value(child, 'visible')))
        except pytest.fail.Exception:
            continue
    assert markers, 'Stale-result wiring: each results consumer has its own guarded marker'
    for text, visible in markers:
        context = (
            'const qsTr=x=>x;const ' + root + '={' + field + ':{}};'
            'const other={' + field + ':{}};const fitArea={running:false};'
        )
        observations = evaluate(
            '[[false,false],[true,false],[false,true]].map(([stale,running])=>{'
            + root
            + '.'
            + field
            + '={outOfDate:stale,stale};'
            'other.' + field + '={outOfDate:!stale,stale:!stale};fitArea.running=running;'
            'return [(' + text + '),(' + visible + ')];})',
            context,
        )
        assert all(re.search(r'out of date', shown, re.IGNORECASE) for shown, _ in observations), (
            'Stale-result wiring: the actual marker tells the user '
            'the retained results are out of date'
        )
        assert [shown for _, shown in observations] == [False, True, False], (
            'Stale-result wiring: the marker shows retained stale results '
            'and hides current results, '
            'using its own rendered result state'
        )
        return
    pytest.fail('Stale-result wiring: retained results need their own effective stale marker')


def test_old_scan_results_are_retained_with_out_of_date_state():
    assert_stale_marker(evolution_component())


def example_inventory(count):
    project_id = f'pd-neut-cwl_cosio-d20_scan-{count}f'
    base = ROOT / 'docs/user/cli' / project_id
    assert base.is_dir(), 'Examples: both selected scan projects must exist in the CLI plane'
    declaration = dict(
        shlex.split(line)
        for line in (base / 'project/analysis/analysis.edi').read_text().splitlines()
        if line.startswith('_sequential_fit.') and len(shlex.split(line)) == 2
    )
    directory = declaration['_sequential_fit.data_dir']
    pattern = declaration['_sequential_fit.file_pattern']
    return {
        file.name: hashlib.sha256(file.read_bytes()).hexdigest()
        for file in (base / 'project' / directory).iterdir()
        if file.is_file() and fnmatch.fnmatchcase(file.name, pattern)
    }


def assert_source_inventory(actual, count):
    corpus = json.loads((ROOT / 'tests/fixtures/c11_t62/scan-inputs.json').read_text())['files']
    expected = {
        Path(name).name: digest
        for name, digest in corpus.items()
        if name.startswith('experiments/d20_scan/')
        and (count == 324 or Path(name).name.startswith('01_'))
    }
    assert len(expected) == count, (
        'Examples: the independent frozen source corpus must contain the selected run'
    )
    assert actual == expected, (
        'Examples: every declared scan filename must match its frozen source checksum'
    )


@pytest.mark.parametrize('count', [162, 324])
@pytest.mark.live_examples('The shipped inventory and registry must match the measured runs.')
def test_scan_examples_have_exact_source_file_inventory_and_checksums(count):
    assert_source_inventory(example_inventory(count), count)
    project_id = f'pd-neut-cwl_cosio-d20_scan-{count}f'
    registry = yaml.safe_load((ROOT / 'docs/user/cli/projects.yml').read_text())['projects']
    assert any(row['id'] == project_id for row in registry), (
        'Examples: the registry must expose each selected scan'
    )


@pytest.mark.parametrize('count', [162, 324])
def test_example_gate_rejects_swapped_names_with_matching_local_provenance(count):
    corpus = json.loads((ROOT / 'tests/fixtures/c11_t62/scan-inputs.json').read_text())['files']
    inventory = {
        Path(name).name: digest
        for name, digest in corpus.items()
        if name.startswith('experiments/d20_scan/')
        and (count == 324 or Path(name).name.startswith('01_'))
    }
    names = sorted(inventory)
    inventory[names[0]], inventory[names[1]] = inventory[names[1]], inventory[names[0]]
    with pytest.raises(AssertionError, match='frozen source checksum'):
        assert_source_inventory(inventory, count)


def test_user_page_and_scale_adr_document_approved_limits():
    nav = (ROOT / 'mkdocs.yml').read_text()
    pages = [
        path
        for path in (ROOT / 'docs/user').rglob('*.md')
        if re.search(r'(?im)^#.*(?:sequential.*app|app.*sequential)', path.read_text())
    ]
    assert pages, 'Docs: a user page must explain sequential fitting in the app'
    assert any(path.name in nav for path in pages), (
        'Docs: the app scan guide must enter navigation'
    )
    adrs = [
        path.read_text()
        for path in (ROOT / 'docs/dev/adrs').glob('*.md')
        if re.search(r'1[ ,]?000[ ,]?000', path.read_text())
    ]
    assert adrs and any('scan' in text.lower() and 'results.csv' in text for text in adrs), (
        'Scale: the ADR must explain the million-file target and disk-backed result store'
    )


def cpp_probe(program, tmp_path):
    file = tmp_path / 'probe.cpp'
    file.write_text(program, encoding='utf-8')
    executable = native_executable(tmp_path / 'probe')
    if os.name == 'nt':
        compiler = shutil.which('cl.exe')
        assert compiler, 'Scan wiring: the Windows probe needs the configured MSVC compiler'
        # Use the runner's native compiler and keep its C++ runtime inside this standalone probe.
        command = [
            compiler,
            '/nologo',
            '/std:c++20',
            '/utf-8',
            '/EHsc',
            '/MT',
            str(file),
            f'/Fe{executable}',
        ]
    else:
        command = ['c++', '-std=c++20', str(file), '-o', str(executable)]
    built = subprocess.run(
        command,
        cwd=tmp_path,
        capture_output=True,
        text=True,
        check=False,
        timeout=10,
    )
    assert built.returncode == 0, (
        'Scan wiring: the observed production operation must compile: '
        + built.stdout
        + built.stderr
    )
    run = subprocess.run(
        [str(executable)], capture_output=True, text=True, check=False, timeout=10
    )
    assert run.returncode == 0, (
        f'Scan wiring: the observed production operation must execute '
        f'(status {run.returncode:#x}): {run.stderr}'
    )
    return run.stdout.splitlines()


def worker_dispatch(text, tmp_path):
    dispatch = block(text, 'FitResultBase fit_by_mode(')
    selectors = (ROOT / 'core/include/edi/selectors.hpp').read_text()
    kind = block(selectors, 'inline std::string fit_kind(')
    if 'FileCompleteCallback' not in dispatch:
        return ['REFUSED'] * 4
    program = """#include <iostream>
#include <string>
#include <stdexcept>
using IterationCallback=int; using PreambleCallback=int; using CancelCallback=int;

 using FileCompleteCallback=int; using ScanStartCallback=int; using FileFittedCallback=int;
using FitResultBase=std::string;
using ParametricIterateCallback=int;
struct CoresBudget {};
struct ScopedCores { explicit ScopedCores(const CoresBudget&) {} };
std::string receipt(std::string mode,std::initializer_list<int> args){

for(int arg:args)mode+=":"+std::to_string(arg);return mode;}
struct Project {struct Scan {bool value;bool declared() const {return value;}} sequential_fit;
std::string mode;
Project(std::string selected,bool scan):sequential_fit{scan},mode(selected){}
std::string fit(int a,int b,int c){return receipt("single",{a,b,c});

}
std::string fit_joint(int a,int b,int c){return receipt("joint",{a,
b,c});
}
std::string fit_sequential(int a,int b,int scan,int d,int c,int fitted){
return receipt("sequential",{a,b,c,scan,d,fitted});
}
std::string fit_independent(int a,int b,int scan,int d,int c,int fitted){
return receipt("independent",{a,b,c,scan,d,fitted});
}
std::string fit_parametric(int a,int b,int scan,int d,int c,int fitted,int iterate){
return receipt("joint scan",{a,b,c,scan,d,fitted,iterate});
}};
std::string effective_fitting_mode(const Project& p){return p.mode;}
KIND
BODY
int main(){for(Project p: {Project{"sequential",true}, Project{"independent",true},
Project{"joint",true}, Project{"joint",false}}){
try{std::cout<<fit_by_mode(p,11,22,33,55,44,66,77,{})<<"\\n";}catch(std::exception&
e){std::cout<<"REFUSED\\n";}}}""".replace('KIND', kind).replace('BODY', dispatch)
    if 'ScanStartCallback' not in dispatch:
        program = program.replace('{a,b,c,scan,d,fitted}', '{a,b,c,d,fitted}')
        program = program.replace(
            'fit_by_mode(p,11,22,33,55,44,66,77,{})', 'fit_by_mode(p,11,22,33,44,66)'
        )
    return cpp_probe(program, tmp_path)


def joint_options(text, tmp_path, *, selector_text=None):
    producer = block(text, 'void AnalysisViewModel::sync(')
    require(
        producer,
        r'const std::vector<std::string> modes = edi::applicable_fitting_modes\(project_\)',
        'Scan mode wiring: the consumed options producer reads the project applicability rule',
    )
    require(
        producer,
        r'fitting_mode_options_->setItemOptions\("fitting_mode\.type", modes,',
        'Scan mode wiring: the selector receives those exact applicable modes',
    )
    rule = block(
        selector_text
        if selector_text is not None
        else (ROOT / 'core/src/selectors.cpp').read_text(),
        'std::vector<std::string> applicable_fitting_modes(',
    )
    program = """#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>
struct Scan{bool value=false;bool declared()const{return value;}};
struct Project{Scan sequential_fit;std::vector<int> experiments{1,2};};
BODY
int main(){Project project;for(bool declared:{false,true,false}){
project.sequential_fit.value=declared;project.experiments.resize(declared ? 1 : 2);
const auto modes=applicable_fitting_modes(project);
std::printf("%d\\n",std::find(modes.begin(),modes.end(),"joint")!=modes.end());}}
""".replace('BODY', rule)
    return cpp_probe(program, tmp_path)


def selection_follow(text, tmp_path, *, program_only=False):
    selection = block(text, 'void ProjectViewModel::setCurrentExperimentIndex(')
    program = """#include <iostream>
#include <sstream>
#include <utility>


struct Fit {
    bool following = true;
    bool scanning() { return true; }
    bool catchingUp() { return false; }
    void setFollowing(bool value) { following = value; }
};

struct ProjectViewModel {
    int current_experiment_ = 1;
    // QList uses a signed size, so -1 is the valid no-selection index.
    struct ExperimentModels { int size() const { return 3; } } experiment_models_;
    Fit model;
    Fit* fit_ = &model;
    bool scan_ = true;
    int current_dataset_ = 1;
    struct { bool active = false; } k_marks_;
    std::ostringstream events;

    void viewDataset(int index) {
        if (index >= 0 && index < 3) current_dataset_ = index;
    }
    void setKSearchActive(bool on) {
        events << ":marking=" << on << '@' << current_experiment_;
        k_marks_.active = on;
    }
    void publishCurrent() {
        events << ":publish=" << k_marks_.active << '@' << current_experiment_;
    }
    void setCurrentExperimentIndex(int index);
};

BODY

int main() {
    for (int index : {2, 1, 17}) {
        ProjectViewModel model;
        model.setCurrentExperimentIndex(index);
        std::cout << model.model.following << ':' << model.current_dataset_ << "\\n";
    }

    const std::pair<int, bool> cases[] = {
        {2, true}, {-1, true}, {1, true}, {-2, true}, {17, true}, {2, false},
    };
    for (auto [index, marking] : cases) {
        ProjectViewModel model;
        model.scan_ = false;
        model.k_marks_.active = marking;
        model.setCurrentExperimentIndex(index);
        std::cout << model.current_experiment_ << ':' << model.k_marks_.active
                  << model.events.str() << "\\n";
    }
}
""".replace('BODY', selection)
    return program if program_only else cpp_probe(program, tmp_path)


def fit_state(header, model, tmp_path, *, program_only=False):
    declarations = []
    for name in ('continuable', 'scanning'):
        inline = re.search(r'bool ' + name + r'\(\) const\s*\{', header)
        declarations.append(
            block(header, 'bool ' + name + '() const')
            if inline
            else block(model, 'bool FitViewModel::' + name + '(').replace('FitViewModel::', '')
        )
    program = """#include <iostream>
struct Scan{bool value=false;bool declared()const{return value;}};struct
Project{Scan sequential_fit;};
struct FitViewModel {bool scanning_=false,continuable_=false,running_=false,

following_=false;Project project_;
BODY
};
int main(){for(int state:{0,1,2}){FitViewModel model;model.project_.sequential_fit.value=state>0;

model.running_=state==1;model.scanning_=state==1;model.continuable_=state==2;

std::cout<<model.scanning()<<":"<<model.continuable()<<"\\n";}}""".replace(
        'BODY', '\n'.join(declarations)
    )
    return program if program_only else cpp_probe(program, tmp_path)


def test_rendered_evolution_and_stale_observers_reject_unrelated_models_handlers_and_flags():
    good = """Item {
 Plot {
  model: view.results.points
  errors: model.uncertainty
  xValues: view.results.xValues
  onPointActivated: index => view.results.selectDataset(index)
 }
}"""
    assert_evolution_bindings(good)
    for old, new in [
        ('errors: model.uncertainty', 'errors: unrelated.uncertainty'),
        ('xValues: view.results.xValues', 'xValues: other.results.xValues'),
        (
            'onPointActivated: index => view.results.selectDataset(index)',
            'onPointActivated: index => view.results.selectDataset(0)',
        ),
        ('model: view.results.points', 'model: other.results.points'),
    ]:
        changed = good.replace(old, new)
        assert changed != good, 'Evolution wiring: the control changes its named connection'
        with pytest.raises((AssertionError, pytest.fail.Exception)):
            assert_evolution_bindings(changed)
    marker = """Item {
 Text {
  text: qsTr("out of date")
  visible: bar.fit.outOfDate
 }
}"""
    assert_stale_marker(marker)
    for changed in [
        marker.replace('visible: bar.fit.outOfDate', 'visible: other.fit.outOfDate'),
        marker.replace('visible: bar.fit.outOfDate', 'visible: true'),
        marker.replace('visible: bar.fit.outOfDate', 'visible: !bar.fit.outOfDate'),
        marker.replace('visible: bar.fit.outOfDate', 'visible: true')
        + '\nText { visible: bar.fit.outOfDate; text: "unrelated" }',
    ]:
        assert changed != marker, 'Stale wiring: the control changes its named marker binding'
        with pytest.raises((AssertionError, pytest.fail.Exception)):
            assert_stale_marker(changed)
