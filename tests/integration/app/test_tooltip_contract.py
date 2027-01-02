"""ADR-0076 point 6 through the public inputs of retained production owners."""

import hashlib
import io
import json
import re
from types import SimpleNamespace

import pytest

from tests.fixtures.shared_ui.generate_tooltip_matrix import render
from tests.integration.app import native_actor, native_actor_integrity
from tests.integration.app.native_actor import NativeActor
from tests.integration.app.test_shared_controls import ROOT

MATRIX_FILE = ROOT / 'tests/fixtures/shared_ui/TooltipContractCases.js'
MATRIX = json.loads(MATRIX_FILE.read_text().split('var cases = ', 1)[1].strip().removesuffix(';'))
CASES = [(group, row['tag']) for group in sorted(MATRIX) for row in MATRIX[group]]
streamed_actor = native_actor.streamed_actor

NATIVE_FILE = 'tst_tooltip_contract.qml'
NATIVE_SELECTORS = {
    f'test_retained_owner_contract[{case}-{tag}]': f'TooltipContract::test_{case}:{tag}'
    for case, tag in CASES
}


@pytest.mark.parametrize(('case', 'tag'), CASES, ids=[case + '-' + tag for case, tag in CASES])
def test_retained_owner_contract(case, tag, streamed_actor):
    streamed_actor.run(f'TooltipContract::test_{case}:{tag}')


def test_input_matrix_is_generated_once_and_has_unambiguous_native_selections():
    assert MATRIX_FILE.read_text() == render(), (
        'ADR-0076: Python and QML selection share the same generated independent input matrix'
    )
    assert len(CASES) == len(set(CASES)), (
        'ADR-0076: every ownership matrix input selects one unambiguous native data row'
    )
    actor = (ROOT / 'tests/unit/app/tst_tooltip_contract.qml').read_text()
    names = set(re.findall(r'function test_(\w+)\(', actor))
    assert {name for name in names if not name.endswith('_data')} == set(MATRIX), (
        'ADR-0076 every native ownership case has a banked Python selection'
    )
    assert {name.removesuffix('_data') for name in names if name.endswith('_data')} == set(
        MATRIX
    ), 'ADR-0076 every native ownership data function uses the same declared input matrix'
    for group in MATRIX:
        assert re.search(
            r'function test_'
            + group
            + r'_data\(\)\s*\{\s*return Matrix.cases.'
            + group
            + r';\s*\}',
            actor,
        ), 'ADR-0076: data functions select inputs without performing case setup or assertions'
    observed = {
        path.name
        for path in (ROOT / 'tests/unit/app').glob('tst_*.qml')
        if re.search(r'\bTurn\.begin\s*\(', path.read_text())
    }
    assert observed == set(ACTOR_STARTUP), (
        'ADR-0076 F2: every streamed actor, including feedback, keeps lifecycle integrity coverage'
    )
    for name in ACTOR_STARTUP:
        if name not in TOOLTIP_ACTORS:
            for escape in ESCAPES:
                assert_actor_escape_refused(name, escape)


def test_native_result_controls_reject_foreign_failed_skipped_or_absent_rows(tmp_path):
    selected = 'TooltipContract::test_composition:button-All-true'
    marker = '::TooltipContract::test_composition(button-All-true)'

    def actor_for(output):
        actor = NativeActor.__new__(NativeActor)
        actor.selections = [selected]
        actor.index = actor.first = actor.failures = 0
        actor.lost = False
        actor.permit = tmp_path / 'permit'
        actor._until = lambda *_: output
        return actor

    actor_for('PASS   : edi_app' + marker).run(selected)
    for output in [
        'FAIL!  : edi_app' + marker,
        'SKIP   : edi_app' + marker,
        'PASS   : edi_app::TooltipContract::test_other()',
        '',
    ]:
        with pytest.raises(AssertionError, match='ADR-0076'):
            actor_for(output).run(selected)
    with pytest.raises(AssertionError, match='ADR-0076'):
        actor_for('PASS   : edi_app' + marker).run(selected + '-foreign')


