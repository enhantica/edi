"""Public workflow checks for the crysta job and SDK subject."""

import copy
import json
import runpy
import subprocess
from pathlib import Path

import yaml

from tests.fixtures.e09_t75_workflow import (
    active,
    crysta_macos_host,
    crysta_plan,
    expression_value,
    resolve_runner_matrix,
)

ROOT = Path(__file__).resolve().parents[3]
WORKFLOWS = ROOT / '.github/workflows'
SDK_CALL = './.github/workflows/crysta-sdk.yml'

# The accepted verification closure covers the harness and both installer manifests.
CRYSTA_INPUTS = {
    '.github',
    'tools/ci',
    'pixi.toml',
    'pixi.lock',
    'pyproject.toml',
    'tools/installer/pixi.toml',
    'tools/installer/pixi.lock',
    'cmake',
    'CMakeLists.txt',
    'conftest.py',
    'tools/testing',
    'tools/checks/python_surface_superset.py',
    'tests/conftest.py',
    'tests/model_calculation.py',
    'tests/fit-sites.yml',
    'tests/system/py/test_e02_fullprof_parity.py',
    'tests/system/py/test_c06_t6_fitting_corpus.py',
    'tests/fixtures',
    'lib/edi',
    'data',
}


def _workflow(name):
    path = WORKFLOWS / name
    assert path.is_file(), f'{name} must exist for the crysta job boundary'
    return yaml.load(path.read_text(encoding='utf-8'), Loader=yaml.BaseLoader)


def test_sdk_producer_is_called_with_one_explicit_crysta_subject(tmp_path, monkeypatch, capsys):
    sdk = _workflow('crysta-sdk.yml')['on']['workflow_call']
    subject = sdk.get('inputs', {}).get('crysta-sha', {})
    assert subject.get('required') == 'true' and subject.get('type') == 'string', (
        'The SDK workflow requires the caller to supply its crysta commit'
    )
    for publisher in ('ci.yml', 'pages.yml', 'installers.yml', 'coverage.yml'):
        jobs = _workflow(publisher)['jobs']
        dedicated = [job for job in jobs.values() if job.get('uses') == SDK_CALL]
        assert len(dedicated) == 1, f'{publisher} has one explicit SDK producer call'
        call = dedicated[0]
        assert call.get('with', {}).get('crysta-sha') and call.get('needs'), (
            f'{publisher} must pass the commit from its prerequisite pin job to the SDK producer'
        )
        if publisher != 'ci.yml':
            assert 'skip-macos' not in call['with'], (
                'Other SDK publishers keep their original platform obligations'
            )
    assert_macos_sdk_receipts(tmp_path, monkeypatch, capsys)


def receipt_tree(directory):
    """Make an unchanged descendant and a changed native input on real Git trees."""

    def git(*args):
        return subprocess.check_output(
            ['git', '-c', 'user.name=CI fixture', '-c', 'user.email=ci@example.invalid', *args],
            cwd=directory,
            text=True,
            timeout=5,
        ).strip()

    git('init', '-q')
    (directory / 'core').mkdir()
    native = directory / 'core/receipt.cpp'
    native.write_text('int receipt = 1;\n', encoding='utf-8')
    git('add', 'core')
    git('commit', '-qm', 'Passing inputs')
    base = git('rev-parse', 'HEAD')
    git('commit', '--allow-empty', '-qm', 'Unchanged inputs')
    head = git('rev-parse', 'HEAD')
    native.write_text('int receipt = 2;\n', encoding='utf-8')
    git('commit', '-qam', 'Changed native input')
    return base, head, git('rev-parse', 'HEAD')


def receipt_jobs(spec, base):
    jobs = {}
    for rule in spec['groups'].values():
        for name, steps in rule['steps'].items():
            job = jobs.setdefault(
                name,
                {
                    'name': name,
                    'run_id': 42,
                    'head_sha': base,
                    'run_attempt': 2,
                    'status': 'completed',
                    'conclusion': 'success',
                    'steps': [],
                },
            )
            job['steps'].extend({'name': step, 'conclusion': 'success'} for step in steps)
    build = 'build · macOS'
    app = 'test · macOS · 1/4'
    static = 'static · macOS · 1/2'
    assert {
        'Build the native code once (core-build, then edi_tests in the same tree)',
        'Build the app host, the test runner and the image comparator',
    } <= {step['name'] for step in jobs[build]['steps']}, (
        'A prior macOS build must prove both core and App binaries'
    )
    assert all(
        title in {step['name'] for step in jobs[job]['steps']}
        for job, title in (
            (app, "The app group's Python tests (tests/integration/app)"),
            (static, 'clang-tidy with the Clang Static Analyzer (zero findings)'),
        )
    ), 'Reuse receipts retain the App Python and static analysis obligations'
    return jobs


