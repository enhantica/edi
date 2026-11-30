"""Owner 2026-10-04: each core starts early; repair runs cannot count as full CI."""

import copy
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
    require_reporting_step,
)
from tests.fixtures.native_process import environment_bash
from tests.integration.py.test_e09_t75_native_workflow import (
    APP_JOBS,
    public_build_boundary,
    public_profile,
)

ROOT = Path(__file__).resolve().parents[3]


def test_platform_cores_wait_only_for_their_own_native_build():
    jobs = ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])
    if public_profile(jobs):
        for sdk in ('linux-64', 'osx-arm64'):
            public_build_boundary(jobs, 'core', sdk)
        cores = [jobs['core'], jobs['system']]
        for sdk in ('linux-64', 'osx-arm64'):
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


def test_full_ci_consumers_run_on_every_event_and_only_skip_core_only_repairs():
    jobs = ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])
    public = public_profile(jobs)
    for event, base in CI_ROUTES:
        for key in ['lint', 'audit', 'notebooks', 'cli-python', 'docs', 'app', 'app-wasm']:
            assert active(
                jobs[key],
                event,
                **ci_route(jobs, event, base),
                states={
                    'changes': 'success',
                    'core': 'success',
                    'native': 'success',
                    'crysta-sdk': 'success',
                },
            ) == (not public or key != 'app-wasm' or event != 'pull_request'), (
                'PRs retain fast consumers; full events also require WebAssembly'
            )
            assert not active(
                jobs[key],
                event,
                **ci_route(jobs, event, base),
                states={
                    'changes': 'success',
                    'core': 'success',
                    'native': 'success',
                    'crysta-sdk': 'success',
                },
                core_only=True,
            ), 'explicitly requested core-only repair skips downstream consumers'
        keys = ['changes', 'crysta-sdk' if public else 'pin-currency', 'native', 'core']
        if public:
            keys.append('system')
        if not public:
            keys.extend(['native-macos', 'core-macos'])
        for key in keys:
            assert active(
                jobs[key],
                event,
                **ci_route(jobs, event, base),
                states={
                    'changes': 'success',
                    'core': 'success',
                    'native': 'success',
                    'crysta-sdk': 'success',
                },
                core_only=True,
            ) == (key != 'system' or event in {'schedule', 'workflow_dispatch'}), (
                'core-only repairs retain core and pin currency, with system on nightly or manual'
            )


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
            'refresh-release-notes',
        }, 'Public Pages retains both component build/publish routes and release-note refresh'
        assert all(
            job.get('steps') or job.get('uses') == './.github/workflows/crysta-sdk.yml'
            for job in pages.values()
        ), 'Every Pages route must do real work'
        assert pages['crysta-sdk']['needs'] == 'pin' and (
            pages['crysta-sdk']['with']['crysta-sha'] == '${{ needs.pin.outputs.sha }}'
        ), 'Pages passes its selected source commit to the common SDK producer'
        for event in ('push', 'workflow_dispatch'):
            for component in ('docs', 'wasm', 'all'):
                for kind in ('docs', 'wasm'):
                    expected = event != 'workflow_dispatch' or component in {kind, 'all'}
                    assert active(pages[kind], event, component=component) == expected, (
                        'Each Pages component builds on push or its explicit dispatch selection'
                    )
                    publish = pages['publish-' + kind]
                    assert publish['needs'] == kind, (
                        'A component publication must wait for its own successful build'
                    )
                    assert active(publish, event, states={kind: 'success'}), (
                        'A successful component build must be publishable in a public repository'
                    )
                    assert not active(publish, event, states={kind: 'failure'}), (
                        'A failed component build must never publish'
                    )
                    assert not active(publish, event, repository_private=True), (
                        'The publicly visible site deploys only from a public repository'
                    )
                assert not active(pages['refresh-release-notes'], event), (
                    'Release-note refresh must not recursively dispatch Pages on ordinary builds'
                )
        assert active(pages['refresh-release-notes'], 'release'), (
            'A published release must dispatch a documentation refresh'
        )
        assert not active(pages['docs'], 'release') and active(pages['wasm'], 'release'), (
            'Stable release events refresh docs and build the web app at the release tag'
        )
        assert not active(pages['wasm'], 'release', prerelease=True), (
            'Prereleases refresh documentation without replacing the stable browser app'
        )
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
        for step in jobs['app-wasm']['steps']
        if artifact_options(step).get('name') == 'edi-webapp'
    ]
    assert len(uploads) == 1 and 'retention-days' not in uploads[0]['with'], (
        'Every full run uploads the webapp with repository default retention'
    )
    if public_profile(jobs):
        assert uploads[0]['uses'] == STORE_ACTION, 'The CI webapp uses the checked upload'
        store = yaml.safe_load((ROOT / STORE_ACTION / 'action.yml').read_text())
        upload = next(
            step
            for step in store['runs']['steps']
            if step.get('uses') == 'actions/upload-artifact@v4'
        )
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
    assert not core.get('continue-on-error') and core['strategy']['fail-fast'] is False, (
        'a red core must remain a red run while both platform legs finish'
    )
    assert not any('/cancel' in step.get('run', '') for step in core['steps']), (
        'a core failure must leave the remaining jobs available to report failures'
    )
    commands = [s.get('run', '').strip() for s in core['steps']]
    split = 'pixi run core-tests' in '\n'.join(commands)
    system = any('pixi run system-tests-part' in c for c in commands)
    if split or system:
        expected = 'pixi run system-tests-part ${{ matrix.part }} 3' if system else None
        required = [
            s
            for s in core['steps']
            if (
                s.get('run', '').strip() == expected
                if system
                else all(
                    task in s.get('run', '')
                    for task in ('pixi run cpp-test', 'pixi run core-tests')
                )
            )
        ]
        assert len(required) == 1, (
            'both CI cadences execute the required core selection or actual system part'
        )
    else:
        required = [s for s in core['steps'] if 'pixi run group-quick' in s.get('run', '')]
        assert len(required) == 1 and 'pixi run group-full' in required[0]['run'], (
            'the red-run control must reach both real event-selected core test groups'
        )
    if split:
        require_reporting_step(required[0], 'build')
    else:
        assert 'if' not in required[0], 'The system tier retains its full event-selected scope'
    assert not any(step.get('continue-on-error') for step in core['steps']), (
        'core commands must propagate failures rather than convert or skip a red result'
    )


