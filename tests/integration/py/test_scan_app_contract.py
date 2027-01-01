"""Structural wiring checks; model state is exercised separately in the
core tier."""

from __future__ import annotations

import json
import re
import subprocess
from pathlib import Path

import pytest

from tests.fixtures.native_ui_script.job_controls import check_job_requirements
from tests.fixtures.native_ui_script.runner import run_javascript
from tests.fixtures.node_runtime import environment_node

ROOT = Path(__file__).resolve().parents[3]
APP = ROOT / 'app'


def lexical_mask(text, *, strings=False):
    # Match whole tokens in source order, so // and /* inside a quoted URL
    # stay in the string. Blanking keeps original offsets and newlines.
    pattern = (
        r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|'
        r"'(?:\\.|[^'\\])*'|`(?:\\.|[^`\\])*`"
    )

    def mask(match):
        token = match.group()
        if strings or token.startswith(('//', '/*')):
            return ''.join('\n' if char == '\n' else ' ' for char in token)
        return token

    return re.sub(pattern, mask, text, flags=re.DOTALL)


def source(path):
    return lexical_mask((APP / path).read_text())


def spans(text):
    # Mask complete lexical tokens before balancing: quoted braces and comment
    # apostrophes are not QML delimiters. Preserve offsets for caller slices.
    masked = lexical_mask(text, strings=True)
    stack, found = [], []
    for position, character in enumerate(masked):
        if character == '{':
            stack.append(position)
        elif character == '}':
            assert stack, 'Scan wiring: source blocks must balance before inspection'
            found.append((stack.pop(), position + 1))
    assert not stack, 'Scan wiring: source blocks must close before inspection'
    return found


def test_qml_spans_ignore_comment_apostrophes_and_quoted_braces(tmp_path, monkeypatch):
    text = 'Item { // owner\'s } comment\n text: "{fake}"; Child { value: 3 } /* } */ }'
    blocks = [text[a:b] for a, b in spans(text)]
    assert blocks == ['{ value: 3 }', text[text.index('{') :]], (
        'QML observers must ignore comment and string delimiters '
        'while retaining real nested objects'
    )

    for comment in ("// owner's } quote\n", "/* owner's } ' quote */"):
        source = 'Item { ' + comment + ' Child { value: 3 } }'
        assert block(source, 'Item {') == source, (
            'QML observers must ignore line and block comment apostrophes when balancing objects'
        )
    decoy = '// delegate: IconLine { fake }\ndelegate: IconLine { height: 7 }'
    assert block(decoy, 'delegate: IconLine {') == 'delegate: IconLine { height: 7 }', (
        'QML observers must locate the real declaration rather than a commented marker'
    )
    with pytest.raises(AssertionError, match='claimed operation'):
        block('// delegate: IconLine { height: 7 }', 'delegate: IconLine {')
    literal = 'Item {\n property string url: "https://host/a/*path*/"\n}'
    assert property_value(literal, 'url') == '"https://host/a/*path*/"', (
        'QML observers must preserve comment-like bytes inside quoted property values'
    )
    array = 'Item {\n model: [1, /* ] owner\'s " quote */ 2]\n}'
    assert re.sub(r'\s+', '', property_value(array, 'model')) == '[1,2]', (
        'QML observers must ignore commented brackets when balancing array properties'
    )
    with pytest.raises(pytest.fail.Exception, match='observed block must close'):
        block('Item { Child { value: 3 }', 'Item {')
    call = 'ApplicationInfo.forward(() => {\n return "} )";\n }, () => {\n return 7;\n })'
    assert property_value('Item {\n onReady: ' + call + '\n}', 'onReady') == call, (
        'The observer retains every callback of the complete native forwarding expression'
    )
    # The same observer must distinguish unavailable core capability from a
    # broken app artifact before any native vector can be skipped.
    check_job_requirements(tmp_path, monkeypatch)


def block(text, marker):
    masked = lexical_mask(text, strings=True)
    assert marker in masked, (
        'Scan wiring: the claimed operation must exist in its effective component: ' + marker
    )
    start = masked.index(marker)
    opening = masked.index('{', start)
    depth = 0
    for position in range(opening, len(masked)):
        character = masked[position]
        if character == '{':
            depth += 1
        elif character == '}':
            depth -= 1
            if depth == 0:
                return text[start : position + 1]
    pytest.fail('Scan wiring: the observed block must close before inspection')


def function_body(text, name):
    function = block(text, f'function {name}(')
    return function[function.index('{') :]


def qml_functions(text):
    declarations = re.finditer(
        r'(?m)^[ \t]*function\s+(\w+)\s*\(', lexical_mask(text, strings=True)
    )
    return {match[1]: block(text[match.start() :], match[0].lstrip()) for match in declarations}


def item(text, object_name):
    match = re.search(r'objectName:\s*["\'`]' + re.escape(object_name) + r'["\'`]', text)
    assert match, 'Scan wiring: the claimed control must exist in the shipped component'
    begin, end = min(
        ((a, b) for a, b in spans(text) if a < match.start() < b), key=lambda x: x[1] - x[0]
    )
    return text[begin:end]


def object_id(text, identifier):
    match = re.search(r'\bid:\s*' + re.escape(identifier) + r'\b', text)
    assert match, 'A display observer must reach its actual object id: ' + identifier
    start, end = min(
        ((a, b) for a, b in spans(text) if a < match.start() < b),
        key=lambda span: span[1] - span[0],
    )
    return text[start:end]


def require(text, pattern, message):
    assert re.search(pattern, text, re.DOTALL), (
        'Scan wiring: the claimed control must preserve its actual binding: ' + message
    )


def continued_expression(text, start):
    end = text.index('\n', start)
    line = text[start:end].strip()
    if line.startswith('if (') and line.endswith(')'):  # its statement is on the next line
        return line + ' ' + text[end + 1 :].splitlines()[0].strip()
    for continuation in text[end + 1 :].splitlines():
        if not continuation.lstrip().startswith(('?', ':')):
            break
        line += ' ' + continuation.strip()
    return line


def multiline_forwarding_value(text, start):
    # A native forwarding call may contain several multiline callbacks.
    # Observe the complete expression rather than its first callback block.
    masked = lexical_mask(text, strings=True)
    first_end = text.find('\n', start)
    first_end = len(text) if first_end < 0 else first_end
    pairs = {')': '(', ']': '[', '}': '{'}
    pending = []
    for char in masked[start:first_end]:
        if char in '([{':
            pending.append(char)
        elif char in pairs:
            if not pending:
                return None
            assert pending[-1] == pairs[char], (
                'A forwarding expression must balance every delimiter before observation'
            )
            pending.pop()
    if pending:
        for end in range(first_end, len(masked)):
            char = masked[end]
            if char in '([{':
                pending.append(char)
            elif char in pairs:
                assert pending and pending[-1] == pairs[char], (
                    'A multiline forwarding expression must retain matched delimiters'
                )
                pending.pop()
            if char == '\n' and not pending:
                return text[start:end].strip()
        assert not pending, 'A forwarding call must close before its expression is observed'
        return text[start:].strip()
    return None


def property_value(text, name, *, default=None):
    text = lexical_mask(text)
    opening = text.find('{')
    nested = [(a, b) for a, b in spans(text) if a > opening]
    pattern = (
        r'(?m)^\s*(?:(?:readonly\s+)?property\s+[\w.]+(?:<[\w.]+>)?\s+)?'
        + re.escape(name)
        + r':\s*'
    )
    for match in re.finditer(pattern, text):
        if any(a < match.start() < b for a, b in nested):
            continue
        start = match.end()
        if text[start] == '{':
            return block(text[start:], '{')
        if text[start] == '[':
            depth = 0
            masked = lexical_mask(text, strings=True)
            for end in range(start, len(masked)):
                character = masked[end]
                if character == '[':
                    depth += 1
                elif character == ']':
                    depth -= 1
                    if depth == 0:
                        return text[start : end + 1]
        forwarded = multiline_forwarding_value(text, start)
        if forwarded is not None:
            return forwarded
        line = continued_expression(text, start)
        if line.endswith('{'):
            opening = text.index('{', start)
            return text[start:opening] + block(text[opening:], '{')
        return line
    if default is not None:
        return default
    pytest.fail('Scan wiring: the claimed property must bind on its own control: ' + name)


def control_type(text, name):
    owned = item(text, name)
    start = text.index(owned)
    match = re.search(r'([\w.]+)\s*$', text[:start])
    assert match, 'Scan wiring: the actual control must resolve its base type'
    return match.group(1)


def javascript(program):
    node = environment_node()
    assert node.is_file(), 'Scan wiring: the declared Python environment supplies Node'
    result = run_javascript(program, timeout=5)
    assert result.returncode == 0, (
        'Scan wiring: the actual expression must execute: ' + result.stderr
    )
    return json.loads(result.stdout)


def evaluate(expression, context=''):
    value = (
        '(function()' + expression + ')()'
        if expression.startswith('{')
        else '(' + expression + ')'
    )
    return javascript(context + '\nconsole.log(JSON.stringify(' + value + '));')


def require_availability(text):
    load_button = item(text, 'experiments.loadData.${row.index}')
    datasets_cell = item(text, 'experiments.datasets.${row.index}')
    loads_data = function_body(text, 'loadsData').replace(' as ExperimentViewModel', '')
    load_visible = property_value(load_button, 'visible')
    load_enabled = property_value(load_button, 'enabled')
    datasets_visible = property_value(datasets_cell, 'visible')
    datasets_editable = property_value(datasets_cell, 'editable')
    created_empty = {'canLoadData': True, 'calculationOnly': True}
    created_loaded = {'canLoadData': True, 'calculationOnly': False}
    imported_empty = {'canLoadData': False, 'calculationOnly': True}
    imported_loaded = {'canLoadData': False, 'calculationOnly': False}
    contexts = [
        (False, created_empty, True, True, True),
        (False, created_loaded, True, True, True),
        (False, imported_empty, True, True, False),
        (False, imported_loaded, True, True, False),
        (False, None, True, True, False),
        (False, None, False, True, False),
        (False, None, False, False, False),
        (True, created_empty, True, True, True),
        (True, created_loaded, True, True, True),
        (True, imported_empty, True, True, False),
        (True, imported_loaded, True, True, False),
        (True, None, True, True, False),
    ]
    groups = [
        {
            'scan': scan,
            'project': {'currentExperiment': experiment, 'canCreateExperiment': can_create}
            if has_project
            else None,
        }
        for scan, experiment, can_create, has_project, _ in contexts
    ]
    program = (
        'const groups=' + json.dumps(groups) + ';'
        'const observed=groups.map(group=>{'
        'const row={experiment:group.project?group.project.currentExperiment:null,index:0};'
        'if(group.project)group.project.experimentGroups={item:()=>row.experiment};'
        f'row.loadsData=(function(row){{{loads_data}}})(row.index);'
        f'return [Boolean(({load_visible}) && ({load_enabled})),'
        f'Boolean(({datasets_visible}) && ({datasets_editable}))];}});'
        'console.log(JSON.stringify(observed));'
    )
    assert javascript(program) == [
        [
            admitted and not scan and experiment['calculationOnly'],
            admitted and (scan or not experiment['calculationOnly']),
        ]
        for scan, experiment, _, _, admitted in contexts
    ], (
        'Load data availability: an admitted empty ordinary experiment uses Load; an admitted '
        'measured or scan experiment uses the Datasets chip; imported or missing targets '
        'cannot open either action'
    )