def test_native_lifecycle_controls_reject_wrong_ack_totals_and_crashes(tmp_path):
    actor = NativeActor.__new__(NativeActor)
    actor.timeout = 20
    actor.limits = {}
    actor.reader = io.StringIO('QDEBUG : NATIVE_OWNER_READY foreign\n')
    actor.process = SimpleNamespace(poll=lambda: None)
    with pytest.raises(AssertionError, match='ADR-0076'):
        NativeActor._until(actor, 'NATIVE_OWNER_READY ', 'requested')
    actor.reader = io.StringIO('')
    actor.process = SimpleNamespace(poll=lambda: 0)
    with pytest.raises(AssertionError, match='ADR-0076'):
        NativeActor._until(actor, 'NATIVE_OWNER_DONE ', 'requested')

    def closed_actor(totals, code, failures=0):
        native = NativeActor.__new__(NativeActor)
        native.selections = ['requested']
        native.index = 1
        native.first = 0
        native.lost = False
        native.failures = failures
        native.reader = io.StringIO('')
        native.console = io.StringIO('')
        native.process = SimpleNamespace(wait=lambda **_: None, poll=lambda: code, returncode=code)
        native.log_path = tmp_path / 'native.log'
        native.log_path.write_text(totals)
        return native

    closed_actor('Totals: 3 passed, 0 failed, 0 skipped', 0).close()
    closed_actor('Totals: 2 passed, 1 failed, 0 skipped', 1, failures=1).close()
    for totals, code in [
        ('', 0),
        ('Totals: 2 passed, 0 failed, 0 skipped', 0),
        ('Totals: 3 passed, 1 failed, 0 skipped', 0),
        ('Totals: 3 passed, 0 failed, 1 skipped', 0),
        ('Totals: 3 passed, 0 failed, 0 skipped', -11),
        ('Totals: 3 passed, 0 failed, 0 skipped', 1),
    ]:
        with pytest.raises(AssertionError, match='ADR-0076'):
            closed_actor(totals, code).close()


