"""acceptance gates for edi's terminal test-suite structure and budget."""

from __future__ import annotations

import copy
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
from datetime import datetime
from pathlib import Path

import pytest

from tests.fixtures.e09_t75_workflow import (
    CI_ROUTES,
    active,
    ci_jobs,
    ci_route,
    crysta_plan,
    expression_value,
    load_workflow,
)
from tests.fixtures.native_process import environment_bash


def _repo_root() -> Path:
    result = subprocess.run(
        ['git', 'rev-parse', '--show-toplevel'],
        check=True,
        capture_output=True,
        text=True,
    )
    return Path(result.stdout.strip())


ROOT = _repo_root()
TESTS = ROOT / 'tests'
LICENCE_MODULE = 'tests/system/py/test_distribution_licences.py'
CONDITION_FIELDS = {
    'status',
    'window_utc',
    'start_load_1m',
    'end_load_1m',
    'quiet_threshold_load_1m',
    'runner_listener',
    'runner_worker_samples',
    'runner_worker_max',
    'runner_worker_cadence_seconds',
}


def _condition_record(output: str) -> tuple[dict[str, str], list[str]]:
    fields: dict[str, str] = {}
    errors: list[str] = []
    for line in output.splitlines():
        match = re.fullmatch(r'measurement-condition\.([a-z0-9_]+)=(.+)', line.strip())
        if match is None:
            continue
        key, value = match.groups()
        if key in fields:
            errors.append(f'duplicate measurement-condition field: {key}')
        fields[key] = value
    missing = sorted(CONDITION_FIELDS - set(fields))
    extra = sorted(set(fields) - CONDITION_FIELDS)
    if missing:
        errors.append(f'missing measurement-condition fields: {missing}')
    if extra:
        errors.append(f'unknown measurement-condition fields: {extra}')
    return fields, errors


def _utc_window_errors(value: str) -> list[str]:
    errors: list[str] = []
    window = value.split(' .. ')
    if len(window) != 2 or not all(item.endswith('Z') for item in window):
        return ['UTC window must contain ISO-8601 start .. end in Z']
    try:
        start = datetime.fromisoformat(window[0])
        end = datetime.fromisoformat(window[1])
        if end < start:
            errors.append('UTC window ends before it starts')
    except ValueError:
        errors.append('UTC window is not ISO-8601')
    return errors


def _observation_numbers(
    fields: dict[str, str],
) -> tuple[dict[str, float], dict[str, int], list[str]]:
    errors: list[str] = []
    numeric: dict[str, float] = {}
    integers: dict[str, int] = {}
    for key in (
        'start_load_1m',
        'end_load_1m',
        'quiet_threshold_load_1m',
        'runner_worker_cadence_seconds',
    ):
        try:
            numeric[key] = float(fields[key])
        except ValueError:
            errors.append(f'{key} must be numeric')
    for key in ('runner_worker_samples', 'runner_worker_max'):
        try:
            integers[key] = int(fields[key])
        except ValueError:
            errors.append(f'{key} must be an integer')
    return numeric, integers, errors


def _observed_condition_errors(fields: dict[str, str]) -> list[str]:
    errors = _utc_window_errors(fields['window_utc'])
    numeric, integers, number_errors = _observation_numbers(fields)
    errors.extend(number_errors)
    if errors:
        return errors
    if fields['runner_listener'] not in {'present', 'absent'}:
        errors.append('Runner.Listener must be recorded as present or absent')
    if any(numeric[key] < 0 for key in ('start_load_1m', 'end_load_1m')):
        errors.append('load observations must be non-negative')
    if numeric['quiet_threshold_load_1m'] <= 0:
        errors.append('quiet threshold must be positive')
    if numeric['runner_worker_cadence_seconds'] <= 0:
        errors.append('worker sampling cadence must be positive')
    if integers['runner_worker_samples'] < 1 or integers['runner_worker_max'] < 0:
        errors.append('worker sampling count/max are out of domain')

    # These are truthful observations of this process's window, not a characterised runner box.
    # A locally chosen load threshold cannot turn them into a complete measurement condition.
    if fields['status'] != 'CONDITION-PROVISIONAL':
        errors.append(
            'an observed but uncharacterised runner must stay CONDITION-PROVISIONAL, '
            f'got {fields["status"]}'
        )
    return errors


def _pretimed_condition_errors(fields: dict[str, str]) -> list[str]:
    errors: list[str] = []
    if fields['status'] != 'CONDITION-PROVISIONAL':
        errors.append('a pre-timed value without a measured box must stay provisional')
    unrecorded = CONDITION_FIELDS - {'status', 'quiet_threshold_load_1m'}
    if {key for key in unrecorded if fields[key] != 'UNRECORDED'}:
        errors.append('pre-timed condition fields must say UNRECORDED, never be invented')
    try:
        if float(fields['quiet_threshold_load_1m']) <= 0:
            errors.append('quiet threshold must be positive')
    except ValueError:
        errors.append('quiet threshold must be numeric')
    return errors


def _condition_errors(output: str, *, observed: bool) -> list[str]:
    fields, errors = _condition_record(output)
    if errors:
        return errors
    if observed:
        return _observed_condition_errors(fields)
    return _pretimed_condition_errors(fields)


def _render_condition_record(**overrides: str) -> str:
    values = {
        'status': 'CONDITION-PROVISIONAL',
        'window_utc': '2026-08-24T01:00:00Z .. 2026-08-24T01:00:01Z',
        'start_load_1m': '0.50',
        'end_load_1m': '0.75',
        'quiet_threshold_load_1m': '2.0',
        'runner_listener': 'present',
        'runner_worker_samples': '4',
        'runner_worker_max': '0',
        'runner_worker_cadence_seconds': '0.25',
    }
    values.update(overrides)
    return '\n'.join(f'measurement-condition.{key}={values[key]}' for key in sorted(values))