def assert_macos_sdk_receipts(tmp_path, monkeypatch, capsys):
    tools = ROOT / 'tools/ci'
    monkeypatch.syspath_prepend(str(tools))
    main = runpy.run_path(str(tools / 'macos_ci.py'))['main']
    planner = main.__globals__
    monkeypatch.setitem(planner['git'].__globals__, 'ROOT', tmp_path)
    base, head, changed = receipt_tree(tmp_path)
    prior = {
        'id': 42,
        'head_sha': base,
        'run_attempt': 2,
        'path': '.github/workflows/ci.yml',
        'updated_at': '2026-01-01T04:00:00Z',
    }
    jobs = receipt_jobs(json.loads((tools / 'macos-ci.json').read_text()), base)
    build = 'build · macOS'
    app = 'test · macOS · 1/4'
    static = 'static · macOS · 1/2'

    current = {'id': 99, 'created_at': '2026-01-02T03:00:00Z'}
    observed = {}

    def api(repo, token, path):
        assert repo == 'enhantica/edi' and token == 'fixture-token', (  # noqa: S105
            'The macOS planner must use the current repository and its Actions credential'
        )
        if path == 'actions/runs/99':
            return current
        if path == (
            'actions/workflows/ci.yml/runs?branch=dev&event=push'
            '&status=completed&per_page=100&page=1'
        ):
            return {'workflow_runs': observed['runs'], 'total_count': len(observed['runs'])}
        assert path == 'actions/runs/42/attempts/2/jobs?per_page=100&page=1', (
            'A macOS receipt must read jobs from the exact prior successful attempt'
        )
        return {'jobs': observed['jobs'], 'total_count': len(observed['jobs'])}

    monkeypatch.setitem(planner, 'api', api)
    for key, value in {
        'GITHUB_REPOSITORY': 'enhantica/edi',
        'GH_TOKEN': 'fixture-token',
        'GITHUB_RUN_ID': '99',
        'GITHUB_EVENT_NAME': 'push',
        'GITHUB_REF': 'refs/heads/dev',
    }.items():
        monkeypatch.setenv(key, value)
    for case, due in (
        ('verified', set()),
        ('no-prior-run', {'build', 'app', 'static'}),
        ('changed', {'build', 'app', 'static'}),
        ('wrong-attempt', {'build'}),
        ('wrong-head', {'build'}),
        ('failed-job', {'build'}),
        ('duplicate-job', {'build'}),
        ('marker-only', {'build', 'app', 'static'}),
        ('failed-app', {'build', 'app'}),
        ('missing-static', {'build', 'static'}),
    ):
        attempt = copy.deepcopy(jobs)
        if case == 'wrong-attempt':
            attempt[build]['run_attempt'] = 1
        elif case == 'wrong-head':
            attempt[build]['head_sha'] = head
        elif case == 'failed-job':
            attempt[build]['conclusion'] = 'failure'
        elif case == 'marker-only':
            for job in attempt.values():
                job['steps'] = [{'name': 'reuse marker', 'conclusion': 'success'}]
        elif case == 'failed-app':
            attempt[app]['steps'][0]['conclusion'] = 'failure'
        elif case == 'missing-static':
            attempt.pop(static)
        observed.update(
            runs=[] if case == 'no-prior-run' else [prior], jobs=list(attempt.values())
        )
        if case == 'duplicate-job':
            observed['jobs'].append(attempt[build])
        monkeypatch.setenv('GITHUB_SHA', changed if case == 'changed' else head)
        assert main() == 0, 'The planner must return a runnable macOS decision'
        outputs = dict(line.split('=', 1) for line in capsys.readouterr().out.splitlines())
        assert_macos_sdk_route(outputs, due, f'42/2 {base}')


