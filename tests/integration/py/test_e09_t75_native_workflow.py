"""D6/I34 topology, using the accepted restore boundary at 12a297d28."""

import copy
import shlex
from pathlib import Path

import pytest
import yaml

from tests.fixtures.e09_t75_workflow import (
    CI_ROUTES,
    active,
    ci_jobs,
    ci_route,
    download_attempts,
    expression_value,
    load_workflow,
    reached,
    require_reporting_step,
)
from tests.fixtures.native_process import environment_bash
from tests.integration.py.ci_runner_contract import platform_job, self_hosted_runners
from tests.integration.py.test_learning_path_ci import source_notebook_steps

ROOT = Path(__file__).resolve().parents[3]
CONSUMERS = ['audit', 'core', 'system', 'notebooks', 'cli-python', 'docs', 'app']
SYSTEM_JOBS = {'linux-64': 'system', 'osx-arm64': 'system-macos'}
# Linux also runs the long night tests, so it is cut finer (ADR-0147).
SYSTEM_PARTS = {'linux-64': 44, 'osx-arm64': 24}
APP_JOBS = {'linux-64': 'build-linux', 'osx-arm64': 'build-macos', 'win-64': 'build-windows'}
NATIVE_JOBS = {sdk: name.replace('build-', 'native-') for sdk, name in APP_JOBS.items()}
TEST_JOBS = {sdk: name.replace('build-', 'test-') for sdk, name in APP_JOBS.items()}
SDK_OS = {'linux-64': 'Linux', 'osx-arm64': 'macOS', 'win-64': 'Windows'}
SUFFIX = {'linux-64': '', 'osx-arm64': '-macos', 'win-64': '-windows'}
SDK_JOB = 'crysta-sdk'
DESKTOP = {'native', 'core', 'cli-python', 'app'}
NIGHTLY_MARKERS = {
    'notebooks': 'Notebooks run at night and in the release run',
    'docs': 'The docs build runs at night and in the release run',
}
NIGHTLY_GUARD = "env.NIGHTLY == 'true'"
# Runs whatever happened before it, so that a failed or stopped run keeps its results too. A round
# without notebooks has none, and then there is nothing to store.
OUTCOMES_STEP = {
    'name': "Keep every test's outcome",
    'if': '${{ always() }}',
    'uses': './.github/actions/store',
    'with': {
        'artifact': 'outcomes-Linux-notebooks-1-${{ github.run_attempt }}',
        'path': 'build/outcomes/*.jsonl',
        'if-no-files-found': 'ignore',
    },
}


def jobs():
    return ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])


def public_profile(data):
    data = ci_jobs(data)
    runners = [
        runner
        for name in (
            set(CONSUMERS)
            | {area + suffix for area in DESKTOP for suffix in SUFFIX.values()}
            | {'system-macos', *APP_JOBS.values()}
        )
        & data.keys()
        for runner in self_hosted_runners(data[name])
    ]
    kinds = {runner[0] for runner in runners}
    assert kinds in ({'github-hosted'}, {'self-hosted'}), (
        'workflow applicability requires one resolved hosted or private runner family'
    )
    return kinds == {'github-hosted'}


def public_build_boundary(data, name, platform=None):
    if platform is None and name in (DESKTOP - {'static-linux', 'static-macos'}) | {'system'}:
        for sdk in SYSTEM_JOBS if name == 'system' else SUFFIX:
            public_build_boundary(data, name, sdk)
        return
    platform = platform or ('osx-arm64' if name == 'static-macos' else 'linux-64')
    key = (
        SYSTEM_JOBS[platform]
        if name == 'system'
        else (NATIVE_JOBS[platform] if name in DESKTOP else name)
    )
    assert key in data, f'{name} must include the prescribed {platform} job'
    job = data[key]
    if name in DESKTOP:
        assert job['name'] == f'native · {SDK_OS[platform]}' and 'strategy' not in job, (
            'Every native build has its own fixed platform identity'
        )
        assert job['steps'] == data['native-linux']['steps'], (
            'The native jobs share the same build and upload steps'
        )
        require_public_job(job, name, platform, data)
        require_desktop_build(job, platform)
        require_app_native_handoff(data[APP_JOBS[platform]], platform)
        if name != 'app':
            require_desktop_shard(data, platform, name)
        return
    if name in {'static-linux', 'static-macos'}:
        require_static_steps(data, key, platform)
        return
    require_public_job(job, name, platform, data)
    require_public_steps(job, name, platform)


def require_hosted_platform(job, name, platform):
    runners = self_hosted_runners(job)
    assert all(runner[0] == 'github-hosted' for runner in runners), (
        'public native jobs must use the approved standard hosted platforms'
    )
    if platform is not None:
        expected_os = SDK_OS[platform]
        if name == 'system':
            matrix = job['strategy']['matrix']
            count = SYSTEM_PARTS[platform]
            assert matrix == {'part': list(range(1, count + 1))} and (
                job['env'].get('APP_PLATFORM') == expected_os
                and job['env'].get('SYSTEM_PARTS') == count
            ), 'each system part binds exactly its prescribed OS and part once'
        assert [runner[1] for runner in runners] == [expected_os], (
            'each public native boundary must execute on its exact prescribed SDK platform'
        )


def require_public_job(job, name, platform, data):
    require_hosted_platform(job, name, platform)
    macos_system = name == 'system' and platform == 'osx-arm64'
    if not macos_system:
        assert 'github.event.pull_request.head.repo.fork == false' in str(job.get('if')), (
            'Public SDK native jobs retain the positive trusted-pull-request fork boundary'
        )
    needs = job.get('needs')
    needs = [needs] if isinstance(needs, str) else needs
    producer = SDK_JOB if name in DESKTOP else APP_JOBS[platform]
    expected_needs = {'changes', producer}
    if name in DESKTOP:
        expected_needs.add('lint')
    if name == 'audit':
        expected_needs.add(SDK_JOB)
    if name == 'system' and platform == 'linux-64':
        expected_needs.update({'wheel-linux', 'wheelhouse-linux', 'docs'})
    if macos_system:
        expected_needs.add(TEST_JOBS[platform])
    assert set(needs or []) == expected_needs, (
        'Native jobs require their own producer and declared source and lint checks'
    )
    for core_only in (False, True):
        assert not active(
            job,
            'pull_request',
            fork=True,
            core_only=core_only,
            **ci_route(data, 'pull_request', 'main'),
            states={'changes': 'success'},
            wasm_build=True,
        ), 'Every public SDK job refuses forks with either core-only input'
    assert_public_job_routes(job, name, platform, data, macos_system)
    if macos_system:
        full = ci_route(data, 'workflow_dispatch', bindings={'inputs.macos_full': True})
        require_macos_system_after_app(job, full, producer)
    assert job.get('environment') == 'crysta-source', (
        'Public native builds must use the protected source environment'
    )
    if name == 'system':
        public_system_app_route(job, platform, producer)
    steps = job['steps']
    assert not any('crysta_sdk_wait.py' in step.get('run', '') for step in steps), (
        'The native producer and direct consumers take the SDK through the composite action'
    )
    assert job.get('env', {}).get('CRYSTA_SOURCE_SHA') == (
        '${{ needs.changes.outputs.crysta_sha }}'
    ), 'Each native consumer retains the workflow-resolved engine source identity'


def require_macos_system_after_app(job, full, producer):
    earlier_app = TEST_JOBS['osx-arm64']
    assert earlier_app in job.get('needs', ()), (
        'Mac system and CIF jobs wait until the app test matrix has finished'
    )
    for archive in ('success', 'failure', 'skipped'):
        route = {
            **full,
            'bindings': {**full['bindings'], f'needs.{producer}.outputs.app_archive': archive},
        }
        for app_tests in ('success', 'failure', 'skipped', 'cancelled'):
            states = {producer: 'failure', earlier_app: app_tests}
            assert active(job, 'workflow_dispatch', **route, states=states) is (
                archive == 'success'
            ), 'The full Mac system and CIF jobs need their archive even when app tests fail'
            assert not active(job, 'workflow_dispatch', **route, states=states, cancelled=True), (
                'The Mac system and CIF jobs stop when the run is cancelled'
            )


