"""Changed WebAssembly build inputs reach the required compile and exclusion check."""

import copy
import json
import os
import shutil
import subprocess
import sys
from itertools import product
from pathlib import Path

import pytest
import yaml

from tests.fixtures.e09_t75_workflow import STORE_ACTION, active, ci_route, require_reporting_step

ROOT = Path(__file__).resolve().parents[3]


def workflow():
    return yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs']


@pytest.mark.parametrize(
    ('event', 'base', 'ref', 'scheduled', 'expected'),
    [
        ('pull_request', 'dev', None, False, False),
        ('pull_request', 'main', None, False, False),
        ('push', '', 'refs/heads/dev', False, False),
        ('push', '', 'refs/heads/main', False, False),
        ('workflow_dispatch', '', 'refs/heads/dev', True, True),
        ('workflow_dispatch', '', 'refs/heads/dev', False, True),
    ],
)
def test_browser_build_and_tests_follow_full_matrix(event, base, ref, scheduled, expected):
    jobs = workflow()
    route = ci_route(jobs, event, base, ref=ref, bindings={'inputs.scheduled': scheduled})
    for key in (
        'build-webassembly',
        'test-webassembly',
        'static-webassembly',
        'report-webassembly',
    ):
        states = {
            name: 'success' if name == 'changes' or expected else 'skipped'
            for name in jobs[key]['needs']
        }
        for changed in (False, True):
            assert (
                active(jobs[key], event, **route, states=states, wasm_build=changed) == expected
            ), f'{key} is owed on full routes independently of the files changed'
    if expected:
        for result in ('failure', 'skipped', 'cancelled'):
            assert not active(
                jobs['test-webassembly'],
                event,
                **route,
                states={'changes': 'success', 'build-webassembly': result},
            ), 'A full route still needs a successful WebAssembly compile before the browser tests'


def dispatch(tmp_path, program, owed):
    binaries = tmp_path / 'commands'
    binaries.mkdir()
    trace = tmp_path / 'commands.jsonl'
    trace_program = tmp_path / 'trace.py'
    trace_program.write_text(
        'import json,os,sys\nfrom pathlib import Path\n'
        'with Path(os.environ["WASM_COMMAND_TRACE"]).open("a") as stream:\n'
        ' stream.write(json.dumps([Path(sys.argv[1]).name,*sys.argv[2:]])+"\\n")\n',
        encoding='utf-8',
    )
    for name in ('pixi', 'bash'):
        command = binaries / name
        command.write_bytes(
            b'#!/bin/sh\nexec "$WASM_TRACE_PYTHON" "$WASM_TRACE_PROGRAM" "$0" "$@"\n'
        )
        command.chmod(0o755)
    real_bash = shutil.which('bash')
    assert real_bash, 'The same Bash entry used by CI must be installed'
    result = subprocess.run(
        [real_bash, '-e', '-c', program],
        cwd=tmp_path,
        env={
            **os.environ,
            'PATH': str(binaries) + os.pathsep + os.environ['PATH'],
            'EDI_WASM_OWED': owed,
            'WASM_COMMAND_TRACE': str(trace),
            'WASM_TRACE_PYTHON': Path(sys.executable).as_posix(),
            'WASM_TRACE_PROGRAM': trace_program.as_posix(),
        },
        check=False,
        capture_output=True,
        text=True,
        timeout=5,
    )
    assert result.returncode == 0, (
        'The actual host dispatch program must execute its selected route'
    )
    return [json.loads(line) for line in trace.read_text().splitlines()] if trace.exists() else []


