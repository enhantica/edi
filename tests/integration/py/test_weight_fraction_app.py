"""Linked-structure wiring and live weight-fraction display behavior."""

import hashlib
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

import edi
import pytest

from tests.fixtures.multiphase import support
from tests.fixtures.native_process import native_executable, native_static_library
from tests.fixtures.native_ui_script.runner import require_runner
from tests.fixtures.table_display import gui_base
from tests.integration.py.test_anisotropic_adps import loop_rows
from tests.integration.py.test_scan_app_contract import (
    block,
    control_type,
    item,
    javascript,
    number_text_context,
    property_value,
)
from tests.integration.py.test_table_display import run_functions

ROOT = Path(__file__).resolve().parents[3]


def source(path):
    return re.sub(r'/\*.*?\*/|//[^\n]*', '', (ROOT / path).read_text(), flags=re.DOTALL)


def fraction_cell(text):
    name = 'linkedStructure.weightFraction.${row.index}'
    assert control_type(text, name) == 'DerivedCell', (
        'Linked structures must display the fraction through the shared derived cell'
    )
    return item(text, name)


def check_cell(cell, derived):
    for binding, role in (('fractionValue', 'value'), ('fractionError', 'uncertainty')):
        assert property_value(cell, binding) == f'known ? row.weightFraction.{role} : 0', (
            'The derived cell reads its own weight-fraction value and uncertainty roles'
        )
    assert (
        property_value(cell, 'fullValue') == 'known ? NumberText.plainFull(fractionValue) : ""'
    ), 'The popup receives the complete fraction independently of the fitted table text'
    assert (
        property_value(cell, 'uid') == '"linked_structure.weight_fraction"'
        and 'row.model.scale.fullName' in property_value(cell, 'derivedName')
        and property_value(cell, 'derivedName').endswith('+ "weight_fraction" : ""')
    ), 'The popup retains the saved linked-structure identity and dictionary UID'
    assert property_value(cell, 'uncertaintyReason') == (
        'known && row.weightFraction.undefined ? NumberText.noDerivedUncertainty : ""'
    ), 'A fraction whose fit gave no uncertainty hands the popup the reason, and no other does'
    assert property_value(cell, 'uncertainty') == (
        'uncertaintyReason !== "" ? "" : known ? '
        'Session.suText("linked_structure.weight_fraction", fractionValue, fractionError) : ""'
    ), 'The popup receives the separately formatted uncertainty, and none beside a reason'
    assert (
        property_value(derived, 'readOnly') == 'true'
        and re.search(r'(?m)^\s*property bool editable:\s*false\s*$', derived)
        and not re.search(r'(?m)^\s*(editable|onCommitted):', cell)
    ), 'The linked fraction grants neither inline editing nor popup writes'
    assert property_value(derived, 'menuValue') == 'fullValue !== "" ? fullValue : shownValue', (
        'The shared popup selects the full value whenever it is available'
    )
    assert 'shownValue !== ""' in property_value(derived, 'clickOpensMenu'), (
        'A known read-only fraction opens the shared popup and an empty fraction does not'
    )
    parameter = property_value(derived, 'parameter')
    assert all(
        f'"{field}": {value}' in parameter
        for field, value in {
            'value': 'cell.fittedValue',
            'error': 'cell.uncertainty',
            'errorReason': 'cell.uncertaintyReason',
            'fittable': 'true',
            'fit': 'false',
        }.items()
    ), 'The ordinary shared popup receives the separate s.u. and a clear Free box'
    free = block(derived, 'Binding {')
    editor = block(block(derived, 'editorComponent: Component {'), 'EaElements.TextField {')
    assert (
        property_value(free, 'target') == 'cell.fitCheckBox'
        and property_value(free, 'property') == '"enabled"'
        and property_value(free, 'value') == 'false'
        and property_value(editor, 'readOnly') == '!cell.editable'
    ), 'The real popup leaves Free disabled and its derived fraction value read-only'


