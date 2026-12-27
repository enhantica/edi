"""Check the pin owner and the archive-only workflow boundary."""

import json
import os
import subprocess
import sys
from pathlib import Path

import yaml

from tests.fixtures.e09_t75_workflow import (
    active,
    crysta_plan,
    expression_value,
    resolve_runner_matrix,
)
from tools.ci import crysta_parts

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
    for name in ('tidy', 'python-full', 'avx512'):
        assert active(jobs[name], 'workflow_dispatch', bindings={'inputs.linux': True}), (
            f'{name} must remain a gating job of a Linux pin'
        )
        assert not active(jobs[name], 'workflow_dispatch', bindings={'inputs.linux': False}), (
            f'{name} cannot run in a wheels-only qualification'
        )
    plan = crysta_plan(jobs['plan'], ROOT, event='workflow_dispatch', ref='refs/heads/dev')
    assert {row['group'] for row in json.loads(plan['python_full'])} == {'nightly', 'others'}, (
        'The full Linux plan must keep both Python cohorts'
    )
    assert {row.get('check') for row in json.loads(plan['macos_full'])} >= {'cpp', 'lto'}, (
        'The macOS plan must retain the C++ and LTO checks alongside Python'
    )
    _check_full_pin_performance_baseline(jobs)


def test_skip_input_covers_files_the_edi_verification_reads(tmp_path, monkeypatch, capsys):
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
    tool = tmp_path / 'tools/ci/crysta_parts.py'
    tool.parent.mkdir(parents=True)
    receipt = tmp_path / 'parts-call.json'
    tool.write_text(
        'import json, os, sys\n'
        'from pathlib import Path\n'
        'Path("parts-call.json").write_text(json.dumps(sys.argv[1:]))\n'
        'sys.exit(int(os.environ["CHECKER_STATUS"]))\n'
    )

    def qualify(scope, sdk, suite, checker_status=0):
        receipt.unlink(missing_ok=True)
        return subprocess.run(
            ['bash', '-e', '-c', proof['run']],
            cwd=tmp_path,
            env={
                'PATH': os.environ['PATH'],
                'SDK': sdk,
                'SUITE': suite,
                'SET': scope,
                'RUNNER_TEMP': str(tmp_path),
                'CHECKER_STATUS': str(checker_status),
            },
            capture_output=True,
            check=False,
            timeout=3,
        )

    for scope in ('linux', 'full'):
        for sdk, suite in (('success', 'success'), ('failure', 'success'), ('success', 'skipped')):
            checked = qualify(scope, sdk, suite)
            allowed = sdk == 'success' and (scope == 'linux' or suite == 'success')
            assert (checked.returncode == 0) is allowed, (
                'Archives are required for every set; only the Linux set may defer a suite failure'
            )
            if allowed:
                assert json.loads(receipt.read_text()) == [
                    '--set',
                    scope,
                    '--out',
                    str(tmp_path / 'parts'),
                ], 'An eligible run must hand its scope and output to the parts checker'
            else:
                assert not receipt.exists(), 'An ineligible run stops before checking the parts'
    checked = qualify('linux', 'success', 'failure', checker_status=23)
    assert receipt.is_file() and checked.returncode == 23, (
        'A Linux qualification must fail when its required parts checker fails'
    )
    _check_required_linux_parts(monkeypatch, capsys, tmp_path)


def _check_required_linux_parts(monkeypatch, capsys, tmp_path):
    roster = json.loads((ROOT / 'tools/ci/ci-shards.json').read_text())['crysta_python_full'][
        'Linux'
    ]
    jobs, artifacts, logged = [], [], {}
    for cohort, count in roster.items():
        for part in range(1, count + 1):
            job_id = len(jobs) + 1
            name = f'crysta / python full · Linux · {cohort} {part}/{count}'
            record = f'crysta-python-outcomes-{cohort}-{part}-{count}'
            jobs.append({
                'id': job_id,
                'name': name,
                'run_attempt': 1,
                'status': 'completed',
                'conclusion': 'success' if cohort != 'nightly' else 'failure',
            })
            if cohort == 'nightly':
                logged[job_id] = {}
            else:
                artifacts.append({'id': job_id, 'name': record})
                logged[job_id] = {job_id: record}
    required = next(job for job in jobs if ' · others ' in job['name'])
    monkeypatch.setenv('GITHUB_REPOSITORY', 'fixture/edi')
    monkeypatch.setenv('GITHUB_RUN_ID', '1')
    monkeypatch.setattr(crysta_parts, 'uploads', lambda _repo, job: logged[job['id']])
    out = tmp_path / 'checked'
    monkeypatch.setattr(sys, 'argv', ['crysta_parts.py', '--set', 'linux', '--out', str(out)])
    for missing in (False, True):
        # Nightly red jobs are allowed in both witnesses. Each other job supplies its own record.
        observed = [
            {**job, 'conclusion': 'failure'} if job is required else job
            for job in jobs
            if not (missing and job is required)
        ]
        monkeypatch.setattr(
            crysta_parts,
            'api',
            lambda _path, key, current=observed: current if key == 'jobs' else artifacts,
        )
        assert crysta_parts.main() == 1, (
            'The real Linux parts checker must reject a red or missing non-nightly part'
        )
        reason = 'did not run' if missing else 'is completed/failure'
        assert f'{required["name"]} {reason}' in capsys.readouterr().err, (
            'The checker attributes the refusal to the exact required part'
        )
        assert not (out / 'parts.json').exists(), (
            'The rejected run cannot leave a qualification receipt'
        )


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
    for scope in ('linux', 'full', 'wheels'):
        bindings = {'needs.pin.outputs.set': scope}
        assert expression_value(
            sdk['with']['linux-only'], 'workflow_dispatch', bindings=bindings
        ) is (scope == 'linux'), 'Only a Linux qualification chooses the limited archive set'
        for existing in ('false', 'true'):
            suite_bindings = {**bindings, 'needs.pin.outputs.existing': existing}
            observed = {
                option: expression_value(value, 'workflow_dispatch', bindings=suite_bindings)
                for option, value in suite['with'].items()
                if option != 'crysta-sha'
            }
            assert observed == {
                'existing': existing == 'true',
                'linux': scope != 'wheels',
                'macos': scope == 'full',
                'wheels': scope == 'wheels',
            }, 'Each dispatch selects its scope and whether to reuse the existing Crysta run'