def assert_macos_sdk_route(outputs, due, receipt):
    jobs = _workflow('ci.yml')['jobs']
    changes = jobs['changes']
    plan = next(step for step in changes['steps'] if step.get('id') == 'macos-plan')
    assert plan['run'] == 'python3 tools/ci/macos_ci.py >> "$GITHUB_OUTPUT"', (
        'The workflow publishes the receipt planner outputs used below'
    )
    step_outputs = {('macos-plan', key): val for key, val in outputs.items()}
    bindings = {
        'needs.changes.outputs.full': 'true',
        'needs.changes.outputs.crysta_checks': 'false',
    }
    for output in ('nightly_run', 'macos_build', 'macos_app', 'macos_static'):
        bindings[f'needs.changes.outputs.{output}'] = expression_value(
            changes['outputs'][output], 'push', outputs=step_outputs
        )
    for group, marker, consumers in (
        ('build', 'Reuse the unchanged macOS build', ('build-macos', 'sdk-macos')),
        ('app', 'Reuse the unchanged macOS App checks', ('test-macos',)),
        ('static', 'Reuse the unchanged macOS static checks', ('moc-macos', 'static-macos')),
    ):
        steps = [step for step in changes['steps'] if step.get('name') == marker]
        assert len(steps) == 1, 'Every reused macOS group has one named marker'
        step = steps[0]
        output = f'{group}_reuse'
        assert active(step, 'push', outputs=step_outputs) == (group not in due), (
            'A macOS group emits its reuse marker precisely when a prior pass covers it'
        )
        assert outputs.get(output) == (receipt if group not in due else None), (
            'Omission requires a receipt with the exact prior run, attempt and Git object'
        )
        assert step['env']['RECEIPT'] == '${{ steps.macos-plan.outputs.' + output + ' }}' and (
            '"$RECEIPT"' in step['run']
        ), 'The reuse marker publishes the receipt from its own group'
        for consumer in consumers:
            assert active(jobs[consumer], 'push', bindings=bindings) == (group in due), (
                'An owed macOS group runs its original job and a verified group runs its marker'
            )
    sdk = jobs['crysta-sdk']['with']['skip-macos']
    assert expression_value(sdk, 'push', bindings=bindings) == ('build' not in due), (
        'SDK omission requires prior coverage of the build and every edi macOS SDK consumer'
    )
    assert not expression_value(
        sdk,
        'push',
        bindings={
            **bindings,
            'needs.changes.outputs.crysta_checks': 'true',
        },
    ), 'An owed Crysta macOS check still requires the SDK producer platform'


def test_crysta_job_group_receives_subject_and_reports_it_in_each_job():
    workflow = _workflow('crysta.yml')
    subject = workflow['on']['workflow_call'].get('inputs', {}).get('crysta-sha', {})
    assert subject.get('required') == 'true' and subject.get('type') == 'string', (
        'The reusable crysta gate cannot choose a different implicit pin'
    )
    jobs = workflow['jobs']
    tests = [
        job
        for key, job in jobs.items()
        if key != 'plan' and 'runs-on' in job and not job.get('name', '').startswith('crysta SDK')
    ]
    planner = next(step for step in jobs['plan']['steps'] if step.get('id') == 'plan')
    assert planner['env'].get('SHA') == '${{ inputs.crysta-sha }}', (
        'The planner validates the same explicit crysta commit that its jobs receive'
    )
    assert tests, 'The reusable workflow must execute the migrated crysta gates'
    for job in tests:
        steps = job.get('steps', [])
        named = [n for n, s in enumerate(steps) if s.get('name') == 'The crysta commit under test']
        assert len(named) == 1, f'Each crysta job has one subject witness step: {job.get("name")}'
        gates = [n for n, step in enumerate(steps) if 'pixi run' in step.get('run', '')]
        assert not gates or named[0] < min(gates), (
            f'{job.get("name")} emits the subject before executing a pixi gate'
        )

    for platform, runner in (('Linux', 'ubuntu-'), ('macOS', 'macos-')):
        qualifiers = [
            job
            for job in tests
            if any(step.get('name') == 'warnings-as-errors build' for step in job['steps'])
        ]
        assert len(qualifiers) == 1, (
            f'Crysta requires exactly one warnings-as-errors producer for {platform}'
        )
        qualification = resolve_runner_matrix(
            qualifiers[0], jobs['plan'], bindings={'inputs.linux-only': False}
        )
        legs = qualification['strategy']['matrix']['include']
        assert [row['platform'] for row in legs if row['runner'].startswith(runner)] == [
            platform
        ], f'Crysta qualifies each {platform} build once'
        assert qualification.get('continue-on-error') in {
            None,
            'false',
        }, f'The crysta {platform} qualification retains red conclusions'
        assert qualification['strategy']['fail-fast'] == 'false', (
            'Crysta build failures leave the other platform available to report'
        )
        titles = {'warnings-as-errors build'}
        if platform == 'Linux':
            titles.add('Runtime-manifest equality audit')
        for title in titles:
            steps = [step for step in qualification['steps'] if step.get('name') == title]
            assert len(steps) == 1 and steps[0].get('continue-on-error') in {None, 'false'}, (
                f'Crysta {platform} retains one required {title} operation'
            )
            assert not any(
                other is not qualifiers[0]
                and any(step.get('name') == title for step in other['steps'])
                and (
                    title != 'warnings-as-errors build' or str(other['runs-on']).startswith(runner)
                )
                for other in tests
            ), f'Crysta {platform} owns each ordinary {title} operation in its platform job'

    for key, title in (
        ('tidy', 'clang-tidy'),
        ('python', 'Hidden numerical suite (Python tiers)'),
    ):
        owners = [
            ident
            for ident, job in jobs.items()
            if any(
                step.get('name') == title
                and active(
                    step,
                    'push',
                    bindings={'needs.plan.outputs.skip': 'false', 'matrix.platform': 'Linux'},
                )
                for step in job.get('steps', [])
            )
        ]
        assert owners == [key] and jobs[key].get('continue-on-error') in {None, 'false'}, (
            f'Crysta runs {title} as a separate gating Linux job'
        )
    assert_crysta_macos_cadence(jobs)


