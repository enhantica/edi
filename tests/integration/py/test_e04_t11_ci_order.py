"""Owner 2026-10-04: each core starts early; repair runs cannot count as full CI."""

import copy
import os
import subprocess
from pathlib import Path

import pytest
import yaml

from tests.fixtures.e09_t75_workflow import (
    CI_ROUTES,
    STORE_ACTION,
    active,
    artifact_options,
    ci_jobs,
    ci_route,
    load_workflow,
    require_reporting_step,
)
from tests.fixtures.native_process import environment_bash
from tests.integration.py.test_e09_t75_native_workflow import (
    APP_JOBS,
    SDK_JOB,
    SYSTEM_JOBS,
    TEST_JOBS,
    public_build_boundary,
    public_profile,
)

ROOT = Path(__file__).resolve().parents[3]


def browser_build_key(jobs):
    return 'build-webassembly' if 'build-webassembly' in jobs else 'app-wasm'


def test_platform_cores_wait_only_for_their_own_native_build():
    jobs = ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])
    if public_profile(jobs):
        public_build_boundary(jobs, 'core')
        cores = [jobs[name] for name in TEST_JOBS.values()]
        cores.extend(jobs[name] for name in SYSTEM_JOBS.values())
        for sdk in SYSTEM_JOBS:
            public_build_boundary(jobs, 'system', sdk)
    else:
        cores = []
        for core, native, sdk in [
            ('core', 'native', 'linux-64'),
            ('core-macos', 'native-macos', 'osx-arm64'),
        ]:
            assert set(jobs[core]['needs']) == {'changes', native}, (
                'each platform core starts when its own native build finishes'
            )
            assert [leg['sdk'] for leg in jobs[core]['strategy']['matrix']['include']] == [sdk], (
                'each early core runs exactly its prescribed platform'
            )
            cores.append(jobs[core])
    for core in cores:
        assert_core_failure_reporting(core)


def test_full_ci_consumers_run_on_every_event_and_only_skip_core_only_repairs(tmp_path):
    jobs = ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])
    public = public_profile(jobs)
    browser_build = browser_build_key(jobs)
    for event, base in CI_ROUTES:
        for release in (False, True) if event == 'workflow_dispatch' else (False,):
            route = ci_route(jobs, event, base, bindings={'inputs.release': release})
            states = {'changes': 'success'}
            downstream = ['lint', 'audit', 'notebooks', 'docs', browser_build]
            if not public:
                downstream.extend(('cli-python', 'app'))
            for key in downstream:
                assert active(jobs[key], event, **route, states=states) == (
                    not public
                    or event == 'workflow_dispatch'
                    or (key == 'lint' and base != 'main')
                ), 'Fast routes retain lint and full routes activate all downstream checks'
                repair = ci_route(jobs, 'workflow_dispatch', bindings={'inputs.core_only': True})
                assert not active(jobs[key], 'workflow_dispatch', **repair, states=states), (
                    'Explicitly requested core-only repair skips downstream consumers'
                )
            keys = (
                ['changes', 'crysta-sdk', 'build-linux', *SYSTEM_JOBS.values()]
                if public
                else ['changes', 'pin-currency', 'native', 'core', 'native-macos', 'core-macos']
            )
            for key in keys:
                assert active(
                    jobs[key],
                    'workflow_dispatch',
                    **repair,
                    states={**states, 'crysta-sdk': 'success'},
                ) == (key not in SYSTEM_JOBS.values()), (
                    'Core-only keeps the core jobs and includes system on nightly or release'
                )

    if public:
        assert_combined_jobs_skip_app_in_core_only_repair(jobs, tmp_path)