# Regression pins of reviewed fixture-only startup and eager declarations. These
# admit factory/window/input preparation and fixture-readiness guards, never cases.
# Any new startup statement or component initializer must be reviewed explicitly.
TOOLTIP_ACTORS = (
    'tst_rendered_captions.qml',
    'tst_tooltip_contract.qml',
    'tst_shared_tooltips.qml',
    'tst_selector_callers.qml',
    'tst_feedback_completion.qml',
    'tst_tooltip_delay.qml',
)
SHARED_STARTUP = {
    'tst_rendered_captions.qml',
    'tst_selector_callers.qml',
    'tst_feedback_completion.qml',
    'tst_tooltip_delay.qml',
    'tst_likes_feedback.qml',
    'tst_magnetic_isotropy.qml',
    'tst_magnetic_k_set.qml',
    'tst_magnetic_operator_workflow.qml',
    'tst_magnetic_structure_type.qml',
    'tst_post_release_stability.qml',
    'tst_stability_feedback.qml',
    'tst_tutorial_navigation.qml',
    'tst_untitled_work.qml',
}
ACTOR_STARTUP = {
    'tst_rendered_captions.qml': (
        'default',
        'gateTurnSelector',
        '6103a70b500e0a53a2430759dfde49d8e0c86f2ec07edc37638ed63afcd20518',
    ),
    'tst_tooltip_contract.qml': (
        'default',
        'gateTurnSelector',
        'e0ae07d5392e17b47137843d133b9f6eee35a1473d7ce4c7f1b5030c6e375e0c',
    ),
    'tst_shared_tooltips.qml': (
        'default',
        'gateTurnSelector',
        '8a8d9083d17e4abae82f34fd5c6feacad9341adb86383feee9e81d8fe86095aa',
    ),
    'tst_selector_callers.qml': (
        'default',
        'gateTurnSelector',
        '1ab15a33de597487e7d9a17de753066c470935795b884b3852b4f1a3c3a811e7',
    ),
    'tst_feedback_completion.qml': (
        'direct',
        'gateTurnSelector',
        'd44a90f06df033e0c34b71aab0e9afe44a03e7cda847a027450e81eefad9bea6',
    ),
    'tst_tooltip_delay.qml': (
        'default',
        'gateTurnSelector',
        'e02466cec71caa3864d6d15b5191d69eab5da6b0615c8c3ba4d670362e52449c',
    ),
    'tst_likes_feedback.qml': (
        'direct',
        'gateTurnSelector',
        'cdef5c6caf7474321d5a14887180e4d6dbb15b01e9265a4d9140dac4b5710e3e',
    ),
    'tst_magnetic_isotropy.qml': (
        'direct',
        'selector',
        '9566623258498babfaba460edc1edb8ffca1df1b78cea6a6c52b0d431a9f24f4',
    ),
    'tst_magnetic_k_set.qml': (
        'direct',
        'selector',
        'bcd2207c6d6d83fc36e90d72bb3b076e481e3df20ca8e6b3fbca33f170e10ba8',
    ),
    'tst_magnetic_mode_support.qml': (
        'direct',
        'selector',
        '8933d65eb558f1ff5dd0dec623ffebc8a4a7435e2ca905b3b23782a3d4d83a04',
    ),
    'tst_magnetic_operator_workflow.qml': (
        'direct',
        'selector',
        'c53269531bacbf7b273375b4387de91bb266936d46df31a12c07928d056ee0c7',
    ),
    'tst_magnetic_parent_output.qml': (
        'direct',
        'selector',
        'f2a654a7e8e62e71eb05563c925382275381fd79ae4b4b85161fe3b303ffa330',
    ),
    'tst_magnetic_structure_type.qml': (
        'direct',
        'selector',
        '52b8ea8a17fb17ddde4e123d10302b5882cf978aa75f1a86f0fb78ad8f2ae16b',
    ),
    'tst_parametric_sharing.qml': (
        'default',
        'gateTurnSelector',
        # The `oldFade` property, which the actor puts back after each row, is new here.
        'ac5d9547abdc93f74f96b49fae7d97bc49f9cc92f266170bacc2186d5092aa1a',
    ),
    'tst_post_release_stability.qml': (
        'direct',
        'gateTurnSelector',
        'f7e1a48cb174ef4eb59a1d1e68a89b73062563c8dc2badee0a4d06936a0db4f7',
    ),
    'tst_shown_press_hits.qml': (
        'default',
        'permit',
        '20237894960933ad05baea65384f6ede3aa7b5018b90e43c558b8f35f1676d4e',
    ),
    'tst_stability_feedback.qml': (
        'direct',
        'gateTurnSelector',
        '4941b15a6a5098bad58172a53fdf4f5d37ede8a2ab8a8c87d3d508fb4ae70fd3',
    ),
    'tst_tutorial_navigation.qml': (
        'default',
        'gateTurnSelector',
        # New here: a binding, off until a picture leaves an item out, which puts the item back.
        '5b1ac3f7acc106c7ff16cb45bc87ecfc347697faccfe29f7764aba48d8b502b3',
    ),
    'tst_untitled_work.qml': (
        'direct',
        'selected',
        '1a2db60dc4e3aa2083a27dc5d205809260c1b614c0f8e9d3c5ff291403e81a06',
    ),
}
ESCAPES = (
    'late-begin',
    'foreign-begin',
    'early-end',
    'startup-case',
    'startup-assertion',
    'eager-case',
    'eager-assertion',
    'indirect-startup',
)


@pytest.mark.parametrize('name', TOOLTIP_ACTORS)
@pytest.mark.parametrize('escape', ESCAPES)
def test_streamed_actor_integrity_rejects_startup_and_request_escapes(name, escape):
    assert_actor_escape_refused(name, escape)