def require_parallel_browser_phases(browser_steps):
    phases = {
        '--ci-timing-only': True,
        '--ci-functional-only': True,
        '--ci-one-worker-only': True,
        '--project-open-click-only': False,
    }
    for phase, nightly in phases.items():
        steps = [step for step in browser_steps if phase in step.get('run', '').split()]
        assert len(steps) == 1, f'The hosted browser job must schedule {phase} exactly once'
        [step] = steps
        assert not step.get('continue-on-error', False), f'The hosted phase {phase} is blocking'
        for event, cadence, outcome, cancelled in product(
            ('pull_request', 'push', 'schedule', 'workflow_dispatch'),
            ('pr', 'night'),
            ('success', 'failure', 'skipped'),
            (False, True),
        ):
            assert active(
                step,
                event,
                outputs={('site', 'outcome'): outcome},
                bindings={'needs.changes.outputs.test_cadence': cadence},
                cancelled=cancelled,
            ) == (
                outcome == 'success' and (not nightly or cadence == 'night') and not cancelled
            ), f'{phase} needs a successful site, its declared cadence and an uncancelled run'


def test_required_linux_wasm_compile_routes_through_sdk_build_and_exclusion_check(tmp_path):
    jobs = workflow()
    job = jobs['build-webassembly']
    browser = jobs['test-webassembly']
    assert job['runs-on'] == browser['runs-on'] == 'ubuntu-24.04', (
        'The WebAssembly compiler and browser run on the declared Linux host'
    )
    assert set(job['needs']) == {'changes', 'crysta-sdk'} and set(browser['needs']) == {
        'changes',
        'build-webassembly',
    }, 'The browser build starts from the pin and its test shard waits for the build'
    steps = job['steps']
    browser_steps = browser['steps']
    require_parallel_browser_phases(browser_steps)
    observers = yaml.safe_load((ROOT / '.github/workflows/crysta.yml').read_text())['jobs'][
        'browser-observers'
    ]['steps']
    assert [
        step['run'].split('crysta-browser-observers ')[1].split()[0]
        for step in observers
        if 'crysta-browser-observers ' in step.get('run', '')
    ] == ['threads', 'simd'], 'The crysta pin workflow owns both browser observer checks'
    source = next(s for s in steps if s.get('uses') == './.github/actions/crysta-source')
    toolchain = next(s for s in steps if s.get('id') == 'toolchain')
    browser_toolchain = next(s for s in browser_steps if s.get('id') == 'toolchain')
    native = next(s for s in browser_steps if 'crysta_sdk_wait.py' in s.get('run', ''))
    core = next(s for s in browser_steps if s.get('run') == 'pixi run core-build')
    build = next(s for s in steps if s.get('id') == 'site')
    ordered = [
        toolchain,
        next(s for s in steps if s.get('uses') == './.github/actions/crysta-sdk'),
        source,
        build,
    ]
    assert [steps.index(step) for step in ordered] == sorted(
        steps.index(step) for step in ordered
    ), 'Install the public toolchain before fetching source and building the browser kit'
    assert source['with']['sha'] == '${{ env.CRYSTA_SOURCE_SHA }}', (
        'The WebAssembly compiler receives exactly the workflow-resolved source pin'
    )
    assert toolchain.get('shell') == 'bash' and job['defaults']['run']['shell'] == (
        'python3 tools/ci/public_log.py {0}'
    ), 'Only commands before the private fetch run under the plain Bash setup shell'
    assert not any(s.get('if') or s.get('continue-on-error') for s in ordered[:-1]), (
        'Toolchain, SDK and exact source remain required predecessors of the browser build'
    )
    assert (
        browser_steps.index(browser_toolchain)
        < browser_steps.index(native)
        < (browser_steps.index(core))
        and 'edi-native-linux-64' in native['run']
    ), 'The browser shard waits for the Linux native artifact before restoring its witness'
    require_reporting_step(build, 'toolchain')
    build = (ROOT / 'tools/ci/wasm-build.sh').read_text()
    assert 'bash "$ROOT/tools/ci/wasm-assistant-check.sh" "$out/app"' in build, (
        'The common multithread builder retains the mandatory assistant-exclusion check'
    )
    expected = [
        ['pixi', 'run', '-e', 'app', 'wasm-toolchain'],
        ['pixi', 'run', '-e', 'app', '--skip-deps', 'wasm-build'],
        ['pixi', 'run', '-e', 'app', 'wasm-toolchain'],
        ['pixi', 'run', 'core-build'],
    ]
    program = '\n'.join(step['run'] for step in (toolchain, ordered[-1], browser_toolchain, core))
    assert dispatch(tmp_path, program, 'true') == expected, (
        'The real full workflow commands execute the early toolchain and late browser build'
    )