def assert_combined_jobs_skip_app_in_core_only_repair(jobs, tmp_path):
    for name in ('build-linux', 'build-macos'):
        steps = jobs[name]['steps']
        inputs = next(step for step in steps if step.get('id') == 'inputs')
        output = tmp_path / name
        replay = subprocess.run(
            [environment_bash(), '-eu', '-c', inputs['run']],
            env={
                **os.environ,
                'MODE': 'core',
                'FAST_APP': 'true',
                'GITHUB_EVENT_NAME': 'workflow_dispatch',
                'GITHUB_OUTPUT': str(output),
            },
            capture_output=True,
            text=True,
            check=False,
            timeout=2,
        )
        assert replay.returncode == 0 and output.read_text() == 'run=false\n', (
            'A core-only repair selects no app work in the real Unix input step'
        )
        build = next(step for step in steps if step.get('id') == 'apphost')
        assert not active(
            build,
            'workflow_dispatch',
            outputs={('inputs', 'run'): 'false', ('build', 'outcome'): 'success'},
            bindings={
                'runner.os': jobs[name]['env']['APP_PLATFORM'],
                'needs.changes.outputs.mode': 'core',
            },
        ), 'The Unix platform cannot build the app during a core-only repair'
    windows = jobs['build-windows']['steps']
    packaging = next(step for step in windows if step.get('id') == 'app-ccache')
    assert all(
        active(
            packaging,
            'workflow_dispatch',
            **ci_route(jobs, 'workflow_dispatch', bindings={'inputs.core_only': repair}),
        )
        == (not repair)
        for repair in (False, True)
    ), 'Windows starts app packaging only on a full route'


def test_pages_visibility_and_webapp_default_retention_follow_the_public_profile():
    jobs = ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])
    if public_profile(jobs):
        pages = yaml.safe_load((ROOT / '.github/workflows/pages.yml').read_text())['jobs']
        # Publish either component while preserving its deployed counterpart.
        assert set(pages) == {
            'pin',
            'crysta-sdk',
            'docs',
            'wasm',
            'publish-docs',
            'publish-wasm',
        }, 'Public Pages retains both component build and publication routes'
        assert all(
            job.get('steps') or job.get('uses') == './.github/workflows/crysta-archives.yml'
            for job in pages.values()
        ), 'Every Pages route must do real work'
        assert pages['crysta-sdk']['needs'] == 'pin' and (
            pages['crysta-sdk']['with']['crysta-sha'] == '${{ needs.pin.outputs.sha }}'
        ), 'Pages passes its selected source commit to the archive handoff'
        for event in ('push', 'workflow_dispatch'):
            for component in ('docs', 'wasm', 'all'):
                for kind in ('docs', 'wasm'):
                    expected = kind == 'wasm' if event == 'push' else component in {kind, 'all'}
                    assert active(pages[kind], event, component=component) == expected, (
                        'Push builds the browser app; dispatch selects either component'
                    )
                    publish = pages['publish-' + kind]
                    assert publish['needs'] == kind, (
                        'A component publication must wait for its own successful build'
                    )
                    assert active(publish, event, states={kind: 'success'}) == (kind == 'wasm'), (
                        'A branch can publish only the successfully built browser app'
                    )
                    assert not active(publish, event, states={kind: 'failure'}), (
                        'A failed component build must never publish'
                    )
                    assert not active(publish, event, repository_private=True), (
                        'The publicly visible site deploys only from a public repository'
                    )
        tag = 'refs/tags/v26.19'
        assert active(pages['docs'], 'release', tag) and not active(
            pages['wasm'], 'release', tag
        ), 'A stable release builds the documentation from its tag and preserves the browser app'
        assert active(pages['publish-docs'], 'release', tag, states={'docs': 'success'}), (
            'A successful stable-tag site can publish'
        )
        places = ('pin', 'crysta-sdk')
        assert all(not active(pages[key], 'release', tag, prerelease=True) for key in places), (
            'A prerelease cannot acquire the documentation build inputs'
        )
        assert not active(
            pages['docs'], 'release', tag, states=dict.fromkeys(places, 'skipped'), prerelease=True
        ), 'Skipped prerequisites prevent the prerelease site from building'
        for kind in ('docs', 'wasm'):
            assert not active(pages[kind], 'pull_request', fork=True), (
                'Pages private SDK acquisition retains the fork credential boundary'
            )
    else:
        pages = {'pages': jobs['pages']}
        assert all(job.get('if') is False and job['steps'] for job in pages.values()), (
            'private CI retains Pages steps with deployment explicitly disabled'
        )
    uploads = [
        step
        for step in jobs[browser_build_key(jobs)]['steps']
        if artifact_options(step).get('name') == 'edi-webapp'
    ]
    assert len(uploads) == 1 and 'retention-days' not in uploads[0]['with'], (
        'Every full run uploads the webapp with repository default retention'
    )
    if public_profile(jobs):
        assert uploads[0]['uses'] == STORE_ACTION, 'The CI webapp uses the checked upload'
        store = yaml.safe_load((ROOT / STORE_ACTION / 'action.yml').read_text())
        uploads = [
            step
            for step in store['runs']['steps']
            if step.get('uses', '').partition('@')[0] == 'actions/upload-artifact'
        ]
        assert len(uploads) == 1, 'The checked store delegates artifact retention to one upload'
        (upload,) = uploads
        assert (
            upload['uses'] == 'actions/upload-artifact@ea165f8d65b6e75b540449e92b4886f43607fa02'
        ), 'The checked store uses the exact reviewed upload commit'
        assert (
            str(store['inputs']['retention-days']['default']) == '0'
            and upload['with']['retention-days'] == '${{ inputs.retention-days }}'
        ), 'The actual checked upload preserves the upstream repository-default retention value'
        pages_webapp = [
            step
            for step in pages['wasm']['steps']
            if artifact_options(step).get('name') == 'pages-webapp'
        ]
        assert (
            len(pages_webapp) == 1
            and pages_webapp[0]['uses'] == STORE_ACTION
            and ('retention-days' not in pages_webapp[0]['with'])
        ), 'Release Pages can still recover the checked WebAssembly artifact at default retention'
    assert not any('pages' in job.get('needs', []) for job in jobs.values()), (
        'site publication must not block another CI job'
    )