def search_functions(shared):
    # Execute the actual shared functions; before the GUI round matches() was self-contained.
    folded = block(shared, 'function folded(')
    matcher = block(shared, 'function matches(')
    picker = block(shared, 'function pickedIndex(')
    return (
        'control.folded = function(text) ' + folded[folded.index('{') :] + ';\n'
        'control.matches = function(text) {let filter = control.filter; '
        + matcher[matcher.index('{') + 1 : -1]
        + '};\n'
        'control.pickedIndex = function() {'
        'let {count,filter,textAt,matches,groupOf=null,shownRows,clickedEntry=-1} = control; '
        + picker[picker.index('{') + 1 : -1]
        + '};\n'
    )


def search_filter_script(shared, delegate=None):
    field = item(shared, 'comboBox.search')
    delegate = delegate or block(shared, 'delegate: EaElements.MenuItem')
    # Both a direct input binding and state updated by the input are valid compositions.
    program = """(()=>{const control = {count: 11, searchText: ""}; const searchField = {text:
""};
const selector = control; const EaStyle = {Sizes: {comboBoxHeight:
24}};
control.indexed = true;
control.nameOf = option => option;
control.blocksTextRole = "label";
const FactorText = {rich: value => value.replace("Rwp", "R<sub>wp</sub>")};
Object.defineProperty(control, 'searchThreshold', {get: () => THRESHOLD}

);
Object.defineProperty(control, 'searchable', {get: () => {let {count,

searchThreshold} = control; return SEARCHABLE}});
Object.defineProperty(control, 'filter', {get: () => {let {searchable,

searchText} = control; return FILTER}});
FUNCTIONS
let output=[];
for (const size of [10,11]) {
 control.count=size;
 for (const term of ["SiO", "absent", "Rwp", "sub"]) {
  const text=term; searchField.text=term; ASSIGN;
  const shown=[0, 16].map(titleHeight=>evaluateRow("CoSiO Rwp cooling.dat", titleHeight));
  output.push([control.searchable, ...shown]);
 }
}
function evaluateRow(value, titleHeight) {
 const entry = {model: {modelData: value, label: value}};
 const plainText = PLAIN_TEXT;
 const text = ROW_TEXT;
 const matching = MATCHING;
 return !!(VISIBLE) && (HEIGHT)>0 && (OPACITY)>0;
}
return output;})()"""
    replacements = {
        'THRESHOLD': property_value(shared, 'searchThreshold'),
        'SEARCHABLE': property_value(shared, 'searchable'),
        'FILTER': property_value(shared, 'filter'),
        'FUNCTIONS': search_functions(shared),
        'ASSIGN': property_value(field, 'onTextChanged'),
        'PLAIN_TEXT': property_value(delegate, 'plainText', default='value'),
        'ROW_TEXT': property_value(delegate, 'text'),
        'MATCHING': property_value(delegate, 'matching') if 'matching:' in delegate else 'true',
        'VISIBLE': property_value(delegate, 'visible', default='true'),
        'HEIGHT': property_value(delegate, 'height', default='24'),
        'OPACITY': property_value(delegate, 'opacity', default='1'),
    }
    for token, value in replacements.items():
        program = program.replace(token, value)
    return program


SEARCH_FILTER_ROWS = [
    [False, True, True],
    [False, True, True],
    [False, True, True],
    [False, True, True],
    [True, True, True],
    [True, False, False],
    [True, True, True],
    [True, False, False],
]


def assert_search(shared, delegate=None):
    field = item(shared, 'comboBox.search')
    # The field may own visibility directly or sit in the popup's painted header.
    holder = (
        field
        if re.search(r'(?m)^\s*visible:', field)
        else block(block(shared, 'id: searchHeader'), 'Rectangle {')
    )
    assert property_value(holder, 'visible') == 'control.searchable', (
        'Search wiring: threshold controls the attached field or its enclosing header'
    )
    completed = property_value(shared, 'Component.onCompleted')
    header_check = (
        '(()=>{const searchHeader={marker:"actual-search-header"};'
        'const ListView={OverlayHeader:"overlay-probe"};'
        'const Qt={binding:callback=>callback};const Text={AlignLeft:"left"};'
        'const control={inTable:false,contentItemLabel:null,delegateModel:{},searchable:true,'
        'popup:{visible:false,contentItem:{header:null},focus:false}};'
        '(function(){' + completed + '}).call(control);'
        'const header=()=>typeof control.popup.contentItem.header==="function"'
        '?control.popup.contentItem.header():control.popup.contentItem.header;'
        'const attached=header()===searchHeader;control.searchable=false;'
        'const absent=header()===null;control.searchable=true;'
        'return [attached,absent,header()===searchHeader,'
        'control.popup.contentItem.headerPositioning===ListView.OverlayHeader];})()'
    )
    accepted = property_value(field, 'onAccepted')
    # The native acceptance writes the index on the original QObject.
    context = (
        '(()=>{let results=[]; for (const term of ["SiO"," cosio cooling.DAT ","absent",""]) {'
        'let picked=[],closed=0;'
        'const control=Qt.createQmlObject("import QtQml; QtObject {'
        'property int count: 3; property int currentIndex: 0; property string filter;'
        'property var textAt; property var folded; property var matches; property var pickedIndex;'
        'property var activated; property var popup }",__nativeFixture,"SearchBoxFixture");'
        'control.textAt=i=>["other","CoSiO warming.dat","CoSiO cooling.dat"][i];'
        'control.activated=i=>picked.push(i);control.popup={close:()=>closed++};'
        + search_functions(shared)
        + 'control.filter=control.folded(term);'
        + '(function(){'
        + accepted
        + '})();'
        'results.push([control.currentIndex,picked,closed]);control.destroy();}'
        'return results;})()'
    )
    picks, filtering, header = javascript(
        'console.log(JSON.stringify(['
        + context
        + ','
        + search_filter_script(shared, delegate)
        + ','
        + header_check
        + ']));'
    )
    assert filtering == SEARCH_FILTER_ROWS, (
        'Search wiring: the shared field and delegate filter above ten items'
    )
    assert header == [True, True, True, True], (
        'Search wiring: completion attaches the search header only when search is available'
    )
    assert picks == [[1, [1], 1], [2, [2], 1], [0, [], 0], [0, [0], 1]], (
        'Search wiring: Enter prefers an exact folded match, otherwise the first original '
        'index, and leaves a no-match search open'
    )


def assert_follow(text):
    follow = item(text, 'statusBar.fit.follow')
    enabled = 'clickable' if re.search(r'(?m)^\s*clickable:', follow) else 'enabled'
    group = item(text, 'statusBar.fit.buttons')
    result = evaluate(
        '[null,{scanning:false,following:false},{scanning:false,following:true},'
        '{scanning:true,following:false},{scanning:true,following:true},'
        '{scanning:true,following:true,home:true},{scanning:false,following:false,scanMode:false}]'
        '.map(fit=>{const bar={fit,onHome:!!fit?.home};'
        'if(fit) fit.scanMode=fit.scanMode??true;'
        'const fitButtons={scanMode:('
        + property_value(group, 'scanMode')
        + ')};return ['
        + property_value(follow, 'shown')
        + ','
        + property_value(follow, enabled)
        + ','
        + property_value(follow, 'checked')
        + '];})',
    )
    assert result == [
        [False, False, False],
        [True, False, False],
        [True, False, False],
        [True, True, False],
        [True, True, True],
        [False, True, True],
        [False, False, False],
    ], 'Status Follow is scan-only, hidden on Home, and actionable and checked only during a scan'
    handler = 'onToggled' if re.search(r'(?m)^\s*onToggled:', follow) else 'onClicked'
    result = evaluate(
        '[false,true].map(initial=>{const bar={fit:{following:initial}};'
        + ('const checked=!initial;(' if handler == 'onToggled' else 'const checked=initial;(')
        + property_value(follow, handler)
        + ');return bar.fit.following;})',
    )
    assert result == [True, False], 'Actual status Follow input toggles its own running fit model'


def test_messages_is_first_in_both_layout_and_width_inventory():
    text = source('qml/Components/StatusBar.qml')
    children = [
        block(text[match.start() :], 'StatusBarItem')
        for match in re.finditer(r'\bStatusBarItem\s*\{', text)
    ]
    assert children and 'objectName: "statusBar.warnings"' in children[0], (
        'Status bar wiring: Messages is the first actual StatusBarItem child'
    )
    require(
        text,
        r'items:\s*\[\s*warningsItem\s*,',
        'Status bar wiring: width inventory starts with Messages',
    )


def test_button_names_and_follow_have_live_model_bindings():
    text = source('qml/Components/StatusBarFitButton.qml')
    require(
        text,
        r'onClicked:[^\n]*fit\.cancel\(\)[^\n]*fit\.start\(\)',
        'Status Fit dispatches stop or start from live worker state',
    )
    running = property_value(text, 'running')
    label = property_value(text, 'valueText')
    assert javascript(
        """
        const qsTr=text=>text;
        const cases=[
            [null,false],
            [{action:"fit",continuable:true},false],
            [{action:"continue",continuable:false},false],
            [{action:"refit",continuable:true},false],
            [{action:"stop"},false],
            [{action:"stop",waitingForData:true},false],
            [{action:"continue",waitingForData:true},true],
        ];
        process.stdout.write(JSON.stringify(cases.map(([fit,loading])=>{
            const running=RUNNING;
            return LABEL;
        })));
        """.replace('RUNNING', running).replace('LABEL', label)
    ) == ['Fit', 'Fit', 'Continue', 'Refit', 'Stop', 'Downloading… Stop', 'Stop'], (
        'Status Fit follows the live action and shows the stopping or loading state first'
    )
    assert_follow(source('qml/Components/StatusBar.qml'))


