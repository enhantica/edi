"""Check the pin owner and the archive-only workflow boundary."""

import itertools
import json
import os
import subprocess
from pathlib import Path

import yaml

from tests.fixtures.e09_t75_workflow import (
    active,
    crysta_plan,
    expression_value,
    resolve_runner_matrix,
)

ROOT = Path(__file__).resolve().parents[3]
WORKFLOWS = ROOT / '.github/workflows'
SDK_CALL = './.github/workflows/crysta-sdk.yml'
TEST_CALL = './.github/workflows/crysta.yml'
ARCHIVE_CALL = './.github/workflows/crysta-archives.yml'


def _workflow(name):
    return yaml.load((WORKFLOWS / name).read_text(encoding='utf-8'), Loader=yaml.BaseLoader)


def _check_full_pin_performance_baseline(jobs):
    release = '31d0f0950d764af3b774997b8c664409941e3f6a'
    event = 'workflow_dispatch'
    scope = {'inputs.linux': True, 'inputs.macos': True}
    performance = resolve_runner_matrix(
        jobs['performance'], jobs['plan'], event=event, bindings=scope
    )
    source = next(step for step in performance['steps'] if 'base' in step.get('with', {}))
    gate = next(
        step for step in performance['steps'] if step.get('name') == 'A/B performance gate'
    )
    pairs = performance['strategy']['matrix']['include']
    assert {row['platform'] for row in pairs} == {'Linux', 'macOS'}, (
        'Full pin qualification must run the same A/B comparison on Linux and macOS'
    )
    for row in pairs:
        context = {**scope, 'matrix.part': row.get('part', '')}
        assert active(source, event, bindings=context), (
            f'{row["platform"]} must fetch the comparison engine'
        )
        assert active(gate, event, bindings=context), f'{row["platform"]} must run the A/B step'
        base = source['with']['base']
        selected = (
            expression_value(base, event, bindings=context) if base.startswith('${{') else base
        )
        assert selected == release, (
            f'{row["platform"]} must use the exact Crysta 26.18 source for this comparison'
        )
    assert 'tools/bench/ab_perf.py' in gate['run'] and '$CRYSTA_BASE_SRC' in gate['run'], (
        'The existing A/B harness must consume the workflow-selected baseline source'
    )
    checkout = os.environ.get('CRYSTA_SRC')
    if checkout and Path(checkout, '.git').exists():
        git = ['git', '-C', checkout]
        main = 'refs/remotes/origin/main'
        shallow = subprocess.check_output(
            [*git, 'rev-parse', '--is-shallow-repository'], text=True
        ).strip()
        if (
            shallow == 'false'
            and subprocess.run(
                [*git, 'show-ref', '--verify', '--quiet', main], check=False
            ).returncode
            == 0
        ):
            ancestry = subprocess.run(
                [*git, 'merge-base', '--is-ancestor', release, main], check=False
            )
            assert ancestry.returncode == 0, (
                'The Crysta 26.18 performance baseline must be reachable from Crysta main'
            )


def test_sdk_producer_is_called_with_one_explicit_crysta_subject():
    workflow = _workflow('crysta-sdk.yml')
    subject = workflow['on']['workflow_call']['inputs']['crysta-sha']
    assert subject['required'] == 'true' and subject['type'] == 'string', (
        'The SDK workflow requires the exact source commit'
    )
    calls = {
        (path.name, key): job
        for path in WORKFLOWS.glob('*.yml')
        for key, job in _workflow(path.name).get('jobs', {}).items()
        if job.get('uses') in {SDK_CALL, TEST_CALL}
    }
    assert set(calls) == {('crysta-pin.yml', 'crysta-sdk'), ('crysta-pin.yml', 'crysta')}, (
        'Only the pin owner may call the SDK build or Crysta test workflow'
    )
    for job in calls.values():
        assert job['needs'] == 'pin' and job['with']['crysta-sha'] == (
            '${{ needs.pin.outputs.sha }}'
        ), 'Both producer calls must use the single pin job subject'
    for name in ('ci.yml', 'pages.yml', 'installers.yml', 'coverage.yml'):
        job = _workflow(name)['jobs']['crysta-sdk']
        assert job.get('uses') == ARCHIVE_CALL, f'{name} may consume only published archives'
        parent = 'changes' if name == 'ci.yml' else 'pin'
        output = 'crysta_sha' if name == 'ci.yml' else 'sha'
        assert job.get('needs') == parent and job['with']['crysta-sha'] == (
            '${{ needs.' + parent + '.outputs.' + output + ' }}'
        ), f'{name} passes the selected commit without consulting a second pin'