def _worker_build_sandbox(root: Path) -> tuple[Path, Path, Path]:
    (root / 'tools/ci').mkdir(parents=True)
    shutil.copy2(ROOT / 'tools/ci/core-build.sh', root / 'tools/ci/core-build.sh')
    (root / 'CMakeLists.txt').write_text(
        'cmake_minimum_required(VERSION 3.20)\n', encoding='utf-8'
    )
    marker = root / 'entered-shared-build.txt'
    shared = root / 'build/shared-worker-artifact'
    stand_in = root / 'tools/ci/build-crysta.sh'
    stand_in.write_text(
        '#!/bin/sh\n'
        'printf "%s\\n" "${PYTEST_XDIST_WORKER:-main}" >> "$C11_T41_BUILD_ENTRY_MARKER"\n'
        'mkdir -p build/shared-worker-artifact\n'
        'exit 91\n',
        encoding='utf-8',
        newline='\n',
    )
    stand_in.chmod(0o755)
    return marker, shared, root / 'tools/ci/core-build.sh'


def _start_core_build(
    root: Path,
    script: Path,
    marker: Path,
    worker: str | None,
) -> subprocess.Popen[str]:
    bash = shutil.which('bash')
    assert bash is not None
    env = os.environ.copy()
    env['C11_T41_BUILD_ENTRY_MARKER'] = str(marker)
    if worker is None:
        env.pop('PYTEST_XDIST_WORKER', None)
    else:
        env['PYTEST_XDIST_WORKER'] = worker
    return subprocess.Popen(
        [bash, str(script)],
        cwd=root,
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )


def _tracked(*pathspecs: str) -> list[str]:
    """Repo-relative paths git actually CARRIES, which is what a layout claim is about."""
    result = subprocess.run(
        ['git', 'ls-files', '-z', '--', *pathspecs],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=True,
    )
    return [entry for entry in result.stdout.split('\0') if entry]


def test_c11_t41_edi_uses_only_the_ruled_category_language_layout() -> None:
    """Ask git, not the filesystem: the layout claim is about the COMMITTED tree.

    `Path.exists()` answers it for one working copy only, and it was wrong in both directions.
    It tripped on the owner's machine on an untracked `__pycache__` left inside a retired
    directory - junk no clone has - and it can NEVER fail in CI, which starts from a fresh
    checkout where the retired paths are absent by construction. A gate that is impossible to
    fail where it runs and easy to trip where it does not is inverted; `git ls-files` is the
    same assertion against the bytes the repo carries.
    """
    for retired in ('acceptance', 'fitting', 'hidden', 'public'):
        stale = _tracked(f'tests/{retired}')
        assert not stale, f'retired layout remains: tests/{retired} carries {stale[:5]}'

    for required in ('unit/py', 'unit/cpp', 'integration/py', 'system/py', 'fixtures'):
        assert _tracked(f'tests/{required}'), f'required tier is empty or absent: tests/{required}'

    assert not _tracked('examples/refine-*'), (
        'edi is a corpus consumer only; fitting-shaped examples must move to crysta or retire'
    )

    groups = json.loads((TESTS / 'test-groups.json').read_text())['groups']
    nightly = set(groups['nightly-only']['paths'])
    misplaced = [
        path
        for path in _tracked('tests/**/test*.py')
        if not path.startswith((
            'tests/unit/py/',
            'tests/integration/py/',
            'tests/integration/app/',
            'tests/system/py/',
            'tests/system/app/',
        ))
        and not (path.startswith('tests/system/slow/') and path in nightly)
    ]
    assert not misplaced, f'test modules outside repo/category/language layout: {misplaced}'


def test_c11_t41_edi_hidden_unit_location_is_repo_declared_and_total() -> None:
    declaration = TESTS / 'hidden-surface.txt'
    assert declaration.is_file()
    globs = [
        line.strip()
        for line in declaration.read_text(encoding='utf-8').splitlines()
        if line.strip() and not line.lstrip().startswith('#')
    ]
    assert globs == ['tests/unit/**']

    hidden = sorted(path for path in (TESTS / 'unit').rglob('*') if path.is_file())
    assert hidden, 'tests/unit must govern a non-empty hidden surface'
    assert not list(TESTS.rglob('*_hidden.py')), 'the retired hidden filename suffix returned'


def test_c11_t41_two_pytest_workers_cannot_enter_the_shared_core_build(
    tmp_path: Path,
) -> None:
    control_marker, control_shared, control_script = _worker_build_sandbox(tmp_path / 'control')
    control = _start_core_build(
        tmp_path / 'control',
        control_script,
        control_marker,
        worker=None,
    )
    control_stdout, control_stderr = control.communicate(timeout=10)
    assert control.returncode == 91, control_stdout + control_stderr
    assert control_marker.read_text(encoding='utf-8').splitlines() == ['main']
    assert control_shared.exists(), 'the input mutation did not reach the shared build path'

    worker_root = tmp_path / 'workers'
    worker_marker, worker_shared, worker_script = _worker_build_sandbox(worker_root)
    workers = {
        worker: _start_core_build(worker_root, worker_script, worker_marker, worker)
        for worker in ('gw0', 'gw1')
    }
    results = {
        worker: (process.communicate(timeout=10), process.returncode)
        for worker, process in workers.items()
    }
    assert not worker_marker.exists(), 'a pytest worker entered the shared build producer'
    assert not worker_shared.exists(), 'pytest workers wrote the same build/artifact path'
    for worker, ((stdout, stderr), returncode) in results.items():
        output = stdout + stderr
        assert returncode != 0
        assert worker in output
        assert 'worker' in output.lower()
        assert 'build' in output.lower() or 'artifact' in output.lower()