def test_follow_observer_rejects_disconnected_controls_and_unrelated_handlers():
    text = source('qml/Components/StatusBar.qml')
    assert_follow(text)
    follow = item(text, 'statusBar.fit.follow')
    for field in ('following', 'scanning'):
        changed = text.replace(follow, follow.replace('fit.' + field, 'fit.disconnected'))
        assert changed != text, 'Each Follow escape changes the actual displayed control'
        changed += '\nButton { onClicked: bar.fit.following = true; enabled: bar.fit.scanning }'
        with pytest.raises(AssertionError):
            assert_follow(changed)


OUTCOMES = [
    ('success', 'Success', 'ed:fit-converged', 'green'),
    ('maxIterations', 'Max iterations', 'ed:fit-reached-a-limit-or-did-not-converge', 'orange'),
    ('noStep', 'No step', 'ed:fit-reached-a-limit-or-did-not-converge', 'orange'),
    ('stopped', 'Stopped', 'ed:fit-stopped', 'themeForegroundMinor'),
    ('superseded', 'Superseded', 'ed:fit-skipped-or-superseded', 'themeForegroundMinor'),
    ('failed', 'Failed', 'ed:fit-failed-or-was-refused', 'red'),
]


def outcome_functions(text, *, include_context=True):
    colors = {color: color for _key, _word, _icon, color in OUTCOMES}
    colors.update(
        themeForeground='themeForeground', statusBarIconForeground='statusBarIconForeground'
    )
    context = 'const qsTr=x=>x; const EaStyle={Colors:' + json.dumps(colors) + '};'
    return (
        (context if include_context else '')
        + '\n'
        + '\n'.join(
            block(text, 'function ' + name + '(')
            for name in ('word', 'icon', 'color', 'textColor', 'ring')
        )
    )


@pytest.mark.parametrize(
    ('key', 'word', 'icon', 'color'), OUTCOMES, ids=[row[0] for row in OUTCOMES]
)
def test_view_model_names_each_outcome_from_owner_table(key, word, icon, color):
    result = evaluate(
        '[word(KEY),icon(KEY),color(KEY)]'.replace('KEY', json.dumps(key)),
        outcome_functions(source('qml/Globals/FitOutcomes.qml')),
    )
    assert result == [word, icon, color], (
        'Outcomes: effective return branches follow the owner tuple'
    )


def scan_value_measurement(table):
    """What the measuring pass reads to size a scan's values, counted by the program's own code."""
    if 'function noteValues(' not in lexical_mask(table, strings=True):
        return []
    return [
        'EaStyle.Fonts={fontFamily:"text"};const caretMetrics={font:{pixelSize:10}};',
        'let valueProject=null,valueRules="",valueForms=new Set();',
        'let valueWidest=0,valueNeed=0,valuesShown=false;',
        'const waitForRest=callback=>callback(),NumberText={resting:text=>text};',
        'function advanceCut(text)'
        + function_body(source('qml/Components/DataTable.qml'), 'advanceCut'),
        'const rowsRead=0,readPlace=place=>place,contentItem={children:[]};',
        'function noteValues(texts)' + function_body(table, 'noteValues'),
    ]


def experiment_column_bindings(table):
    def binding(name, declaration='const'):
        expression = property_value(table, name)
        # The fixture already supplies the ExperimentViewModel fields as JS objects.
        expression = expression.replace(' as ExperimentViewModel', '')
        if expression.startswith('{'):
            expression = f'(function(){expression})()'
        return f'{declaration} {name}=({expression});'

    bindings = [binding('sharedRoom')]
    measurements = ('nameLeast', 'fileLeast', 'fileNatural')
    if 'function measureTexts(' in lexical_mask(table, strings=True):
        # Run the real measurement pass against the fixture's text metrics before reading shares.
        bindings.extend(binding(name, 'let') for name in (*measurements, 'nameNatural'))
        bindings.extend((
            'const forgetWidths=()=>{};',
            *scan_value_measurement(table),
            'function measureTexts()' + function_body(table, 'measureTexts'),
            'measureTexts();',
        ))
    else:
        bindings.extend(binding(name) for name in measurements)
    bindings.extend(binding(name) for name in ('shares', 'nameColumnWidth', 'fileColumnWidth'))
    return ''.join(bindings)


def fitted_number_label():
    label = source('qml/Components/NumberLabel.qml')
    assert property_value(label, 'elide') == 'Text.ElideNone', (
        'The fitted numeric label must leave ellipsis disabled'
    )
    assert property_value(label, 'text') == 'shownNumber', (
        'Numeric labels display the digits their column width allows'
    )
    assert property_value(label, 'shownNumber') == 'number', (
        'Numeric labels start from the entire chosen token until a table sizes them'
    )
    assert property_value(label, 'onNumberChanged') == 'refit()', (
        'Numeric labels refresh their displayed text whenever their input changes'
    )
    return label


def number_label_text(cell):
    label = fitted_number_label()
    return (
        '(number=>{const shownNumber='
        + property_value(label, 'shownNumber')
        + ';return ('
        + property_value(label, 'text')
        + ');})('
        + property_value(cell, 'number')
        + ')'
    )


def number_text_context():
    text = source('qml/Globals/NumberText.qml')
    functions = qml_functions(text)
    # These wiring probes supply the native formatting inputs; NumberText still owns the display.
    return (
        'const NumberText=(()=>{const qsTr=text=>text;'
        'const numberPresentationBridge={NumberExponent:"exponent",NumberPlainFull:"plainFull",'
        'numberPresentation(kind,value,digits){'
        'if(kind==="exponent") return value.toExponential(digits-1);'
        'if(kind==="plainFull") return String(value);'
        'throw Error("Unstubbed NumberText presentation: "+kind);}};\n'
        + '\n'.join(functions.values()).replace('ApplicationInfo.', 'numberPresentationBridge.')
        + '\nreturn {'
        + ','.join(functions)
        + ',noDerivedUncertainty:('
        + property_value(text, 'noDerivedUncertainty')
        + ')};})();'
    )


def number_label_display(number, full='number'):
    label = fitted_number_label()
    return (
        '(()=>{const EaStyle={Sizes:{fontPixelSize:14}};'
        'const number=(' + number + '),full=(' + full + '),truncated=false;'
        'const position=false,named=false;'
        'const metrics={font:{pixelSize:14},advanceWidth:value=>8*value.length,'
        'tightBoundingRect:value=>({width:8*value.length})};'
        'const leftPadding=5,rightPadding=5,implicitWidth=10+8*number.length,basePixelSize=14;'
        + number_text_context()
        + 'const observe=width=>{let sized=false,shownNumber=number;'
        + block(label, 'function refit(')
        + ';refit();const rounded=(()=>'
        + property_value(label, 'rounded')
        + ')();return ['
        + ','.join(
            property_value(label, name)
            for name in ('text', 'font.pixelSize', 'fullText', 'shortened')
        )
        + '];};return [observe(200),observe(42)];})()'
    )


def displayed_status_icon(label):
    # This wiring probe follows the semantic reference through the label. The
    # Motif resolver gate independently checks the rendered glyph and family.
    return (
        '(()=>{const resolvedIcon=('
        + property_value(label, 'resolvedIcon')
        + ');return ('
        + property_value(label, 'text')
        + ');})()'
    )


def outcome_result_expressions(dialog):
    icon_cell = block(dialog, 'IconCell {')
    value_name = 'fit.results.value.${row.index}'
    assert control_type(dialog, value_name) == 'NumberLabel', (
        'Outcomes: results render through the shared fitted value label'
    )
    value_cell = item(dialog, value_name)
    return (
        '['
        + ','.join([
            property_value(icon_cell, 'icon'),
            property_value(icon_cell, 'iconColor'),
            number_label_text(value_cell),
            property_value(value_cell, 'color'),
        ])
        + ']'
    )


def observe_outcome_consumers(bar, label, *dialogs):
    summary = item(bar, 'statusBar.fit.outcome')
    require(
        summary,
        r'outcome:\s*bar\.fit\s*\?\s*bar\.fit\.outcome\s*:\s*""',
        'Outcomes wiring: status summary reads the actual fit outcome',
    )
    context = (
        outcome_functions(source('qml/Globals/FitOutcomes.qml'))
        + '\nconst FitOutcomes={word,icon,color,textColor};'
        + 'EaStyle.Fonts={icon:reference=>({text:reference})};'
    )
    icon_label = object_id(label, 'iconLabel')
    value_label = object_id(label, 'value')
    context += '\nconst keys=' + json.dumps([key for key, *_ in OUTCOMES]) + ';'
    display_expressions = [
        displayed_status_icon(icon_label),
        property_value(value_label, 'text'),
        property_value(icon_label, 'color'),
        property_value(value_label, 'color'),
    ]
    assignments = ','.join(
        key + ':(' + property_value(summary, key) + ')'
        for key in ('keyIcon', 'valueText', 'iconColor', 'valueColor')
    )
    observed = evaluate(
        '[false,true].map(stale=>keys.map(key=>{'
        'const bar={fit:{outcome:key,outdated:stale,recordNote:""}};'
        'const outcome=('
        + property_value(summary, 'outcome')
        + ');const outdated=('
        + property_value(summary, 'outdated')
        + ');const note=('
        + property_value(summary, 'note')
        + ');const row={outcome,icon:"fallback",value:"17"}; '
        'const control={'
        + assignments
        + '}; return [['
        + ','.join(display_expressions)
        + '],'
        + ','.join(outcome_result_expressions(dialog) for dialog in dialogs)
        + '];}))',
        context,
    )
    return [
        [[(row[0], row[index]) for row in rows] for rows in observed]
        for index in range(1, len(dialogs) + 1)
    ]