def fraction_binding(cell, derived, overlay):
    bindings = ''.join(
        f'const {name}=({property_value(cell, name)});'
        for name in (
            'known',
            'fractionValue',
            'fractionError',
            'shownValue',
            'fullValue',
            'uncertaintyReason',
            'uncertainty',
        )
    )
    badge = block(derived, 'readonly property ValueBadge valueBadge: ValueBadge {')
    mark = block(derived, 'ValueMark {')
    display_bindings = ''.join(
        f'const {name}=({property_value(derived, name)});'
        for name in ('badgeSpace', 'fullRightPadding', 'markRoom', 'fitted', 'rightPadding')
    )
    return (
        'weightFraction => { const row = {weightFraction};'
        + bindings
        + 'const cell={shownValue,uncertainty,uncertaintyReason,uid,'
        'derivedName:"bank.structure.weight_fraction",derivedUnits:"",computed:true};'
        'cell.valueBadge={shown:('
        + property_value(badge, 'givenKind')
        + ')!==""};const mark={implicitWidth:cell.valueBadge.shown ? 8 : 0};'
        'const display=width=>{'
        + display_bindings
        + 'cell.fitted=fitted;cell.fittedValue=('
        + property_value(derived, 'fittedValue')
        + ');const parameter=('
        + property_value(derived, 'parameter')
        + ');const control={value:('
        + property_value(overlay, 'value')
        + ')};return [('
        + property_value(overlay, 'text')
        + '),('
        + property_value(derived, 'font.pixelSize')
        + '),('
        + property_value(mark, 'visible')
        + '),rightPadding];};'
        + 'return [shownValue,fullValue,uncertainty,('
        + property_value(derived, 'clickOpensMenu')
        + '),('
        + property_value(cell, 'ToolTip.text')
        + '),display(100),display(50),display(40),uncertaintyReason]; }'
    )


def run_fraction_bindings(variants):
    overlay = (ROOT / 'app/qml/Base/Gui/Components/ListViewParameter.qml').read_text()
    functions = ',\n'.join(fraction_binding(cell, derived, overlay) for cell, derived in variants)
    prelude = """
const uid = "linked_structure.weight_fraction";
const format = text => (name, value, error) => {
    if (name !== uid || value !== 0.375 || error !== 0.012)
        throw Error("Wrong fraction operands");
    return text;
};
const Session = {
    valueText: format("0.375"), suText: format("0.012"),
    tooltip: name => name, documentationUrl: name => name,
};
const EaStyle = {Sizes: {fontPixelSize: 14}};
const leftPadding = 5, padding = 5;
const AppSizes = {tableCellMargin: 5};
const cellMetrics = {
    font: {pixelSize: 14},
    advanceWidth: text => 8 * text.length,
    tightBoundingRect: text => ({width: 8 * text.length}),
};
const qsTr = text => text;
const editable = false;
const cases = [{value: 0.375, uncertainty: 0.012}, {extracted: true}, {}, undefined,
    {value: 0.375, uncertainty: 0.012, undefined: true}];
"""
    return javascript(
        number_text_context()
        + prelude
        + f'console.log(JSON.stringify([{functions}].map(run => cases.map(run))));'
    )


def check_fraction_text(observed):
    known, extracted, missing, disabled, unknown = observed
    assert known[:5] == ['0.375', '0.375', '0.012', True, 'linked_structure.weight_fraction'], (
        'A known fraction shows the formatted value and opens its separate read-only details'
    )
    wide, narrow, without_mark = known[5:8]
    assert not known[8], 'A fraction with an uncertainty has no reason for a missing one'
    assert unknown[:4] == ['0.375', '0.375', '', True], (
        'A fraction without an uncertainty keeps its value and popup and shows no word'
    )
    assert unknown[8] == 'No s.u.: the fit gave none that it could be calculated from', (
        'The popup gets the reason for the missing uncertainty'
    )
    assert wide == ['0.375', 14, True, 13], (
        'A weight fraction that fits shows its chosen token and its computed mark'
    )
    assert narrow == ['0.38', 14, True, 13], (
        'A narrow weight fraction shows fewer digits beside its mark at the same font size'
    )
    assert without_mark == ['0.4', 14, False, 5], (
        'When the shortest fraction cannot fit beside its mark, it uses the returned space'
    )
    assert extracted[:4] == ['—', '', '', False], (
        'An extraction fraction shows a dash without a numeric value, uncertainty or popup'
    )
    assert all(word in extracted[4].lower() for word in ('intensit', 'extract')), (
        'The extraction tooltip explains why the table cannot determine a weight fraction'
    )
    unavailable_display = ['', 14, False, 5]
    unavailable = [
        '',
        '',
        '',
        False,
        'linked_structure.weight_fraction',
        unavailable_display,
        unavailable_display,
        unavailable_display,
        '',
    ]
    assert missing == disabled == unavailable, (
        'Other unavailable fractions stay empty and offer no value popup'
    )