def _partition_transport(groups, omitted, *, core=False, tier='system'):
    with tempfile.TemporaryDirectory(prefix='system-part-contract-') as scratch:
        replay = Path(scratch)
        (replay / 'tests').mkdir()
        (replay / 'tests/test-groups.json').write_text(json.dumps({'groups': groups}))
        for path in (ROOT / 'tests').glob('test_*.py'):
            (replay / 'tests' / path.name).touch()
        selector = replay / 'tools/ci/selector_files.py'
        selector.parent.mkdir(parents=True)
        shutil.copyfile(ROOT / 'tools/ci/selector_files.py', selector)
        shutil.copyfile(ROOT / 'tools/ci/ci-shards.json', selector.with_name('ci-shards.json'))
        bindir = replay / 'bin'
        bindir.mkdir()
        shim = bindir / 'python'
        shim.write_text(
            '#!' + sys.executable + '\nimport json, os, sys\n'
            'if sys.argv[1] in ("-c", "tools/ci/selector_files.py"):\n'
            '    os.execv(sys.executable, [sys.executable, *sys.argv[1:]])\n'
            'print(json.dumps(sys.argv[1:]))\n',
            newline='\n',
        )
        shim.chmod(0o755)
        env = {
            **os.environ,
            'PATH': str(bindir) + os.pathsep + os.defpath,
            'EDI_RUN_NIGHTLY_ONLY': 'false' if omitted else 'true',
            'EDI_TEST_LIST': '',
            'EDI_TEST_DURATIONS': str(replay / 'no-prior-durations.json'),
            'EDI_TEST_SHARD': '',
            'RUNNER_OS': 'Linux',
        }
        result = subprocess.run(
            (
                [environment_bash(), str(ROOT / 'tools/ci/core-tests.sh'), '--collect-only']
                if core
                else [
                    environment_bash(),
                    str(ROOT / 'tools/ci/system-tests-part.sh'),
                    '1',
                    '24',
                    tier,
                ]
            ),
            cwd=replay,
            env=env,
            capture_output=True,
            text=True,
            timeout=2,
            check=False,
        )
    assert result.returncode == 0, (
        'The requested production partition runner reaches its pytest transport: ' + result.stderr
    )
    return result


def _assert_nightly_inclusion(switch, seeded, active):
    for mode, cadence in (
        ('fast', 'pr'),
        ('full', 'pr'),
        ('full', 'night'),
        ('core', 'pr'),
        ('replay', 'pr'),
    ):
        bindings = {
            'needs.changes.outputs.mode': mode,
            'needs.changes.outputs.test_cadence': cadence,
        }
        assert active({'if': switch}, 'workflow_dispatch', bindings=bindings) is (
            cadence == 'night'
        ), 'Only night cadence selects the nightly cohort, even with a full PR-cadence matrix'
        for part in (1, 2, 3):
            part_bindings = {**bindings, 'matrix.part': part, 'env.SYSTEM_TIER': 'system'}
            assert active(seeded, 'workflow_dispatch', bindings=part_bindings) is (
                cadence == 'night' and part == 1
            ), 'The first system shard alone runs the seeded series at night cadence'
            assert not active(
                seeded, 'workflow_dispatch', bindings=part_bindings, cancelled=True
            ), 'Cancelled shards cannot run the seeded series'


LICENCE_ROUTES = {
    'test-linux': ('python,cli', 'desktop or python or cli', 'apphost', 'build-linux'),
    'test-webassembly': ('web', 'web', 'site', 'build-webassembly'),
}
# What gives the licence checks to one part of the job: on Linux the condition of the staging, in
# the browser job the first line of both steps, so that a check no part has is red.
LICENCE_CONDITION = "steps.shard.outputs.surfaces == 'true'"
LICENCE_GUARD = (
    'case "${{ steps.shard.outputs.browser_app }}" in true) ;; '
    "false) echo 'Another part runs this check.'; exit 0 ;; "
    "*) echo 'No part runs browser_app.' >&2; exit 1 ;; esac"
)