def assert_outcome_observations(observed, bar, label, dialog):
    for stale, rows in zip((False, True), observed, strict=True):
        for (_key, word, icon, color), (segments, overall) in zip(OUTCOMES, rows, strict=True):
            neutral = color == 'themeForegroundMinor'
            text_color = 'themeForeground' if neutral else color
            status_icon_color = 'statusBarIconForeground' if neutral else color
            expected = (
                ['ed:outdated-fit-result', 'Outdated', 'orange', 'orange']
                if stale
                else [icon, word, status_icon_color, text_color]
            )
            assert segments == expected, (
                'Outcomes: status uses its current outcome or the amber outdated history marker'
            )
            assert overall[0] == icon, 'Outcomes: results retain the original outcome icon'
            assert overall[1] == color, 'Outcomes: results retain the original outcome icon color'
            # FitTablePolish checks the actual displayed word and geometry.
            assert overall[2] == word, (
                'Outcomes: the result receives the complete original outcome word'
            )
            assert overall[3] == text_color, 'Outcomes: neutral result text stays readable'
    assert not re.search(r'font\.underline:\s*true', bar + label + dialog), (
        'Outcomes: clickable summaries do not underline'
    )


def assert_outcome_consumers(bar, label, dialog):
    (observed,) = observe_outcome_consumers(bar, label, dialog)
    assert_outcome_observations(observed, bar, label, dialog)


def test_result_row_and_status_summary_share_outcome_presentation():
    assert_outcome_consumers(
        source('qml/Components/StatusBar.qml'),
        source('qml/Components/FitStatusItem.qml'),
        source('qml/Components/FitResultsDialog.qml'),
    )
    rows = block(source('src/fit_view_model.cpp'), 'void FitResultListModel::setRecord(')
    require(
        rows,
        r'row\(QString\(\),\s*tr\("Overall status"\),'
        r'\s*status_text\(recorded\),\s*outcome_key\(recorded\)\)',
        'Outcomes wiring: Overall status carries the recorded outcome text and key',
    )


def test_outcome_gate_rejects_a_different_results_word():
    bar, label, dialog = (
        source('qml/Components/' + name)
        for name in ('StatusBar.qml', 'FitStatusItem.qml', 'FitResultsDialog.qml')
    )
    changed = dialog.replace('FitOutcomes.word(row.outcome)', 'qsTr("Different")')
    assert changed != dialog, (
        'Outcomes: the different-word escape must reach the actual results consumer'
    )
    with pytest.raises(AssertionError, match='complete original outcome word'):
        assert_outcome_consumers(bar, label, changed)


def status_item_declarations(text):
    area = item(text, 'statusBar.fit')
    base = source('qml/Components/FitStatusItem.qml')
    fields = ('keyIcon', 'keyText', 'iconColor', 'valueColor', 'showKey')
    declarations = []
    for raw_identifier in property_value(area, 'items').strip('[]').split(','):
        identifier = raw_identifier.strip()
        body = object_id(area, identifier)
        prefix = (
            'const outcome=(' + property_value(body, 'outcome') + ');'
            'const outdated=(' + property_value(body, 'outdated') + ');'
            'const note=(' + property_value(body, 'note') + ');'
            if identifier == 'statusItem'
            else ''
        )
        values = []
        for field in fields:
            owned = re.search(r'(?m)^\s*' + field + r':', body)
            values.append(field + ':(' + property_value(body if owned else base, field) + ')')
        declarations.append(
            'const '
            + identifier
            + '=(()=>{'
            + prefix
            + 'const valueText=('
            + property_value(body, 'valueText')
            + ');'
            + 'return {valueText,shown:('
            + property_value(body, 'shown')
            + '),'
            + ','.join(values)
            + '};})();'
        )
    return '\n'.join(declarations) + '\nfitArea.items=' + property_value(area, 'items') + ';'


def status_item_results(text, fits):
    area = item(text, 'statusBar.fit')
    base = source('qml/Components/FitStatusItem.qml')
    labels = {name: object_id(base, name) for name in ('iconLabel', 'keyLabel', 'value')}
    context = (
        'String.prototype.arg=function(value){return this.replace(/%[1-9]/,String(value));};'
        'const qsTr=value=>value;const EaStyle={Colors:{green:"#009900",red:"#cc0000",'
        'orange:"#cc9900",themeForeground:"#111111",themeForegroundMinor:"#666666",'
        'statusBarIconForeground:"#666666",statusBarTextForeground:"#666666"},'
        'Fonts:{icon:reference=>({text:reference})}};'
    )
    context += outcome_functions(source('qml/Globals/FitOutcomes.qml'), include_context=False)
    context += '\nconst FitOutcomes={word,icon,color,textColor};'
    body = 'const bar={keysFit:true,fit,onHome:false};const fitArea={};'
    for name in ('running', 'scanning', 'summary', 'scanSummary'):
        body += (
            'const '
            + name
            + '=('
            + property_value(area, name)
            + ');fitArea.'
            + name
            + '='
            + name
            + ';'
        )
    body += status_item_declarations(text)
    observed = (
        'fitArea.items.filter(item=>item.shown).map(control=>({'
        'key:(' + property_value(labels['keyLabel'], 'text') + '),'
        'key_shown:(' + property_value(labels['keyLabel'], 'visible') + '),'
        'value:(' + property_value(labels['value'], 'text') + '),'
        'icon:(' + displayed_status_icon(labels['iconLabel']) + '),'
        'icon_color:(' + property_value(labels['iconLabel'], 'color') + '),'
        'value_color:(' + property_value(labels['value'], 'color') + ')}))'
    )
    return evaluate(
        json.dumps(fits) + '.map(fit=>{' + body + 'return ' + observed + ';})', context
    )


def status_progress_results(text, states, context):
    area = item(text, 'statusBar.fit')
    progress = item(text, 'statusBar.fit.progress')
    outcome = item(text, 'statusBar.fit.outcome')
    assert control_type(text, 'statusBar.fit.progress') == 'FitProgressBar', (
        'Status bar wiring: the live progress uses the shared fitting and download control'
    )
    component = block(source('qml/Components/FitProgressBar.qml'), 'Item {')
    inputs = (
        'fitting',
        'fittedCount',
        'downloadLocal',
        'downloadTotal',
        'indeterminate',
        'fraction',
    )
    facts = ('buffering', 'bufferFraction', 'fittedFraction', 'striped', 'fillWidth')
    context += '\nconst example=bar.fit; const AppState={};'
    program = """
states.map(state=>{
    bar.fit=state.fit===null?null:{...example,...state.fit};
    bar.project=state.project?{readingData:"",...state.project}:null;
    bar.onHome=state.home??false;
    bar.opening=state.opening??false;
    AppState.analysisPageEnabled=state.analysis??true;
    AREA_PROPERTIES
    PROGRESS_PROPERTIES
    const outcome=(OUTCOME_VALUE);
    const progress=((INPUTS)=>{
        const width=120;
        const bar={width,INPUTS};
        PROGRESS_FACTS
        return {...bar,visible:(PROGRESS_VISIBLE),downloadWidth:(DOWNLOAD_WIDTH)};
    })(BINDINGS);
    const areaVisible=(AREA_VISIBLE);
    const progressVisible=areaVisible && progress.visible;
    return [areaVisible,progressVisible,(TERMINAL),progressVisible?
        [progress.fitting,progress.striped,progress.fraction,progress.fillWidth,progress.downloadWidth]:null];
})
"""
    visible = property_value(progress, 'visible', default='')
    replacements = {
        'AREA_PROPERTIES': ''.join(
            f'const {name}=({property_value(area, name)});fitArea.{name}={name};'
            for name in ('running', 'loading', 'scanning', 'summary')
        ),
        'PROGRESS_PROPERTIES': ''.join(
            f'const {name}=({property_value(progress, name)});'
            for name in ('downloadShown', 'counted', 'scanned')
        ),
        'INPUTS': ','.join(inputs),
        'PROGRESS_FACTS': ''.join(
            f'const {name}=({property_value(component, name)});bar.{name}={name};'
            for name in facts
        ),
        'PROGRESS_VISIBLE': property_value(component, 'visible'),
        'DOWNLOAD_WIDTH': property_value(item(component, 'downloadFill'), 'width'),
        'BINDINGS': ','.join(f'({property_value(progress, name)})' for name in inputs),
        'AREA_VISIBLE': property_value(area, 'visible'),
        'OUTCOME_VALUE': property_value(outcome, 'outcome'),
        'TERMINAL': property_value(outcome, 'shown'),
    }
    if visible:
        program = program.replace(
            'areaVisible && progress.visible', 'areaVisible && (' + visible + ')'
        )
    for token, value in replacements.items():
        program = program.replace(token, value)
    return evaluate(program, context + '\nconst states=' + json.dumps(states) + ';')