def assert_crysta_macos_cadence(jobs):
    matrices = {
        'full-macos': 'macos_full',
        'asan': 'asan',
        'performance': 'performance',
    }
    planner = jobs['plan']
    for key, output in matrices.items():
        assert (
            jobs[key]['strategy']['matrix']['include']
            == ('${{ fromJSON(needs.plan.outputs.' + output + ') }}')
            and planner['outputs'][output] == '${{ steps.plan.outputs.' + output + ' }}'
        ), 'Each Crysta job consumes the cadence-aware matrix emitted by the actual planner'
        assert jobs[key]['strategy']['fail-fast'] == 'false', (
            'Every Crysta cadence matrix keeps running its independent checks after a red'
        )
    assert crysta_macos_host(jobs['full-macos']['runs-on']) == 'macos-15', (
        'Crysta macOS full checks preserve their hosted runner fallback'
    )
    assert (
        jobs['full-macos']['name']
        == ("full · macOS · ${{ matrix.check || format('{0} {1}', matrix.group, matrix.shard) }}")
        and jobs['asan']['name'] == '${{ matrix.name }}'
    ), 'The narrower cadence preserves the published macOS job names'
    assert_crysta_run_cadence(jobs)

    unchanged = crysta_plan(
        planner,
        ROOT,
        event='push',
        ref='refs/heads/dev',
        inputs={'${{ steps.inputs.outputs.run }}': 'false'},
    )
    assert unchanged['skip'] == 'true', 'An unchanged Crysta dev plan publishes its marker route'
    bindings = {f'needs.plan.outputs.{key}': raw for key, raw in unchanged.items()}
    for key in ('checks', *matrices):
        steps = jobs[key]['steps']
        assert active(steps[0], 'push', bindings=bindings) and not steps[0].get('uses'), (
            'An unchanged Crysta plan reaches the existing marker'
        )
        assert 'did not change' in steps[0]['run'], (
            'The marker identifies why the Crysta checks did not execute'
        )
        assert all(
            not active(
                step,
                'push',
                bindings={
                    **bindings,
                    'matrix.check': 'cpp',
                    'matrix.shard': '',
                    'matrix.platform': 'macOS',
                    'matrix.part': '',
                    'runner.environment': 'github-hosted',
                    'env.CRYSTA_SOURCE_LINE_LIST': '',
                    'inputs.diagnostic': False,
                    'steps.ccache.outcome': 'skipped',
                    'github.run_attempt': '1',
                },
            )
            for step in steps[1:]
        ), 'An unchanged Crysta group executes only its marker'