def _assert_licence_delivery(jobs, active):
    for name, (surfaces, selector, provision, producer) in LICENCE_ROUTES.items():
        job = jobs.get(name)
        assert job and not job.get('continue-on-error') and producer in job.get('needs', []), (
            'Delegated licence checks require both mandatory same-platform artifact jobs'
        )
        steps = job['steps']
        stage = shlex.split(
            'pixi run --skip-deps python tests/fixtures/distribution_licences/stage.py'
        ) + ['--surfaces', surfaces]
        check = shlex.split('pixi run --skip-deps python -m pytest ' + LICENCE_MODULE)
        check += ['-k', selector]
        commands = [
            shlex.split(line)
            for step in steps
            for line in step.get('run', '').replace('\\\n', ' ').splitlines()
            if line.lstrip().startswith('pixi run ')
        ]
        assert all(commands.count(tokens) == 1 for tokens in (stage, check)), (
            'Delegated licence checks retain the actual staging and consumer command'
        )
        index = [i for i, step in enumerate(steps) if step.get('id') == provision]
        staging = [
            i
            for i, step in enumerate(steps)
            if 'distribution_licences/stage.py' in step.get('run', '')
        ]
        checking = [
            i for i, step in enumerate(steps) if 'pytest ' + LICENCE_MODULE in step.get('run', '')
        ]
        assert len(index) == len(staging) == len(checking) == 1 and index < staging < checking, (
            'Delegated licence checks use artifacts verified before staging and checking'
        )
        restore, stage_step, check_step = (
            steps[offset[0]] for offset in (index, staging, checking)
        )
        assert not any(
            step.get('continue-on-error') for step in (restore, stage_step, check_step)
        ), 'Delegated licence checks cannot forgive a failed producer or consumer'
        if name == 'test-webassembly':
            assert all(
                step['run'].splitlines()[0] == LICENCE_GUARD for step in (stage_step, check_step)
            ), 'Delegated licence checks run in the one browser part that has them'
        else:
            assert LICENCE_CONDITION in str(stage_step['if']), (
                'Delegated licence staging runs in the one part that has the checks'
            )
        marker = stage_step['id']
        for event in ('push', 'workflow_dispatch'):
            assert active(
                job,
                event,
                states={producer: 'success'},
                bindings={
                    'needs.changes.outputs.mode': 'full',
                    'needs.changes.outputs.fast_core': 'false',
                    'needs.changes.outputs.fast_cli': 'false',
                },
            ), 'Delegated licence checks remain reachable on push, nightly and release'
            for platform in ('Linux', 'macOS'):
                bindings = {
                    'runner.os': platform,
                    'env.APP_PLATFORM': platform,
                    'steps.shard.outputs.surfaces': 'true',
                }
                expected = name == 'test-webassembly' or platform == 'Linux'
                assert (
                    active(
                        stage_step,
                        event,
                        outputs={(provision, 'outcome'): 'success'},
                        bindings=bindings,
                    )
                    is expected
                ), 'Delegated licence staging follows its qualified platform artifact'
                assert not active(
                    stage_step,
                    event,
                    outputs={(provision, 'outcome'): 'failure'},
                    bindings=bindings,
                ), 'Delegated licence staging requires qualified output'
                if name == 'test-linux':
                    assert not active(
                        stage_step,
                        event,
                        outputs={(provision, 'outcome'): 'success'},
                        bindings={**bindings, 'steps.shard.outputs.surfaces': 'false'},
                    ), 'Delegated licence staging runs in the one part that has the checks'
                for outcome in ('success', 'failure'):
                    assert active(
                        check_step,
                        event,
                        outputs={(marker, 'outcome'): outcome},
                        bindings=bindings,
                    ) == (outcome == 'success'), (
                        'Delegated licence checks require the actual completed staging step'
                    )


def _assert_licence_delivery_controls(jobs, active):
    for name in LICENCE_ROUTES:
        for mutation in (
            'missing-job',
            'missing-build',
            'missing-stage',
            'missing-check',
            'order',
            'job-off',
            'stage-off',
            'check-off',
            'job-optional',
            'stage-optional',
            'check-optional',
            'surfaces',
            'selector',
            'platform',
            'every-part',
        ):
            job = copy.deepcopy(jobs[name])
            changed = {**jobs, name: job}
            stage, check = [
                next(step for step in job['steps'] if fragment in step.get('run', ''))
                for fragment in ('distribution_licences/stage.py', 'pytest ' + LICENCE_MODULE)
            ]
            if mutation == 'missing-job':
                del changed[name]
            elif mutation == 'missing-build':
                job['steps'].remove(
                    next(
                        step for step in job['steps'] if step.get('id') == LICENCE_ROUTES[name][2]
                    )
                )
            elif mutation in {'missing-stage', 'missing-check'}:
                job['steps'].remove(stage if mutation == 'missing-stage' else check)
            elif mutation == 'order':
                job['steps'].remove(stage)
                job['steps'].append(stage)
            elif mutation == 'surfaces':
                stage['run'] = stage['run'].replace('--surfaces ', '--surfaces invalid,')
            elif mutation == 'selector':
                check['run'] = check['run'].rstrip() + ' -k desktop'
            elif mutation == 'platform':
                stage['if'] = "${{ !cancelled() && runner.os == 'macOS' }}"
            elif mutation == 'every-part' and name == 'test-webassembly':
                check['run'] = check['run'].replace(LICENCE_GUARD + '\n', '')
            elif mutation == 'every-part':
                stage['if'] = stage['if'].replace(LICENCE_CONDITION, 'true')
            else:
                target = {'job': job, 'stage': stage, 'check': check}[mutation.split('-')[0]]
                target[
                    'if' if mutation.endswith('-off') else 'continue-on-error'
                ] = not mutation.endswith('-off')
            with pytest.raises(AssertionError, match='Delegated licence'):
                _assert_licence_delivery(changed, active)