def assert_actor_escape_refused(name, escape):
    source = (ROOT / 'tests/unit/app' / name).read_text()
    reporter, permit, pin = ACTOR_STARTUP[name]
    shared_startup = name in SHARED_STARTUP
    assert not native_actor_integrity.problems(
        source, reporter, pin, shared_startup=shared_startup, permit=permit
    ), f'ADR-0076 F2: each escape starts from an admitted actual actor: {name}'
    baseline = source
    if escape == 'late-begin':
        source = source.replace(
            f'{permit} = Turn.begin',
            f'verify(true, "Behavior before permit"); {permit} = Turn.begin',
            1,
        )
    elif escape == 'foreign-begin':
        source = source.replace('Turn.begin(test, Probe', 'Turn.begin(test, OtherProbe', 1)
    elif escape == 'early-end':
        source = source.replace(
            'function cleanup() {', f'function cleanup() {{ Turn.end({permit});', 1
        )
    elif escape in {'startup-case', 'startup-assertion', 'indirect-startup'}:
        body = {
            'startup-case': 'test_unrequested();',
            'startup-assertion': 'compare(2+2, 4, "Unrequested correctness");',
            'indirect-startup': 'runUnrequested();',
        }[escape]
        if 'function initTestCase() {' in source:
            source = source.replace(
                'function initTestCase() {', 'function initTestCase() {' + body, 1
            )
        else:
            source = source.replace(
                'function init() {', 'function initTestCase() {' + body + '} function init() {', 1
            )
        if escape == 'indirect-startup':
            source = source.replace(
                'function init() {',
                'function runUnrequested() { test_unrequested(); } function init() {',
                1,
            )
    elif escape == 'eager-assertion':
        source = source.replace(
            'TestCase {',
            'TestCase { Component.onCompleted: compare(2+2, 4, "Unrequested correctness");',
            1,
        )
    else:
        source = source.replace(
            'TestCase {', 'TestCase { Component.onCompleted: test_unrequested();', 1
        )
    assert source != baseline, f'ADR-0076 F2: {escape} must alter {name}'
    assert set(
        native_actor_integrity.problems(
            source, reporter, pin, shared_startup=shared_startup, permit=permit
        )
    ) == escape_diagnostics(escape, shared_startup), (
        f'ADR-0076 F2: {name} refuses {escape} for its own admission violation'
    )


def escape_diagnostics(escape, shared_startup):
    if escape in {'late-begin', 'foreign-begin'}:
        expected = {'every behavior row must wait for its own request before setup'}
    elif escape == 'early-end':
        expected = {'every behavior row must finish its own work before completion'}
    else:
        expected = {'startup or eager declarations exceed reviewed fixture-only work'}
        if escape == 'eager-case':
            expected.add('eager declarations cannot invoke behavior methods')
        if 'startup' in escape and not shared_startup:
            expected.add('unapproved shared lifecycle startup')
    return expected


# The portable permit and log reader keep the same protocol when a late row
# needs a fresh host for the remaining rows or has a measured time limit of its own.
NATIVE_PROTOCOL_REGRESSION = {
    'tests/unit/app/NativeTurn.js': (
        '59cb4cdb2caafb7e155924a34df819c843abccaddba02e0f0243f8fd43b425ce'
    ),
    'tests/integration/app/native_actor.py': (
        'b80738413e38d736c6072d36088dd32260d1b3a06fe39a0d5ec9206a85a3f7d3'
    ),
}


def test_measured_startup_keeps_the_reviewed_request_and_result_protocol():
    for relative, expected in NATIVE_PROTOCOL_REGRESSION.items():
        assert hashlib.sha256((ROOT / relative).read_bytes()).hexdigest() == expected, (
            'ADR-0076 F2: measured startup cannot alter the reviewed per-row barrier, reporter '
            'or request/result accounting without an explicit integrity adaptation: ' + relative
        )