def test_crysta_job_group_receives_subject_and_reports_it_in_each_job():
    workflow = _workflow('crysta.yml')
    subject = workflow['on']['workflow_call']['inputs']['crysta-sha']
    assert subject['required'] == 'true' and subject['type'] == 'string', (
        'The test workflow requires the same source commit as SDK production'
    )
    jobs = workflow['jobs']
    planner = next(step for step in jobs['plan']['steps'] if step.get('id') == 'plan')
    assert planner['env'] == {'SHA': '${{ inputs.crysta-sha }}'}, (
        'The planner validates the explicit Crysta commit'
    )
    for key, job in jobs.items():
        if key == 'plan':
            continue
        steps = job['steps']
        witness = [
            i for i, step in enumerate(steps) if step.get('name') == 'The crysta commit under test'
        ]
        gates = [
            i
            for i, step in enumerate(steps)
            if 'pixi run' in step.get('run', '') and 'wasm-toolchain' not in step.get('run', '')
        ]
        assert len(witness) == 1 and (not gates or witness[0] < min(gates)), (
            f'{key} must name the tested commit before running a gate'
        )

    for macos in (False, True):
        bindings = {'inputs.linux': True, 'inputs.macos': macos}
        checks = resolve_runner_matrix(jobs['checks'], jobs['plan'], bindings=bindings)
        platforms = [row['platform'] for row in checks['strategy']['matrix']['include']]
        assert platforms == (['Linux', 'macOS'] if macos else ['Linux']), (
            'The selected pin scope qualifies each requested platform once'
        )
        assert any(step.get('name') == 'warnings-as-errors build' for step in checks['steps']), (
            'Each selected platform retains its warnings-as-errors build'
        )
        assert active(jobs['full-macos'], 'workflow_dispatch', bindings=bindings) is macos, (
            'The full macOS suite follows the pin owner scope'
        )
    for name in ('tidy', 'python-full', 'python-full-nightly', 'avx512'):
        assert active(jobs[name], 'workflow_dispatch', bindings={'inputs.linux': True}), (
            f'{name} must remain a gating job of a Linux pin'
        )
        assert not active(jobs[name], 'workflow_dispatch', bindings={'inputs.linux': False}), (
            f'{name} cannot run in a wheels-only qualification'
        )
    plan = crysta_plan(jobs['plan'], ROOT, event='workflow_dispatch', ref='refs/heads/dev')
    for output, cohort in (('python_full', 'others'), ('python_nightly', 'nightly')):
        assert {row['group'] for row in json.loads(plan[output])} == {cohort}, (
            'The full Linux plan must keep both Python cohorts, each in its own job'
        )
    assert {row.get('check') for row in json.loads(plan['macos_full'])} >= {'cpp', 'lto'}, (
        'The macOS plan must retain the C++ and LTO checks alongside Python'
    )
    _check_full_pin_performance_baseline(jobs)