def _assert_platform_nightly_partition(groups, tasks, jobs, active):
    nightly_paths = [
        'tests/system/py/test_scan_app_execution.py',
        'tests/system/py/test_scan_accident_paths.py',
        'tests/system/py/test_plain_data_app.py',
    ]
    assert set(nightly_paths) <= set(groups['nightly-only']['paths']), (
        'The exclusive nightly cohort retains all original app-builder witnesses'
    )
    nightly_paths = groups['nightly-only']['paths']
    core_step = next(
        step
        for step in jobs['test-linux']['steps']
        if step.get('run') == 'pixi run --skip-deps core-tests'
    )
    for name in ('system', 'cif'):
        parts = [
            step
            for step in jobs[name]['steps']
            if 'pixi run system-tests-part' in step.get('run', '')
        ]
        assert len(parts) == 1, 'Every system part invokes one required partition runner'
        switch = parts[0]['env']['EDI_RUN_NIGHTLY_ONLY']
        assert core_step['env']['EDI_RUN_NIGHTLY_ONLY'] == switch, (
            'Core and both system jobs use the same nightly and release switch'
        )
        seeded = [
            step
            for step in jobs[name]['steps']
            if step.get('run')
            == 'if [ "$SYSTEM_TIER" = system ]; then pixi run slow-seeded-series; fi'
        ]
        assert len(seeded) == 1 and not seeded[0].get('continue-on-error'), (
            'Each system job retains exactly one required seeded-series step'
        )
        if name == 'system':
            _assert_nightly_inclusion(switch, seeded[0], active)
        else:
            assert not active(
                seeded[0],
                'workflow_dispatch',
                bindings={
                    'needs.changes.outputs.test_cadence': 'night',
                    'matrix.part': 1,
                    'env.SYSTEM_TIER': 'cif',
                },
            ), 'The CIF check never repeats the slow seeded series'
    weekly_paths = groups['weekly-only']['paths']
    shards = json.loads((ROOT / 'tools/ci/ci-shards.json').read_text())
    # The selector job and the performance job each run their own files.
    selector_ignores = [
        f'--ignore={path}' for path in (*shards['selector'], *shards['performance'])
    ]
    builder_files = shards['builders']
    for omitted in (False, True):
        result = _partition_transport(groups, omitted)
        ignores = ['--ignore=' + path for path in nightly_paths] if omitted else []
        core_result = _partition_transport(groups, omitted, core=True)
        weekly_ignores = ['--ignore=' + path for path in weekly_paths]
        assert json.loads(core_result.stdout) == [
            '-m',
            'pytest',
            '-p',
            'tools.ci.outcomes',
            'tests/unit',
            'tests/integration',
            'tests/system/py/test_runtime_publication_reuse.py',
            'tests/system/py/test_phase_scan_parity.py',
            'tests/system/py/test_public_content_workflows.py',
            'tests/system/py/test_cylinder_size_fit.py',
            'tests/system/py/test_crystallite_shape_freedom.py',
            'tests/system/py/test_microstructure_switch.py',
            '--ignore=tests/integration/app',
            '-q',
            # Named one by one, 51 of the 55 files directly in tests/ ran nowhere.
            *sorted(f'tests/{path.name}' for path in (ROOT / 'tests').glob('test_*.py')),
            'tests/fixtures/magnetic_parent_settings/check_parent.py',
            'tests/fixtures/symmetry_mode_fitting/check_phase_profile_roundtrip.py',
            *ignores,
            *weekly_ignores,
            *selector_ignores,
            '--collect-only',
        ], 'The core runner keeps its ordinary selections and delegates both CIF matrices'
        # At night on Linux a job of its own runs the files that build an app.
        own_job = not omitted and sys.platform.startswith('linux')
        builder_ignores = [f'--ignore={path}' for path in builder_files] if own_job else []
        for tier, selections, left_out in (
            ('system', ['tests/system', *weekly_ignores], builder_ignores),
            ('cif', weekly_paths, []),
            ('builders', builder_files, []),
        ):
            result = _partition_transport(groups, omitted, tier=tier)
            assert json.loads(result.stdout) == [
                '-m',
                'pytest',
                '-p',
                'tools.ci.outcomes',
                '-p',
                'tools.ci.system_split',
                '-q',
                *selections,
                *ignores,
                *left_out,
                *selector_ignores,
                '--ignore=tests/system/app',
                '--ignore=' + LICENCE_MODULE,
                '--ignore=tests/system/py/test_survey_events.py',
                '--durations-path',
                f'build/test-durations-{tier}-1.json',
                '--store-durations',
            ], 'Each partition keeps its own selected tests, delegated modules and timing output'

    assert tasks['nightly-only-tests']['cmd'] == [
        'python',
        '-m',
        'pytest',
        *nightly_paths,
        '-q',
    ], 'The local exclusive-nightly entry point must execute every declared nightly file'


def _assert_core_and_system_scopes(jobs, triggers, active):
    from tests.integration.py.test_e04_t11_ci_order import (  # noqa: PLC0415
        assert_core_failure_reporting,
    )
    from tests.integration.py.test_e09_t75_native_workflow import (  # noqa: PLC0415
        APP_JOBS,
        TEST_JOBS,
        public_build_boundary,
        public_system_app_route,
        require_macos_system_after_app,
        require_public_steps,
        selects_sdk,
    )

    public_build_boundary(jobs, 'core')
    for sdk, name in TEST_JOBS.items():
        core = jobs[name]
        assert_core_failure_reporting(core)
        expected = {'changes', APP_JOBS[sdk]}
        if sdk == 'linux-64':
            expected.add('app-inputs-linux')
        assert set(core['needs']) == expected, (
            'Each core shard waits for its platform build and any Linux app inputs'
        )
    assert triggers['workflow_dispatch']['inputs']['release']['type'] == 'boolean' and (
        triggers['workflow_dispatch']['inputs']['release']['default'] is False
    ), 'The full release matrix requires an explicit Boolean dispatch input'
    app, sdk = 'build-linux', 'linux-64'
    full_macos = ci_route(jobs, 'workflow_dispatch', bindings={'inputs.macos_full': True})
    candidate = ci_route(jobs, 'workflow_dispatch', bindings={'inputs.release': True})
    for name, count in (('system-macos', 24), ('cif-macos', 36)):
        job = jobs[name]
        assert job['strategy']['matrix'] == {'part': list(range(1, count + 1))}, (
            f'{name} runs every part on the full macOS route'
        )
        require_macos_system_after_app(job, full_macos, APP_JOBS['osx-arm64'])
        assert not active(job, 'workflow_dispatch', **candidate), (
            f'{name} belongs exclusively to the full macOS route'
        )
    for name, count in (('system', 44), ('cif', 20)):
        job = jobs[name]
        assert_core_failure_reporting(job)
        expected = {'changes', app}
        if name == 'system':
            expected.update({'wheel-linux', 'wheelhouse-linux', 'docs'})
        assert set(job['needs']) == expected, (
            f'{name} waits for the Linux build and, for system tests, the wheel and built site'
        )
        assert job['strategy']['matrix'] == {'part': list(range(1, count + 1))}, (
            f'{name} assigns every published part once'
        )
        if name == 'system':
            public_system_app_route(job, sdk, app)
            require_public_steps(job, 'system', sdk)
        transfers = [
            step
            for step in job['steps']
            if step.get('uses') in {'./.github/actions/crysta-sdk', './.github/actions/edi-native'}
        ]
        assert len(transfers) == 2 and all(selects_sdk(step, sdk) for step in transfers), (
            f'{name} restores both Linux artifacts'
        )
        for event, base in CI_ROUTES:
            route = ci_route(jobs, event, base)
            assert active(job, event, **route) is (
                name == 'system' and event == 'workflow_dispatch'
            ), f'{name} obeys the ordinary full cadence'
            assert not active(job, event, cancelled=True, **route), (
                f'{name} stops when the run is cancelled'
            )
        candidate = ci_route(jobs, 'workflow_dispatch', bindings={'inputs.release': True})
        assert active(job, 'workflow_dispatch', **candidate), (
            f'The full release candidate includes {name}'
        )
    assert set(jobs['system-durations']['needs']) == {
        'changes',
        'system',
        'builders',
        'cif',
    }, 'Duration refresh observes the ordinary, app-building and CIF part sets'
    for status in ('success', 'failure', 'skipped'):
        assert active(
            jobs['system-durations'], 'workflow_dispatch', states={'system': status}
        ) is (status != 'skipped'), 'Duration refresh follows a finished system run, red or green'