def assert_core_failure_reporting(core):
    # Before: the first red core cancelled its entire run. After owner 2026-10-06:
    # preserve the red core result while later jobs report their own failures.
    assert core.get('permissions', {}).get('actions') != 'write', (
        'core failure reporting must not retain run-cancellation authority'
    )
    system = any('pixi run system-tests-part' in step.get('run', '') for step in core['steps'])
    assert not core.get('continue-on-error') and not core.get('strategy', {}).get(
        'fail-fast', system
    ), 'a red core must remain a red run while both platform legs finish'
    assert not any('/cancel' in step.get('run', '') for step in core['steps']), (
        'a core failure must leave the remaining jobs available to report failures'
    )
    commands = [s.get('run', '').strip() for s in core['steps']]
    split = any('core-tests' in cmd.split() for cmd in commands)
    if system:
        required = [
            step
            for step in core['steps']
            if step.get('run', '').strip()
            == 'pixi run system-tests-part ${{ matrix.part }} "$SYSTEM_PARTS" "$SYSTEM_TIER"'
        ]
        assert len(required) == 1 and 'if' not in required[0], (
            'The system tier retains its full event-selected scope'
        )
    elif split:
        for task in ('cpp-test', 'core-tests'):
            steps = [step for step in core['steps'] if task in step.get('run', '').split()]
            assert len(steps) == 1, 'The platform runs each required core tier exactly once'
            shard = {
                'needs.changes.outputs.mode': 'full',
                'needs.changes.outputs.fast_core': 'false',
            }
            if task == 'cpp-test':
                shard['steps.shard.outputs.cpp_unit'] = 'true'
            require_reporting_step(steps[0], 'build', bindings=shard)
    else:
        required = [s for s in core['steps'] if 'pixi run group-quick' in s.get('run', '')]
        assert len(required) == 1 and 'pixi run group-full' in required[0]['run'], (
            'the red-run control must reach both real event-selected core test groups'
        )
        assert 'if' not in required[0], 'The core tier retains its full event-selected scope'
    optional = [step for step in core['steps'] if step.get('continue-on-error')]
    if system:
        optional.remove(require_system_preparation_reporting(core['steps'], required[0]))
        # Before: no other optional step but the machine's. After: also the builders' toolchain,
        # which a test installs itself when this step could not.
        command = 'pixi run -e app wasm-toolchain'
        (toolchain,) = (step for step in core['steps'] if step.get('run', '').strip() == command)
        assert toolchain['if'] == "${{ env.SYSTEM_TIER == 'builders' }}", (
            'Only the app builders prepare the WebAssembly toolchain'
        )
        assert core['steps'].index(toolchain) < core['steps'].index(required[0]), (
            'The toolchain is installed before the tests that build with it'
        )
        optional.remove(toolchain)
    allowed = {
        'Print the machine': 'machine.sh',
        'Print the machine after the build': 'machine.sh',
        'Check assistant UI witnesses after app artifact transfer': 'edi_assistant_ui_tests',
    }
    assert len(optional) <= 2 and all(
        step.get('name') in allowed and allowed[step['name']] in step.get('run', '')
        for step in optional
    ), 'Only machine and transfer diagnostics may continue after a failure'
    if any('edi_assistant_ui_tests' in step.get('run', '') for step in optional):
        assert any(
            'app-test-assistant-ui' in step.get('run', '') and not step.get('continue-on-error')
            for step in core['steps']
        ), 'The transfer witness leaves the required assistant UI suite in path'