def assert_public_job_routes(job, name, platform, data, macos_system):
    for event, base in CI_ROUTES:
        for release in (False, True) if event == 'workflow_dispatch' else (False,):
            for core_only in (
                (False, True) if event == 'workflow_dispatch' and not release else (False,)
            ):
                route = ci_route(
                    data,
                    event,
                    base,
                    bindings={'inputs.release': release, 'inputs.core_only': core_only},
                )
                fast = event in {'pull_request', 'push', 'schedule'}
                repair = core_only and event == 'workflow_dispatch'
                if macos_system or (event == 'pull_request' and base == 'main'):
                    expected = False
                elif repair:
                    expected = name in DESKTOP or name in {'cli-native', 'report-macos'}
                elif fast:
                    expected = name in DESKTOP and platform == 'linux-64'
                else:
                    expected = name != 'cli-native'
                states = {
                    'changes': 'success',
                    SDK_JOB: 'skipped'
                    if event == 'pull_request' and base == 'main'
                    else 'success',
                    APP_JOBS[platform]: 'success'
                    if not fast or platform == 'linux-64'
                    else 'skipped',
                    'moc-linux': 'success',
                    'moc-macos': 'success',
                    'moc-windows': 'success',
                }
                assert active(job, event, **route, states=states) == expected, (
                    f'{name}/{platform} follows the fast, full and core-only route'
                )


def require_public_steps(job, name, platform):
    steps = job['steps']
    if platform is not None:
        for action in ('crysta-sdk', 'edi-native'):
            matching = [
                step for step in steps if step.get('uses') == f'./.github/actions/{action}'
            ]
            assert len(matching) == 1, (
                'Each native route has the prescribed SDK and artifact transfer steps'
            )
            assert all(selects_sdk(step, platform) for step in matching), (
                'Every transfer selects the SDK or native artifact for its platform'
            )
            if name == 'audit' and action == 'crysta-sdk':
                require_audit_sdk_wait(matching[0], SDK_JOB)
    if name in NIGHTLY_MARKERS:
        require_nightly_work(job, NIGHTLY_MARKERS[name])
    builds = [
        (i, step)
        for i, step in enumerate(steps)
        if step.get('run', '').strip() == 'pixi run core-build'
    ]
    assert len(builds) == 1, 'Every native route crosses one explicit core-build boundary'
    index, build = builds[0]
    expected_condition = {
        'docs': NIGHTLY_GUARD,
        'notebooks': NIGHTLY_GUARD
        + (
            " && (github.repository == 'enhantica/edi' && "
            "(github.event_name != 'pull_request' || "
            '(github.event.pull_request.head.repo.full_name == github.repository && '
            'github.event.pull_request.head.repo.fork == false)))'
        ),
        'static-linux': "steps.inputs.outputs.run == 'true'",
        'static-macos': "steps.inputs.outputs.run == 'true'",
    }.get(name)
    assert step_condition(build) == expected_condition and not build.get('continue-on-error'), (
        'The native build or restore follows the declared protected execution scope'
    )
    public_native_transfer(steps, index, name)
    first_use = FIRST_USE[name]
    uses = [i for i, step in enumerate(steps) if first_use in step.get('run', '')]
    assert uses and index < uses[0], (
        'Each native build or restore finishes before the first public native use'
    )
    assert_first_public_use(name, build, steps[uses[0]], expected_condition)


def require_audit_sdk_wait(transfer, readiness):
    options = transfer['with']
    assert set(options) == {'platform', 'already-ready'} and not transfer.get(
        'continue-on-error'
    ), 'The audit must still download the same-run SDK and propagate transfer failures'
    action = yaml.safe_load((ROOT / '.github/actions/crysta-sdk/action.yml').read_text())
    assert action['inputs']['already-ready']['default'] == 'false', (
        'Consumers without a successful readiness prerequisite keep the SDK waiter'
    )
    steps = action['runs']['steps']
    waiter = next(step for step in steps if 'crysta_sdk_wait.py' in step.get('run', ''))
    downloads = download_attempts(steps)
    assert steps.index(waiter) < steps.index(downloads[0]) and not waiter.get(
        'continue-on-error'
    ), 'The fallback readiness wait precedes download and propagates failures'
    for outcome in ('success', 'failure', 'skipped', 'cancelled'):
        ready = expression_value(options['already-ready'], 'push', states={readiness: outcome})
        assert ready is (outcome == 'success'), (
            'Only a successful SDK prerequisite for the audit platform can skip the duplicate wait'
        )
        assert active(waiter, 'push', bindings={'inputs.already-ready': str(ready).lower()}) is (
            not ready
        ), 'The SDK action runs the fallback wait for every other readiness outcome'


def require_desktop_build(job, platform):
    steps = job['steps']
    sdk = [step for step in steps if step.get('uses') == './.github/actions/crysta-sdk']
    assert len(sdk) == 1 and selects_sdk(sdk[0], platform, env=job.get('env', {})), (
        'The desktop build acquires exactly its pinned platform SDK'
    )
    assert not any(step.get('uses') == './.github/actions/edi-native' for step in steps), (
        'Each producer compiles native code before its shards can restore it'
    )
    builds = [step for step in steps if step.get('run') == 'pixi run core-build']
    assert len(builds) == 1 and steps.index(sdk[0]) < steps.index(builds[0]), (
        'The SDK precedes exactly one native build in each desktop job'
    )
    build = builds[0]
    assert build.get('id') == 'build' and not build.get('if'), (
        'Native consumers depend on the actual unfiltered build step'
    )
    assert not build.get('continue-on-error'), 'A red native build remains a failure'
    environment = {**job.get('env', {}), **build.get('env', {})}
    assert environment.get('EDI_CORE_TARGETS') == 'edi_tests edi_integration_tests', (
        'Each platform builds both required native test targets'
    )
    assert str(environment.get('EDI_NATIVE_ARTIFACT', '0')) == '0', (
        'The platform producer must compile the native tree'
    )
    producer_boundary(job, checked=True)


def require_app_native_handoff(job, platform):
    steps = job['steps']
    waiters = [step for step in steps if 'crysta_sdk_wait.py --job' in step.get('run', '')]
    transfers = [
        step
        for step in steps
        if step.get('uses') == 'actions/download-artifact@v4'
        and step.get('with', {}).get('path') == 'build/edi-native-artifact'
    ]
    restores = [step for step in steps if step.get('id') == 'build']
    assert len(waiters) == len(transfers) == len(restores) == 1, (
        'The app build waits for, downloads and restores exactly one native artifact'
    )
    waiter, transfer, restore = waiters[0], transfers[0], restores[0]
    address = 'edi-native-win-64' if platform == 'win-64' else 'edi-native-${{ env.PLATFORM_SDK }}'
    assert shlex.split(waiter.get('run', '')) == [
        'python3',
        'tools/ci/crysta_sdk_wait.py',
        '--job',
        address,
        'native · ${{ env.APP_PLATFORM }}',
    ], 'The app waits for the named native producer and the platform artifact'
    assert transfer['with'] == {'name': address, 'path': 'build/edi-native-artifact'}, (
        'The app downloads the exact native artifact from its current run'
    )
    assert platform == 'win-64' or job['env'].get('PLATFORM_SDK') == platform, (
        'The app binds the native artifact address to its own platform'
    )
    assert steps.index(waiter) < steps.index(transfer) < steps.index(restore), (
        'The wait precedes download and download precedes native restore'
    )
    assert 'EDI_NATIVE_ARTIFACT=1 pixi run core-build' in restore.get('run', '').splitlines(), (
        'The app uses the downloaded native artifact in restore-only mode'
    )
    assert all(
        step_condition(step) == '!cancelled()' and not step.get('continue-on-error')
        for step in (waiter, transfer, restore)
    ), 'The native handoff runs whenever the app build is active and propagates failures'


