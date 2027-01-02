"""Exercise the app's real QML arithmetic against the owner's declared display rules."""

import json
import shutil
import subprocess
from pathlib import Path

import pytest
import yaml

from tests.fixtures.node_runtime import NODE_SECONDS
from tests.integration.py.test_scan_app_contract import (
    javascript,
    object_id,
    property_value,
    qml_functions,
    status_item_results,
)

ROOT = Path(__file__).resolve().parents[3]
RUNNER = ROOT / 'tests/fixtures/table_display/run_functions.cjs'


def run_functions(source, names, calls, *, fit=None, consumer=None, bridge=None):
    if consumer is None:
        functions = qml_functions(source.read_text())
        missing = sorted((set(names) | {call['name'] for call in calls}) - functions.keys())
        assert not missing, f'{source.name} is missing QML functions: {", ".join(missing)}'
        program = 'const Session={project:null};' + '\n'.join(functions.values())
        program += 'const NumberText={' + ','.join(functions) + '};'
        program += 'const calls=' + json.dumps(calls) + ';'
        program += (
            'console.log(JSON.stringify(calls.map(call=>NumberText[call.name](...call.args))));'
        )
        return javascript(program)
    node = shutil.which('node')
    assert node, 'Scientific display gates require the declared Node runtime'
    request = {
        'source': str(source),
        'functions': names,
        'calls': calls,
        'fit': fit,
        'consumer': consumer,
        'bridge': bridge,
    }
    result = subprocess.run(
        [node, str(RUNNER)],
        input=json.dumps(request),
        capture_output=True,
        text=True,
        check=False,
        timeout=NODE_SECONDS,
    )
    assert result.returncode == 0, (
        'Scientific display executes the real QML function body: ' + result.stderr
    )
    return json.loads(result.stdout)


def test_shorter_notation_preserves_signed_display_digits():
    cases = [
        (999.9, '999.9'),
        (1000, '1000'),
        (0.001, '0.001'),
        (0.000999, '0.000999'),
        (0, '0'),
        (-1000, '-1000'),
        (0.0001, '0.0001'),
        (0.0000999, '9.99\u00d710⁻⁵'),
        (-0.0001, '-0.0001'),
        (-0.00001, '-1\u00d710⁻⁵'),
        (22900000, '22900000'),
        (229000000, '2.29\u00d710⁸'),
    ]
    actual = run_functions(
        ROOT / 'app/qml/Globals/NumberText.qml',
        ['parameter', 'exponent'],
        [{'name': 'parameter', 'args': [value, 0, 64]} for value, _ in cases],
    )
    assert actual == [text for _, text in cases], (
        'Nonzero magnitudes below 0.0001 use a power of ten and the boundary stays decimal'
    )


def test_sequential_count_colours_follow_zero_and_nonzero_state():
    states = [(False, ok, failed) for ok, failed in ((0, 0), (7, 0), (0, 3), (7, 3))]
    for state, actual in observe_sequential_count_states(states):
        assert_sequential_count_state(*state, actual)


@pytest.mark.parametrize(
    'project',
    [
        'pd-neut-tof_diamond-dream_basic',
        'pd-neut-cwl_lab6-echidna_fcj-asymmetry',
        'pd-neut-tof_fe_pseudo-voigt',
        'pd-xray-cwl_lif_single',
        'pd-neut-cwl_y2o3_beta-adp',
    ],
)
@pytest.mark.live_examples('The app release catalogue must exclude verification projects.')
def test_fullprof_comparison_projects_retain_verification_purpose(project):
    # The declared FullProf comparison corpus is an input independent of the app filter.
    rows = yaml.safe_load((ROOT / 'docs/user/cli/projects.yml').read_text())['projects']
    row = next(row for row in rows if row['id'] == project)
    assert row.get('verification') is True, (
        'ADR-0054 keeps FullProf verification in the registry after retiring project purpose'
    )
    metadata = json.loads((ROOT / 'app/examples/metadata.json').read_text())
    assert project not in metadata['examples'], (
        'Verification fixtures retain their stored purpose and stay outside the app catalogue'
    )


@pytest.mark.parametrize('summary', [False, True], ids=['running', 'completed-summary'])
@pytest.mark.parametrize(('ok', 'failed'), [(0, 0), (7, 0), (0, 3), (7, 3)])
def test_displayed_sequential_counts_consume_state_colours(summary, ok, failed):
    for state, actual in observe_sequential_count_states([(summary, ok, failed)]):
        assert_sequential_count_state(*state, actual)