def test_skip_input_covers_files_the_edi_verification_reads(tmp_path):
    jobs = _workflow('crysta-pin.yml')['jobs']
    qualification = jobs['qualification']
    assert set(qualification['needs']) == {'pin', 'crysta-sdk', 'crysta'}, (
        'Pin qualification must depend on both archives and the Crysta test suite'
    )
    pin = jobs['pin']
    read = next(step for step in pin['steps'] if step.get('id') == 'commit')
    assert 'tools/ci/crysta_sdk.py pins pixi.toml' in read['run'], (
        'An ordinary qualification reads the same committed pin as the consumers'
    )
    assert pin['outputs']['run'] == '${{ steps.state.outputs.run }}', (
        'The owner records whether this exact pin needs qualification'
    )
    for need in ('crysta-sdk', 'crysta'):
        assert not active(
            jobs[need],
            'push',
            bindings={
                'needs.pin.outputs.run': 'false',
                'needs.pin.outputs.set': 'full',
            },
        ), f'An already qualified pin must not repeat {need}'
    proof = next(
        step
        for step in qualification['steps']
        if step.get('name') == ('Every archive was built and every job passed')
    )
    # The part reader judges every job of the run by itself; its own verdict is the last word.
    reader = tmp_path / 'python3'
    reader.write_text('#!/bin/sh\necho "$*" >>"$READ"\nexit "$PARTS"\n', encoding='utf-8')
    reader.chmod(0o755)
    for scope, sdk, suite, parts, qualifies in (
        ('full', 'success', 'success', 0, True),
        ('full', 'failure', 'success', 0, False),
        ('full', 'success', 'failure', 0, False),
        ('full', 'success', 'skipped', 0, False),
        ('full', 'success', 'success', 1, False),
        ('linux', 'success', 'success', 0, True),
        ('linux', 'success', 'failure', 0, True),  # a red nightly part the reader set aside
        ('linux', 'success', 'failure', 1, False),
        ('linux', 'failure', 'success', 0, False),
    ):
        read = tmp_path / 'read'
        read.write_text('', encoding='utf-8')
        checked = subprocess.run(
            ['bash', '-e', '-c', proof['run']],
            env={
                'PATH': f'{tmp_path}{os.pathsep}{os.defpath}',
                'READ': str(read),
                'PARTS': str(parts),
                'RUNNER_TEMP': str(tmp_path),
                'SET': scope,
                'SDK': sdk,
                'SUITE': suite,
            },
            capture_output=True,
            check=False,
            timeout=3,
        )
        assert (checked.returncode == 0) is qualifies, (
            f'A {scope} set with archives {sdk}, suite {suite} and part verdict {parts} '
            'must qualify only when nothing but a set-aside nightly part is red'
        )
        if qualifies:
            assert read.read_text(encoding='utf-8').splitlines() == [
                f'tools/ci/crysta_parts.py --set {scope} --out {tmp_path}/parts'
            ], 'Every qualification must read the outcome of each part of its own set'


def test_diagnostic_dispatch_is_a_distinct_non_pin_workflow():
    workflow = _workflow('crysta-pin.yml')
    dispatch = workflow['on']['workflow_dispatch']['inputs']
    assert {'crysta-sha', 'set', 'again'} <= dispatch.keys(), (
        'A diagnostic dispatch needs an explicit commit, scope and repeat control'
    )
    jobs = workflow['jobs']
    step = next(step for step in jobs['pin']['steps'] if step.get('id') == 'commit')
    checked = next(s for s in jobs['pin']['steps'] if 'git/commits/$SHA' in s.get('run', ''))
    assert step['env']['ASKED'] == '${{ inputs.crysta-sha }}' and checked['env']['SHA'] == (
        '${{ steps.commit.outputs.sha }}'
    ), 'The pin owner proves the manually supplied commit exists before using it'
    sdk, suite = jobs['crysta-sdk'], jobs['crysta']
    for scope, existing in itertools.product(('linux', 'full', 'wheels'), ('true', 'false')):
        bindings = {'needs.pin.outputs.set': scope, 'needs.pin.outputs.existing': existing}
        assert expression_value(
            sdk['with']['linux-only'], 'workflow_dispatch', bindings=bindings
        ) is (scope == 'linux'), 'Only a Linux qualification chooses the limited archive set'
        observed = {
            option: expression_value(value, 'workflow_dispatch', bindings=bindings)
            for option, value in suite['with'].items()
            if option != 'crysta-sha'
        }
        assert observed == {
            'existing': existing == 'true',
            'linux': scope != 'wheels',
            'macos': scope == 'full',
            'wheels': scope == 'wheels',
        }, 'Each dispatch selects its exact test scope and passes on an earlier pin'
