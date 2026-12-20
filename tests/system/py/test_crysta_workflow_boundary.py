"""Public workflow checks for the crysta job and SDK subject."""

import hashlib
import io
import json
import os
import shlex
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path

import yaml

from tests.fixtures.e09_t75_workflow import (
    active,
    crysta_macos_host,
    crysta_plan,
    expression_value,
    resolve_runner_matrix,
)
from tests.fixtures.fast_ci.workflow import needs
from tests.fixtures.native_process import environment_bash
from tests.fixtures.public_artifact_contract import CRYSTA_SDK_ARTIFACT
from tools.ci import crysta_sdk_wait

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


def test_release_performance_compares_both_platforms_with_crysta_26_18():
    release = '31d0f0950d764af3b774997b8c664409941e3f6a'
    jobs = _workflow('crysta.yml')['jobs']
    plan = crysta_plan(
        jobs['plan'],
        ROOT,
        event='push',
        ref='refs/heads/main',
        inputs={'${{ inputs.set }}': 'release'},
    )
    performance = jobs['performance']
    source = next(step for step in performance['steps'] if 'base' in step.get('with', {}))
    gate = next(
        step for step in performance['steps'] if step.get('name') == 'A/B performance gate'
    )
    pairs = [row for row in json.loads(plan['performance']) if not row['part']]
    assert {row['platform'] for row in pairs} == {'Linux', 'macOS'}, (
        'The release planner must run the same A/B comparison on Linux and macOS'
    )
    for row in pairs:
        context = {'matrix.part': row['part'], 'needs.plan.outputs.skip': plan['skip']}
        assert active(source, 'push', bindings=context), (
            f'{row["platform"]} must fetch the comparison engine'
        )
        assert active(gate, 'push', bindings=context), f'{row["platform"]} must run the A/B step'
        base = source['with']['base']
        selected = (
            expression_value(base, 'push', bindings=context) if base.startswith('${{') else base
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


def test_sdk_producer_is_called_with_one_explicit_crysta_subject(tmp_path, monkeypatch):
    workflow = _workflow('crysta-sdk.yml')
    call = workflow['on']['workflow_call']
    subject = call.get('inputs', {}).get('crysta-sha', {})
    assert subject.get('required') == 'true' and subject.get('type') == 'string', (
        'The SDK workflow requires the caller to supply its crysta commit'
    )
    jobs = _workflow('ci.yml')['jobs']
    producer = workflow['jobs']
    assert_sdk_callers_use_the_pin(jobs)
    sha = assert_sdk_resolves_subject(call, producer, tmp_path)
    assert_sdk_reuse(producer['build'], tmp_path, sha)
    assert_platform_sdk_readiness(jobs, producer, monkeypatch)


def assert_sdk_callers_use_the_pin(ci_jobs):
    for publisher, jobs, pin_job, output, step_id in (
        ('ci.yml', ci_jobs, 'changes', 'crysta_sha', 'crysta-source'),
        *(
            (name, _workflow(name)['jobs'], 'pin', 'sha', 'pin')
            for name in ('pages.yml', 'installers.yml', 'coverage.yml')
        ),
    ):
        dedicated = [job for job in jobs.values() if job.get('uses') == SDK_CALL]
        assert len(dedicated) == 1, f'{publisher} has one explicit SDK producer call'
        call = dedicated[0]
        assert pin_job in needs(call) and call['with'].get('crysta-sha') == (
            '${{ needs.' + pin_job + '.outputs.' + output + ' }}'
        ), f'{publisher} must pass the commit from its prerequisite pin job to the SDK producer'
        pin = jobs[pin_job]
        assert pin['outputs'][output] == '${{ steps.' + step_id + '.outputs.sha }}' and any(
            step.get('id') == step_id and 'bash tools/ci/crysta-source.sh' in step.get('run', '')
            for step in pin['steps']
        ), f'{publisher} must publish the selected Crysta commit from the pin reader'
        if publisher != 'ci.yml':
            assert 'skip-macos' not in call['with'], (
                'Other SDK publishers keep their original platform obligations'
            )


def assert_sdk_resolves_subject(call, jobs, tmp_path):
    resolve = jobs['resolve']
    build = jobs['build']
    pin = next(step for step in resolve['steps'] if step.get('id') == 'pin')
    assert pin['env']['SHA'] == '${{ inputs.crysta-sha }}' and (
        resolve['outputs']['sha'] == '${{ steps.pin.outputs.sha }}'
        and call['outputs']['sha']['value'] == '${{ jobs.resolve.outputs.sha }}'
        and 'resolve' in needs(build)
    ), 'SDK jobs and callers use the commit resolved from the explicit input'
    source = [
        step for step in build['steps'] if step.get('uses') == './.github/actions/crysta-source'
    ]
    assert len(source) == 1 and source[0]['with']['sha'] == '${{ needs.resolve.outputs.sha }}', (
        'The SDK build fetches the source of the same resolved commit'
    )
    output = tmp_path / 'pin-output'
    sha = 'a7' * 20
    result = run_sdk_step(pin, tmp_path, {'SHA': sha, 'GITHUB_OUTPUT': output.as_posix()})
    assert result.returncode == 0 and output.read_text().splitlines() == [f'sha={sha}'], (
        'The SDK resolver publishes the exact full commit it received'
    )
    return sha


def run_sdk_step(step, directory, environment):
    assert step.get('shell') == 'bash', 'The replay uses the declared SDK Bash step'
    command = step['run'].replace('python3 ', shlex.quote(Path(sys.executable).as_posix()) + ' ')
    return subprocess.run(
        [environment_bash(), '-e', '-o', 'pipefail', '-c', command],
        cwd=directory,
        env={**os.environ, **environment},
        capture_output=True,
        text=True,
        timeout=5,
        check=False,
    )


def assert_sdk_reuse(build, tmp_path, sha):
    steps = {step.get('id'): step for step in build['steps']}
    cache = steps['cache']['with']
    prior = steps['reuse']['with']
    identity = (
        '${{ matrix.platform }}-${{ needs.resolve.outputs.sha }}-'
        '${{ steps.toolchain.outputs.recipe }}'
    )
    assert (
        cache['key'] == f'crysta-sdk-v5-{identity}'
        and cache['path'] == 'crysta-sdk-archives'
        and not cache.get('restore-keys')
    ), 'The SDK cache matches the exact platform, subject and toolchain recipe'
    assert steps['earlier']['env']['NAME'] == f'edi-crysta-sdk-index-{identity}' and (
        prior['name'] == 'edi-crysta-sdk-${{ matrix.platform }}'
        and prior['run-id'] == '${{ steps.earlier.outputs.run }}'
        and prior['path'] == '${{ runner.temp }}/earlier-sdk'
        and not prior.get('pattern')
    ), 'Earlier-run reuse selects the exact identity and downloads its platform artifact'
    expected = {
        'SHA': '${{ needs.resolve.outputs.sha }}',
        'SDK_PLATFORM': '${{ matrix.platform }}',
        'RECIPE': '${{ steps.toolchain.outputs.recipe }}',
    }
    for key in ('cached', 'have'):
        assert {field: steps[key]['env'][field] for field in expected} == expected, (
            'Both archive verification paths receive the resolved subject, platform and recipe'
        )
    pack = next(step for step in build['steps'] if 'sdk-pack' in step.get('run', ''))
    for transport in ('cache', 'earlier'):
        for defect in ('none', 'sha', 'platform', 'recipe'):
            case = tmp_path / f'{transport}-{defect}'
            availability = replay_sdk_archive(steps, case, sha, transport, defect)
            assert active(pack, 'push', outputs={('have', 'sdk'): availability}) == (
                defect != 'none'
            ), f'{transport} {defect} must force a build unless its SDK identity verifies'


def replay_sdk_archive(steps, directory, sha, transport, defect):
    tools = directory / 'tools/ci'
    tools.mkdir(parents=True)
    for name in ('crysta_sdk.py', 'crysta_sdk_record.py', 'crysta_subject.py'):
        shutil.copyfile(ROOT / 'tools/ci' / name, tools / name)
    archive_path = directory / ('crysta-sdk-archives' if transport == 'cache' else 'earlier-sdk')
    platform, recipe = 'osx-arm64', 'c9' * 32
    write_sdk_receipt(archive_path, sha, platform, recipe, defect)
    output = directory / 'output'
    env = {
        'SHA': sha,
        'SDK_PLATFORM': platform,
        'RECIPE': recipe,
        'RUNNER_TEMP': directory.as_posix(),
        'GITHUB_OUTPUT': output.as_posix(),
    }
    outputs = {
        ('cache', 'cache-hit'): str(transport == 'cache').lower(),
        ('earlier', 'run'): '17' if transport == 'earlier' else '',
    }
    cached = 'skipped'
    if active(steps['cached'], 'push', outputs=outputs):
        verified = run_sdk_step(steps['cached'], directory, env)
        cached = 'success' if verified.returncode == 0 else 'failure'
    assert cached == (
        ('success' if defect == 'none' else 'failure') if transport == 'cache' else 'skipped'
    ), f'{transport} {defect} must attempt and honor the real cache verification'
    outputs['cached', 'outcome'] = cached
    assert active(
        steps['earlier'], 'push', outputs=outputs, bindings={'inputs.diagnostic': False}
    ) == (cached != 'success'), 'Only an unverified cache needs an earlier SDK lookup'
    assert active(steps['reuse'], 'push', outputs=outputs) == (transport == 'earlier'), (
        'The previous archive is downloaded only from a selected run'
    )
    outputs['reuse', 'outcome'] = 'success' if transport == 'earlier' else 'skipped'
    env.update({
        key: str(expression_value(steps['have']['env'][key], 'push', outputs=outputs)).lower()
        for key in ('CACHED', 'DOWNLOADED')
    })
    result = run_sdk_step(steps['have'], directory, env)
    expected = str(defect == 'none').lower()
    assert result.returncode == 0 and output.read_text().splitlines() == [f'sdk={expected}'], (
        f'{transport} {defect} must reuse only verified archive bytes'
    )
    assert (directory / 'crysta-sdk-archives').is_dir() == (defect == 'none'), (
        'The build directory receives only a verified SDK archive'
    )
    return expected


def write_sdk_receipt(directory, sha, platform, recipe, defect):
    directory.mkdir()
    archive = directory / f'crysta-sdk-{sha}-{platform}.tar.gz'
    identity = {
        'sha': '5a' * 20 if defect == 'sha' else sha,
        'platform': 'linux-64' if defect == 'platform' else platform,
        'recipe': '6b' * 32 if defect == 'recipe' else recipe,
    }
    tree = '3b' * 20
    tested = {'cpp_tier': {'passed': 3, 'total': 3}, 'corpus': {'passed': 7, 'total': 7}}
    manifest = json.dumps({
        'source_sha': identity['sha'],
        'source_tree': tree,
        'platform': identity['platform'],
        'tested': tested,
    }).encode()
    with tarfile.open(archive, 'w:gz') as package:
        member = tarfile.TarInfo('share/crysta-sdk/manifest.json')
        member.size = len(manifest)
        package.addfile(member, io.BytesIO(manifest))
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    archive.with_name(archive.name + '.sha256').write_text(
        f'{digest}  {archive.name}\n', encoding='ascii', newline='\n'
    )
    record = {
        'sha': identity['sha'],
        'tree': tree,
        'platform': identity['platform'],
        'archive_sha256': digest,
        'cpp_tests': '3/3',
        'corpus_cases': '7/7',
        'recipe': identity['recipe'],
        'run': 17,
        'attempt': 2,
        'job': f'crysta-sdk / crysta SDK · {identity["platform"]}',
    }
    (directory / f'crysta-sdk-{platform}.json').write_text(json.dumps(record), encoding='ascii')


def assert_platform_sdk_readiness(jobs, producer, monkeypatch):
    event = 'workflow_dispatch'
    bindings = {'needs.changes.outputs.mode': 'full'}
    fast = {'needs.changes.outputs.mode': 'fast'}
    platforms = {'linux': 'linux-64', 'macos': 'osx-arm64', 'windows': 'win-64'}
    call = jobs['crysta-sdk']
    for mode, context, expected in (
        (event, bindings, list(platforms.values())),
        ('push', fast, ['linux-64']),
    ):
        linux_only = expression_value(call['with']['linux-only'], mode, bindings=context)
        planned = resolve_runner_matrix(
            producer['build'],
            None,
            resolver=producer['resolve'],
            bindings={'inputs.linux-only': linux_only},
        )
        assert sorted(row['platform'] for row in planned['strategy']['matrix']['include']) == (
            sorted(expected)
        ), f'{mode} must build exactly the SDK platforms owed by its CI mode'
    assert_sdk_delivery(jobs, producer['build'], platforms, monkeypatch)


def assert_sdk_delivery(jobs, sdk_build, platforms, monkeypatch):
    event = 'workflow_dispatch'
    bindings = {'needs.changes.outputs.mode': 'full'}
    fast = {'needs.changes.outputs.mode': 'fast'}
    assert any(
        step.get('uses') == './.github/actions/store'
        and step['with'].get('artifact') == CRYSTA_SDK_ARTIFACT
        and step['with'].get('path') == 'crysta-sdk-archives'
        for step in sdk_build['steps']
    ), 'The SDK build publishes the named artifact for the ready job'
    for label, platform in platforms.items():
        ready_id = f'sdk-{label}'
        ready = jobs[ready_id]
        assert needs(ready) == {'changes', 'lint'} and active(ready, event, bindings=bindings), (
            f'The {platform} ready job can wait independently for its producer'
        )
        assert active(ready, 'push', ref='refs/heads/dev', bindings=fast) == (label == 'linux'), (
            f'The fast dev route must wait only for the Linux SDK, checking {platform}'
        )
        waiter = [step for step in ready['steps'] if 'crysta_sdk_wait.py' in step.get('run', '')]
        assert (
            len(waiter) == 1
            and ready['env']['SDK_PLATFORM'] == platform
            and (
                waiter[0]['run']
                == 'python3 tools/ci/crysta_sdk_wait.py '
                '"edi-crysta-sdk-$SDK_PLATFORM" "$SDK_PLATFORM"'
                and active(waiter[0], event)
                and waiter[0].get('continue-on-error', 'false') == 'false'
            )
        ), f'The {platform} waiter requires the artifact and producer of its own SDK'
        build = jobs[f'build-{label}']
        assert ready_id in needs(build) and active(build, event, bindings=bindings), (
            f'The {platform} build uses the result of its SDK ready job'
        )
        assert not active(build, event, states={ready_id: 'failure'}, bindings=bindings), (
            f'The {platform} build stays blocked if its SDK fails to become ready'
        )
        assert_sdk_wait_state(monkeypatch, platform, platforms.values())


def assert_sdk_wait_state(monkeypatch, platform, platforms):
    own = f'crysta-sdk / crysta SDK · {platform}'
    other = [
        {
            'name': f'crysta-sdk / crysta SDK · {peer}',
            'status': 'completed',
            'conclusion': 'success',
        }
        for peer in platforms
        if peer != platform
    ]
    producer = {'name': own, 'status': 'in_progress'}
    monkeypatch.setattr(crysta_sdk_wait, 'jobs', lambda _run: [*other, producer])
    assert crysta_sdk_wait.sdk_state('17', platform, {}, listed=True)[0] == 'wait', (
        'Another platform completing cannot release this platform while its producer runs'
    )
    producer.update(status='completed', conclusion='success')
    assert crysta_sdk_wait.sdk_state('17', platform, {}, listed=False)[0] == 'wait', (
        'The successful producer must also hand on this platform artifact'
    )
    assert crysta_sdk_wait.sdk_state('17', platform, {}, listed=True)[0] == 'ready', (
        'Only the successful platform producer with a matching artifact releases the waiter'
    )
    producer['conclusion'] = 'failure'
    assert crysta_sdk_wait.sdk_state('17', platform, {}, listed=True)[0] == 'refuse', (
        'A listed artifact cannot release a failed platform producer'
    )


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