def assert_scan_status(text):
    area = item(text, 'statusBar.fit')
    values = item(text, 'statusBar.fit.values')
    context = """String.prototype.arg=function(value){return this.replace(/%[1-9]/,String(value));

};const qsTr=x=>x;
const FitOutcomes={separator:' | '};
const bar={keysFit:true,onHome:false,fit:{
running:true,scanning:true,parametric:false,scanSummary:true,
ok:7,fail:2,scanOk:7,scanFailed:2,elapsed:'TIME',

eta:'ETA',chi:'CHI',goodnessOfFit:'CHI',completed:12,total:24,fraction:0.5,waitingForData:false,

percent:50,scanFitted:9,scanSkipped:3,scanProcessed:12,scanTotal:24,iterations:'13',outcome:'success',
recordNote:''}};
const fitArea={};const outcome='success';const outdated=false;
const EaStyle={Colors:{red:'red',green:'green',themeForeground:'neutral',
statusBarIconForeground:'neutral'}};"""
    downloading = {'downloadLocal': 6, 'downloadTotal': 24}
    states = [
        ('per-file scan', {'fit': {}}, [True, True, False, [True, False, 0.5, 60, 0]]),
        ('single fit', {'fit': {'scanning': False}}, [True, True, False, [True, True, 0, 120, 0]]),
        (
            'counted stage of a single fit',
            {'fit': {'scanning': False, 'longStage': True, 'workDone': 2, 'workTotal': 5}},
            [True, True, False, [True, False, 0.4, 48, 0]],
        ),
        (
            'named load takes the bar on Home, ahead of the live scan and download',
            {
                'fit': {},
                'project': {**downloading, 'readingData': 'Reading pattern.xye'},
                'home': True,
                'analysis': False,
            },
            [True, True, False, [True, True, 0, 120, 0]],
        ),
        ('terminal summary', {'fit': {'running': False}}, [True, False, True, None]),
        (
            'Joint scan',
            {'fit': {'parametric': True}},
            [True, True, False, [True, True, 0, 120, 0]],
        ),
        (
            'download before Analysis is available',
            {
                'fit': {'running': False, 'scanning': False, 'outcome': ''},
                'project': downloading,
                'analysis': False,
            },
            [True, True, False, [False, False, 0, 0, 30]],
        ),
        (
            'overlapping fit and download',
            {'fit': {}, 'project': {'downloadLocal': 18, 'downloadTotal': 24}},
            [True, True, False, [True, False, 0.5, 45, 90]],
        ),
        (
            'fit waiting for data',
            {
                'fit': {'running': False, 'waitingForData': True, 'outcome': ''},
                'project': downloading,
                'analysis': False,
            },
            [True, True, False, [True, False, 0.5, 0, 30]],
        ),
        (
            'download complete without a fit',
            {
                'fit': {'running': False, 'scanning': False, 'outcome': ''},
                'project': {'downloadLocal': 24, 'downloadTotal': 24},
                'analysis': False,
            },
            [False, False, False, None],
        ),
        (
            'Home',
            {'fit': {}, 'project': downloading, 'home': True},
            [False, False, False, None],
        ),
        (
            'project opening',
            {'fit': {}, 'project': downloading, 'opening': True},
            [False, False, False, None],
        ),
    ]
    actual = status_progress_results(text, [data for _, data, _ in states], context)
    for (state, _, expected), observed in zip(states, actual, strict=True):
        assert observed == expected, (
            'Status bar wiring: the fit area, progress, terminal outcome, processed fraction '
            'and independent fitted and download fills must follow the actual state: ' + state
        )
    # Execute the live value bindings passed to the native status text join.
    assert property_value(values, 'text') == 'ApplicationInfo.statusFitValues()', (
        'Status bar wiring: the live-value consumer calls the native fit status formatter'
    )
    state = context + "bar.fit.scanning=true;bar.fit.running=true;bar.fit.outcome='success';"
    state += (
        outcome_functions(source('qml/Globals/FitOutcomes.qml'), include_context=False)
        + '\nconst FitPresentation={word,icon,color,textColor};'
    )
    state = state.replace("const FitOutcomes={separator:' | '};", '')
    state += '\nconst FitOutcomes=FitPresentation;'
    native = block(source('src/app_info.cpp'), 'QJSValue ApplicationInfo::statusFitValues()')
    for operation in (
        r'assistantContextField\(f, "fitArea", "items"\)',
        r'"slice", \{QJSValue\(1\)\}',
        r'"filter", \{projectGuardedClosure\(f, 174, 1\)\}',
        r'"map", \{projectGuardedClosure\(f, 175, 1\)\}',
        r'"join", \{QJSValue\(QStringLiteral\(" "\)\)\}',
    ):
        require(
            native, operation, 'The native status formatter joins the actual visible value tail'
        )
    for name in ('running', 'scanning', 'summary', 'scanSummary'):
        expression = property_value(area, name)
        state += 'const ' + name + '=(' + expression + ');fitArea.' + name + '=' + name + ';'
    state += status_item_declarations(text)
    shown = evaluate(
        'fitArea.items.slice(1).filter(item=>item.shown).map(item=>item.valueText).join(" ")',
        state,
    )
    assert re.match(r'^CHI.*7.*2.*TIME.*ETA', shown), (
        'Status bar wiring: reduced chi-square comes first, then ok, fail, time and ETA in order'
    )
    # ADR-0017 §17 gives the shared Fit/Stop control this lifecycle. The
    # independent assistant Cancel consumer elsewhere in the bar is unrelated.
    fit_control = block(area, 'StatusBarFitButton {')
    assert property_value(fit_control, 'fit') == 'bar.fit', (
        'The shared Fit and Stop control must retain this actual fit owner'
    )
    assert not re.search(r'\.(?:cancel|stop)\s*\(', area), (
        'The progress display delegates fitting lifecycle actions to the shared fit control'
    )


def test_status_fit_area_binds_live_progress_and_terminal_summary():
    assert_scan_status(source('qml/Components/StatusBar.qml'))


def create_dialog_check(text):
    create = item(text, 'experiments.create')
    require(
        create,
        r'enabled:\s*group\.project !== null && group\.project\.canCreateExperiment',
        'Create wiring: the actual button admits valid simulation creation',
    )
    dialog_instance = object_id(text, 'typeDialog')
    assert property_value(dialog_instance, 'project') == 'group.project', (
        'Create wiring: the dialog owns the project that opened it'
    )
    dialog = source('qml/Pages/Experiment/ExperimentTypeDialog.qml')
    return (
        'return [[true,null],[true,"existing draft"],[false,null]].map(([takes,target])=>{'
        'const calls=[];'
        'const project={takesChanges:()=>takes,newExperimentTarget:target,'
        'newExperimentValues:["wavelength"],openNewExperiment(){'
        'calls.push(["draft"]);this.newExperimentTarget="new draft";}};'
        'const group={project};'
        'const valueFields={fill:(...args)=>calls.push(["fill",...args])};'
        'let creating=false,experiment={},experimentIndex=4,finished=true;'
        'const open=()=>calls.push(["open"]);'
        + block(dialog, 'function begin(')
        + block(dialog, 'function openCreate(')
        + ';const typeDialog={openCreate};'
        + property_value(create, 'onClicked')
        + ';return [calls,creating,experiment,experimentIndex,finished];});'
    )


def test_create_experiment_is_enabled_and_routes_to_view_model():
    text = source('qml/Pages/Experiment/ExperimentsGroup.qml')
    open_check = create_dialog_check(text)
    body = block(source('src/project_view_model.cpp'), 'bool ProjectViewModel::createExperiment(')
    require(
        body,
        r'apply_creation_control\(edi::Edit::create_experiment\(',
        'Create wiring: the supported method applies the closed core edit',
    )
    require(
        body,
        r'setCurrentExperimentIndex\(static_cast<int>\(experiment_models_\.size\(\)\) - 1\);',
        'Create wiring: creation selects the newly added row',
    )
    dialog = object_id(text, 'loadDialog')
    accepted = property_value(dialog, 'onAccepted')
    assert property_value(dialog, 'fileMode') == 'FileDialog.OpenFiles', (
        'Load wiring: desktop chooses multiple files'
    )
    load = item(text, 'experiments.load')
    action = property_value(load, 'onClicked')
    chosen = property_value(
        item(object_id(load, 'loadMenu'), 'experiments.load.experimentFile'), 'onTriggered'
    )
    received = next(
        (
            block(text[match.start() :], 'function onFilesOpened(')
            for match in re.finditer(r'function onFilesOpened\(', text)
            if 'ApplicationInfo.formFilesOpened'
            in block(text[match.start() :], 'function onFilesOpened(')
        ),
        '',
    )
    assert received, 'Load wiring: the full-experiment result reaches the C++ bridge'
    program = """
const files=['a.edi','b.edi'];
const DialogFolders={remember:()=>{}};
function exercise(available, target, takes=true) {
    const calls=[];
    const original={takesChanges:()=>takes,loadExperiments:paths=>calls.push(['original',paths])};
    const successor={loadExperiments:paths=>calls.push(['successor',paths])};
    const group={project:original,webRequest:0,webRequestProject:null,webDataExperiment:null};
    const WebFiles={available,openFiles:(filter,multiple)=>{
        calls.push(['web',filter,multiple]); return 41;
    }};
    const loadDialog={open:()=>calls.push(['desktop'])};
    const loadMenu={open:()=>calls.push(['menu'])};
    function openMenu() { OPEN }
    function chooseFile() { CHOSEN }
    function accept(selectedFiles) { ACCEPTED }
    RECEIVED
    openMenu();
    chooseFile();
    if (!takes) return [calls,group.webRequest];
    if (available) {
        if (target === 'foreign') group.project=successor;
        if (target === 'closed') group.project=null;
        onFilesOpened(42,['foreign.edi']);
        onFilesOpened(41,files);
        onFilesOpened(41,['duplicate.edi']);
    } else {
        accept(files);
    }
    return calls;
}
const openState=()=>{CREATE_OPEN};
console.log(JSON.stringify([openState(),[
    exercise(false, 'original'), exercise(true, 'original'),
    exercise(true, 'foreign'), exercise(true, 'closed'),
    exercise(false, 'original', false), exercise(true, 'original', false)
]]));
"""
    for marker, handler in (
        ('CREATE_OPEN', open_check),
        ('OPEN', action),
        ('CHOSEN', chosen),
        ('ACCEPTED', accepted),
        ('RECEIVED', received),
    ):
        program = program.replace(marker, handler)
    opened, loaded = javascript(program)
    assert opened == [
        [[['draft'], ['fill', ['wavelength'], False], ['open']], True, None, -1, False],
        [[['open']], True, None, -1, False],
        [[], False, {}, 4, True],
    ], (
        'Create wiring: the real begin fills a fresh draft, preserves an existing draft, '
        'and a project that takes no changes opens and resets nothing'
    )
    # test_create_collects_until_create presses Create and OK of Type in the real dialogs.
    web = ['web', '.cif,.edi', True]
    assert loaded == [
        [['menu'], ['desktop'], ['original', ['a.edi', 'b.edi']]],
        [['menu'], web, ['original', ['a.edi', 'b.edi']]],
        [['menu'], web],
        [['menu'], web],
        [[['menu']], 0],
        [[['menu']], 0],
    ], (
        'Load wiring: the real menu dispatches a multi-file chooser on either platform '
        'and the browser only delivers the matching result to its original open project; '
        'a project that takes no changes opens no chooser and keeps no request'
    )