def require_system_preparation_reporting(steps, tests):
    sources = [step for step in steps if step.get('id') == 'deps-sources']
    assert len(sources) == 1, 'Each system shard has a single source preparation step'
    source = sources[0]
    assert (
        source.get('run') == 'pixi run --skip-deps python tools/ci/fetch_deps_sources.py'
        and source.get('continue-on-error') is True
        and 'if' not in source
    ), 'System jobs attempt source preparation and still test if it fails'
    notice = [
        step
        for step in steps
        if step.get('name') == 'Go on without the pinned sources if they were not fetched'
    ]
    failure = [step for step in steps if step.get('name') == 'The pinned sources were fetched']
    assert len(notice) == len(failure) == 1, (
        'A failed source preparation both marks the missing input and leaves a red job result'
    )
    notice, failure = notice[0], failure[0]
    assert steps.index(source) < steps.index(notice) < steps.index(tests) < steps.index(failure), (
        'System tests run after the missing-input notice and before the hard preparation failure'
    )
    assert (
        not tests.get('continue-on-error')
        and not notice.get('continue-on-error')
        and not failure.get('continue-on-error')
        and failure.get('run', '').strip().splitlines()[-1:] == ['exit 1']
        and 'build/ci/_deps' in notice.get('run', '')
        and 'EDI_NOT_PREPARED=' in notice.get('run', '')
        and '$GITHUB_ENV' in notice.get('run', '')
    ), 'The preparation notice reaches pytest and the restored failure cannot be turned green'
    for outcome in ('success', 'failure', 'skipped'):
        outputs = {('deps-sources', 'outcome'): outcome, ('deps-sources', 'conclusion'): 'success'}
        for earlier in ('success', 'failure'):
            for cancelled in (False, True):
                context = {
                    'outputs': outputs,
                    'states': {'earlier': earlier},
                    'cancelled': cancelled,
                }
                assert all(
                    active(step, 'workflow_dispatch', **context)
                    == (outcome == 'failure' and not cancelled)
                    for step in (notice, failure)
                ), 'Both preparation handlers use the raw failure even after a later test failure'
    return source