def crysta_cadence_cases():
    dev = 'refs/heads/dev'
    main = 'refs/heads/main'
    merge = 'refs/pull/42/merge'
    final = 'checks tidy python-full edi-verification cpp-full cppcheck asan release performance'
    main_push = 'checks tidy python-full cpp-full cppcheck asan release performance coverage'
    release = f'{final} coverage seeded'
    nightly = f'{release} full-macos'
    probe = f'{nightly} python wheels'
    all_groups = ('nightly', 'others')
    return (
        ('pull_request', merge, '', final, ('others',), False),
        ('push', dev, '', main_push, (), True),
        ('push', main, '', main_push, (), True),
        ('pull_request', merge, 'release', release, all_groups, True),
        ('push', main, 'release', release, all_groups, True),
        ('workflow_dispatch', dev, 'release', nightly, all_groups, True),
        ('schedule', main, '', nightly, all_groups, True),
        ('workflow_dispatch', dev, 'probe', probe, all_groups, False),
    )


def assert_crysta_run_cadence(jobs):
    for event, ref, requested, rows, macos_groups, macos_performance in crysta_cadence_cases():
        scenario = f'{event} on {ref} (set={requested or "default"})'
        if requested == 'release':
            full_call = _workflow('ci.yml')['jobs']['crysta']
            caller = {
                'needs.changes.outputs.mode': 'full',
                'needs.changes.outputs.fast_crysta': 'false',
                'inputs.scheduled': ref == 'refs/heads/dev',
            }
            actual_set = expression_value(
                full_call['with']['set'], event, ref=ref, bindings=caller
            )
            assert active(full_call, event, ref, bindings=caller) and actual_set == requested, (
                f'{scenario} must call the Crysta release planner from edi full CI'
            )
        settings = {'${{ inputs.set }}': requested}
        if event == 'pull_request':
            settings['${{ github.base_ref }}'] = 'main'
        plan = crysta_plan(jobs['plan'], ROOT, event=event, ref=ref, inputs=settings)
        expected_rows = set(rows.split())
        assert_crysta_selected_jobs(jobs, event, ref, plan, expected_rows, scenario)
        assert_crysta_cadence_matrices(
            plan,
            'seeded' in expected_rows,
            macos_groups,
            macos_performance,
            requested == 'probe',
            scenario,
        )


def assert_crysta_selected_jobs(jobs, event, ref, plan, expected_rows, scenario):
    bindings = {f'needs.plan.outputs.{key}': raw for key, raw in plan.items()}
    assert sorted(json.loads(plan['rows'])) == sorted(expected_rows), (
        f'{scenario} must select exactly the prescribed Crysta rows, once each'
    )
    expected_jobs = (expected_rows - {'seeded'}) | {'plan', 'python-full-cache'}
    assert {
        key for key, job in jobs.items() if active(job, event, ref, bindings=bindings)
    } == expected_jobs, f'{scenario} must reach every selected Crysta job and its cache producer'
    checks = resolve_runner_matrix(
        jobs['checks'], jobs['plan'], event=event, bindings={'inputs.linux-only': False}
    )
    assert [
        (row['platform'], row['runner']) for row in checks['strategy']['matrix']['include']
    ] == [('Linux', 'ubuntu-24.04'), ('macOS', 'macos-15')], (
        f'{scenario} must keep the Linux and macOS platform checks'
    )
    if 'full-macos' in expected_jobs:
        assert_crysta_macos_steps(jobs['full-macos'], event, ref, bindings)


def assert_crysta_cadence_matrices(plan, seeded, macos_groups, macos_performance, probe, scenario):
    counts = json.loads((ROOT / 'tools/ci/ci-shards.json').read_text())['crysta_python_full']
    seeded_checks = ['seeded'] if seeded else []
    assert json.loads(plan['linux_native']) == ['cpp', 'scalar', 'lto', *seeded_checks], (
        f'{scenario} must keep every Linux native check'
    )
    for platform, output, groups, native in (
        ('Linux', 'python_full', ('nightly', 'others') if seeded else ('others',), []),
        ('macOS', 'macos_full', macos_groups, ['cpp', 'lto', *seeded_checks]),
    ):
        assert json.loads(plan[output]) == [
            {
                'group': group,
                'select': 'nightly' if group == 'nightly' else '!nightly',
                'shard': f'{part}/{counts[platform][group]}',
            }
            for group in groups
            for part in range(1, counts[platform][group] + 1)
        ] + [{'check': check} for check in native], (
            f'{scenario} must preserve the exact {platform} matrix for {output}'
        )
    assert [(row['name'], row['runner'], row['task']) for row in json.loads(plan['asan'])] == [
        ('asan · Linux', 'ubuntu-24.04', 'cpp-asan'),
        ('asan pool · Linux', 'ubuntu-24.04', 'cpp-asan-pool'),
    ] + ([('asan · macOS', 'macos-15', 'cpp-asan')] if macos_groups else []), (
        f'{scenario} must keep both Linux ASan checks and the macOS check in the full sets'
    )
    parts = [str(part) for part in range(1, 11)] if probe else ['']
    assert json.loads(plan['performance']) == [
        {'platform': 'Linux', 'runner': 'ubuntu-24.04', 'part': part} for part in parts
    ] + ([{'platform': 'macOS', 'runner': 'macos-15', 'part': ''}] if macos_performance else []), (
        f'{scenario} must keep the exact Linux and macOS performance rows'
    )