def test_type_selectors_live_in_explorer_and_follow_selected_row():
    explorer = source('qml/Pages/Experiment/ExperimentsGroup.qml')
    cell = item(explorer, 'experiments.type.${row.index}')
    dialog = source('qml/Pages/Experiment/ExperimentTypeDialog.qml')
    program = (
        """
function exercise(remembered, visible=false, cancellable=true, scan=false) {
    const calls=[];
    const draft={id:'draft'};
    const pending=[];
    const row={index:2,experiment:{id:'clicked row'}};
    const project={currentExperiment:{id:'previous group'},currentExperimentIndex:0,scan,
        experiments:{keptRow:index=>({row:index,valid:true}),
            item:(index,role)=>role==='experiment' ? {id:`row ${index}`} : null},
        newExperimentTarget:draft,
        cancelNewExperiment() {
            calls.push(['cancel draft']);
            if(cancellable) this.newExperimentTarget=null;
            return cancellable;
        },
        selectExperimentGroup(index) {
            calls.push(['select group',index]);
            this.currentExperiment=remembered ? {id:'remembered bank'} : null;
            this.currentExperimentIndex=7;
        }};
    let creating=true,experimentIndex=-1,finished=false;
    // The window's experiment: a value, or a binding read anew, until the next one is given.
    let experimentRow=null,held={bound:()=>draft};
    const shown={configurable:true,get:()=>held.bound ? held.bound() : held.value,
        set:given=>{held=given?.bound ? given : {value:given};}};
    Object.defineProperty(globalThis,'experiment',shown);
    const dialog=Object.defineProperty({project,get experimentIndex(){return experimentIndex},
        reopen:function(asked) DIALOG_REOPEN},'experiment',shown);
    function holdRow() DIALOG_HOLD
    const Qt={binding:bound=>({bound}),
        callLater:(callback,target)=>pending.push([callback,target])};
    const open=()=>calls.push(['open',creating,experimentIndex,dialog.experiment.id,
        experimentRow?.row ?? null]);
    function settle() DIALOG_SETTLE
    const typeDialog={openType:function(experiment,index) DIALOG_OPEN};
    const group={openType:function(row,experiment) EXPLORER_OPEN};
    CLICK;
    if(pending.length) {
        const [callback,target]=pending[0];
        return [calls,creating,finished,pending.length,callback===dialog.reopen,target.id];
    }
    project.currentExperiment={id:'replacement bank'};
    const replacement=dialog.experiment.id;
    project.currentExperimentIndex=8;
    project.currentExperiment={id:'other bank'};
    return [calls,replacement,dialog.experiment.id];
}
console.log(JSON.stringify([exercise(true),exercise(false),exercise(true,true),exercise(true,true,false),
    exercise(true,false,true,true),exercise(false,false,true,true)]));
"""
        .replace('DIALOG_REOPEN', function_body(dialog, 'reopen'))
        .replace('DIALOG_HOLD', function_body(dialog, 'holdRow'))
        .replace('DIALOG_SETTLE', function_body(dialog, 'settle'))
        .replace('DIALOG_OPEN', function_body(dialog, 'openType'))
        .replace('EXPLORER_OPEN', function_body(explorer, 'openType'))
        .replace('CLICK', property_value(cell, 'onClicked'))
    )
    assert javascript(program) == [
        [[['select group', 2], ['open', False, 7, 'row 7', 7]], 'row 7', 'row 7'],
        [[['select group', 2], ['open', False, 7, 'row 7', 7]], 'row 7', 'row 7'],
        [
            [['select group', 2], ['cancel draft'], ['open', False, 7, 'row 7', 7]],
            'row 7',
            'row 7',
        ],
        [[['select group', 2], ['cancel draft']], True, False, 1, True, 'draft'],
        [
            [['select group', 2], ['open', False, 7, 'remembered bank', None]],
            'replacement bank',
            'other bank',
        ],
        [
            [['select group', 2], ['open', False, 7, 'clicked row', None]],
            'replacement bank',
            'other bank',
        ],
    ], (
        'The clicked Type cell selects its group before opening on the row of its remembered '
        'bank, and keeps that row whichever experiment is current later. The rows of a scan are '
        'runs of one experiment, so its window follows the current one. A visible draft must '
        'cancel before Type opens, or keep Create active and schedule its own reopen while the '
        'draft is committed.'
    )
    component = block(dialog, 'ExperimentTypeGroup {')
    assert 'experiments.typeDialog.type' in property_value(component, 'objectName'), (
        'The shared selectors are addressable inside the Type popup'
    )
    fields = evaluate(
        '(()=>{const dialog={draft:null,creating:false,experiment:"clicked",experimentIndex:7,'
        'project:{currentExperiment:"other",currentExperimentIndex:3}};return ['
        + property_value(component, 'experiment')
        + ','
        + property_value(component, 'experimentIndex')
        + '];})()'
    )
    assert fields == ['clicked', 7], (
        'The popup shares the clicked row and selected index with its fields'
    )
    assert 'ExperimentTypeGroup' not in explorer, (
        'The experiment sidebar leaves editable type controls to the popup'
    )


@pytest.mark.parametrize('axis', ['sampleForm', 'beamMode', 'radiationProbe', 'scatteringType'])
def test_data_free_experiment_type_has_a_write_boundary(axis):
    text = source('qml/Pages/Experiment/ExperimentTypeGroup.qml')
    control = item(text, '${row.objectName}.' + axis)
    enabled = property_value(control, 'enabled')
    editable = property_value(text, 'editable')
    calibrated = property_value(text, 'calibrated')
    availability = block(text, 'function canChoose(')
    require(
        control,
        r'onSelected:\s*token => row\.choose\("' + axis + r'",\s*token\)',
        'Type wiring: each supported axis uses the selected-row edit route',
    )
    chooser = block(text, 'function choose(')
    activation = property_value(source('qml/Components/SelectorField.qml'), 'onActivated')
    program = (
        """const Qt={binding:f=>f()}; let calls=[];
const creating=false,project={};
let experimentRow=null,choosing=false; const during=[];
const row={experimentIndex:3,project};
function canChoose(options, token) AVAILABILITY
row.canChoose=canChoose;
const empty={calculationOnly:true,canLoadData:true,instrumentFile:'',resolutionTable:false};
const measured=Object.assign({},empty,{calculationOnly:false});
const states=[
    [empty, [true], 1],
    [empty, [true, false], 1],
    [empty, [true, true], 2],
    [measured, [true, true], 2],
    [Object.assign({},empty,{instrumentFile:'standard.irf'}), [true, true], 2],
    [Object.assign({},empty,{resolutionTable:true}), [true, true], 2],
    [null, [true, true], 2],
    [empty, null, 0],
    [empty, [true, true], 0],
    [null, [true, true], 2, true, true],
    [null, [true, true], 2, false, true],
];
const availability=states.map(([experiment, choices, revision, drafting=false, creating=false])=>{
    const calibrated=(CALIBRATED);
    row.editable=(EDITABLE);
    const token='old';
    const tokens=['old','chosen'];
    const options=choices===null?null:{revision,count:choices.length,
        tokenAt:index=>tokens[index],isEnabled:value=>choices[tokens.indexOf(value)]};
    return (ENABLED);
});
const options={revision:0,isEnabled:value=>value!=='ruled out',
               tokenAt:index=>['old','chosen','ruled out'][index],
               indexOf:value=>['old','chosen','ruled out'].indexOf(value)};
const editorLife={alive:true}; let activation=null;
const selector={token:'old',options,get activation(){return activation}};
const token=selector.token; let currentIndex=1; let refusal=''; let ruledOutToken='';
const Session={project:{lastError:''}};
const ApplicationInfo={
    chooseExperimentType:(axis,token)=>{during.push(choosing);calls.push([row.experimentIndex,axis,token]);},
    activateSelector:(index,reset)=>{selected(options.tokenAt(index));reset();}
};
CHOOSER
const selected=token=>choose(AXIS,token);
const activate=ACTIVATION;
const attempts=[2,1].map(index=>{
    calls=[]; currentIndex=index; activate(index);
    return [calls,currentIndex,ruledOutToken];
});
const held=[{valid:true},{valid:false}].map(kept=>{
    calls=[]; experimentRow=kept; currentIndex=1; activate(1);
    return calls;
});
console.log(JSON.stringify([availability,attempts,held,during,choosing]));"""
        .replace('AVAILABILITY', availability[availability.index('{') :])
        .replace('CALIBRATED', calibrated)
        .replace('EDITABLE', editable)
        .replace('ENABLED', enabled)
        .replace('CHOOSER', chooser)
        .replace('AXIS', json.dumps(axis))
        .replace('ACTIVATION', activation)
    )
    observed, (refused, accepted), held, during, choosing = javascript(program)
    assert observed == [False, False, True, *[False] * 7, True], (
        'ADR-0054: a data-free selector enables only with an available alternative in a ready '
        'option model. Measured data, an instrument source, a resolution table and the files '
        'chosen in Create experiment each fix the experiment type; without a file it is free.'
    )
    assert refused == [[], 0, 'ruled out'], (
        'Type wiring: a ruled-out option writes nothing to the project, restores the stored '
        'index and is kept, so that the selector can say why it was refused'
    )
    assert accepted == [[[3, axis, 'chosen']], 0, ''], (
        'Type wiring: activation forwards the selected experiment, axis and option token, '
        'restores its stored index and forgets the option ruled out before'
    )
    assert held == [[[3, axis, 'chosen']], []], (
        'Type wiring: a choice is written while the row the window was opened for is there, '
        'and nowhere once that row is gone'
    )
    assert during == [True, True] and choosing is False, (
        'Type wiring: the window is told that a choice remakes its row only while it is made'
    )
    require(
        block(source('src/project_view_model.cpp'), 'bool ProjectViewModel::setExperimentType('),
        r'apply_creation_control\(edi::Edit::replace_experiment\(project,\s*experiment,',
        'Type wiring: supported edits reach the core replacement boundary',
    )