@pytest.mark.parametrize('event', ['pull_request', 'push', 'schedule', 'workflow_dispatch'])
@pytest.mark.parametrize('upstream', ['success', 'failure', 'skipped'])
def test_later_jobs_report_after_core_and_native_results(event, upstream):
    jobs = ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])
    browser_build = browser_build_key(jobs)
    bases = ('dev', 'main') if event == 'pull_request' else ('',)
    for base in bases:
        for release in (False, True) if event == 'workflow_dispatch' else (False,):
            route = ci_route(jobs, event, base, bindings={'inputs.release': release})
            states = {
                'changes': 'success',
                **dict.fromkeys(APP_JOBS.values(), upstream),
                SDK_JOB: 'success' if active(jobs[SDK_JOB], event, **route) else 'skipped',
            }
            for name in (
                'audit',
                'notebooks',
                'docs',
                browser_build,
                *SYSTEM_JOBS.values(),
                *APP_JOBS.values(),
            ):
                desktop = name in APP_JOBS.values()
                full = event == 'workflow_dispatch'
                expected = (
                    full if not desktop else full or (name == 'build-linux' and base != 'main')
                )
                if name in SYSTEM_JOBS.values():
                    expected = name == SYSTEM_JOBS['linux-64'] and full and upstream == 'success'
                assert active(jobs[name], event, states=states, **route) == expected, (
                    'Ordinary full runs select each due build and use the Linux system job'
                )
                assert not jobs[name].get('continue-on-error'), (
                    'Later reporting retains each job failure in the overall conclusion'
                )
    if event == 'workflow_dispatch':
        macos_full = ci_route(jobs, event, bindings={'inputs.macos_full': True})
        for platform, name in SYSTEM_JOBS.items():
            assert active(
                jobs[name], event, states={APP_JOBS[platform]: upstream}, **macos_full
            ) is (platform == 'osx-arm64' and upstream == 'success'), (
                'The macOS full dispatch starts system tests only after its own successful build'
            )


@pytest.mark.parametrize('event', ['pull_request', 'push', 'schedule', 'workflow_dispatch'])
@pytest.mark.parametrize('block', ['changes-failed', 'changes-skipped', 'cancelled', 'core-only'])
def test_reporting_keeps_source_cancellation_and_repair_boundaries(event, block):
    jobs = ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])
    states = {
        'changes': 'success',
        **dict.fromkeys(APP_JOBS.values(), 'failure'),
    }
    if block.startswith('changes-'):
        states['changes'] = 'failure' if block == 'changes-failed' else 'skipped'
    for name in ['audit', 'notebooks', 'docs', browser_build_key(jobs)]:
        assert not active(
            jobs[name],
            event,
            states=states,
            cancelled=block == 'cancelled',
            bindings={
                'needs.changes.outputs.macos_only': 'false',
                'needs.changes.outputs.mode': {
                    'core-only': 'core',
                    'changes-failed': '',
                    'changes-skipped': '',
                }.get(block, 'full'),
            },
        ), (
            'later reporting must refuse cancelled runs, failed source resolution '
            'and core-only repair'
        )
    assert all(
        not active(
            jobs[name],
            'pull_request',
            **ci_route(jobs, 'pull_request', 'main'),
            states=states,
            fork=True,
        )
        for name in ['audit', 'notebooks', 'docs', *APP_JOBS.values()]
    ), 'later reporting must retain the private SDK fork credential boundary'