def require_desktop_shard(data, platform, area):
    key = TEST_JOBS[platform]
    assert key in data, f'{area} needs the {platform} shard group'
    job = data[key]
    steps = job['steps']
    producer = APP_JOBS[platform]
    expected_needs = {'changes', producer}
    if platform == 'linux-64':
        expected_needs.add('app-inputs-linux')
    assert set(job.get('needs', ())) == expected_needs, (
        'Every desktop shard waits for its platform build and the declared App input preparation'
    )
    assert [runner[1] for runner in self_hosted_runners(job)] == [SDK_OS[platform]], (
        'The test shards execute on the platform that built their artifact'
    )
    restore = [step for step in steps if step.get('id') == 'build']
    assert len(restore) == 1 and restore[0].get('run') == 'pixi run core-build', (
        'Shards restore and validate the native tree before any test'
    )
    transfer = [step for step in steps if step.get('uses') == './.github/actions/edi-native']
    assert len(transfer) == 1 and steps.index(transfer[0]) < steps.index(restore[0]), (
        'The platform artifact is selected before the shard restores it'
    )
    assert selects_sdk(transfer[0], platform, env=job.get('env', {})), (
        'The shard selects the native artifact for its own platform'
    )
    command = {
        'native': 'cpp-test',
        'core': 'crysta-consumer',
        'cli-python': 'cli-projects',
    }[area]
    selector = {'native': 'cpp_unit', 'core': 'consumer', 'cli-python': 'cli_projects'}[area]
    uses = [
        step
        for step in steps
        if any(
            command in shlex.split(line, comments=True)
            for raw in step.get('run', '').splitlines()
            if (line := raw.strip()).startswith('pixi run ')
        )
    ]
    assert len(uses) == 1 and steps.index(restore[0]) < steps.index(uses[0]), (
        'The restored native build precedes the desktop test in each shard'
    )
    use = uses[0]
    bindings = {
        f'steps.shard.outputs.{selector}': 'true',
        'inputs.core_only': False,
        'needs.changes.outputs.mode': 'full',
        'needs.changes.outputs.fast_core': 'false',
        'needs.changes.outputs.fast_cli': 'false',
    }
    require_reporting_step(use, 'build', bindings=bindings)
    assert not active(
        use,
        'push',
        outputs={('build', 'outcome'): 'success'},
        bindings={**bindings, f'steps.shard.outputs.{selector}': 'false'},
    ), 'An independent check executes only on its assigned shard'


def require_static_steps(data, key, platform):
    producer = APP_JOBS[platform]
    job = data[key]
    steps = job['steps']
    assert set(job['needs']) == {'changes', producer}, (
        'Static parts wait for their own build and run beside the test shards'
    )
    listing = next(step for step in data[producer]['steps'] if step.get('id') == 'static-list')
    moc = next(step for step in steps if step.get('id') == 'moc')
    tidy, cppcheck = [step for step in steps if step.get('name', '').endswith('(zero findings)')]
    assert all(
        command in listing.get('run', '')
        for command in (
            'pixi run -e cpp-lint cpp-tidy list',
            'pixi run -e cpp-lint cpp-cppcheck list',
        )
    ), 'The static inventory takes both analyzer selections from the full build'
    assert (
        tidy.get('run')
        == 'EDI_TIDY_JOBS="${EDI_TIDY_JOBS:-$(getconf _NPROCESSORS_ONLN)}" '
        'pixi run -e cpp-lint cpp-tidy "$STATIC_PART"'
        and cppcheck.get('run') == 'pixi run -e cpp-lint cpp-cppcheck "$STATIC_PART"'
    ), 'Both analyzer runners receive the same part and select their own files'
    assert steps.index(moc) < steps.index(tidy) < steps.index(cppcheck), (
        'The static parts prepare the generated inputs before either analyzer'
    )
    for analyzer in (tidy, cppcheck):
        require_reporting_step(analyzer, 'moc')
    report = data[key.replace('static-', 'report-')]
    assert key in report['needs'] and any(
        'static_join.py "$APP_PLATFORM" "$STATIC_PARTS"' in step.get('run', '')
        for step in report['steps']
    ), 'The report waits for its static parts and joins their complete analyzer inventory'


def require_nightly_work(job, marker_name):
    if marker_name == NIGHTLY_MARKERS['docs']:
        source_notebook_steps(job)
    nightly = {'if': job.get('env', {}).get('NIGHTLY', False)}
    markers = [step for step in job['steps'] if step.get('name') == marker_name]
    assert len(markers) == 1, 'A single skip receipt keeps the required check name'
    marker = markers[0]
    assert (
        set(marker) == {'name', 'if', 'run', 'shell'}
        and marker['shell'] == 'bash'
        and marker['run'] == (f'echo "{marker_name}; this $GITHUB_EVENT_NAME run does not."')
    ), 'The skip receipt only reports the cadence'
    outcomes = {
        ('build', 'outcome'): 'success',
        ('tutorials', 'outcome'): 'success',
        ('lesson-wheel', 'outcome'): 'skipped',
    }
    candidate_steps = [
        step
        for step in job['steps']
        if step.get('id') == 'lesson-wheel'
        or 'steps.lesson-wheel.outcome' in step.get('if', '')
        or 'inputs.lesson_receipt' in step.get('if', '')
    ]
    for event, release in (
        ('pull_request', False),
        ('push', False),
        ('schedule', False),
        ('workflow_dispatch', False),
        ('workflow_dispatch', True),
    ):
        full = event != 'pull_request'
        mode = 'full' if full else 'fast'
        enabled = active(
            nightly,
            event,
            bindings={
                'inputs.release': release,
                'needs.changes.outputs.mode': mode,
            },
        )
        assert enabled == full, 'Only the nightly and release events enable the real work'
        selected = [
            step
            for step in job['steps']
            if active(
                step,
                event,
                outputs={
                    **outcomes,
                    ('notebook-collection', 'outcome'): 'success' if enabled else 'skipped',
                    ('site', 'outcome'): 'success' if enabled else 'skipped',
                },
                bindings={
                    'env.NIGHTLY': str(enabled).lower(),
                    'inputs.release': release,
                    'inputs.lesson_installer_run': '',
                    'inputs.lesson_receipt': '',
                },
            )
        ]
        assert selected == (
            [step for step in job['steps'] if step is not marker and step not in candidate_steps]
            if full
            else [
                step
                for step in job['steps']
                if step is marker
                or step == OUTCOMES_STEP
                or step.get('uses') in {'actions/checkout@v5', './.github/actions/setup-pixi'}
            ]
        ), 'Round jobs print the receipt while nightly and release jobs execute the real work'


def assert_first_public_use(name, build, use, expected_condition):
    if name in {'native', 'core'}:
        assert build.get('id') == 'build', (
            'A guarded native use must name its actual core-build producer'
        )
        require_reporting_step(use, 'build')
    elif name == 'app-wasm':
        require_reporting_step(use, 'toolchain')
    else:
        assert step_condition(use) == expected_condition and not use.get('continue-on-error'), (
            'The first public native use executes whenever its protected restore succeeds'
        )


def step_condition(step):
    value = step.get('if')
    if isinstance(value, str):
        return value.removeprefix('${{').removesuffix('}}').strip()
    return value


def selects_sdk(step, platform, *, env=None):
    value = step['with']['platform']
    if not value.startswith('${{'):
        return value == platform
    expression = step_condition({'if': value})
    return active(
        {'if': f"({expression}) == '{platform}'"},
        'schedule',
        bindings={
            'runner.os': SDK_OS[platform],
            'matrix.sdk': platform,
            **{f'env.{key}': value for key, value in (env or {}).items()},
        },
    )