def test_disabled_placeholders_and_load_data_are_present():
    types = source('qml/Pages/Experiment/ExperimentTypeGroup.qml')
    for placeholder in ('dimensionality', 'polarisation'):
        assert (
            property_value(item(types, '${row.objectName}.' + placeholder), 'enabled') == 'false'
        ), 'Each experiment descriptor with one admitted value remains disabled'
    polarisation = item(types, '${row.objectName}.polarisation')
    assert evaluate(
        '([true,false].flatMap(creating=>[true,false].map(present=>{'
        'const row={creating,project:present?{newExperimentPolarisationOptions:"create"}:null,'
        'experiment:present?{polarisationOptions:"current"}:null};return ('
        + property_value(polarisation, 'options')
        + '); })))',
    ) == ['create', None, 'current', None], (
        'ADR-0054 displays the fixed polarisation options for Create or the edited experiment'
    )
    datasets = source('qml/Pages/Experiment/DatasetsGroup.qml')
    load = item(datasets, 'datasets.load')
    assert property_value(load, 'text') == 'qsTr("Load data")', (
        'The Datasets group exposes the Load data action'
    )
    explorer = source('qml/Pages/Experiment/ExperimentsGroup.qml')
    chip = item(explorer, 'experiments.datasets.${row.index}')
    page = source('qml/Pages/Experiment/ExperimentPage.qml')
    dataset_group = block(page, 'DatasetsGroup {')
    program = (
        """
const calls=[];
const loadData={id:'footer'},datasetsCell={id:'chip'};
const experimentsGroup={openDataMenu:(target,anchor,replacing,adding)=>
    calls.push([target.id,anchor.id,replacing,adding])};
const selected={id:'selected bank'};
for (const scan of [false,true]) {
    const group={scan,project:{currentExperiment:selected},dataMenuRequested:FORWARD,
        openDataMenu:experimentsGroup.openDataMenu};
    FOOTER;
    for (const datasetCount of [1,3]) {
        const row={datasetCount,experiment:{id:'clicked row'}};
        CHIP;
    }
}
console.log(JSON.stringify(calls));
"""
        .replace('FORWARD', property_value(dataset_group, 'onDataMenuRequested'))
        .replace('FOOTER', property_value(load, 'onClicked'))
        .replace('CHIP', property_value(chip, 'onClicked'))
    )
    assert javascript(program) == [
        ['selected bank', 'footer', False, True],
        ['clicked row', 'chip', True, False],
        ['clicked row', 'chip', False, True],
        ['selected bank', 'footer', False, False],
        ['clicked row', 'chip', False, False],
        ['clicked row', 'chip', False, False],
    ], (
        'The Datasets footer forwards the selected bank and only adds outside a scan. The chip '
        'targets its own row and chooses replacement for one dataset or addition for a group.'
    )


@pytest.mark.parametrize('field', ['minimum', 'maximum', 'step'])
def test_simulation_range_fields_have_live_write_bindings(field):
    text = source('qml/Pages/Experiment/MeasuredRangeGroup.qml')
    control = item(text, 'range.' + field)
    assert property_value(control, 'editable') == 'group.editable', (
        'Range wiring: each actual field shares the simulation guard'
    )
    require(
        text,
        r'property bool editable:\s*experiment !== null && experiment\.calculationOnly',
        'Range wiring: measured data locks range edits',
    )
    handler = property_value(control, 'onCommitted')
    result = evaluate(
        '(' + handler + ')("13.25")',
        'let calls=[]; const '
        'group={range:{minimum:4,maximum:80,step:0.2},experiment:{setRange'
        ':(...args)=>{calls.push(args);return calls}}};',
    )
    expected = [4, 80, 0.2]
    expected[['minimum', 'maximum', 'step'].index(field)] = 13.25
    assert result == [expected], (
        'Range wiring: the activated field forwards its value and '
        'preserves the other two coordinates'
    )
    require(
        block(source('src/experiment_view_model.cpp'), 'void ExperimentViewModel::setRange('),
        r'editor_\.apply\(edi::Edit::data_range\(experiment,\s*start,\s*end,\s*step\)',
        'Range wiring: the supported method applies the validated core range edit',
    )


def test_sidebar_tabs_have_requested_names():
    text = source('qml/Components/WorkflowPage.qml')
    assert [
        property_value(item(text, 'sideBar.tab.' + key), 'text')
        for key in ('basic', 'extras', 'text')
    ] == ['qsTr("Main")', 'qsTr("Extra")', 'qsTr("Text")'], (
        'Sidebar: actual tabs read Main, Extra, Text'
    )


def explorer_outcome_script(qml):
    control = item(qml, 'experiments.fit.${row.index}')
    assert 'onClicked' not in control and 'onToggled' not in control, (
        'Fitted displays an experiment result without offering input'
    )
    outcomes = source('qml/Globals/FitOutcomes.qml')
    marks = ' '.join(
        block(outcomes, f'function {name}(')
        .replace('fitted: bool', 'fitted')
        .replace('fitted: int', 'fitted')
        .replace('total: int', 'total')
        .replace('): var', ')')
        for name in ('datasetMark', 'experimentMark')
    )
    segments = property_value(control, 'segments')
    segments = f'(function(){segments})()' if segments.startswith('{') else f'({segments})'
    return (
        '(()=>{'
        + outcome_functions(outcomes)
        + marks
        + 'const FitOutcomes={word,experimentMark};'
        + 'const AppSizes={tableCellMargin:5};'
        + 'EaStyle.Colors.themeForegroundDisabled="disabled";'
        + 'EaStyle.Sizes={mediumIconPixelSize:18,fontPixelSize:14};'
        + 'String.prototype.arg=function(value){return this.replace(/%[0-9]/,value)};'
        + 'return [[0,0,"",true],[0,5,"",false],[1,5,"success",false],'
        '[5,5,"success",false],[1,1,"maxIterations",false],[1,1,"noStep",false],'
        '[0,1,"stopped",false],[0,1,"superseded",false],[0,1,"failed",false]].map('
        '([fittedCount,datasetCount,fitOutcome,loadsData])=>{'
        'const row={fittedCount,datasetCount,fitOutcome,loadsData};'
        'const width=120,countMetrics={advanceWidth:24};'
        'const partial=(' + property_value(control, 'partial') + ');'
        'const segments=' + segments + ';'
        'return [segments.map(({fitMark,text,color,ring})=>[fitMark,text,color,ring]),('
        + property_value(control, 'toolTip')
        + ')];});})()'
    )


def assert_explorer_outcomes(observed):
    empty = [['empty', None, 'disabled', True]]
    fitted = [['fitted', None, 'green', False]]
    assert observed == [
        [empty, 'Load data to include this experiment in the fit'],
        [empty, 'Not fitted'],
        [
            [['partial', None, 'green', None], [None, '1/5', 'green', None]],
            '1 of 5 datasets fitted',
        ],
        [fitted, 'Success'],
        [fitted, 'Max iterations'],
        [fitted, 'No step'],
        [empty, 'Stopped'],
        [empty, 'Superseded'],
        [empty, 'Failed'],
    ], (
        'Fitted displays the passive empty, partial or completed mark with progress and outcome '
        'tooltips and shows the load prompt for an empty experiment'
    )


def test_explorer_fit_column_has_outcome_model_roles():
    qml = source('qml/Pages/Experiment/ExperimentsGroup.qml')
    assert_explorer_outcomes(
        javascript('console.log(JSON.stringify(' + explorer_outcome_script(qml) + '));')
    )


@pytest.mark.parametrize(
    ('prop', 'fallback'),
    [
        pytest.param('segments', 'FitOutcomes.experimentMark(0, 5)', id='checked-false'),
        pytest.param('segments', '[{fitMark:"fitted",color:"red",ring:false}]', id='color-"red"'),
        pytest.param('toolTip', '"Failed"', id='text-"Failed"'),
    ],
)
def test_explorer_observer_rejects_untaken_mapping_branches(prop, fallback):
    qml = source('qml/Pages/Experiment/ExperimentsGroup.qml')
    control = item(qml, 'experiments.fit.${row.index}')
    expression = property_value(control, prop)
    taken = f'(function(){expression})()' if expression.startswith('{') else expression
    changed = control.replace(expression, 'false ? (' + taken + ') : ' + fallback, 1)
    assert changed != control, 'Fitted: the escape alters the actual cell expression'
    good, mutated = javascript(
        'console.log(JSON.stringify(['
        + explorer_outcome_script(qml)
        + ','
        + explorer_outcome_script(qml.replace(control, changed, 1))
        + ']));'
    )
    assert_explorer_outcomes(good)
    with pytest.raises(AssertionError, match='displays the passive'):
        assert_explorer_outcomes(mutated)


def test_javascript_uses_declared_runtime_with_empty_path(monkeypatch):
    monkeypatch.setenv('PATH', '')
    assert evaluate('3 * 7') == 21, (
        'Scan wiring: expression execution uses the declared runtime without ambient PATH'
    )


@pytest.mark.parametrize('component', ['AliasesGroup', 'ConstraintsGroup'])
def test_long_parameter_pickers_use_shared_search_component(component):
    text = source(f'qml/Pages/Analysis/{component}.qml')
    pickers = re.findall(r'\b(?:EaElements\.)?(\w*ComboBox)\s*\{', text)
    assert all(name == 'SearchableComboBox' for name in pickers), (
        'Search wiring: every project-item picker uses the shared search component'
    )
    if component == 'AliasesGroup':
        picker = item(text, 'alias.parameter.${row.index}')
        assert picker == object_id(block(text, 'SearchableComboBox {'), 'parameterBox'), (
            'The alias parameter cell uses the shared search component'
        )
    else:
        expression = item(text, 'constraint.expression.${row.index}')
        assert property_value(expression, 'entryRow') == 'row', (
            'The expression is typed into the row, which is applied when it is left'
        )
        assert property_value(expression, 'entryRole') == '"expression"', (
            'The field of the expression writes the expression of its row'
        )
        assert property_value(expression, 'value') == 'row.model.expression', (
            'Constraints keep their editable expression field'
        )
    assert_search(
        source('qml/Components/SearchableComboBox.qml'),
        block(source('qml/Components/BlockSelector.qml'), 'delegate:'),
    )


def status_mapping(text, tmp_path):
    declarations = """#include <iostream>
#include <string>
#include <edi/fit_status.hpp>
using QString = std::string;
#define QStringLiteral(value) std::string(value)
struct FitViewModel {
    static std::string tr(const char* value) { return value; }
};
"""
    declarations += (
        block(text, 'QString outcome_key(') + '\n' + block(text, 'QString status_text(')
    )
    declarations += """
int main() {
    using edi::FitStatus;
    for (auto status : {FitStatus::DONE, FitStatus::MAX_ITER, FitStatus::NO_STEP,
                        FitStatus::CANCELLED, FitStatus::SUPERSEDED, FitStatus::UNAVAILABLE,
                        FitStatus::ERROR, FitStatus::NOT_PHYSICAL}) {
        std::cout << outcome_key(status) << "|" << status_text(status) << "\\n";
    }
}
"""
    file = tmp_path / 'mapping.cpp'
    file.write_text(declarations)
    executable = tmp_path / 'mapping'
    result = subprocess.run(
        ['c++', '-std=c++20', '-I', str(ROOT / 'core/include'), str(file), '-o', str(executable)],
        capture_output=True,
        text=True,
        check=False,
        timeout=10,
    )
    assert result.returncode == 0, (
        'Outcomes: the actual typed producer mapping must compile: ' + result.stderr
    )
    return subprocess.run(
        [str(executable)], capture_output=True, text=True, check=True, timeout=5
    ).stdout.splitlines()