def cache_workflows():
    pages = yaml.safe_load((ROOT / '.github/workflows/pages.yml').read_text())['jobs']
    return workflow(), pages


def save_for(steps, path):
    saves = [
        step
        for step in steps
        if step.get('uses', '').partition('@')[0] in {'actions/cache/save', STORE_ACTION}
        and step.get('with', {}).get('path') == path
    ]
    assert len(saves) == 1, f'Exactly one explicit publisher owns the {path} cache'
    return saves[0]


def verify_wasm_cache_route(job, *, release):
    steps = job['steps']
    calls = [step for step in steps if step.get('uses') == './.github/actions/wasm-cache']
    assert len(calls) == 1 and not calls[0].get('with'), (
        'Every builder uses the one shared restore action without any operation selector'
    )
    restore = calls[0]
    assert restore.get('id') == 'wasm-cache' and not (
        restore.get('if') or restore.get('continue-on-error')
    ), 'The shared restore always runs and a restore error remains a job failure'
    toolchain = next(step for step in steps if step.get('id') == 'toolchain')
    source = next(step for step in steps if step.get('uses') == './.github/actions/crysta-source')
    build = next(step for step in steps if 'wasm-build' in step.get('run', ''))
    tool_save = save_for(steps, '~/.cache/edi-wasm')
    object_save = save_for(steps, '~/.cache/edi-ccache')
    assert (
        tool_save['uses'].partition('@') == ('actions/cache/save', '@', 'v4')
        and tool_save['with']['key'] == '${{ steps.wasm-cache.outputs.toolchain }}'
        and object_save['uses'] == STORE_ACTION
        and object_save['with']['key'] == '${{ steps.wasm-cache.outputs.objects }}'
        and object_save['with'].get('ccache') == 'pixi run --skip-deps python'
        and not any(step.get('continue-on-error') for step in (tool_save, object_save))
    ), 'Toolchain and checked objects are saved under the exact restore action outputs'
    assert (
        steps.index(restore)
        < steps.index(toolchain)
        < steps.index(tool_save)
        < (steps.index(source))
        < steps.index(build)
        < steps.index(object_save)
    ), 'Public tooling is cached before source admission and compiled objects after the build'
    job_limit = job['timeout-minutes']
    assert 0 < build.get('timeout-minutes', job_limit) < job_limit, (
        'The WebAssembly build step can time out before the job ends and reach the cache save'
    )
    for event, ref, tool_writer, object_writer in (
        ('push', 'refs/heads/dev', True, True),
        ('workflow_dispatch', 'refs/heads/dev', True, True),
        ('push', 'refs/heads/main', release, release),
        ('workflow_dispatch', 'refs/heads/main', release, release),
        ('push', 'refs/heads/next-cache-check', not release, not release),
        ('workflow_dispatch', 'refs/heads/next-cache-check', not release, not release),
        ('workflow_dispatch', 'refs/heads/probe', False, False),
        ('push', 'refs/tags/next-cache-check', False, False),
        ('pull_request', 'refs/pull/42/merge', False, False),
        ('pull_request', 'refs/heads/dev', False, False),
        ('pull_request', 'refs/heads/main', False, False),
        ('pull_request', 'refs/heads/next-cache-check', False, False),
    ):
        for hit, install in product(('true', 'false'), ('success', 'failure')):
            assert active(
                tool_save,
                event,
                ref=ref,
                outputs={('wasm-cache', 'toolchain-hit'): hit},
                states={'toolchain': install},
            ) == (tool_writer and hit == 'false' and install == 'success'), (
                'Only a permitted branch with a cold cache and successful install saves tooling'
            )
        for outcome, compiled, cancelled in product(
            ('success', 'failure', 'skipped', 'cancelled'),
            ('success', 'failure', 'cancelled'),
            (False, True),
        ):
            assert active(
                object_save,
                event,
                ref=ref,
                outputs={('wasm-cache', 'outcome'): outcome, ('site', 'outcome'): compiled},
                states={'build': compiled},
                cancelled=cancelled,
            ) == (object_writer and outcome == 'success' and not cancelled), (
                f'{event} on {ref} (release={release}, restore={outcome}, '
                f'build={compiled}, cancelled={cancelled}): checked object saves require a '
                'permitted branch and successful restore, even after a build failure or timeout'
            )


