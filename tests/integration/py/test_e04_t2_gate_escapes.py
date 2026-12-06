"""Review F4/F5 escape controls exercise the same predicates as the live gates."""

from copy import deepcopy

import pytest
import test_e04_t1_app_contract as app_contract
import yaml
from test_e04_t1_app_contract import assert_image_families, assert_numbered_states

from tests.fixtures.e09_t75_workflow import load_workflow
from tests.integration.py.ci_runner_contract import RUNNERS, self_hosted_runners


def matrix_job():
    return {
        'runs-on': '${{ matrix.runner }}',
        'strategy': {
            'matrix': {
                'include': [
                    {'platform': platform, 'runner': labels.copy()}
                    for platform, labels in RUNNERS.items()
                ]
            }
        },
    }


def test_resolved_runner_positive_controls():
    for labels in RUNNERS.values():
        assert self_hosted_runners({'runs-on': labels}) == [labels], (
            'F5: legacy literal self-hosted jobs retain their runner meaning'
        )
    assert self_hosted_runners(matrix_job()) == list(RUNNERS.values()), (
        'F5: a valid matrix resolves both actual runner values'
    )


@pytest.mark.parametrize(
    'binding',
    [
        '${{ matrix.os }}',
        '${{ matrix.platform }}',
        '${{ matrix.missing }}',
        'ubuntu-latest',
        ['self-hosted', 'Linux', 'X64'],
    ],
)
def test_wrong_runner_binding_is_rejected(binding):
    job = matrix_job()
    job['runs-on'] = binding
    job['strategy']['matrix']['include'][0]['os'] = 'ubuntu-latest'
    job['strategy']['matrix']['include'][1]['os'] = 'macos-latest'
    with pytest.raises(AssertionError, match='E01:'):
        self_hosted_runners(job)


@pytest.mark.parametrize(
    'runner',
    [
        'ubuntu-latest',
        ['Linux', 'X64'],
        ['self-hosted', 'Linux', 'ARM64'],
        ['self-hosted', 'macOS', 'ARM64'],
        None,
    ],
)
def test_wrong_runner_row_is_rejected(runner):
    job = matrix_job()
    job['strategy']['matrix']['include'][0]['runner'] = runner
    with pytest.raises(AssertionError, match='E01:'):
        self_hosted_runners(job)


@pytest.mark.parametrize('damage', ['duplicate', 'missing', 'extra', 'replacement'])
def test_numbered_state_inventory_rejects_damage(damage):
    names = [f'{number:02d}-state.png' for number in range(1, 29)]
    assert_numbered_states(names)
    if damage == 'duplicate':
        names.append('01-other.png')
    elif damage == 'missing':
        names.pop()
    elif damage == 'extra':
        names.append('29-extra.png')
    else:
        names[-1] = '01-other.png'
    with pytest.raises(AssertionError, match='exactly one expected image'):
        assert_numbered_states(names)


@pytest.mark.parametrize(
    'damage',
    [
        'example-missing',
        'example-extra',
        'capture-missing',
        'capture-unmapped',
        'unrelated',
        'duplicate-state',
    ],
)
def test_image_family_inventory_rejects_damage(damage):
    names = [f'{number:02d}-state.png' for number in range(1, 29)]
    examples = {'ex-example.png'}
    captures = [{'image': 't2-01-state.png'}, {'image': '01-state.png'}]
    names += sorted(examples) + ['t2-01-state.png']
    assert_image_families(names, examples, deepcopy(captures))
    if damage == 'example-missing':
        names.remove('ex-example.png')
    elif damage == 'capture-missing':
        names.remove('t2-01-state.png')
    else:
        names.append(
            {
                'example-extra': 'ex-unknown.png',
                'capture-unmapped': 't2-02-unmapped.png',
                'unrelated': 'unknown.png',
                'duplicate-state': '01-other.png',
            }[damage]
        )
    # Inventory damage names missing/extra files; numbered damage names the state family.
    reason = (
        'exactly one expected image' if damage == 'duplicate-state' else 'Example image inventory'
    )
    with pytest.raises(AssertionError, match=reason):
        assert_image_families(names, examples, captures)


def windows_job_escapes(workflow):
    for escape in (
        'missing',
        'duplicate',
        'runner',
        'missing-build',
        'duplicate-build',
        'command',
        'disabled-job',
        'disabled-step',
        'unguarded-step',
        'test-tier',
    ):
        changed = deepcopy(workflow)
        windows = changed['jobs']['build-windows']
        build = next(
            step
            for step in windows['steps']
            if step.get('name') == app_contract.WINDOWS_BUILD_TITLE
        )
        if escape == 'missing':
            del changed['jobs']['build-windows']
        elif escape == 'duplicate':
            changed['jobs']['extra-windows'] = deepcopy(windows)
        elif escape == 'runner':
            windows['runs-on'] = 'ubuntu-24.04'
        elif escape == 'missing-build':
            windows['steps'].remove(build)
        elif escape == 'duplicate-build':
            windows['steps'].append(deepcopy(build))
        elif escape == 'command':
            build['run'] = 'true'
        elif escape == 'disabled-job':
            windows['if'] = False
        elif escape == 'disabled-step':
            build['if'] = False
        elif escape == 'unguarded-step':
            build.pop('if')
        else:
            windows['steps'].append({'name': app_contract.APP_TIER_STEPS[0][0], 'run': 'true'})
        yield changed


@pytest.mark.parametrize(
    'damage', ['duplicate-platform', 'missing-platform', 'wrong-binding', 'wrong-row']
)
def test_live_app_gate_rejects_matrix_damage(tmp_path, monkeypatch, damage):
    """Reject each matrix mutation after a positive full-route witness."""
    workflow = load_workflow(app_contract.ROOT / '.github/workflows/ci.yml')
    app_contract.test_local_and_ci_gates_reach_app_tests()
    job = workflow['jobs']['build-linux']
    if damage == 'duplicate-platform':
        workflow['jobs']['app-copy'] = deepcopy(job)
    elif damage == 'missing-platform':
        del workflow['jobs']['build-macos']
    elif damage == 'wrong-binding':
        job['runs-on'] = '${{ matrix.platform }}'
    else:
        job['runs-on'] = RUNNERS['macOS']
    workflow_path = tmp_path / '.github/workflows/ci.yml'
    workflow_path.parent.mkdir(parents=True)
    dumper = getattr(yaml, 'CSafeDumper', yaml.SafeDumper)
    workflow_path.write_text(yaml.dump(workflow, Dumper=dumper))
    (tmp_path / 'pixi.toml').write_text((app_contract.ROOT / 'pixi.toml').read_text())
    if damage == 'duplicate-platform':
        original = load_workflow(app_contract.ROOT / '.github/workflows/ci.yml')
        for changed in windows_job_escapes(original):
            workflow_path.write_text(yaml.dump(changed, Dumper=dumper))
            with monkeypatch.context() as patch:
                patch.setattr(app_contract, 'ROOT', tmp_path)
                with pytest.raises(AssertionError, match='gate 7:'):
                    app_contract.test_local_and_ci_gates_reach_app_tests()
        workflow_path.write_text(yaml.dump(workflow, Dumper=dumper))
    monkeypatch.setattr(app_contract, 'ROOT', tmp_path)
    diagnostic = {
        'duplicate-platform': 'one fixed producer job per platform',
        'missing-platform': 'one fixed producer job per platform',
        'wrong-binding': r'gate 7:|E01:',
        'wrong-row': r'gate 7:|E01:',
    }[damage]
    with pytest.raises(AssertionError, match=diagnostic):
        app_contract.test_local_and_ci_gates_reach_app_tests()