def test_c11_t41_edi_ci_tiers_name_pr_merge_and_local_surfaces() -> None:
    workflow = (ROOT / '.github/workflows/ci.yml').read_text(encoding='utf-8')
    import yaml  # noqa: PLC0415 - defer cross-module test wiring

    from tests.integration.py.ci_runner_contract import (  # noqa: PLC0415 - avoid test-module import cycles
        self_hosted_runners,
    )
    from tests.integration.py.test_e09_t75_native_workflow import (  # noqa: PLC0415
        APP_JOBS,
        TEST_JOBS,
    )

    if yaml.__with_libyaml__:
        declared = yaml.load(workflow, Loader=yaml.CSafeLoader)
    else:
        declared = yaml.safe_load(workflow)
    jobs = ci_jobs(declared['jobs'])
    triggers = declared.get('on', declared.get(True))
    assert {'pull_request', 'push', 'workflow_dispatch'} <= set(triggers), (
        'complete system selections retain PR, main, nightly and on-demand workflow triggers'
    )
    scheduler = yaml.safe_load((ROOT / '.github/workflows/dev-nightly.yml').read_text())
    schedule = scheduler.get('on', scheduler.get(True))['schedule']
    assert [row['cron'] for row in schedule] == ['0 5 * * *'], (
        'The scheduler dispatches from the default branch once daily at 05:00 UTC'
    )
    dispatch = scheduler['jobs']['dispatch']['steps'][0]['run']
    assert (
        '--ref dev -f scheduled=true' in dispatch
        and 'if [ "$(date -u +%u)" = 7 ]' in dispatch
        and '--ref dev -f macos_full=true' in dispatch
    ), 'The scheduler sends the full test request to dev, with a separate full macOS run on Sunday'
    assert triggers['push']['branches'] == ['dev'], 'A dev push runs the fast test route'
    for jobs_by_sdk in (APP_JOBS, TEST_JOBS):
        runners = [
            runner
            for platform in ('linux-64', 'osx-arm64')
            for runner in self_hosted_runners(jobs[jobs_by_sdk[platform]])
            if runner[1] == ('Linux' if platform == 'linux-64' else 'macOS')
        ]
        assert {tuple(r[1:]) for r in runners} == {('Linux', 'X64'), ('macOS', 'ARM64')}, (
            'CI tiers must actually bind both prescribed operating systems and architectures'
        )
    import json  # noqa: PLC0415 - scoped contract input
    import tomllib  # noqa: PLC0415 - scoped contract input

    groups = json.loads((ROOT / 'tests/test-groups.json').read_text())['groups']
    tasks = tomllib.loads((ROOT / 'pixi.toml').read_text())['tasks']
    for group in ('quick', 'full'):
        task = groups[group]['task']
        assert task in tasks, 'both cadences retain a declared executable local test-group task'
        assert {'unit/py', 'unit/cpp', 'integration/py', 'system/py'} <= set(
            groups[group]['tiers']
        ), 'Both cadences retain all core unit, integration and system Python selections'
        if 'system' not in jobs:
            assert 'pixi run ' + task in workflow, (
                'Both PR and merge CI must invoke their declared executable test-group tasks'
            )
    assert {'integration/app', 'system/app'} <= set(groups['app']['tiers']), (
        'The Qt-qualified app cohort retains both native integration and system cases'
    )
    if 'system' in jobs:
        # Before: one event-selected aggregator. After the parallel-jobs
        # decision: the exact same tier selection across required core and parts.
        from tests.fixtures.e09_t75_workflow import active  # noqa: PLC0415

        for group, python_task in (('quick', 'quick-tests'), ('full', 'test')):
            assert tasks[groups[group]['task']]['depends-on'] == [
                python_task,
                'cpp-test',
                'group-browser',
            ], (
                'Both local cadences retain all Python and C++ selections '
                'plus their browser-provisioned survey group'
            )
        assert tasks['quick-tests']['cmd'] == [
            'python',
            '-m',
            'pytest',
            'tests/unit',
            'tests/integration',
            'tests/system',
            '--ignore=tests/integration/app',
            '--ignore=tests/system/app',
            '--ignore=tests/system/py/test_survey_events.py',
            '-q',
        ], 'the unsplit local group and split CI jobs must retain identical tier selections'
        assert tasks['test']['cmd'] == [
            'bash',
            'tools/ci/pytest-lenient.sh',
            '--ignore=tests/integration/app',
            '--ignore=tests/system/app',
            '--ignore=tests/system/py/test_survey_events.py',
        ], 'the local merge group retains its complete default collection outside the app tier'
        assert tasks['core-tests']['cmd'] == ['bash', 'tools/ci/core-tests.sh'], (
            'The split core task uses the runner that preserves the explicit nightly selection'
        )
        assert tasks['system-tests-part']['cmd'] == ['bash', 'tools/ci/system-tests-part.sh'], (
            'each system part invokes the actual declared partition executable'
        )
        assert groups['browser']['paths'] == ['tests/system/py/test_survey_events.py'], (
            'The complete survey browser module belongs to the browser-provisioned group'
        )
        assert tasks['group-browser']['depends-on'] == [
            'core-build',
            {'task': 'wasm-toolchain', 'environment': 'app'},
        ], (
            'Both local verification cadences provision Playwright and Chrome '
            'before real survey browsers'
        )
        partition = (ROOT / 'tools/ci/system-tests-part.sh').read_text()
        assert (
            'exec python -m pytest -p tools.ci.outcomes -p tools.ci.system_split' in partition
        ), 'The partition runner invokes pytest with outcome and file-shard plugins'
        assert 'EDI_SYSTEM_PART="$part/$parts"' in partition, (
            'The production partition runner supplies the requested part and count'
        )
        _assert_platform_nightly_partition(groups, tasks, jobs, active)
        _assert_licence_delivery(jobs, active)
        _assert_licence_delivery_controls(jobs, active)
        _assert_core_and_system_scopes(jobs, triggers, active)
    assert 'edi verification' in workflow.lower() or 'crysta-consumer' in workflow
    local = ROOT / 'tools/ci/local-ci.sh'
    assert local.is_file()
    local_text = local.read_text(encoding='utf-8')
    assert 'tests/system' in local_text and 'tests/integration' in local_text