def test_linked_structure_table_displays_weight_fraction_without_an_editor(fraction_bridge):
    text = source('app/qml/Pages/Experiment/LinkedStructureGroup.qml')
    assert re.search(r'HeaderLabel\s*\{[^}]*uid:\s*"linked_structure.weight_fraction"', text), (
        'Linked structures must display a weight fraction column'
    )
    cell = fraction_cell(text)
    derived = source('app/qml/Components/DerivedCell.qml')
    check_cell(cell, derived)
    shown = property_value(cell, 'shownValue')
    assert shown in cell, 'The presentation escapes reach the actual fraction binding'
    replacements = (
        'known ? Session.valueText(uid, fractionValue, fractionError) : ""',
        'known ? Session.valueText(uid, fractionValue, fractionError) : "—"',
        (
            'known ? Session.suText(uid, fractionValue, fractionError) : '
            '(row.weightFraction?.extracted ? "—" : "")'
        ),
        '"—"',
    )
    broken = [cell.replace(shown, replacement, 1) for replacement in replacements]
    reason = property_value(cell, 'ToolTip.text')
    assert reason in cell, 'The explanation escape reaches the displayed tooltip binding'
    broken.append(cell.replace(reason, 'Session.tooltip(uid)', 1))
    variants = [(variant, derived) for variant in [cell, *broken]]
    for old, new in (
        ('"value": cell.fittedValue', '"value": "0.375"'),
        ('width - leftPadding - fullRightPadding', '100'),
        ('fullRightPadding, markRoom, cellMetrics', 'fullRightPadding, 0, cellMetrics'),
        ('fullRightPadding - (fitted.marked ? 0 : markRoom)', 'fullRightPadding'),
    ):
        assert old in derived, 'The width escapes reach the bound token and its available room'
        variants.append((cell, derived.replace(old, new, 1)))
    observed, *escaped = run_fraction_bindings(variants)
    check_fraction_text(observed)
    assert len(escaped) == len(variants) - 1, 'Every deliberately broken binding is executed'
    for result in escaped:
        with pytest.raises(AssertionError):
            check_fraction_text(result)
    value = subprocess.check_output(
        [str(fraction_bridge), 'linked_structure.weight_fraction', '1', '0'], text=True
    )
    assert value == '1\t', 'The real dictionary bridge shows exact single-phase unity without s.u.'
    for old, new in (
        ('row.weightFraction.value', '0'),
        ('row.weightFraction.uncertainty', '0'),
        ('NumberText.plainFull(fractionValue)', 'shownValue'),
    ):
        assert old in cell, 'The app escape must reach its real bound role or read-only flag'
        with pytest.raises(AssertionError):
            check_cell(cell.replace(old, new), derived)
    for old, new in (
        ('readOnly: true', 'readOnly: false'),
        ('"fit": false', '"fit": true'),
        ('value: false', 'value: true'),
    ):
        assert old in derived, 'Each escape reaches the shared popup or cell declaration'
        with pytest.raises(AssertionError):
            check_cell(cell, derived.replace(old, new, 1))


def run_fraction_workflow(tmp_path, case):
    runner = Path(
        os.environ.get(
            'EDI_APP_TEST_RUNNER', native_executable(ROOT / 'build/app/app/edi_app_tests')
        )
    )
    require_runner(runner)
    witness = tmp_path / 'tst_weight_fraction_role.qml'
    shutil.copyfile(ROOT / 'tests/fixtures/fraction_display_native' / witness.name, witness)
    observed = subprocess.run(
        [str(runner), '-input', str(witness), '-o', '-,txt', f'WeightFractionRole::{case}'],
        capture_output=True,
        text=True,
        check=False,
        timeout=15,
        env={**os.environ, 'QT_QPA_PLATFORM': 'offscreen', 'QT_QUICK_BACKEND': 'software'},
    )
    if os.environ.get('GITHUB_ACTIONS') == 'true':
        head = os.environ.get('GITHUB_SHA')
        assert head and f'edi_app_tests: built at {head}\n' in observed.stdout, (
            'CI exercises the actual same-head clean Qt runner'
        )
    assert (
        observed.returncode == 0
        and f'PASS   : edi_app::WeightFractionRole::{case}()' in observed.stdout
    ), 'The real Linked structures workflow reaches its independent oracle:\n' + (
        observed.stdout + observed.stderr
    )