def public_system_app_route(job, platform, needed):
    steps = job['steps']
    transfers = [step for step in steps if step.get('id') == 'app-artifact']
    assert len(transfers) == 1, 'System downloads exactly one executable archive'
    transfer = transfers[0]
    assert transfer.get('uses') == 'actions/download-artifact@v4' and transfer.get('with') == {
        'name': 'edi-app-test-${{ env.APP_PLATFORM }}-${{ env.APP_ATTEMPT }}',
        'path': 'build/edi-app-artifact',
    }, 'System downloads its platform and producer-attempt archive from the current run'
    app_platform = SDK_OS[platform]
    assert job['env'].get('APP_PLATFORM') == app_platform, (
        'Each system shard addresses the App archive for its own matrix platform'
    )
    assert job['env'].get('APP_ATTEMPT') == '${{ needs.' + needed + '.outputs.app_attempt }}', (
        'Each system shard takes the attempt from its own app producer'
    )
    restores = [step for step in steps if step.get('id') == 'apphost']
    runners = [step for step in steps if 'pixi run system-tests-part' in step.get('run', '')]
    assert len(restores) == len(runners) == 1 and steps.index(transfer) < steps.index(
        restores[0]
    ) < steps.index(runners[0]), (
        'Every system partition verifies the downloaded executables before testing'
    )
    restore = restores[0]
    assert restore.get('run', '').splitlines() == [
        'pixi run -e app --skip-deps bash tools/ci/build-crysta.sh',
        (
            'pixi run -e app --skip-deps python tools/ci/app_test_artifact.py restore '
            '--attempt "$APP_ATTEMPT"'
        ),
    ], 'System restores the toolchain and verifies the current run and producer attempt'
    assert all(not step.get('continue-on-error') for step in (transfer, restore)), (
        'A missing archive or failed executable verification fails the shard'
    )
    results = ('success', 'failure', 'skipped', 'cancelled')
    for linux in results:
        for macos in results:
            bindings = {
                'needs.build-linux.result': linux,
                'needs.build-macos.result': macos,
                'matrix.platform': SDK_OS[platform],
            }
            for step in (transfer, restore):
                assert active(step, 'schedule', bindings=bindings), (
                    f'Full {needed} consumers must try their own archive even on a missed build'
                )


@pytest.mark.parametrize(
    'condition',
    [
        'true',
        'github.event.pull_request.head.repo.fork != false',
        'github.event.pull_request.head.repo.fork == false || inputs.core_only != true',
        'github.event.pull_request.head.repo.fork == false && inputs.core_only == true',
        'github.event.pull_request.head.repo.fork == false && inputs.unknown != true',
    ],
)
def test_public_sdk_boundary_rejects_guard_and_core_only_escapes(condition):
    data = jobs()
    public_build_boundary(data, 'audit')
    damaged = copy.deepcopy(data)
    damaged['audit']['if'] = condition
    with pytest.raises(AssertionError):
        public_build_boundary(damaged, 'audit')
    damaged = copy.deepcopy(data)
    transfer = next(
        step
        for step in damaged['audit']['steps']
        if step.get('uses') == './.github/actions/crysta-sdk'
    )
    transfer['with']['already-ready'] = '${{ true }}'
    with pytest.raises(AssertionError, match='successful SDK prerequisite'):
        public_build_boundary(damaged, 'audit')


@pytest.mark.parametrize('damage', ['missing-part', 'duplicate-part', 'wrong-sdk'])
def test_public_system_boundary_proves_every_part_and_sdk(damage):
    data = jobs()
    public_build_boundary(data, 'system')
    public_build_boundary(data, 'system', 'linux-64')
    damaged = copy.deepcopy(data)
    legs = damaged['system']['strategy']['matrix']['part']
    if damage == 'missing-part':
        legs.pop()
    elif damage == 'duplicate-part':
        legs[-1] = legs[-2]
    else:
        sdk = next(
            step
            for step in damaged['system']['steps']
            if step.get('uses') == './.github/actions/crysta-sdk'
        )
        sdk['with']['platform'] = 'osx-arm64'
    with pytest.raises(AssertionError, match=r'prescribed OS and part|for its platform'):
        public_build_boundary(damaged, 'system', 'linux-64')
    if damage == 'wrong-sdk':
        damaged = copy.deepcopy(data)
        archive = next(
            step for step in damaged['system']['steps'] if step.get('id') == 'app-artifact'
        )
        archive['if'] = "needs.build-macos.result != 'skipped'"
        with pytest.raises(AssertionError, match='must try their own archive'):
            public_build_boundary(damaged, 'system', 'linux-64')
        del archive['if']
        archive['with']['run-id'] = '77'
        with pytest.raises(AssertionError, match='from the current run'):
            public_build_boundary(damaged, 'system', 'linux-64')
        damaged = copy.deepcopy(data)
        damaged['system']['env']['APP_ATTEMPT'] = '${{ needs.build-macos.outputs.app_attempt }}'
        with pytest.raises(AssertionError, match='its own app producer'):
            public_build_boundary(damaged, 'system', 'linux-64')


def test_d6_one_unfiltered_native_matrix_uploads_the_prescribed_artifacts():
    data = jobs()
    if public_profile(data):
        public_build_boundary(data, 'native')
        ready = data[SDK_JOB]
        assert ready['uses'] == './.github/workflows/crysta-archives.yml', (
            'Native builds must consume qualified archives from the selected pin'
        )
        assert ready['needs'] == 'changes' and not ready.get('continue-on-error'), (
            'Archive lookup waits for the selected pin and propagates failures'
        )
        assert ready['with']['crysta-sha'] == '${{ needs.changes.outputs.crysta_sha }}', (
            'The archive handoff must receive the immutable pin from changes'
        )
        for platform, key in NATIVE_JOBS.items():
            job = data[key]
            route = ci_route(data, 'workflow_dispatch', bindings={'inputs.release': True})
            for lint in ('success', 'skipped', 'failure', 'cancelled'):
                assert active(job, 'workflow_dispatch', **route, states={'lint': lint}) == (
                    lint in {'success', 'skipped'}
                ), 'Lint must succeed or be outside the selected route'
            for state in ('failure', 'skipped', 'cancelled'):
                assert not active(
                    job,
                    'workflow_dispatch',
                    **route,
                    states={'changes': 'success', SDK_JOB: state},
                ), f'{platform} requires a successful archive handoff before allocating its runner'
        return
    producers = [platform_job(data, 'native', sdk) for sdk in ('linux-64', 'osx-arm64')]
    legs = [leg for job in producers for leg in job['strategy']['matrix']['include']]
    assert len(legs) == 2, 'native production covers exactly the two supported platforms'
    assert {leg.get('sdk') for leg in legs} == {'linux-64', 'osx-arm64'}, (
        'native production retains both independently prescribed SDK platforms'
    )
    assert {tuple(leg['runner']) for leg in legs} == {
        ('self-hosted', 'Linux', 'X64'),
        ('self-hosted', 'macOS', 'ARM64'),
    }, 'native production compiles once on each supported platform'
    for job in producers:
        producer_boundary(job)
        assert 'if' not in job, 'default native production runs on every event without filters'
        assert job.get('needs') in ('changes', ['changes']), (
            'each native producer uses the common source resolution'
        )
        upload = next(
            step['with']
            for step in job['steps']
            if step.get('uses', '').startswith('actions/upload-artifact@')
        )
        assert upload['name'] == 'edi-native-${{ matrix.sdk }}', (
            'native artifact names retain the prescribed platform prefix'
        )
        assert 'edi-native' in str(upload['path']), (
            'native uploads preserve executable bits through tar and include identity metadata'
        )
        assert str(upload.get('retention-days')) == '1' and upload.get('overwrite') is True, (
            'native artifacts expire in one day and all-job reruns replace them'
        )