def test_crysta_full_linux_keeps_all_runtime_balanced_coverage_shards() -> None:
    jobs = load_workflow(ROOT / '.github/workflows/crysta.yml')['jobs']
    shards = jobs['python-full']
    assert (
        shards['strategy']['matrix']['include']
        == ('${{ fromJSON(needs.plan.outputs.python_full) }}')
        and shards['strategy']['fail-fast'] is False
    ), 'Every emitted Linux coverage shard runs independently'
    # The pin workflow takes both partitions from the committed shard inventory.
    table = json.loads((ROOT / 'tools/ci/ci-shards.json').read_text())
    counts = table['crysta_python_full']['Linux']
    expected = [
        {'group': group, 'select': select, 'shard': f'{index}/{count}'}
        for group, select in (('nightly', 'nightly'), ('others', '!nightly'))
        for count in (counts[group],)
        for index in range(1, count + 1)
    ]
    plan = crysta_plan(
        jobs['plan'],
        ROOT,
        event='workflow_dispatch',
        ref='refs/heads/dev',
    )
    assert json.loads(plan['python_full']) == expected, (
        'The pin owner emits every nightly and other-group shard and its exact selection'
    )
    suites = [step for step in shards['steps'] if 'cpp-ci suite-coverage' in step.get('run', '')]
    assert len(suites) == 1 and not suites[0].get('continue-on-error'), (
        'Each Linux part executes the required coverage task exactly once'
    )
    suite = suites[0]
    assert (
        suite['env']['CRYSTA_PYTEST_GROUP'] == '${{ matrix.select }}'
        and suite['env']['CRYSTA_PYTEST_SHARD'] == '${{ matrix.shard }}'
    ), 'The coverage command uses every selected group and shard verbatim'
    assert '--record "$CRYSTA_PYTEST_RECORD" cpp-ci suite-coverage' in suite['run'], (
        'Each shard retains its own pytest outcome receipt and coverage command'
    )
    assert active(suite, 'workflow_dispatch'), (
        'An allocated shard always reaches coverage after cached build setup'
    )
    assert active(shards, 'workflow_dispatch', bindings={'inputs.linux': True}), (
        'The Linux pin qualification starts the planned Python shards'
    )
    assert not active(shards, 'workflow_dispatch', bindings={'inputs.linux': False}), (
        'A wheels-only qualification cannot start the Python suite'
    )