@pytest.fixture(scope='module')
def status_receipts(tmp_path_factory, status_control):
    tmp_path = tmp_path_factory.mktemp('outcomes')
    expected = [key + '|' + word for key, word, _icon, _color in OUTCOMES[:5]] + [
        'failed|Failed',
        'failed|Failed',
        'notPhysical|Not physical',
    ]
    text = source('src/fit_view_model.cpp')
    good = status_mapping(text, tmp_path)
    changed = text.replace(
        'case edi::FitStatus::MAX_ITER: return QStringLiteral("maxIterations");',
        'case edi::FitStatus::MAX_ITER: return QStringLiteral("failed");',
    )
    assert changed != text, (
        'Outcomes: the producer escape must alter MAX_ITER at its actual branch'
    )
    return good, status_mapping(changed, tmp_path), expected, status_control


@pytest.mark.parametrize('variant', ['actual', 'wrongMAX'])
def test_typed_status_producer_matches_the_shared_outcome_keys(status_receipts, variant):
    good, bad, expected, _control = status_receipts
    assert (good == expected) if variant == 'actual' else (bad != expected), (
        'Outcomes: the typed map follows the owner table and rejects a wrong MAX_ITER key'
    )


@pytest.mark.parametrize(
    'channel',
    [
        'outcome-icon',
        'outcome-color',
        'outcome-word',
        'search-input',
        'search-height',
        'search-opacity',
        'search-header',
        'search-index',
        'block-delegate',
    ],
)
def test_effective_consumers_reject_wrong_branches_and_disconnected_search(channel):
    bar, label, dialog = (
        source('qml/Components/' + name)
        for name in ('StatusBar.qml', 'FitStatusItem.qml', 'FitResultsDialog.qml')
    )
    if channel.startswith('outcome-'):
        for old, new in [
            ('row.outcome !== "" ? FitOutcomes.icon', 'row.outcome === "" ? FitOutcomes.icon'),
            ('row.outcome !== "" ? FitOutcomes.color', 'row.outcome === "" ? FitOutcomes.color'),
            ('row.outcome !== "" ? FitOutcomes.word', 'row.outcome === "" ? FitOutcomes.word'),
        ]:
            if not old.endswith(channel.removeprefix('outcome-')):
                continue
            mutated = dialog.replace(old, new)
            assert mutated != dialog, (
                'Outcomes: each wrong-branch escape reaches the effective results expression'
            )
            diagnosis = {
                'outcome-icon': 'Outcomes: results retain the original outcome icon',
                'outcome-color': 'Outcomes: results retain the original outcome icon color',
                'outcome-word': 'Outcomes: the result receives the complete original outcome word',
            }[channel]
            actual, changed = observe_outcome_consumers(bar, label, dialog, mutated)
            assert_outcome_observations(actual, bar, label, dialog)
            # Pytest appends the compared values after the assertion's diagnostic line.
            with pytest.raises(AssertionError, match=rf'\A{re.escape(diagnosis)}(?:\n|\Z)'):
                assert_outcome_observations(changed, bar, label, mutated)
    shared = source('qml/Components/SearchableComboBox.qml')
    for old, new in [
        ('control.searchText = text', 'control.searchText = ""'),
        (
            'matching ? EaStyle.Sizes.comboBoxHeight : 0',
            'matching ? 0 : EaStyle.Sizes.comboBoxHeight',
        ),
        ('matching ? 1 : 0', 'matching ? 0 : 1'),
        (
            'control.popup.contentItem.model = Qt.binding(',
            (
                'control.popup.contentItem.header = null; '
                'control.popup.contentItem.model = Qt.binding('
            ),
        ),
        (
            'ApplicationInfo.searchAccepted()',
            'control.currentIndex = 0; control.activated(0); control.popup.close()',
        ),
    ]:
        key = {
            'control.searchText = text': 'search-input',
            'matching ? EaStyle.Sizes.comboBoxHeight : 0': 'search-height',
            'matching ? 1 : 0': 'search-opacity',
            'control.popup.contentItem.model = Qt.binding(': 'search-header',
            'ApplicationInfo.searchAccepted()': 'search-index',
        }[old]
        if channel != key:
            continue
        mutated = shared.replace(old, new)
        assert mutated != shared, (
            'Search wiring: each escape must change the connected input or row'
        )
        with pytest.raises(AssertionError):
            assert_search(mutated)
    if channel != 'block-delegate':
        return
    block_delegate = block(source('qml/Components/BlockSelector.qml'), 'delegate:')
    changed = block_delegate.replace('selector.matches(text)', 'true')
    assert changed != block_delegate, 'Search wiring: the escape changes the overridden delegate'
    good, mutated = javascript(
        'console.log(JSON.stringify(['
        + search_filter_script(shared, block_delegate)
        + ','
        + search_filter_script(shared, changed)
        + ']));'
    )
    assert good == SEARCH_FILTER_ROWS, 'The actual grouped delegate filters matching items'
    assert mutated != SEARCH_FILTER_ROWS, 'A bypassed grouped delegate fails substring filtering'


def test_search_accepts_direct_field_and_state_compositions():
    shared = source('qml/Components/SearchableComboBox.qml')
    direct = shared.replace(
        'searchable ? control.folded(searchText)',
        'searchable ? control.folded(searchField.text)',
    )
    assert direct != shared, (
        'Search wiring: the control supplies the alternative field composition'
    )
    delegate = block(shared, 'delegate: EaElements.MenuItem')
    visible_delegate = (
        delegate
        .replace(
            'height: matching ? EaStyle.Sizes.comboBoxHeight : 0',
            'height: EaStyle.Sizes.comboBoxHeight',
        )
        .replace('opacity: matching ? 1 : 0', 'opacity: 1')
        .replace(
            'readonly property bool matching:',
            'visible: matching\n        readonly property bool matching:',
        )
    )
    assert property_value(visible_delegate, 'visible') == 'matching', (
        'Search wiring: the alternative hides rows with the same predicate as the shipped control'
    )
    assert_search(shared)
    assert_search(direct, visible_delegate)
    label = property_value(delegate, 'text')
    assert evaluate(
        '[true,false].map(indexed=>{'
        'const control={indexed,nameOf:option=>"Named "+option};'
        'return (' + label + ');})',
        'const plainText="Rwp";'
        'const FactorText={rich:value=>value.replace("Rwp","R<sub>wp</sub>")};',
    ) == ['Named R<sub>wp</sub>', 'Rwp'], (
        'An indexed row displays the supplied name as rich text and a plain row keeps its option'
    )
    rich_search = delegate.replace('control.matches(plainText)', 'control.matches(text)', 1)
    assert rich_search != delegate, 'Search wiring: the test changes the live search predicate'
    with pytest.raises(
        AssertionError, match='the shared field and delegate filter above ten items'
    ):
        assert_search(shared, rich_search)
    order = block(shared, 'function searchOrder(')
    shown = block(shared, 'function shownRows(')
    program = (
        'const texts=["15D","D","Ir","Duo","145Gd","Duo"];'
        'const count=texts.length, textAt=i=>texts[i], groupOf=i=>i<4?"a":"b";'
        'const filter="d", control={filter};'
        + search_functions(shared)
        + 'const {folded,matches}=control;'
        + order
        + shown
        + 'const ordered={rows:searchOrder()};'
        'Object.assign(control,{groupOf,shownRows});'
        'console.log(JSON.stringify([ordered.rows,shownRows(),control.pickedIndex()]));'
    )
    assert javascript(program) == [[1, 3, 0, 5, 4, 2], [1, 3, 0, 5, 4], 1], (
        'A typed search ranks matches within each group and Enter takes the first shown row'
    )
    assert 'ordered.arrange(order)' in block(shared, 'function orderEntries('), (
        'The popup applies the search order to the delegate model'
    )
    assert 'entries.items.move(' in block(shared, 'DelegateModel {'), (
        'The ordered delegate model moves existing rows and retains their original identities'
    )


@pytest.fixture(scope='module')
def status_control():
    actual = source('qml/Components/StatusBar.qml')
    # The producer has landed: qualify its actual consumer before every escape.
    assert_scan_status(actual)
    return actual


@pytest.mark.parametrize('channel', ['polarity', 'fill', 'producer', 'facts'])
def test_status_observer_rejects_wrong_progress_polarity_fill_producer_and_unused_facts(
    channel, status_control
):
    good = status_control
    for key, (old, new) in zip(
        ['polarity', 'fill', 'producer', 'facts'],
        [
            (
                property_value(item(good, 'statusBar.fit.progress'), 'indeterminate'),
                'bar.fit.scanning',
            ),
            (
                property_value(item(good, 'statusBar.fit.progress'), 'fraction'),
                '1',
            ),
            ('bar.fit !== null && bar.fit.running', 'false'),
            (property_value(item(good, 'statusBar.fit.values'), 'text'), '"wrong"'),
        ],
        strict=True,
    ):
        if key != channel:
            continue
        bad = good.replace(old, new)
        assert bad != good, (
            'Status bar wiring: each wrong effective branch reaches the actual control'
        )
        with pytest.raises(AssertionError):
            assert_scan_status(bad)

        if channel == 'fill':
            fitted = good.replace('bar.fit.scanProcessed', 'bar.fit.scanFitted')
            assert fitted != good, (
                'Status bar wiring: the fitted-only escape reaches the processed numerator'
            )
            with pytest.raises(AssertionError):
                assert_scan_status(fitted)
            processed = good.replace('bar.fit.scanFitted : 0', 'bar.fit.scanProcessed : 0', 1)
            assert processed != good, (
                'Status bar wiring: the processed-count escape reaches the buffered fit fill'
            )
            with pytest.raises(AssertionError):
                assert_scan_status(processed)

        if channel == 'producer':
            for lost_branch, state in (
                ('progress.buffering || ', 'download before Analysis is available'),
                ('bar.fit.waitingForData || ', 'fit waiting for data'),
            ):
                disconnected = good.replace(lost_branch, '', 1)
                assert disconnected != good, (
                    f'Status bar wiring: the mutation must remove the branch for {state}'
                )
                with pytest.raises(AssertionError, match=rf'actual state: {state}(?:\n|\Z)'):
                    assert_scan_status(disconnected)