def shared_cache_routes(ci, pages):
    assert not any(
        step.get('uses') == './.github/actions/wasm-cache' or 'wasm-build' in step.get('run', '')
        for name, job in ci.items()
        if name.startswith(('build-', 'test-', 'static-')) and not name.endswith('-webassembly')
        for step in job['steps']
    ), 'Desktop jobs cannot duplicate the dedicated browser build/cache route'
    verify_wasm_cache_route(ci['build-webassembly'], release=False)
    verify_wasm_cache_route(pages['wasm'], release=True)


def cache_action_boundary(action):
    steps = action['runs']['steps']
    restores = [step for step in steps if step.get('uses') == 'actions/cache/restore@v4']
    assert not action.get('inputs') and len(restores) == 2, (
        'The restore-only composite accepts no mode and restores exactly two cache families'
    )
    assert not any(
        step.get('uses', '').startswith(('actions/cache/save@', 'actions/cache@'))
        or step.get('uses') == STORE_ACTION
        for step in steps
    ), 'Cache publication is available only to the two explicit workflow stages'
    compiler = next(step for step in steps if step.get('id') == 'compiler')
    key_step = next(step for step in steps if step.get('id') == 'keys')
    assert compiler.get('uses') == './.github/actions/ccache' and not (
        compiler.get('if') or compiler.get('continue-on-error')
    ), 'The common action still configures the declared compiler wrapper'
    expected = {'~/.cache/edi-ccache': 'objects', '~/.cache/edi-wasm': 'toolchain'}
    assert {step['with']['path'] for step in restores} == expected.keys(), (
        'No restore may use a partial or foreign cache directory'
    )
    for restore in restores:
        output = expected[restore['with']['path']]
        key = '${{ steps.keys.outputs.' + output + ' }}'
        assert (
            restore['with']['key'] == action['outputs'][output]['value'] == key
            and not restore.get('if')
            and not restore.get('continue-on-error')
            and steps.index(compiler) < steps.index(key_step) < steps.index(restore)
        ), 'Each required restore and its public output use the same computed cache identity'
    toolchain = next(step for step in restores if step.get('id') == 'toolchain')
    assert toolchain['with']['path'] == '~/.cache/edi-wasm' and (
        action['outputs']['toolchain-hit']['value'] == '${{ steps.toolchain.outputs.cache-hit }}'
    ), 'The warmth flag comes from the actual toolchain restore'
    keys = key_step['run']
    for dimension in (
        'steps.compiler.outputs.key-prefix',
        'github.run_id',
        'github.run_attempt',
        'github.job',
        'runner.os',
        'runner.arch',
        "hashFiles('tools/ci/wasm-env.sh')",
        "hashFiles('tools/ci/wasm-env.sh', 'tests/fixtures/web_parallel/package-lock.json')",
    ):
        assert '${{ ' + dimension + ' }}' in keys, (
            'Cache keys retain platform, lock/tool inputs, run/attempt and job ownership'
        )


def test_every_wasm_route_uses_shared_toolchain_and_compiler_caches_and_rejects_partial_restore():
    ci, pages = cache_workflows()
    shared_cache_routes(ci, pages)
    store = yaml.safe_load((ROOT / STORE_ACTION / 'action.yml').read_text())
    checked = [
        step['uses']
        for step in store['runs']['steps']
        if step.get('uses', '').partition('@')[0] == 'actions/cache/save'
    ]
    assert checked == ['actions/cache/save@0057852bfaa89a56745cba8c7296529d2fc39830'], (
        'The source-bearing compiler cache uses the reviewed fixed save commit'
    )
    cache_action_boundary(
        yaml.safe_load((ROOT / '.github/actions/wasm-cache/action.yml').read_text())
    )
    for area in ('build-webassembly', 'pages'):
        changed_ci, changed_pages = copy.deepcopy(ci), copy.deepcopy(pages)
        job = changed_pages['wasm'] if area == 'pages' else changed_ci[area]
        step = next(
            step for step in job['steps'] if step.get('uses') == './.github/actions/wasm-cache'
        )
        step['uses'] = 'actions/cache@v4'
        step['with'] = {'path': '~/.cache/edi-wasm', 'key': 'partial-toolchain-only'}
        with pytest.raises(AssertionError):
            shared_cache_routes(changed_ci, changed_pages)