def test_newer_heads_still_cancel_superseded_runs():
    workflows = ROOT / '.github/workflows'
    tests = yaml.safe_load((workflows / 'ci.yml').read_text())['concurrency']
    installers = yaml.safe_load((workflows / 'installers.yml').read_text())['concurrency']
    shared = 'edi-main-push-and-release'
    release = (
        "inputs.verify_published_preview == '' && "
        '(inputs.prepare_preview_release || inputs.release_plan_run)'
    )
    from tests.fixtures.e09_t75_workflow import expression_value  # noqa: PLC0415

    routes = [
        ('push', 'refs/heads/dev', True, 'single'),
        ('push', 'refs/heads/main', False, 'max'),
        ('workflow_dispatch', 'refs/heads/dev', False, 'max'),
        ('pull_request', 'refs/pull/42/merge', True, 'single'),
    ]
    for event, ref, supersedes, queue in routes:
        assert expression_value(tests['cancel-in-progress'], event, ref=ref) is supersedes, (
            'Only a later push to dev or to the same pull request supersedes an active run'
        )
        assert expression_value(tests['queue'], event, ref=ref) == queue, (
            'A full run retains its queued predecessors'
        )
    assert all(
        key in tests['group']
        for key in (
            'edi-tests-',
            'github.event.pull_request.number',
            'inputs.scheduled',
            'inputs.macos_full',
        )
    ), 'PR, nightly and weekly macOS test runs retain independent concurrency groups'
    # Other branches wait for a crysta commit's run, so a later push never cancels one.
    pin = yaml.safe_load((workflows / 'crysta-pin.yml').read_text())
    waited_for = [pin, *pin['jobs'].values()]
    assert not any((node.get('concurrency') or {}) for node in waited_for), (
        'A run whose crysta results other branches wait for is never superseded'
    )
    assert installers == {
        'group': (
            f"${{{{ {release} && '{shared}' || "
            "format('desktop-installers-{0}', github.event_name == 'push' && "
            'github.ref || github.run_id) }}'
        ),
        'cancel-in-progress': "${{ github.event_name == 'push' }}",
        'queue': f"${{{{ {release} && 'max' || 'single' }}}}",
    }, (
        'Publication shares the main Tests queue, preview verification has its own group, '
        'and ordinary installer pushes still supersede by ref'
    )


@pytest.mark.parametrize(
    'escape', ['cancel', 'permission', 'optional-job', 'optional-step', 'fail-fast']
)
def test_red_core_reporting_refuses_success_conversion_and_run_cancel_escapes(escape):
    jobs = ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])
    names = [*TEST_JOBS.values(), *SYSTEM_JOBS.values()]
    for name in names if public_profile(jobs) else ('core',):
        core = jobs[name]
        assert_core_failure_reporting(core)
        damaged = copy.deepcopy(core)
        if escape == 'cancel':
            damaged['steps'].append({'if': 'failure()', 'run': 'gh api run/cancel'})
        elif escape == 'permission':
            damaged['permissions'] = {'actions': 'write'}
        elif escape == 'optional-job':
            damaged['continue-on-error'] = True
        elif escape == 'optional-step':
            required = next(
                step
                for step in damaged['steps']
                if {'cpp-test', 'system-tests-part'} & set(step.get('run', '').split())
            )
            required['continue-on-error'] = True
        else:
            damaged.setdefault('strategy', {})['fail-fast'] = True
        with pytest.raises(AssertionError):
            assert_core_failure_reporting(damaged)

        if escape == 'optional-step' and name in SYSTEM_JOBS.values():
            for change in ('omit', 'optional', 'conclusion'):
                damaged = copy.deepcopy(core)
                verdict = next(
                    step
                    for step in damaged['steps']
                    if step.get('name') == 'The pinned sources were fetched'
                )
                if change == 'omit':
                    damaged['steps'].remove(verdict)
                elif change == 'optional':
                    verdict['continue-on-error'] = True
                else:
                    verdict['if'] = verdict['if'].replace('.outcome', '.conclusion')
                with pytest.raises(AssertionError):
                    assert_core_failure_reporting(damaged)