def check_live_fraction_role_and_menu(tmp_path):
    project = support.write_project(
        tmp_path / 'project', scales={'alpha': '3.0(1)', 'beta': '5.00(19)'}
    )
    # Equal cell volumes and masses reduce the Hill-Howard fractions to scale ratios.
    alpha = (project / 'structures/alpha.edi').read_text()
    (project / 'structures/beta.edi').write_text(alpha.replace('data_alpha', 'data_beta', 1))
    (project / 'project.edi').write_text('_edi.schema_version 3\n_su_format.rule iucr_19\n')
    run_fraction_workflow(tmp_path, 'test_live_fraction_and_uncertainty')


def test_shared_scale_fraction_in_live_table_derived_result_and_saved_project(tmp_path):
    project = support.write_project(
        tmp_path / 'sharedProject', scales={'alpha': '2.00(25)', 'beta': '2'}
    )
    alpha = (project / 'structures/alpha.edi').read_text(encoding='utf-8')
    (project / 'structures/beta.edi').write_text(
        alpha.replace('data_alpha', 'data_beta', 1), encoding='utf-8'
    )
    bank = project / 'experiments/pattern.edi'
    authored = bank.read_text(encoding='utf-8')
    bank.unlink()
    for name in ('a', 'b'):
        text = authored.replace('data_pattern', f'data_{name}', 1)
        if name == 'b':
            text = text.replace('alpha 2.00(25)\nbeta 2', 'alpha 2\nbeta 6')
        (project / f'experiments/{name}.edi').write_text(text, encoding='utf-8')
    (project / 'project.edi').write_text(
        '_edi.schema_version 3\n_su_format.rule iucr_99\n', encoding='utf-8'
    )
    (project / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type joint\n'
        '_fit_result.result_kind deterministic\n_fit_result.success true\n'
        '_fit_result.n_free_parameters 1\n_fit_result.covariance_available true\n'
        'loop_\n_parametric_fit_shared.parameter_unique_name\na.linked_structure.alpha.scale\n',
        encoding='utf-8',
    )
    model = edi.Project.load(project)
    a, b = [support.links(model.experiments[name]) for name in ('a', 'b')]
    assert [row.scale.free for row in (a['alpha'], a['beta'], b['alpha'], b['beta'])] == [
        True,
        False,
        True,
        False,
    ], 'ADR-0116: the shared scale has one Free flag in both banks; the other stays fixed'
    run_fraction_workflow(tmp_path, 'test_shared_scale_fraction_before_save_and_after_reopen')

    saved = tmp_path / 'sharedSaved'
    for bank_name, expected, uncertainty, tokens in (
        ('a', (1 / 2, 1 / 2), 1 / 32, ('0.500(32)', '0.500(32)')),
        ('b', (1 / 4, 3 / 4), 3 / 128, ('0.250(24)', '0.750(24)')),
    ):
        for source in (model, edi.Project.load(saved)):
            links = support.links(source.experiments[bank_name])
            for phase, value in zip(('alpha', 'beta'), expected, strict=True):
                fraction = links[phase].weight_fraction
                assert fraction is not None, 'The derived result includes each enabled phase'
                assert fraction.value == pytest.approx(value), 'Each bank uses its own denominator'
                assert fraction.uncertainty == pytest.approx(uncertainty), (
                    'The original and reopened derived results propagate the shared variance'
                )
        rows = loop_rows(
            (saved / f'experiments/{bank_name}.edi').read_text(encoding='utf-8'),
            '_linked_structure',
        )
        assert {
            row['_linked_structure.structure_id']: row['_linked_structure.weight_fraction']
            for row in rows
        } == dict(zip(('alpha', 'beta'), tokens, strict=True)), (
            'The IUCr rule: each linked phase saves the independently rounded two-digit s.u.'
        )