def assert_crysta_macos_steps(job, event, ref, bindings):
    gates = {
        'Hidden numerical suite (cpp surface)': ('cpp-test-merge', {'matrix.check': 'cpp'}),
        'LTO correctness (-DCRYSTA_LTO=ON byte-identical build + parity)': (
            '_lto_correctness.sh',
            {'matrix.check': 'lto'},
        ),
        'Hidden numerical suite with coverage (Python tiers)': (
            'suite-coverage',
            {'matrix.shard': '1/6'},
        ),
    }
    for name, (command, row) in gates.items():
        matches = [step for step in job['steps'] if step.get('name') == name]
        assert len(matches) == 1 and command in matches[0]['run'], (
            'MacOS preserves the required C++, LTO and coverage commands'
        )
        step = matches[0]
        assert not step.get('continue-on-error') or step['continue-on-error'] == 'false', (
            'Crysta macOS checks keep their gating failure conclusions'
        )
        assert active(
            step, event, ref, bindings={**bindings, 'matrix.check': '', 'matrix.shard': '', **row}
        ), 'Each macOS gate runs on its actual matching matrix row'
        assert not active(
            step, event, ref, bindings={**bindings, 'matrix.check': 'seeded', 'matrix.shard': ''}
        ), 'Each macOS gate is excluded from an unrelated matrix row'


def test_skip_input_covers_files_the_edi_verification_reads():
    path = ROOT / 'tools/ci/crysta-inputs.txt'
    assert path.is_file(), 'The skip boundary needs a committed closed verification input list'
    entries = [
        line.strip()
        for line in path.read_text(encoding='utf-8').splitlines()
        if line.strip() and not line.lstrip().startswith('#')
    ]
    assert len(entries) == len(set(entries)) and set(entries) == CRYSTA_INPUTS, (
        'The skip list must preserve the reviewed verification and workflow inputs exactly'
    )


def test_diagnostic_dispatch_is_a_distinct_non_pin_workflow():
    workflow = _workflow('crysta-diagnostic.yml')
    trigger = workflow['on']
    assert set(trigger) == {'workflow_dispatch'}, (
        'The diagnostic crysta workflow runs manually outside pull request and main evidence'
    )
    assert {'crysta-sha', 'set'} <= set(trigger['workflow_dispatch']['inputs']), (
        'Dispatch accepts a subject distinct from the pin and the requested gate set'
    )
    calls = [
        spec
        for spec in workflow['jobs'].values()
        if spec.get('uses') in {SDK_CALL, './.github/workflows/crysta.yml'}
    ]
    subject = workflow['jobs']['subject']
    assert subject['outputs']['sha'] == '${{ steps.subject.outputs.sha }}', (
        'The diagnostic subject publishes the commit it verified'
    )
    checked = next(step for step in subject['steps'] if step.get('id') == 'subject')
    assert checked.get('env', {}).get('SHA') == '${{ inputs.crysta-sha }}', (
        'The diagnostic subject receives the manually supplied commit'
    )
    assert 'git/commits/$SHA' in checked.get('run', '') and 'sha=$SHA' in checked['run'], (
        'The diagnostic subject checks and forwards the same commit'
    )
    assert calls and all(
        spec.get('with', {}).get('crysta-sha') == '${{ needs.subject.outputs.sha }}'
        and (spec.get('needs') == 'subject' or 'subject' in spec.get('needs', []))
        for spec in calls
    ), 'Each diagnostic workflow call waits for and forwards the manually supplied commit'