@pytest.mark.parametrize('failed_task', ['cpp-test', 'core-tests', 'system-tests-part'])
def test_split_test_step_propagates_each_real_command_failure(tmp_path, failed_task):
    jobs = ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])
    job = jobs['system' if failed_task == 'system-tests-part' else 'test-linux']
    assert_core_failure_reporting(job)
    tasks = (
        ('system-tests-part',)
        if failed_task == 'system-tests-part'
        else ('cpp-test', 'core-tests')
    )
    commands = [
        next(step['run'] for step in job['steps'] if task in step.get('run', '').split())
        for task in tasks
    ]
    executable = tmp_path / 'pixi'
    executable.write_text(
        f'#!/bin/sh\necho "$*" >> "{tmp_path / "calls"}"\n'
        f'[ "${{2#--skip-deps}}" != "{failed_task}" ] && '
        f'[ "${{3:-}}" != "{failed_task}" ] || exit 37\n',
        newline='\n',
    )
    executable.chmod(0o755)
    receipts = [
        subprocess.run(
            [
                environment_bash(),
                '-e',
                '-o',
                'pipefail',
                '-c',
                cmd.replace('${{ matrix.part }}', '2'),
            ],
            env={
                **os.environ,
                'PATH': str(tmp_path) + os.pathsep + os.environ['PATH'],
                'SYSTEM_PARTS': '24',
                'SYSTEM_TIER': 'system',
            },
            capture_output=True,
            text=True,
            timeout=2,
            check=False,
        ).returncode
        for cmd in commands
    ]
    assert receipts == [37 if task == failed_task else 0 for task in tasks], (
        'Each real command failure keeps its individual Actions step red'
    )
    if failed_task != 'system-tests-part':
        assert (tmp_path / 'calls').read_text().splitlines() == [
            'run --skip-deps cpp-test',
            'run --skip-deps core-tests',
        ], 'Both independent core tiers execute even when the first command fails'
    assert f' {failed_task}' in (tmp_path / 'calls').read_text(), (
        'the red control must reach its actual workflow-selected test task'
    )


@pytest.mark.parametrize('state', ['success', 'failure', 'skipped'])
def test_condition_observer_distinguishes_implicit_success_and_reporting(state):
    preceding = {'core': state}
    assert all(
        active({'if': value}, 'push', states=preceding) == (state == 'success')
        for value in ('true', True)
    ), (
        'Actions implicit success must prevent a plain condition from concealing '
        'a failed dependency'
    )
    assert active({'if': '!cancelled()'}, 'push', states=preceding), (
        'an explicit status function allows the owner later-job reporting contract'
    )
    assert active({'if': 'failure()'}, 'push', states=preceding) == (state == 'failure'), (
        'the failure observer must use the preceding job result'
    )
    assert not active({'if': '!cancelled()'}, 'push', states=preceding, cancelled=True), (
        'the cancellation observer must use the actual workflow cancellation state'
    )
    with pytest.raises(AssertionError, match='must be resolved'):
        active({'if': "needs.unknown.result == 'success'"}, 'push', states=preceding)
    with pytest.raises(AssertionError, match='must be resolved'):
        active({'if': 'unknown()'}, 'push', states=preceding)


@pytest.mark.parametrize('changed', [False, True])
def test_browser_work_is_full_only_even_when_browser_sources_change(changed):
    jobs = yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs']
    job = jobs[browser_build_key(jobs)]
    states = {'changes': 'success'}
    assert not active(
        job,
        'pull_request',
        states=states,
        wasm_build=changed,
        **ci_route(jobs, 'pull_request', 'dev'),
    ), 'Ordinary pull requests leave browser work to the full runs'
    release = ci_route(jobs, 'workflow_dispatch', bindings={'inputs.release': True})
    assert active(job, 'workflow_dispatch', states=states, wasm_build=changed, **release), (
        'The release candidate dispatch always qualifies the browser'
    )
    merge = ci_route(jobs, 'pull_request', 'main')
    assert not active(job, 'pull_request', states=states, **merge), (
        'The release merge pull request does not allocate a browser build'
    )
    assert not active(job, 'pull_request', states=states, fork=True, **release), (
        'Forks cannot request protected browser source'
    )

    repair = ci_route(jobs, 'workflow_dispatch', bindings={'inputs.core_only': True})
    assert not active(job, 'workflow_dispatch', states=states, **repair), (
        'A core-only repair cannot qualify the browser'
    )