def test_weight_fraction_role_and_menu_preserve_live_uncertainty_and_single_phase_unity(
    tmp_path,
    fraction_bridge,
):
    value = subprocess.check_output(
        [str(fraction_bridge), 'linked_structure.weight_fraction', '0.375', '0.012'], text=True
    )
    assert value == '0.375\t0.012', (
        'The real bridge rounds a nontrivial fraction by IUCr and retains the separate uncertainty'
    )
    cmake = source('cmake/EdiGuiBase.cmake')
    components = cmake[cmake.index('edi_gui_base_module(edi_gui_components') :]
    assert re.search(r'\bListViewParameter\b', components.split('REPLACED')[0]), (
        'The weight-fraction menu ships from the pinned upstream ListViewParameter'
    )
    assert 'ListViewParameter' in components.split('REPLACED')[1].split(')')[0], (
        'The declared parameter overlay supplies the qualified-name link menu'
    )
    overlay = (ROOT / 'app/qml/Base/Gui/Components/ListViewParameter.qml').read_text()
    assert all(
        'parameter.' + role in property_value(overlay, role) for role in ('value', 'error')
    ), 'The shipped parameter overlay consumes the live value and separate uncertainty'
    assert 'control.openContextMenu(menuArea)' in overlay and 'control.fullName' in overlay, (
        'The actual parameter menu retains its context action and datablock-qualified name'
    )
    reference = ROOT / 'tests/fixtures/table_display/ListViewParameter.qml'
    assert hashlib.sha256(reference.read_bytes()).hexdigest() == gui_base.PARAMETER_SHA256, (
        'The menu reference is the byte-exact upstream parameter cell at the pinned revision'
    )
    control = reference.read_text()
    assert 'control.openContextMenu(menuArea)' in control, (
        'The read-only parameter must retain its ordinary value context menu'
    )
    assert re.search(
        r'visible:\s*\(control.fittable\s*\|\|\s*control.readOnly\)\s*&&\s*control.error', control
    ), 'A read-only derived value must show its uncertainty in the context menu'
    assert re.search(r'text:\s*control.error\b', control), (
        'The parameter menu must display the separate uncertainty role'
    )
    assert re.search(r'visible:\s*control.fittable\s*&&\s*!control.readOnly', control), (
        'A read-only value must hide the menu free checkbox'
    )

    check_live_fraction_role_and_menu(tmp_path)


@pytest.fixture(scope='module')
def fraction_bridge(tmp_path_factory):
    tmp_path = tmp_path_factory.mktemp('fraction-bridge')
    build = Path(sys.modules['edi._edi'].__file__).resolve().parents[2]
    cache = (build / 'CMakeCache.txt').read_text()
    sdk_match = re.search(r'^crysta_DIR:(?:PATH|UNINITIALIZED)=(.+)$', cache, re.MULTILINE)
    assert sdk_match, 'The actual consumer cache declares its SDK package directory'
    sdk = sdk_match[1]
    compiler = re.search(r'^CMAKE_CXX_COMPILER:[^=]*=(.+)$', cache, re.MULTILINE)
    assert compiler, 'The actual consumer cache names the compiler used by the native bridge'
    core = native_static_library(build / 'core/libedi_core.a')
    assert core.is_file(), 'The display bridge must link the actual prepared native Edi core'
    output = tmp_path / 'build'
    commands = [
        [
            'cmake',
            '-S',
            str(ROOT / 'tests/fixtures/fraction_display_native'),
            '-B',
            str(output),
            '-G',
            'Ninja',
            '-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_CXX_COMPILER=' + compiler[1],
            '-Dcrysta_DIR=' + sdk,
            '-DEDI_INCLUDE=' + str(ROOT / 'core/include'),
            '-DEDI_CORE=' + str(core),
        ],
        ['cmake', '--build', str(output), '--config', 'Release', '--parallel', '2'],
    ]
    deadline = time.monotonic() + 20
    for command in commands:
        remaining = deadline - time.monotonic()
        assert remaining > 0, 'The native display bridge retains its original total build budget'
        result = subprocess.run(
            command, capture_output=True, text=True, check=False, timeout=remaining
        )
        assert result.returncode == 0, (
            'The fraction witness links the actual consumer core and its declared SDK: '
            + result.stdout
            + result.stderr
        )
    native = native_executable(output / 'fraction')
    assert native.is_file(), 'The display bridge requires its real compiled native executable'
    return native


def test_single_fraction_cell_renders_unity_and_preserves_multiphase_formatting(fraction_bridge):
    actual = run_functions(
        ROOT / 'app/qml/Globals/NumberText.qml',
        [],
        [
            {'name': 'fraction', 'args': args}
            for args in ([1.0, 0], [0.375, 0.012], [None, 0], [0.375, 0.012, True])
        ],
        consumer='fraction',
        bridge=str(fraction_bridge),
    )
    unknown = actual.pop()
    assert unknown['reason'].startswith('No s.u.') and not unknown['error'], (
        'A fraction the fit gave no s.u. for carries the reason and no word or number'
    )
    assert unknown['value'], 'A fraction without an s.u. keeps its value'
    assert actual == [
        {'value': '1', 'error': '', 'reason': ''},
        {'value': '0.375', 'error': '0.012', 'reason': ''},
        {'value': '', 'error': '', 'reason': ''},
    ], (
        'The real cell uses dictionary unity, IUCr value and separate s.u.; '
        'absent values stay empty'
    )