@pytest.mark.parametrize('consumer', CONSUMERS)
def test_d6_every_default_native_consumer_waits_downloads_and_selects_artifact_mode(consumer):
    data = jobs()
    if public_profile(data):
        public_build_boundary(data, consumer)
        return
    job = data[consumer]
    needs = job.get('needs', [])
    if isinstance(needs, str):
        needs = [needs]
    platforms = {runner[1] for runner in self_hosted_runners(job)}
    producers = {'native' if platform == 'Linux' else 'native-macos' for platform in platforms}
    cores = (
        {'core' if platform == 'Linux' else 'core-macos' for platform in platforms}
        if consumer != 'core'
        else set()
    )
    assert set(needs) == {'changes', *producers, *cores}, (
        'every native consumer waits for its own platform builds and source resolution; '
        'downstream consumers also wait for those platforms core tests'
    )
    assert str(job.get('env', {}).get('EDI_NATIVE_ARTIFACT')) == '1', (
        ' D6 all implicit core-build dependencies in every consumer'
        ' must select refuse-never-rebuild mode'
    )
    downloads = [
        step
        for step in job['steps']
        if step.get('uses', '').startswith('actions/download-artifact@')
        and 'edi-native-' in str(step.get('with', {}).get('name', ''))
    ]
    assert len(downloads) == 1, (
        ' D6 every default native consumer must download exactly its native artifact'
    )
    step = downloads[0]
    assert not step.get('continue-on-error'), (
        ' D6 a missing native artifact must fail the job rather tha'
        'n continue or conditionally rebuild'
    )
    assert step.get('if', 'success()') == 'success()', (
        ' D6 a missing native artifact must fail the job rather tha'
        'n continue or conditionally rebuild'
    )
    params = step['with']
    assert 'pattern' not in params, (
        ' D6 artifact selection must be exact and confined to the same workflow run'
    )
    assert params.get('run-id', '${{ github.run_id }}') == '${{ github.run_id }}', (
        ' D6 artifact selection must be exact and confined to the same workflow run'
    )
    assert params.get('repository', '${{ github.repository }}') in {
        '${{ github.repository }}',
        'enhantica/edi',
    }, ' D6 default native consumers must download only edi artifacts'


ROSTER = [
    (job, platform)
    for job in CONSUMERS
    for platform in (
        ('linux-64', 'osx-arm64')
        if job in {'core', 'system', 'cli-python', 'app'}
        else ('linux-64',)
    )
]
FIRST_USE = {
    'audit': 'per-pr-audit',
    'core': 'crysta-consumer',
    'system': 'system-tests-part',
    'notebooks': 'notebook-tests',
    'cli-python': 'cli-projects',
    'docs': 'notebook-exec-ci',
    'app': 'app-build',
    'app-wasm': 'wasm-build',
    'static-linux': 'app-build',
    'static-macos': 'app-build',
}


def consumer_boundary(job, platform):
    legs = job.get('strategy', {}).get('matrix', {}).get('include', [{}])
    matches = []
    for leg in legs:
        runner = str(leg.get('runner', job.get('runs-on', [])))
        actual = 'osx-arm64' if 'macOS' in runner else 'linux-64' if 'Linux' in runner else None
        if actual == platform:
            matches.append(leg)
    assert len(matches) == 1, ' I34 each consumer must have exactly its declared platform leg'
    leg = matches[0]

    def resolve(value):
        value = str(value)
        for key, item in leg.items():
            value = value.replace('${{ matrix.' + key + ' }}', str(item))
        return value

    downloads = [
        (i, step)
        for i, step in enumerate(job['steps'])
        if step.get('uses', '').startswith('actions/download-artifact@')
        and 'edi-native-' in str(step.get('with', {}).get('name', ''))
    ]
    assert len(downloads) == 1, ' I34 requires one exact native download on every platform'
    index, download = downloads[0]
    params = download.get('with', {})
    assert resolve(params['name']) == 'edi-native-' + platform, (
        ' I34 artifact selection must name this platform, never a sibling platform'
    )
    assert params.get('repository', '${{ github.repository }}') in {
        '${{ github.repository }}',
        'enhantica/edi',
    }, ' I34 native download must address edi'
    assert str(params.get('run-id', '${{ github.run_id }}')) == '${{ github.run_id }}', (
        ' I34 native download must address this run'
    )
    assert 'pattern' not in params, ' I34 native artifact resource is selected exactly'
    restores = [
        (i, step)
        for i, step in enumerate(job['steps'])
        if step.get('name') == 'Restore and validate the native artifact'
    ]
    assert len(restores) == 1, ' I34 each consumer needs its explicit restore boundary'
    ri, restore = restores[0]
    assert restore.get('run', '').strip() == 'pixi run core-build', (
        ' I34 restore must execute artifact-mode core-build'
    )
    for step in (download, restore):
        assert step.get('if', 'success()') in {'success()', '${{ success() }}'}, (
            ' I34 download and restoration must execute whenever the consumer succeeds'
        )
        assert not step.get('continue-on-error'), ' I34 resource refusal must fail the consumer'
    for step in job['steps']:
        assert str(step.get('env', {}).get('EDI_NATIVE_ARTIFACT', '1')) == '1', (
            ' I34 no consumer step can override refuse-never-rebuild mode'
        )
    first = next(
        (
            i
            for i, step in enumerate(job['steps'])
            if FIRST_USE[job['_consumer']] in step.get('run', '')
        ),
        None,
    )
    assert first is not None, (
        ' I34 actual download must precede restore and every first native use'
    )
    assert index < ri < first, (
        ' I34 actual download must precede restore and every first native use'
    )
    return download, restore, leg


@pytest.mark.parametrize(('consumer', 'platform'), ROSTER)
def test_d6_explicit_restore_runs_between_exact_download_and_first_native_use(consumer, platform):
    data = jobs()
    if public_profile(data):
        public_build_boundary(data, consumer, platform)
        return
    job = {**platform_job(data, consumer, platform), '_consumer': consumer}
    consumer_boundary(job, platform)


def producer_boundary(job, *, checked=False):
    steps = job['steps']
    builds = [
        (i, step)
        for i, step in enumerate(steps)
        if step.get('run', '').strip() == 'pixi run core-build'
    ]
    packs = [
        (i, step)
        for i, step in enumerate(steps)
        if 'edi_native.py' in step.get('run', '') and ' pack ' in step['run']
    ]
    uploads = [
        (i, step)
        for i, step in enumerate(steps)
        if (
            step.get('uses') == './.github/actions/store'
            and str(step.get('with', {}).get('artifact', '')).startswith('edi-native-')
            if checked
            else step.get('uses', '').startswith('actions/upload-artifact@')
        )
    ]
    assert len(builds) == len(packs) == len(uploads) == 1, (
        ' I34 producer requires one actual native build, pack and upload'
    )
    bi, build = builds[0]
    pi, pack = packs[0]
    ui, upload = uploads[0]
    assert bi < pi < ui, ' I34 actual workflow must build before packing before uploading'
    expected_artifact = 'edi-native-${{ env.PLATFORM_SDK }}'
    if job.get('env', {}).get('APP_PLATFORM') == 'Windows':
        expected_artifact = 'edi-native-win-64'
    assert upload.get('with', {}).get('artifact' if checked else 'name') == (
        expected_artifact if checked else 'edi-native-${{ matrix.sdk }}'
    ), 'The producer artifact name matches the platform-addressed native consumer'
    assert upload.get('with', {}).get('path') == 'build/edi-native-artifact', (
        'The producer uploads only its validated tar and binding manifest directory'
    )

    if checked:
        assert upload['with'].get('if-no-files-found') == 'error', (
            'The checked handoff must fail when the validated native artifact is missing'
        )
        assert not any(
            step.get('uses', '').startswith('actions/upload-artifact@') for step in steps
        ), 'The native build must publish only through its source-aware store action'
    for step in (build, pack, upload):
        for event in ('pull_request', 'push', 'workflow_dispatch'):
            bindings = (
                {'needs.changes.outputs.mode': 'full', 'needs.changes.outputs.macos_only': 'false'}
                if checked
                else {}
            )
            states = {'changes': 'success', SDK_JOB: 'success'} if checked else None
            reached(job, event, bindings=bindings, states=states)
            reached(step, event)
    environment = {**job.get('env', {}), **build.get('env', {})}
    assert environment.get('EDI_CORE_TARGETS') == 'edi_tests edi_integration_tests', (
        ' I34 producer build must include the independently required native test target'
    )
    assert str(environment.get('EDI_NATIVE_ARTIFACT', '0')) == '0', (
        ' I34 producer must build, never accidentally restore artifact mode'
    )
    return builds[0], packs[0], uploads[0]