@pytest.mark.parametrize('operation', ['restore', 'save', '', 'RESTORE', 'upload', 'restore save'])
def test_shared_cache_route_cannot_select_any_retired_operation(operation):
    ci, pages = cache_workflows()
    shared_cache_routes(ci, pages)
    for release, job in ((False, ci['build-webassembly']), (True, pages['wasm'])):
        damaged = copy.deepcopy(job)
        action = next(step for step in damaged['steps'] if step.get('id') == 'wasm-cache')
        action['with'] = {'operation': operation}
        with pytest.raises(AssertionError, match='without any operation'):
            verify_wasm_cache_route(damaged, release=release)


def test_shared_cache_rejects_missing_save_wrong_identity_and_bypassed_validation():
    ci, pages = cache_workflows()
    shared_cache_routes(ci, pages)
    for release, job in ((False, ci['build-webassembly']), (True, pages['wasm'])):
        for damage in ('missing-save', 'wrong-key', 'wrong-phase', 'optional-restore', 'no-check'):
            damaged = copy.deepcopy(job)
            steps = damaged['steps']
            save = save_for(steps, '~/.cache/edi-ccache')
            if damage == 'missing-save':
                steps.remove(save)
            elif damage == 'wrong-key':
                save['with']['key'] = 'foreign-objects'
            elif damage == 'wrong-phase':
                steps.insert(0, steps.pop(steps.index(save)))
            elif damage == 'optional-restore':
                next(step for step in steps if step.get('id') == 'wasm-cache')[
                    'continue-on-error'
                ] = True
            else:
                save['with'].pop('ccache')
            with pytest.raises(AssertionError):
                verify_wasm_cache_route(damaged, release=release)
    for path in ('~/.cache/edi-wasm', '~/.cache/edi-ccache'):
        damaged = copy.deepcopy(pages['wasm'])
        save = save_for(damaged['steps'], path)
        save['if'] = save['if'].replace(" || github.ref == 'refs/heads/main'", '')
        with pytest.raises(AssertionError, match='permitted branch'):
            verify_wasm_cache_route(damaged, release=True)
    action = yaml.safe_load((ROOT / '.github/actions/wasm-cache/action.yml').read_text())
    cache_action_boundary(action)
    key = next(step for step in action['runs']['steps'] if step.get('id') == 'keys')
    key['run'] = key['run'].replace('${{ github.job }}', 'shared-job')
    with pytest.raises(AssertionError, match='run/attempt and job ownership'):
        cache_action_boundary(action)


def test_survey_browser_checks_run_after_the_shared_chrome_toolchain_is_installed():
    steps = workflow()['test-webassembly']['steps']
    toolchain = next(step for step in steps if step.get('run') == 'pixi run -e app wasm-toolchain')
    surveys = [step for step in steps if 'test_survey_events.py' in step.get('run', '')]
    assert len(surveys) == 1 and steps.index(toolchain) < steps.index(surveys[0]), (
        'Survey browser checks run after the shared chrome toolchain is installed.'
    )
    require_reporting_step(surveys[0], 'toolchain')
    jobs = workflow()
    assert not any(
        'test_survey_events.py' in step.get('run', '')
        for name, job in jobs.items()
        if name.startswith(('build-', 'test-', 'static-')) and not name.endswith('-webassembly')
        for step in job['steps']
    ), 'Survey browser checks run after the shared chrome toolchain is installed.'