@pytest.mark.parametrize('event', ['pull_request', 'push', 'schedule', 'workflow_dispatch'])
@pytest.mark.parametrize('upstream', ['success', 'failure', 'skipped'])
def test_later_jobs_report_after_core_and_native_results(event, upstream):
    jobs = ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])
    bases = ('dev', 'main') if event == 'pull_request' else ('',)
    for base in bases:
        desktop = set(APP_JOBS.values())
        for name in (
            'audit',
            'notebooks',
            'cli-python',
            'docs',
            'app-wasm',
            'system',
            *APP_JOBS.values(),
        ):
            states = {
                'changes': 'success',
                'core': upstream,
                'app': upstream,
                'crysta-sdk': 'success',
            }
            if name == 'notebooks':
                states['native'] = upstream
            if name in desktop:
                states = dict.fromkeys(('changes', 'native', 'crysta-sdk'), 'success')
            expected = not (
                (name == 'system' and event in {'pull_request', 'push'})
                or (base == 'dev' and name in desktop - {'app'})
                or (name == 'app-wasm' and event == 'pull_request')
            )
            assert (
                active(jobs[name], event, states=states, **ci_route(jobs, event, base)) == expected
            ), 'desktop apps run without a core result and later jobs retain their reporting scope'
            assert not jobs[name].get('continue-on-error'), (
                'later reporting must retain each job failure in the overall run conclusion'
            )


@pytest.mark.parametrize('event', ['pull_request', 'push', 'schedule', 'workflow_dispatch'])
@pytest.mark.parametrize('block', ['changes-failed', 'changes-skipped', 'cancelled', 'core-only'])
def test_reporting_keeps_source_cancellation_and_repair_boundaries(event, block):
    jobs = ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])
    states = {
        'changes': 'success',
        'core': 'failure',
        'native': 'failure',
        'crysta-sdk': 'success',
    }
    if block.startswith('changes-'):
        states['changes'] = 'failure' if block == 'changes-failed' else 'skipped'
    for name in ['audit', 'notebooks', 'cli-python', 'docs', 'app', 'app-wasm']:
        assert not active(
            jobs[name],
            event,
            states=states,
            cancelled=block == 'cancelled',
            core_only=block == 'core-only',
        ), (
            'later reporting must refuse cancelled runs, failed source resolution '
            'and core-only repair'
        )
    assert all(
        not active(jobs[name], 'pull_request', states=states, fork=True)
        for name in ['audit', 'notebooks', 'cli-python', 'docs', 'app']
    ), 'later reporting must retain the private SDK fork credential boundary'