def assert_crysta_python_cache_order(producer, shards):
    def order(steps, *selectors):
        positions = []
        for label, selected in selectors:
            indices = [index for index, step in enumerate(steps) if selected(step)]
            assert len(indices) == 1, f'Crysta cache handoff requires exactly one {label}'
            positions.extend(indices)
        assert positions == sorted(set(positions)), (
            'Crysta cache restore precedes editable installation, build and suite work'
        )

    def installs(step):
        return 'pixi install ' in step.get('run', '')

    for job in (producer, shards):
        pixi = [
            step for step in job['steps'] if step.get('uses') == './.github/actions/setup-pixi'
        ]
        assert len(pixi) == 1 and pixi[0]['with']['install'] is False, (
            'The Pixi setup wrapper cannot install the editable package before cache restoration'
        )
    order(
        producer['steps'],
        ('cache root', lambda step: 'CCACHE_BASEDIR=$RUNNER_TEMP/crysta' in step.get('run', '')),
        ('persistent cache restore', lambda step: step.get('id') == 'warm-cache'),
        ('locked install', installs),
        ('dependency preparation', lambda step: '--dependencies-only' in step.get('run', '')),
        ('run-local upload', lambda step: 'artifact' in step.get('with', {})),
    )
    order(
        shards['steps'],
        ('cache root', lambda step: 'CCACHE_BASEDIR=$RUNNER_TEMP/crysta' in step.get('run', '')),
        (
            'run-local cache download',
            lambda step: step.get('uses') == 'actions/download-artifact@v4',
        ),
        ('locked install', installs),
        ('native build', lambda step: 'pixi run -e cpp-ci cpp-build' in step.get('run', '')),
        ('coverage suite', lambda step: 'cpp-ci suite-coverage' in step.get('run', '')),
    )


def test_crysta_python_cache_restores_before_install_and_build():
    jobs = load_workflow(ROOT / '.github/workflows/crysta.yml')['jobs']
    producer, shards = jobs['python-full-cache'], jobs['python-full']
    assert_crysta_python_cache_order(producer, shards)
    broken = copy.deepcopy(shards)
    steps = broken['steps']
    download = next(step for step in steps if step.get('uses') == 'actions/download-artifact@v4')
    steps.remove(download)
    index = next(i for i, step in enumerate(steps) if 'pixi install ' in step.get('run', ''))
    steps.insert(index + 1, download)
    with pytest.raises(AssertionError, match='restore precedes editable installation'):
        assert_crysta_python_cache_order(producer, broken)
    assert not download.get('if') and not download.get('continue-on-error'), (
        'Every allocated pin qualification shard must restore the prepared cache'
    )


def test_fast_assistant_witness_follows_the_current_app_build():
    jobs = load_workflow(ROOT / '.github/workflows/ci.yml')['jobs']
    steps = jobs['build-linux']['steps']
    build = next(step for step in steps if step.get('id') == 'apphost')
    witness = next(
        step
        for step in steps
        if step.get('name') == 'Check assistant UI witnesses before app artifact transfer'
    )
    packed = next(step for step in steps if step.get('id') == 'app-artifact')
    assert steps.index(build) < steps.index(witness) < steps.index(packed), (
        'The assistant witness sees this App build before the artifact boundary'
    )
    for event, base, ref in (
        ('pull_request', 'dev', None),
        ('push', '', 'refs/heads/dev'),
    ):
        route = ci_route(jobs, event, base, ref=ref)
        assert active(
            witness,
            event,
            outputs={('apphost', 'outcome'): 'success'},
            states={'app-lint': 'failure'},
            **route,
        ), 'An earlier lint failure cannot suppress the fast assistant witness'
        for outcome in ('failure', 'skipped', 'cancelled'):
            assert not active(
                witness, event, outputs={('apphost', 'outcome'): outcome}, **route
            ), 'A missing successful App build cannot run the witness'
        assert not active(
            witness,
            event,
            outputs={('apphost', 'outcome'): 'success'},
            cancelled=True,
            **route,
        ), 'Cancellation stops the fast assistant witness'