@pytest.mark.parametrize(
    'defect',
    ['missing-build', 'upload-first', 'pack-first', 'target', 'mode', 'build-if', 'job-if'],
)
def test_native_producer_contract_refuses_missing_reordered_or_nonbuilding_work(defect):
    job = {
        'steps': [
            {
                'run': 'pixi run core-build',
                'id': 'build',
                'env': {'EDI_CORE_TARGETS': 'edi_tests edi_integration_tests'},
            },
            {'run': 'pixi run python tools/ci/edi_native.py pack --out "$RUNNER_TEMP/edi-native"'},
            {
                'uses': 'actions/upload-artifact@ea165f8d65b6e75b540449e92b4886f43607fa02',
                'with': {
                    'name': 'edi-native-${{ matrix.sdk }}',
                    'path': 'build/edi-native-artifact',
                },
            },
        ]
    }
    producer_boundary(job)
    mutant = copy.deepcopy(job)
    if defect == 'missing-build':
        mutant['steps'].pop(0)
    elif defect == 'upload-first':
        mutant['steps'] = [mutant['steps'][2], *mutant['steps'][:2]]
    elif defect == 'pack-first':
        mutant['steps'][:2] = mutant['steps'][1::-1]
    elif defect == 'target':
        mutant['steps'][0]['env']['EDI_CORE_TARGETS'] = 'edi_core'
    elif defect == 'mode':
        mutant['steps'][0]['env']['EDI_NATIVE_ARTIFACT'] = '1'
    elif defect == 'build-if':
        mutant['steps'][0]['if'] = False
    else:
        mutant['if'] = "github.ref == 'refs/heads/main'"
    with pytest.raises(
        AssertionError,
        match='required workflow route' if defect in {'build-if', 'job-if'} else 'I34',
    ):
        producer_boundary(mutant)

    require_public_producer_escapes(defect)


def require_public_producer_escapes(defect):
    data = jobs()
    public_build_boundary(data, 'native', 'linux-64')
    changed = copy.deepcopy(data)
    public_mutant = changed['native-linux']
    steps = public_mutant['steps']
    build, pack, upload = (index for index, _ in producer_boundary(public_mutant, checked=True))
    if defect == 'missing-build':
        steps.pop(build)
    elif defect == 'upload-first':
        steps.insert(build, steps.pop(upload))
    elif defect == 'pack-first':
        steps.insert(build, steps.pop(pack))
    elif defect == 'target':
        steps[build]['env']['EDI_CORE_TARGETS'] = 'edi_core'
    elif defect == 'mode':
        public_mutant['env']['EDI_NATIVE_ARTIFACT'] = '1'
    elif defect == 'build-if':
        steps[build]['if'] = False
    else:
        public_mutant['if'] = True
    with pytest.raises(AssertionError):
        public_build_boundary(changed, 'native', 'linux-64')
    if defect == 'build-if':
        disabled = copy.deepcopy(data)
        use = next(
            step for step in disabled['test-linux']['steps'] if 'cpp-test' in step.get('run', '')
        )
        use['if'] = False
        with pytest.raises(AssertionError, match='independent check'):
            public_build_boundary(disabled, 'native', 'linux-64')


def public_native_transfer(steps, index, name):
    transports = [
        (i, step)
        for i, step in enumerate(steps)
        if step.get('uses') == './.github/actions/edi-native'
    ]
    assert len(transports) == 1, 'Each consumer selects one same-run native artifact action'
    transfer_index, transfer = transports[0]
    assert transfer_index < index, 'Artifact selection precedes restoration and first use'
    assert set(transfer['with']) == {'platform'}, (
        'Default native consumers restore this run and cannot select another producer run'
    )
    assert transfer.get('with', {}).get('platform') in {
        "${{ runner.os == 'macOS' && 'osx-arm64' || 'linux-64' }}",
        '${{ matrix.sdk }}',
    }, 'Each consumer requests its actual platform artifact rather than a sibling platform'
    guard = {'app': "runner.os != 'Windows'", **dict.fromkeys(NIGHTLY_MARKERS, NIGHTLY_GUARD)}.get(
        name
    )
    assert step_condition(transfer) == guard and not transfer.get('continue-on-error'), (
        'The native artifact action cannot be optional or bypassed'
    )
    for step in steps:
        assert str(step.get('env', {}).get('EDI_NATIVE_ARTIFACT', '1')) == '1', (
            'A later consumer step cannot switch artifact restoration back to compilation'
        )


def native_action_boundary(action):
    assert action['inputs']['run-id'].get('default') == '', (  # noqa: PLC1901 - absence and non-string defaults refuse
        'Native downloads default to the current run when no producer is supplied'
    )
    steps = action['runs']['steps']
    downloads = download_attempts(steps)
    options = downloads[0]['with']
    assert all(attempt['with'] == options for attempt in downloads), (
        'Every retry addresses the same native artifact'
    )
    wait = steps[0]
    script = wait.get('run', '').splitlines()
    assert (
        wait.get('name') == "Wait for this platform's native build"
        and wait.get('if') == "inputs.run-id == ''"
        and wait.get('env', {}).get('NATIVE_PLATFORM') == '${{ inputs.platform }}'
        and any(line.startswith('case "$NATIVE_PLATFORM" in ') for line in script)
        and 'python3 tools/ci/crysta_sdk_wait.py --job "edi-native-$NATIVE_PLATFORM" "$job"'
        in script
        and steps.index(wait) < steps.index(downloads[0])
        and not wait.get('continue-on-error')
    ), 'Current-run consumers require the same-platform wait before the first download'
    assert all(name.casefold() != 'platform' for step in steps for name in step.get('env', {})), (
        'Native action environment names cannot collide with MSVC Platform'
    )
    assert all(
        f"{platform}) job='native · {os}'" in wait['run'] for platform, os in SDK_OS.items()
    ), 'Each native wait observes the producer on its selected platform'
    assert options.get('name') == 'edi-native-${{ inputs.platform }}', (
        'Native artifact names bind their platform'
    )
    assert options.get('path') == 'build/edi-native-artifact', (
        'The native checker reads the selected download directory'
    )
    assert options.get('run-id') == '${{ inputs.run-id }}', (
        'Native downloads address only the caller-selected producer or the current run'
    )
    assert options.get('github-token') == "${{ inputs.run-id != '' && github.token || '' }}", (
        'An explicit producer uses this repository token; default restoration stays same-run'
    )
    assert options.get('repository', '${{ github.repository }}') == '${{ github.repository }}', (
        'Native downloads address this repository'
    )
    assert not options.get('pattern') and not options.get('merge-multiple'), (
        'Native downloads cannot merge sibling artifacts'
    )
    assert not any('cache' in step.get('uses', '') for step in steps), (
        'A cache cannot replace native artifact transport'
    )
    selectors = [step for step in steps if 'EDI_NATIVE_ARTIFACT=1' in step.get('run', '')]
    assert len(selectors) == 1, 'The consumer explicitly enables refuse-without-compile mode'
    assert selectors[0].get('env', {}).get('PRODUCER_RUN_ID') == '${{ inputs.run-id }}', (
        'The restore checker receives the same producer identity selected for download'
    )
    assert (
        steps.index(downloads[-1]) < steps.index(selectors[0])
        and 'if' not in selectors[0]
        and not selectors[0].get('continue-on-error')
    ), 'Artifact download precedes selection for restoration'
    return selectors[0]['run']