def test_newer_heads_still_cancel_superseded_runs():
    workflows = ROOT / '.github/workflows'
    tests = yaml.safe_load((workflows / 'ci.yml').read_text())['concurrency']
    installers = yaml.safe_load((workflows / 'installers.yml').read_text())['concurrency']
    shared = 'edi-main-push-and-release'
    release = 'inputs.prepare_preview_release || inputs.release_plan_run'
    assert tests == {
        'group': (
            f"${{{{ github.event_name == 'push' && '{shared}' || "
            "format('{0}-{1}-{2}', github.workflow, github.event.pull_request.number || "
            'github.ref, github.event.schedule) }}'
        ),
        'cancel-in-progress': "${{ github.event_name != 'push' }}",
        'queue': "${{ github.event_name == 'push' && 'max' || 'single' }}",
    }, (
        'Main-push Tests retain running and queued work; other Tests supersede only '
        'within the same workflow, PR or ref, and schedule'
    )
    assert installers == {
        'group': (
            f"${{{{ ({release}) && '{shared}' || "
            "format('desktop-installers-{0}', github.event_name == 'push' && "
            'github.ref || github.run_id) }}'
        ),
        'cancel-in-progress': "${{ github.event_name == 'push' }}",
        'queue': f"${{{{ ({release}) && 'max' || 'single' }}}}",
    }, (
        'Both release entry points share the multi-run Tests queue; ordinary installer '
        'pushes still supersede by ref and other installer runs keep their own group'
    )


@pytest.mark.parametrize(
    'escape', ['cancel', 'permission', 'optional-job', 'optional-step', 'fail-fast']
)
def test_red_core_reporting_refuses_success_conversion_and_run_cancel_escapes(escape):
    jobs = ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])
    for name in ('core', 'system') if public_profile(jobs) else ('core',):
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
            damaged['steps'][0]['continue-on-error'] = True
        else:
            damaged['strategy']['fail-fast'] = True
        with pytest.raises(AssertionError):
            assert_core_failure_reporting(damaged)


@pytest.mark.parametrize('failed_task', ['cpp-test', 'core-tests', 'system-tests-part'])
def test_split_test_step_propagates_each_real_command_failure(tmp_path, failed_task):
    jobs = ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])
    job = jobs['system' if failed_task == 'system-tests-part' else 'core']
    assert_core_failure_reporting(job)
    command = next(
        step['run'] for step in job['steps'] if f'pixi run {failed_task}' in step.get('run', '')
    ).replace('${{ matrix.part }}', '2')
    # Exercise Actions' actual bash -e semantics. Only the test executable is
    # doubled: its exit and receipt prove that this required step stays red.
    executable = tmp_path / 'pixi'
    executable.write_text(
        f'#!/bin/sh\necho "$*" >> "{tmp_path / "calls"}"\n'
        f'[ "$2" != "{failed_task}" ] || exit 37\n',
        newline='\n',
    )
    executable.chmod(0o755)
    import os  # noqa: PLC0415 - scoped runner environment

    result = subprocess.run(
        [environment_bash(), '-e', '-o', 'pipefail', '-c', command],
        env={**os.environ, 'PATH': str(tmp_path) + os.pathsep + os.environ['PATH']},
        capture_output=True,
        text=True,
        timeout=2,
        check=False,
    )
    assert result.returncode == (37 if failed_task == 'system-tests-part' else 1), (
        'Each real command failure keeps its Actions step red, including aggregated core exits'
    )
    if failed_task != 'system-tests-part':
        assert (tmp_path / 'calls').read_text().splitlines() == [
            'run cpp-test',
            'run core-tests',
        ], 'Both independent core tiers execute even when the first command fails'
    assert f'run {failed_task}' in (tmp_path / 'calls').read_text(), (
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
def test_browser_source_changes_are_qualified_on_trusted_pull_requests(changed):
    job = yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs']['app-wasm']
    states = {'changes': 'success', 'native': 'success', 'crysta-sdk': 'success'}
    assert active(job, 'pull_request', states=states, wasm_build=changed) == changed, (
        'Browser source changes are qualified on trusted pull requests.'
    )
    assert not active(job, 'pull_request', states=states, wasm_build=changed, fork=True), (
        'Browser source changes are qualified on trusted pull requests.'
    )
    assert not active(job, 'pull_request', states=states, wasm_build=changed, core_only=True), (
        'Browser source changes are qualified on trusted pull requests.'
    )