def test_fast_app_witness_retains_the_required_app_checks_and_full_assistant_suite() -> None:
    jobs = load_workflow(ROOT / '.github/workflows/ci.yml')['jobs']
    fast, witness = (
        next(step for step in jobs['build-linux']['steps'] if step.get('name') == name)
        for name in (
            'Check the selected App area',
            'Check assistant UI witnesses before app artifact transfer',
        )
    )
    assert shlex.split(witness['run']) == [
        'QT_QPA_PLATFORM=offscreen',
        'pixi',
        'run',
        '-e',
        'app',
        '--skip-deps',
        './build/app/app/edi_assistant_ui_tests',
        'sessionTitlesUseAvailableColumnWidth',
        'shownActionsKeepWorkingIndicator',
    ], 'Fast App runs both assistant witnesses offscreen from its existing build'
    assert witness.get('continue-on-error') is True, (
        'The targeted witness retains its advisory role in the App producer'
    )
    required = {'app-format-check', 'display-glyphs-check', 'native-wiring'}
    assert not fast.get('continue-on-error') and all(
        f'{task} || status=1' in fast['run'] for task in required
    ), 'The fast App verdict still requires format, display glyph and wiring checks'
    for platform in ('linux', 'macos'):
        steps = jobs[f'test-{platform}']['steps']
        checked = next(
            step
            for step in steps
            if step.get('name') == 'Check assistant edits, controls and runtime lifetime'
        )
        ui = next(step for step in steps if step.get('name') == "Check the assistant's interface")
        # The suite runs in parts; the first one also runs the Python tests of the task.
        first, others = (
            re.search(
                rf'(?m)^ *{re.escape(part)}\) pixi run -e app --skip-deps (.+) ;;$', ui['run']
            )
            for part in ('1/*', '*')
        )
        assert (first and first[1], others and others[1]) == (
            'app-test-assistant-ui',
            'bash tools/ci/app-test-assistant-ui.sh build/app/app/edi_assistant_ui_tests',
        ), f'{platform} retains the required full assistant UI suite in its own parts'
        assert ui['env']['EDI_ASSISTANT_UI_PART'] == '${{ steps.shard.outputs.unit_part }}', (
            f'{platform} gives each part its own share of the assistant UI suite'
        )
        assert not ui.get('continue-on-error'), f'{platform} requires the assistant UI suite'
        # The commands stand in a list, and one that fails does not hold back the next ones.
        listed = checked['run'].partition('commands=(')[2].partition(')')[0]
        assert "'pixi run -e app --skip-deps app-test-assistant-lifetime'" in listed and (
            'run-each.sh "${commands[@]}" || status=1' in checked['run']
            and checked['run'].rstrip().endswith('exit "$status"')
            and not checked.get('continue-on-error')
        ), f'{platform} retains the required assistant lifetime checks in the other shard'
        assert 'steps.shard.outputs.assistant_ui' in ui['if'] and (
            "steps.apphost.outcome == 'success'" in ui['if']
        ), f'{platform} runs the UI suite after restoring its app executable'

    assert_full_mac_assistant_part(jobs, ui)


def assert_full_mac_assistant_part(jobs, ui):
    from tools.ci import ci_shard  # noqa: PLC0415 - inspect the actual planner

    full = ci_route(jobs, 'workflow_dispatch', bindings={'inputs.macos_full': True})
    bindings = full['bindings']
    cadence = bindings['needs.changes.outputs.macos_cadence']
    plan = ci_shard.plan(ci_shard.table(), 'macOS', cadence)
    # The assistant has three parts of its own: its interface, the shown and sequence cases of the
    # interface, and its project loads.
    own = ['assistant_ui', 'assistant_ui_long', 'assistant_load']
    dedicated = [part for part in plan if part['core_shard'] == 'none']
    assert len(plan) == 7 and dedicated == plan[4:], (
        'A full Mac run keeps four core parts and adds the three parts of the assistant'
    )
    assert [part['units'] for part in dedicated] == [[unit] for unit in own], (
        'Each of the three parts runs one unit of the assistant alone'
    )
    for unit in own:
        assert sum(unit in part['units'] for part in plan) == 1, (
            f'Every test of {unit} is owed by one Mac part'
        )
    assert all(part['app'] and not part['app_python'] for part in dedicated), (
        'These parts use the app artifact and leave general app tests to the other parts'
    )
    job = jobs['test-macos']
    assert job['timeout-minutes'] == int(job['env']['JOB_MINUTES']) == 240, (
        'The Mac app parts give the job and outcome recorder the same 240-minute budget'
    )
    switches = {
        **bindings,
        'runner.os': 'macOS',
        'env.APP_PLATFORM': 'macOS',
        'env.CI_CADENCE': cadence,
        'steps.shard.outputs.assistant_ui': 'true',
        'steps.shard.outputs.app': 'true',
        'steps.shard.outputs.app_tiers': 'false',
    }
    fetch = next(step for step in job['steps'] if step.get('id') == 'app-artifact')
    restore = next(step for step in job['steps'] if step.get('id') == 'apphost')
    assert not fetch.get('continue-on-error') and not restore.get('continue-on-error'), (
        'A part that cannot fetch or verify its app cannot report green'
    )
    assert active(
        fetch, 'workflow_dispatch', bindings=switches, outputs={('inputs', 'run'): 'true'}
    ), 'The interface part fetches its own platform artifact'
    assert active(
        restore,
        'workflow_dispatch',
        bindings=switches,
        outputs={
            ('app-artifact', 'outcome'): 'success',
            ('app-group-configure', 'outcome'): 'skipped',
        },
    ), 'The Mac part restores the app even without a general app-group configuration'
    assert active(
        ui, 'workflow_dispatch', bindings=switches, outputs={('apphost', 'outcome'): 'success'}
    ), 'The interface part runs the required assistant UI after restoring the app'
    assert (
        expression_value(
            ui['env']['EDI_ASSISTANT_UI_CASES'], 'workflow_dispatch', bindings=switches
        )
        == 'ordinary'
    ), 'The interface part of a full Mac run leaves the shown and sequence cases to their own part'
    long = next(
        step
        for step in job['steps']
        if step.get('name') == 'Check the shown and sequence assistant interface cases on macOS'
    )
    assert long['env']['EDI_ASSISTANT_UI_CASES'] == 'shown-sequence', (
        'The long part runs the cases that the interface part leaves out'
    )
    switches['steps.shard.outputs.assistant_ui_long'] = 'true'
    assert not long.get('continue-on-error') and active(
        long, 'workflow_dispatch', bindings=switches, outputs={('apphost', 'outcome'): 'success'}
    ), 'The long part runs its cases after restoring the app, and a failure counts'