@pytest.mark.parametrize(
    'damage',
    [
        'run-id',
        'repository',
        'name',
        'path',
        'pattern',
        'merge-multiple',
        'cache',
        'optional',
        'disabled',
        'mode',
    ],
)
def test_native_action_refuses_foreign_optional_and_fallback_routes(tmp_path, damage):
    action = yaml.safe_load((ROOT / '.github/actions/edi-native/action.yml').read_text())
    selector = native_action_boundary(action)
    import os  # noqa: PLC0415
    import subprocess  # noqa: PLC0415 - execute only the authored transport selector

    for run_id in ('', '431'):
        environment = tmp_path / ('job-environment-' + (run_id or 'current'))
        subprocess.run(
            [environment_bash(), '-e', '-c', selector],
            env={**os.environ, 'GITHUB_ENV': str(environment), 'PRODUCER_RUN_ID': run_id},
            check=True,
            capture_output=True,
            timeout=5,
        )
        expected = 'EDI_NATIVE_ARTIFACT=1\n'
        if run_id:
            expected += 'EDI_NATIVE_PRODUCER_RUN_ID=431\n'
        assert environment.read_text() == expected, (
            'The action selects artifact mode and forwards only the explicitly addressed producer'
        )
    for section, key, replacement in (
        ('download', 'github-token', '${{ secrets.OTHER_TOKEN }}'),
        ('selector', 'PRODUCER_RUN_ID', '${{ github.run_id }}'),
        ('input', 'default', '431'),
    ):
        changed = copy.deepcopy(action)
        download = download_attempts(changed['runs']['steps'])[-1]
        select = changed['runs']['steps'][-1]
        spelling = {
            'download': download['with'],
            'selector': select['env'],
            'input': changed['inputs']['run-id'],
        }
        spelling[section][key] = replacement
        with pytest.raises(AssertionError):
            native_action_boundary(changed)
    for alias in ('PLATFORM', 'Platform', 'platform'):
        changed = copy.deepcopy(action)
        changed['runs']['steps'][0]['env'][alias] = '${{ inputs.platform }}'
        with pytest.raises(AssertionError, match='collide with MSVC Platform'):
            native_action_boundary(changed)
    mutant = copy.deepcopy(action)
    download = download_attempts(mutant['runs']['steps'])[-1]
    if damage == 'cache':
        download['uses'] = 'actions/cache/restore@v4'
    elif damage in {'optional', 'disabled'}:
        download['continue-on-error' if damage == 'optional' else 'if'] = (
            True if damage == 'optional' else 'false'
        )
    elif damage == 'mode':
        mutant['runs']['steps'][-1]['run'] = 'echo EDI_NATIVE_ARTIFACT=0'
    else:
        download['with'][damage] = 'foreign'
    with pytest.raises(AssertionError):
        native_action_boundary(mutant)


def native_ancestors(data, name, trail=()):
    assert name in data, 'Artifact scheduling must reference an existing workflow job'
    assert name not in trail, 'Artifact scheduling cannot rely on a cyclic dependency graph'
    dependencies = data[name].get('needs', [])
    dependencies = [dependencies] if isinstance(dependencies, str) else dependencies
    ancestors = set(dependencies)
    for dependency in dependencies:
        ancestors.update(native_ancestors(data, dependency, (*trail, name)))
    return ancestors


def assert_qualification_native_producer(job, transfers):
    assert job.get('environment') == 'crysta-source' and job.get('needs') == 'changes', (
        'Earlier-run qualification follows the changes plan in the protected source environment'
    )
    env = job.get('env', {})
    assert (
        env.get('APP_PLATFORM') == 'Linux'
        and env.get('APP_SDK') == 'linux-64'
        and [runner[1] for runner in self_hosted_runners(job)] == ['Linux']
    ), 'Earlier-run qualification uses only the Linux runner and SDK'
    selectors = [step for step in job['steps'] if step.get('id') == 'producer']
    assert len(selectors) == 1, 'Qualification needs exactly one earlier-run producer selector'
    selector = selectors[0]
    assert selector.get('env', {}).get('REPLAY_SOURCE') == '${{ inputs.replay_app_from }}', (
        'The producer lookup uses the earlier-run dispatch input'
    )
    assert shlex.split(selector.get('run', '')) == [
        'python3',
        'tools/ci/find_native_artifact.py',
        '--app',
        '$APP_PLATFORM',
        '--from-run',
        '$REPLAY_SOURCE',
    ], 'Qualification resolves a producer from the requested earlier run and Linux platform'
    assert (
        len(transfers) == 1
        and transfers[0].get('with')
        == {
            'platform': 'linux-64',
            'run-id': '${{ steps.producer.outputs.run-id }}',
        }
        and job['steps'].index(selector) < job['steps'].index(transfers[0])
        and all(
            'if' not in step and not step.get('continue-on-error')
            for step in (selector, transfers[0])
        )
    ), 'Qualification requires the Linux native artifact from the exact selected earlier run'


def native_reusers_wait_for_producer(data):
    reusers = {
        name: [
            step
            for step in job.get('steps', [])
            if step.get('uses') == './.github/actions/edi-native'
        ]
        for name, job in data.items()
        if any(step.get('uses') == './.github/actions/edi-native' for step in job.get('steps', []))
    }
    assert reusers, 'The workflow must expose its real native artifact restoration routes'
    if 'qualify-app-linux' in data:
        assert_qualification_native_producer(
            data['qualify-app-linux'], reusers.pop('qualify-app-linux', [])
        )
    for name, transfers in reusers.items():
        assert len(transfers) == 1 and set(transfers[0].get('with', {})) == {'platform'}, (
            'Every native consumer waits for its own platform in the current run'
        )
        runners = {runner[1] for runner in self_hosted_runners(data[name])}
        assert len(runners) == 1, 'Each artifact reuser has one platform'
        platform = next(sdk for sdk, host in SDK_OS.items() if host in runners)
        assert selects_sdk(transfers[0], platform, env=data[name].get('env', {})), (
            'An artifact reuser selects its own platform with an available native artifact'
        )
        ancestors = native_ancestors(data, name)
        expected_app = set() if name == 'selector-receipt' else {APP_JOBS[platform]}
        assert ancestors & set(APP_JOBS.values()) == expected_app, (
            'An artifact reuser waits for its own app producer only when it consumes that app'
        )
        native = data.get(NATIVE_JOBS[platform], {})
        assert native.get('name') == f'native · {SDK_OS[platform]}', (
            'Every native download addresses a separately named same-platform producer'
        )
        assert SDK_JOB in ancestors, (
            'Every native artifact descends from the qualified SDK handoff'
        )
    return set(reusers)


def test_every_actual_native_artifact_reuser_waits_for_completed_producer():
    data = jobs()
    assert 'qualify-app-linux' in data, 'The workflow retains its protected qualification route'
    reusers = native_reusers_wait_for_producer(data)
    for name in reusers:
        changed = copy.deepcopy(data)
        deps = changed[name]['needs']
        wrong = (
            'build-macos' if 'build-macos' not in native_ancestors(data, name) else 'build-linux'
        )
        changed[name]['needs'] = [*deps, wrong]
        with pytest.raises(AssertionError, match='own app producer'):
            native_reusers_wait_for_producer(changed)
    for field, replacement in (
        ('run-id', '${{ github.run_id }}'),
        ('run-id', '77'),
        ('run-id', None),
        ('platform', 'osx-arm64'),
        ('if', False),
        ('continue-on-error', True),
    ):
        changed = copy.deepcopy(data)
        transfer = next(
            step
            for step in changed['qualify-app-linux']['steps']
            if step.get('uses') == './.github/actions/edi-native'
        )
        target = transfer['with'] if field in {'platform', 'run-id'} else transfer
        if replacement is None:
            del target[field]
        else:
            target[field] = replacement
        with pytest.raises(AssertionError, match='exact selected earlier run'):
            native_reusers_wait_for_producer(changed)
    changed = copy.deepcopy(data)
    changed['future-unordered-consumer'] = {
        'steps': [{'uses': './.github/actions/edi-native', 'with': {'run-id': '77'}}],
        'needs': 'changes',
    }
    with pytest.raises(AssertionError, match='current run'):
        native_reusers_wait_for_producer(changed)