def observe_sequential_count_states(states):
    fits = [
        {
            'outOfDate': False,
            'scanOk': ok,
            'scanFailed': failed,
            'scanning': not summary,
            'running': not summary,
            'scanSummary': summary,
            'scanFiles': '10 files',
            'elapsed': '1s',
            'eta': '2s',
            'goodnessOfFit': '1.4',
            'iterations': '8',
            'outcome': 'success',
            'recordNote': '',
        }
        for summary, ok, failed in states
    ]
    text = (ROOT / 'app/qml/Components/StatusBar.qml').read_text()
    return zip(states, status_item_results(text, fits), strict=True)


def assert_sequential_count_state(summary, ok, failed, actual):
    # Before: coloured HTML count fragments. After the owner's status items:
    # the shared icon and numeric value carry the state colour; the key stays neutral.
    rows = {row['key']: row for row in actual}
    for key, count, colour, icon in (
        ('OK', ok, '#009900', 'ed:files-whose-fit-converged'),
        ('Failed', failed, '#cc0000', 'ed:close'),
    ):
        assert rows[key]['value'] == str(count) and rows[key]['icon'] == icon, (
            'The actual sequential consumer retains each supplied count and its own semantic icon'
        )
        expected = {colour} if count else {'#111111', '#666666'}
        assert rows[key]['value_color'] in expected and rows[key]['icon_color'] in expected, (
            'Running scans and completed summaries display state-coloured counts '
            'through their real consumer bindings; zero remains neutral'
        )
        assert rows[key]['key_shown'], (
            'The actual status item shows its semantic key '
            'when the caller provides room for every key'
        )
    keys = [row['key'] for row in actual]
    assert next(key for key in keys if key) == 'χ²' and (
        keys.index('OK') < keys.index('Failed') < keys.index('Time')
    ), (
        'The first sequential fit metric is reduced chi-square, with OK, Failed and Time '
        'in their existing order'
    )
    assert rows['Time']['value'] == '1s' and rows['χ²']['value'] == '1.4', (
        'The actual shared status cells display the supplied time and goodness of fit'
    )
    assert ('Files' in rows) is summary and ('ETA' in rows) is (not summary), (
        'The actual status items distinguish running progress from a completed scan summary'
    )
    if summary:
        assert rows['Files']['value'] == '10 files', (
            'The completed summary keeps the supplied file inventory'
        )
    else:
        assert rows['ETA']['value'] == '2s', (
            'A running scan keeps the supplied remaining-time estimate'
        )


@pytest.mark.parametrize('escape', ['unused-formatter', 'coloured-zero'])
def test_scan_consumer_gate_rejects_disconnected_or_coloured_zero_display(
    tmp_path, monkeypatch, escape
):
    source = (ROOT / 'app/qml/Components/StatusBar.qml').read_text()
    ok_item = object_id(source, 'okItem')
    colour = property_value(ok_item, 'valueColor')
    if escape == 'unused-formatter':
        changed_item = ok_item.replace(
            'valueColor: ' + colour, 'valueColor: EaStyle.Colors.themeForeground'
        )
        ok, failed = 7, 3
    else:
        changed_item = ok_item.replace('valueColor: ' + colour, 'valueColor: EaStyle.Colors.green')
        ok, failed = 0, 0
    mutated = source.replace(ok_item, changed_item)
    assert mutated != source, 'The consumer escape exercise reaches the actual scan text binding'
    target = tmp_path / 'app/qml/Components/StatusBar.qml'
    target.parent.mkdir(parents=True)
    target.write_text(mutated)
    singleton = tmp_path / 'app/qml/Globals/FitOutcomes.qml'
    singleton.parent.mkdir(parents=True)
    singleton.write_text((ROOT / 'app/qml/Globals/FitOutcomes.qml').read_text())
    monkeypatch.setitem(observe_sequential_count_states.__globals__, 'ROOT', tmp_path)
    for state, actual in observe_sequential_count_states([
        (False, ok, failed),
        (True, ok, failed),
    ]):
        with pytest.raises(AssertionError, match='display state-coloured counts'):
            assert_sequential_count_state(*state, actual)