def test_native_artifact_scheduling_accepts_real_transitive_edges_and_refuses_graph_escapes():
    data = {
        'changes': {},
        SDK_JOB: {'needs': 'changes'},
        'native-linux': {'name': 'native · Linux', 'needs': ['changes', SDK_JOB]},
        'build-linux': {'needs': ['changes', SDK_JOB]},
        'build-macos': {'needs': ['changes']},
        'diagnostic-ready': {'needs': 'build-linux'},
        'reader': {
            'needs': 'diagnostic-ready',
            'runs-on': 'ubuntu-24.04',
            'steps': [{'uses': './.github/actions/edi-native', 'with': {'platform': 'linux-64'}}],
        },
    }
    assert native_reusers_wait_for_producer(data) == {'reader'}, (
        'The app and SDK remain transitive prerequisites beside the named native producer'
    )
    changed = copy.deepcopy(data)
    del changed['native-linux']
    with pytest.raises(AssertionError, match='separately named same-platform producer'):
        native_reusers_wait_for_producer(changed)
    for escape in ('absent-job', 'reader', 'build-macos', 'changes'):
        changed = copy.deepcopy(data)
        changed['diagnostic-ready']['needs'] = escape
        with pytest.raises(AssertionError):
            native_reusers_wait_for_producer(changed)


def test_browser_diagnostics_wait_for_native_completion_without_requiring_native_test_success():
    workflow = jobs()
    producer = workflow['build-webassembly']
    browser = workflow['test-webassembly']
    assert set(producer['needs']) == {'changes', SDK_JOB} and set(browser['needs']) == {
        'changes',
        'build-webassembly',
    }, 'The WebAssembly build starts beside Linux and its tests wait for the browser artifact'
    for key in (
        'build-webassembly',
        'test-webassembly',
        'static-webassembly',
        'report-webassembly',
    ):
        assert not active(
            workflow[key],
            'pull_request',
            **ci_route(workflow, 'pull_request', 'dev'),
            states={
                'changes': 'success',
                'build-webassembly': 'skipped',
                'test-webassembly': 'skipped',
            },
        ), 'Fast pull requests cannot allocate any browser job'
    event = 'workflow_dispatch'
    full = ci_route(workflow, event, bindings={'inputs.release': True})
    assert active(producer, event, states={'changes': 'success'}, **full), (
        'The release candidate selects the browser producer'
    )
    core = ci_route(workflow, 'workflow_dispatch', bindings={'inputs.core_only': True})
    assert not active(producer, 'workflow_dispatch', states={'changes': 'success'}, **core), (
        'The browser producer retains the explicit core-only selection'
    )
    states = {'changes': 'success', 'build-webassembly': 'success', 'build-linux': 'failure'}
    assert active(browser, event, states=states, **full), (
        'Native test failure after upload must still permit independent browser diagnostics'
    )
    assert not active(browser, event, states=states, cancelled=True, **full), (
        'A cancelled workflow must not launch independent browser diagnostics'
    )
    assert not active(browser, 'pull_request', states=states, fork=True, **full), (
        'Native diagnostic independence must retain the trusted-repository boundary'
    )
    assert not active(browser, event, states={**states, 'build-webassembly': 'failure'}, **full), (
        'A failed browser producer must prevent its test job from starting'
    )
    waiter = next(step for step in browser['steps'] if 'crysta_sdk_wait.py' in step.get('run', ''))
    assert "--job edi-native-linux-64 'build · Linux'" in waiter['run'], (
        'The browser step waits for the Linux native artifact from its named producer'
    )


@pytest.mark.parametrize('escape', ['producer-id', 'unguarded', 'implicit-success', 'optional'])
def test_native_reporting_requires_actual_build_and_retains_earlier_reds(escape):
    data = jobs()
    public_build_boundary(data, 'native', 'linux-64')
    bad = copy.deepcopy(data)
    steps = bad['test-linux']['steps']
    build = next(step for step in steps if step.get('id') == 'build')
    use = next(step for step in steps if 'cpp-test' in step.get('run', ''))
    if escape == 'producer-id':
        build['id'] = 'unrelated'
    elif escape == 'unguarded':
        use['if'] = '!cancelled()'
    elif escape == 'implicit-success':
        use['if'] = "steps.build.outcome == 'success'"
    else:
        use['continue-on-error'] = True
    with pytest.raises(AssertionError):
        public_build_boundary(bad, 'native', 'linux-64')


def test_crysta_full_python_shards_wait_for_the_single_cache_producer():
    pipeline = load_workflow(ROOT / '.github/workflows/crysta.yml')['jobs']
    assert {'python-full-cache', 'python-full'} <= pipeline.keys(), (
        'The full Linux Python matrix needs a dedicated compiler cache producer'
    )
    prepare, shards = pipeline['python-full-cache'], pipeline['python-full']
    assert prepare['needs'] == 'plan' and 'strategy' not in prepare, (
        'The plan starts one cache producer independently of every shard'
    )
    assert set(shards['needs']) == {'plan', 'python-full-cache'}, (
        'Every full Python shard waits for both the plan and the producer'
    )
    route = {'inputs.linux': True}
    event = 'workflow_dispatch'
    assert active(prepare, event, bindings=route), 'A selected Linux pin starts cache preparation'
    for outcome in ('success', 'failure', 'skipped', 'cancelled'):
        assert active(shards, event, states={'python-full-cache': outcome}, bindings=route) is (
            outcome == 'success'
        ), 'Full Python consumes the successful preparation result'
        assert not active(
            shards, event, states={'plan': outcome}, cancelled=True, bindings=route
        ), 'Cancellation stops the Python matrix even after a successful plan'
    for job in (prepare, shards):
        for outcome in ('failure', 'skipped'):
            assert not active(job, event, states={'plan': outcome}, bindings=route), (
                'A missing successful plan cannot launch Python work'
            )
        assert not active(job, event, bindings={'inputs.linux': False}), (
            'A wheels-only pin cannot launch the full Python cache or matrix'
        )
        assert not active(job, 'pull_request', fork=True, bindings=route), (
            'A fork cannot allocate the protected Crysta Python jobs'
        )


def test_fast_assistant_witness_uses_no_full_app_artifact():
    data = jobs()
    steps = data['build-linux']['steps']
    previous, producer, pack = (
        next(step for step in steps if step.get('id') == name)
        for name in ('previous-app', 'apphost', 'app-artifact')
    )
    witness = next(
        step
        for step in steps
        if step.get('name') == 'Check assistant UI witnesses before app artifact transfer'
    )
    outcomes = {
        ('build', 'outcome'): 'success',
        ('inputs', 'run'): 'true',
        ('apphost', 'outcome'): 'success',
    }
    fast = ci_route(data, 'pull_request', 'dev')
    event = 'workflow_dispatch'
    full = ci_route(data, event, bindings={'inputs.release': True})
    assert active(producer, 'pull_request', outputs=outcomes, **fast), (
        'The selected fast App route builds the executable set locally'
    )
    assert active(witness, 'pull_request', outputs=outcomes, **fast), (
        'The assistant witness can run with only the local fast build'
    )
    for step in (previous, pack):
        assert not active(step, 'pull_request', outputs=outcomes, **fast), (
            'Fast App checks neither look up nor pack a full App artifact'
        )
        assert active(step, event, outputs=outcomes, **full), (
            'The full route retains its qualified App reuse and packaging'
        )
    assert active(witness, event, outputs=outcomes, **full), (
        'The full App producer keeps the same assistant witness before artifact transfer'
    )
