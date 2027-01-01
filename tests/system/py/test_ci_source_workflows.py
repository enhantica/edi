# SPDX-License-Identifier: BSD-3-Clause
"""Exercise checked cache saves and publication policy through the committed workflow graph."""

import os
import re
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

import pytest
import yaml

from tests.fixtures.e09_t75_workflow import (
    CRYSTA_SDK_CACHE_PREFIX,
    RETIRED_CRYSTA_CACHE_PREFIX,
    active,
    expression_value,
    render_workflow_string,
)
from tests.integration.py import test_ci_source_runtime as runtime
from tools.ci import source_publishers
from tools.ci.source_lists import mark_entry

ROOT = Path(__file__).resolve().parents[3]
ci_runner = runtime.runner


def compile_warning(scratch, cache, runner, name, *, reveal, direct=False):
    compiler = shutil.which('cc')
    ccache = shutil.which('ccache')
    assert compiler and ccache, 'The cache test requires cc and ccache on the runner'
    source = scratch / f'{name}.c'
    source.write_bytes(
        b'int f(void) {\n'
        + (runtime.SOURCE_LINE if reveal else b'int publicValue = 31;')
        + b'\nreturn 0;\n}\n'
    )
    disable_caret = (
        '-fno-caret-diagnostics' if sys.platform == 'darwin' else '-fno-diagnostics-show-caret'
    )
    flags = [] if reveal else [disable_caret]
    before = set(cache.rglob('*'))
    result = subprocess.run(
        [
            ccache,
            compiler,
            '-Wall',
            '-fdiagnostics-color=never',
            *flags,
            '-c',
            str(source),
            '-o',
            str(source.with_suffix('.o')),
        ],
        env={
            **{name: value for name, value in runner.items() if name != 'CCACHE_NODIRECT'},
            'CCACHE_DIR': str(cache),
            'CCACHE_CONFIGPATH': os.devnull,
            **({'CCACHE_DIRECT': 'true'} if direct else {'CCACHE_NODIRECT': 'true'}),
            'LC_ALL': 'C',
        },
        cwd=scratch,
        capture_output=True,
        timeout=10,
        check=True,
    )
    assert b'unused variable' in result.stderr, 'An actual compiler warning is stored by ccache'
    assert (runtime.SOURCE_LINE in result.stderr) is reveal, (
        'Real compiler stderr contains the planted source line only in the unsafe control'
    )
    results = cache_entries(ccache, set(cache.rglob('*')) - before, b'(result)')
    assert len(results) == 1, 'A successful compile wrote one actual ccache result'
    return results[0]


def cache_entries(ccache, paths, kind):
    """Use ccache's inspector to distinguish entries across cache formats."""
    entries = []
    for path in paths:
        if not path.is_file():
            continue
        inspected = subprocess.run(
            [ccache, '--inspect', str(path)],
            capture_output=True,
            timeout=5,
            check=False,
        )
        if inspected.returncode == 0 and kind in inspected.stdout:
            entries.append(path)
    return entries


CACHE_ROUTES = [
    ('crysta-sdk.yml', 'build', 'crysta-sdk', '${{ runner.temp }}/crysta-ccache'),
    ('ci.yml', 'native-linux', 'core', '~/.cache/edi-ccache'),
    ('ci.yml', 'build-linux', 'app', '~/.cache/edi-ccache'),
    ('ci.yml', 'build-macos', 'app', '~/.cache/edi-ccache'),
    ('ci.yml', 'build-windows', 'app-windows', '${{ runner.temp }}/edi-ccache'),
    ('installers.yml', 'installers', 'installer', '${{ runner.temp }}/edi-ccache'),
    ('ci.yml', 'build-webassembly', 'wasm', '~/.cache/edi-ccache'),
    ('pages.yml', 'wasm', 'wasm', '~/.cache/edi-ccache'),
]
ROUTE_IDS = [
    'sdk',
    'native',
    'app-linux',
    'app-macos',
    'app-windows',
    'installer',
    'ci-wasm',
    'pages-wasm',
]
WORKFLOWS = Path('.github/workflows')
ACTIONS = Path('.github/actions')


def yaml_file(root, path):
    return yaml.safe_load((root / path).read_text(encoding='utf-8'))


def action_steps(root, name):
    return yaml_file(root, ACTIONS / name / 'action.yml')['runs']['steps']


def uses(step, action):
    return step.get('uses', '').split('@', 1)[0] == action


def compiler_cache_prefix(family):
    return CRYSTA_SDK_CACHE_PREFIX if family == 'crysta-sdk' else f'ccache2-{family}-'


def workflow_cache_restore(steps, family, path):
    candidates = [
        step
        for step in steps
        if uses(step, 'actions/cache/restore')
        and step['with']['path'] == path
        and compiler_cache_prefix(family) in step['with']['restore-keys']
        and (family == 'app-windows' or 'ccache2-app-windows-' not in step['with']['restore-keys'])
    ]
    assert len(candidates) == 1, (
        'The actual workflow has one restore for this compiler cache family'
    )
    return candidates[0]['with']


EVENT = 'event.json'
COMPLETE_BUILD = "${{ job.status == 'success' }}"


def run_compiler_cache_save(tmp_path, runner, inputs, action):
    resolved = {
        key: spec['default'] for key, spec in action['inputs'].items() if 'default' in spec
    } | inputs
    store = action['runs']['steps']
    script = tmp_path / 'compiler-cache-step.sh'
    output = tmp_path / 'compiler-cache-output'
    event = tmp_path / EVENT
    # The runner can rewrite this even though the cache's pre-restore mark must stay fixed.
    event.write_text('{}', encoding='utf-8')
    bindings = {
        **{f'inputs.{key}': value for key, value in resolved.items()},
        'github.workspace': str(ROOT),
        'github.event_path': str(event),
    }

    def render(value):
        return render_workflow_string(value, 'pull_request', bindings=bindings)

    save = next(step for step in store if uses(step, 'actions/cache/save'))
    checks = [
        step
        for step in store[: store.index(save)]
        if 'run' in step and active(step, 'pull_request', bindings=bindings)
    ]
    assert len(checks) == 1 and 'continue-on-error' not in checks[0], (
        'Exactly one required composite check runs before the real cache save'
    )
    check = checks[0]
    assert check.get('id') == 'entries', (
        'The compiler cache check is the producer of the save receipt'
    )
    args = {key: render(value) for key, value in check.get('env', {}).items()}
    script.write_text(render(check['run']), encoding='utf-8')
    output.write_text('', encoding='utf-8')
    shell = shlex.split(render(check['shell']).format(shlex.quote(str(script))))
    result = subprocess.run(
        shell,
        cwd=ROOT,
        env={**runner, 'GITHUB_EVENT_PATH': str(event), 'GITHUB_OUTPUT': str(output), **args},
        capture_output=True,
        check=False,
        timeout=15,
    )
    receipt = dict(line.split('=', 1) for line in output.read_text(encoding='utf-8').splitlines())
    # Actions returns an empty string when the known optional output was never written.
    outputs = {(check['id'], key): value for key, value in ({'save': ''} | receipt).items()}
    handoff = (
        {
            key: (
                expression_value(value, 'pull_request', bindings=bindings, outputs=outputs)
                if key == 'enableCrossOsArchive'
                else render(value)
            )
            for key, value in save['with'].items()
        }
        if active(
            save,
            'pull_request',
            bindings=bindings,
            outputs=outputs,
            states={check['id']: 'failure' if result.returncode else 'success'},
        )
        else None
    )
    return result, handoff, receipt


def compiler_runner(tmp_path, runner):
    # Preserve the workflow's selected Python environment at the pixi boundary without provisioning
    # remote runner environments. The actual store shell, checker and compiler cache still execute.
    launcher = tmp_path / 'pixi'
    launcher.write_text(
        '#!/bin/sh\n[ "$1" = run ] || exit 89\n'
        'while [ "$1" != python ]; do [ "$#" -gt 0 ] || exit 89; shift; done\n'
        'shift\nexec "$REPLAY_PYTHON" "$@"\n',
        encoding='utf-8',
    )
    launcher.chmod(0o755)
    mark = tmp_path / 'source-marks'
    mark.write_text(mark_entry(runtime.SOURCE_LINE) + '\n', encoding='ascii')
    forget(mark, age=120)
    return {
        **runner,
        'CRYSTA_SOURCE_MARK_LIST': str(mark),
        'PATH': str(tmp_path) + os.pathsep + runner['PATH'],
        'REPLAY_PYTHON': sys.executable,
    }


def require_planted_diagnostic(tmp_path, planted):
    extracted = tmp_path / 'cache-result'
    extracted.mkdir()
    subprocess.run(
        [shutil.which('ccache'), '--extract-result', str(planted)],
        cwd=extracted,
        capture_output=True,
        timeout=5,
        check=True,
    )
    assert any(
        runtime.SOURCE_LINE in re.sub(rb'\x1b\[[0-?]*[ -/]*[@-~]', b'', entry.read_bytes())
        for entry in extracted.glob('*.stderr')
    ), 'The saved ccache result really contains the sensitive compiler diagnostic'


def compiler_save_inputs(workflow, job, family, path):
    steps = yaml_file(ROOT, WORKFLOWS / workflow)['jobs'][job]['steps']
    stores = [
        step
        for step in steps
        if uses(step, './.github/actions/store')
        and step['with'].get('ccache')
        and step['with']['path'] == path
    ]
    assert len(stores) == 1, 'The actual workflow selects a single checked save for this cache'
    store = stores[0]
    runner_os = {'build-windows': 'Windows', 'build-macos': 'macOS'}.get(job, 'Linux')
    bindings = {
        'runner.os': runner_os,
        'inputs.diagnostic': False,
        'matrix.platform': 'linux-64',
    }
    outputs = {
        ('ccache', 'outcome'): 'success',
        ('app-ccache', 'outcome'): 'success',
        ('build', 'outcome'): 'success',
        ('apphost', 'outcome'): 'success',
        ('compiler-inputs', 'outcome'): 'success',
        ('compiler-cache', 'outcome'): 'success',
        ('cache', 'cache-hit'): 'false',
        ('have', 'sdk'): 'false',
        ('inputs', 'run'): 'true',
        ('wasm-cache', 'outcome'): 'success',
    }
    assert active(store, 'push', 'refs/heads/dev', bindings=bindings, outputs=outputs), (
        'The dev build reaches the checked compiler-cache save'
    )
    next_ref = 'refs/heads/next-cache-check'
    assert active(store, 'push', next_ref, bindings=bindings, outputs=outputs) is (
        workflow == 'ci.yml'
    ), 'Only the CI compiler caches can save their own next-branch entries'
    # A pull request keeps the Linux SDK's compiler cache for its own next push (ADR-0147).
    for platform in ('linux-64', 'osx-arm64', 'win-64'):
        assert active(
            store,
            'pull_request',
            'refs/pull/42/merge',
            bindings={**bindings, 'matrix.platform': platform},
            outputs=outputs,
        ) is (family == 'crysta-sdk' and platform == 'linux-64'), (
            'A pull request saves the compiler cache of the Linux SDK and no other'
        )
    # ADR-0147: a release build that is stopped runs again from what it compiled, so the web
    # build and the installers keep their compiler caches on main as well.
    kept_on_main = (workflow, job) in {('pages.yml', 'wasm'), ('installers.yml', 'installers')}
    for event in ('push', 'workflow_dispatch'):
        assert (
            active(store, event, 'refs/heads/main', bindings=bindings, outputs=outputs)
            is kept_on_main
        ), 'Only the compiler caches of the release builds can be saved on main'
        assert not active(
            store, event, 'refs/heads/task-cache-check', bindings=bindings, outputs=outputs
        ), 'Compiler cache saves refuse ordinary task branches'
    if workflow == 'ci.yml' and family in {'app', 'core'}:
        compiles = 'apphost' if family == 'app' else 'build'
        for outcome in ('failure', 'skipped', 'cancelled'):
            assert active(
                store,
                'push',
                'refs/heads/dev',
                bindings=bindings,
                outputs={**outputs, (compiles, 'outcome'): outcome},
            ) is (outcome != 'skipped'), (
                'A build that began saves its compiler cache, also when it failed or was stopped'
            )
    restore = workflow_cache_restore(
        action_steps(ROOT, 'wasm-cache') if family == 'wasm' else steps, family, path
    )
    expected_key = (
        '${{ steps.wasm-cache.outputs.objects }}' if family == 'wasm' else restore['key']
    )
    assert store['with']['key'] == expected_key, (
        'The checked save publishes the compiler cache under the same identity as its restore'
    )

    given = dict(store['with'])
    # These are concrete values from the replay's cache producer, after the
    # actual caller's restore and save key expressions have been compared.
    key_context = {
        **bindings,
        'runner.arch': 'ARM64' if runner_os == 'macOS' else 'X64',
        'steps.compiler-inputs.outputs.lock': 'compiler-lock',
        'steps.ccache.outputs.key-prefix': 'compiler-prefix-',
        'steps.wasm-cache.outputs.objects': 'ccache2-wasm-linux-objects',
        'needs.resolve.outputs.sha': 'a' * 40,
        "hashFiles('tools/installer/pixi.lock')": 'installer-lock',
        'github.ref_name': 'dev',
        'github.run_id': '42',
        'github.run_attempt': '1',
    }
    given['key'] = render_workflow_string(expected_key, 'pull_request', bindings=key_context)
    if 'drop-unused' in given:
        assert given['drop-unused'] == COMPLETE_BUILD, (
            'Only a complete build knows which objects it did not use'
        )
        given['drop-unused'] = 'true'
    return given


def forget(result, age=3600):
    """Date a cached result an hour before the job, as a restored one that nothing used."""
    earlier = result.stat().st_mtime - age
    os.utime(result, (earlier, earlier))


@pytest.mark.skipif(os.name != 'posix', reason='The cache save replay uses a POSIX C compiler')
@pytest.mark.parametrize(('workflow', 'job', 'family', 'path'), CACHE_ROUTES, ids=ROUTE_IDS)
def test_full_cache_save_omits_source_diagnostics_in_new_and_untouched_restored_entries(
    tmp_path, ci_runner, workflow, job, family, path
):
    inputs = compiler_save_inputs(workflow, job, family, path)
    env = compiler_runner(tmp_path, ci_runner)
    cold = tmp_path / 'cold-cache'
    warm = tmp_path / 'warm-cache'
    planted = compile_warning(tmp_path, cold, ci_runner, 'private', reveal=True)
    earlier = compile_warning(tmp_path, cold, ci_runner, 'earlier', reveal=False)
    forget(earlier)
    shutil.copytree(cold, warm)  # keeps the dates
    require_planted_diagnostic(tmp_path, planted)
    composite = yaml_file(ROOT, ACTIONS / 'store/action.yml')
    for cache in (cold, warm):
        unsafe = cache / planted.relative_to(cold)
        before = (unsafe.read_bytes(), unsafe.stat().st_mtime_ns)
        allowed = compile_warning(tmp_path, cache, ci_runner, 'public', reveal=False)
        cutoff = Path(env['CRYSTA_SOURCE_MARK_LIST']).stat().st_mtime
        # Keep a generous gap on both sides, even on a runner with coarse timestamps.
        os.utime(allowed, (cutoff + 60, cutoff + 60))
        assert (cache / earlier.relative_to(cold)).stat().st_mtime < cutoff, (
            'The untouched cache result predates the pre-restore mark'
        )
        assert (unsafe.read_bytes(), unsafe.stat().st_mtime_ns) == before, (
            'Compiling a public object leaves the planted cache result untouched'
        )
        inputs['path'] = str(cache)
        failed, handoff, _ = run_compiler_cache_save(
            tmp_path,
            {**env, 'CRYSTA_SOURCE_BLOB_LIST': str(tmp_path / 'absent')},
            inputs,
            composite,
        )
        assert failed.returncode != 0 and handoff is None and unsafe.is_file(), (
            'The live save path stops before handoff if the compiler cache cannot be judged'
        )
        checked, handoff, _ = run_compiler_cache_save(tmp_path, env, inputs, composite)
        assert checked.returncode == 0 and handoff == {
            'key': inputs['key'],
            'path': str(cache),
            'enableCrossOsArchive': False,
        }, 'The live cache action hands off the exact directory and key after checking'
        assert not unsafe.exists() and allowed.is_file(), (
            'The checked cache drops unsafe results and keeps the result built after the mark'
        )
        assert cutoff < allowed.stat().st_mtime < (tmp_path / EVENT).stat().st_mtime, (
            'The compiled result falls between the pre-restore mark and the fresh event file'
        )
        assert (cache / earlier.relative_to(cold)).is_file() is (
            inputs.get('drop-unused') != 'true'
        ), 'A result this job did not use is left out only where the workflow asks for it'
        assert runtime.SOURCE_LINE not in checked.stdout + checked.stderr, (
            'The cache check does not print the discarded compiler diagnostic'
        )


@pytest.mark.skipif(os.name != 'posix', reason='The cache save replay uses a POSIX C compiler')
def test_compiler_cache_save_skips_a_manifest_without_results(tmp_path, ci_runner):
    env = compiler_runner(tmp_path, ci_runner)
    cache = tmp_path / 'cache'
    result = compile_warning(tmp_path, cache, ci_runner, 'manifest', reveal=False, direct=True)
    manifests = cache_entries(shutil.which('ccache'), cache.rglob('*'), b'(manifest)')
    assert len(manifests) == 1, 'The compile creates a real ccache manifest beside its result'
    (manifest,) = manifests
    forget(result)
    inputs = {**compiler_save_inputs(*CACHE_ROUTES[0]), 'path': str(cache)}
    action = yaml_file(ROOT, ACTIONS / 'store/action.yml')
    checked, handoff, receipt = run_compiler_cache_save(tmp_path, env, inputs, action)
    assert checked.returncode == 0 and manifest.is_file() and not result.exists(), (
        'The checked cache is readable and retains the manifest alone after trimming'
    )
    assert b'NOT SAVED: 0 of 1 compiler results are left' in checked.stdout, (
        'A manifest counts as neither the original compiled result nor a retained one'
    )
    assert receipt == {'save': 'false'} and handoff is None, (
        'The real checker emits save=false and the actual save step skips a manifest-only cache'
    )


@pytest.mark.skipif(os.name != 'posix', reason='The cache save replay uses a POSIX C compiler')
@pytest.mark.parametrize('drop_unused', ['true', 'false'], ids=['trim', 'keep'])
def test_compiler_cache_save_needs_the_mark_only_when_trimming(tmp_path, ci_runner, drop_unused):
    env = compiler_runner(tmp_path, ci_runner)
    del env['CRYSTA_SOURCE_MARK_LIST']
    cache = tmp_path / 'cache'
    result = compile_warning(tmp_path, cache, ci_runner, 'without-mark', reveal=False)
    inputs = {
        **compiler_save_inputs(*CACHE_ROUTES[0]),
        'path': str(cache),
        'drop-unused': drop_unused,
    }
    action = yaml_file(ROOT, ACTIONS / 'store/action.yml')
    checked, handoff, _ = run_compiler_cache_save(tmp_path, env, inputs, action)
    assert result.is_file(), 'The original compiler result survives with or without trimming'
    if drop_unused == 'true':
        assert checked.returncode != 0 and handoff is None, 'Trimming without a mark refuses'
    else:
        assert checked.returncode == 0 and handoff == {
            'key': inputs['key'],
            'path': str(cache),
            'enableCrossOsArchive': False,
        }, 'Explicitly disabling trimming allows the checked save without a mark'


def test_compiler_cache_replay_refuses_an_unresolved_drop_expression(tmp_path, monkeypatch):
    action = yaml_file(ROOT, ACTIONS / 'store/action.yml')
    check = next(step for step in action['runs']['steps'] if step.get('id') == 'entries')
    check['env']['DROP'] = "${{ inputs.unknown == 'true' && '1' || '' }}"

    def unexpected_run(*_args, **_kwargs):
        pytest.fail('An unresolved cache input must never reach the shell')

    monkeypatch.setattr(subprocess, 'run', unexpected_run)
    with pytest.raises(AssertionError, match='workflow condition must be resolved'):
        run_compiler_cache_save(
            tmp_path, {}, {'path': str(tmp_path), 'key': 'probe', 'ccache': 'python3'}, action
        )


@pytest.fixture
def policy_checkout(tmp_path):
    shutil.copytree(ROOT / '.github', tmp_path / '.github')
    checker = tmp_path / 'tools/ci/source_publishers.py'
    checker.parent.mkdir(parents=True)
    shutil.copyfile(ROOT / checker.relative_to(tmp_path), checker)

    def check():
        return subprocess.run(
            [sys.executable, str(checker)],
            cwd=tmp_path,
            capture_output=True,
            text=True,
            check=False,
            timeout=10,
        )

    clean = check()
    assert clean.returncode == 0, (
        f'The committed workflow policy passes before mutation: {clean.stderr}'
    )
    return tmp_path, check


def rewrite_policy_file(root, path, document):
    (root / path).write_text(yaml.safe_dump(document, sort_keys=False), encoding='utf-8')


@pytest.mark.parametrize(('workflow', 'job', 'family', 'path'), CACHE_ROUTES, ids=ROUTE_IDS)
def test_actual_compiler_restore_rejects_foreign_cache_family(
    policy_checkout, workflow, job, family, path
):
    compiler_save_inputs(workflow, job, family, path)
    root, check = policy_checkout
    target = ACTIONS / 'wasm-cache/action.yml' if family == 'wasm' else WORKFLOWS / workflow
    document = yaml_file(root, target)
    steps = document['runs']['steps'] if family == 'wasm' else document['jobs'][job]['steps']
    restore = workflow_cache_restore(steps, family, path)
    foreign = 'core' if family == 'crysta-sdk' else 'crysta-sdk'
    foreign_key = compiler_cache_prefix(foreign) + '${{ runner.os }}-${{ runner.arch }}-'
    restore['restore-keys'] += '\n' + foreign_key
    rewrite_policy_file(root, target, document)
    refused = check()
    assert refused.returncode == 1 and any(
        f'{workflow}/{job}:' in line and foreign_key in line
        for line in refused.stderr.splitlines()
    ), 'Policy refuses a live restore whose fallback borrows a different compiler cache family'


def test_actual_compiler_restore_rejects_retired_crysta_prefixes():
    routes = (
        (
            'crysta-sdk.yml',
            'build',
            'Restore the SDK compiler cache',
            'sdk-${{ matrix.platform }}-',
            CRYSTA_SDK_CACHE_PREFIX,
        ),
        (
            'crysta.yml',
            'checks',
            'Restore the crysta compiler cache',
            'checks-${{ runner.os }}-',
            'ccache3-crysta-checks-',
        ),
    )
    for workflow, job_name, name, suffix, current_prefix in routes:
        job = yaml_file(ROOT, WORKFLOWS / workflow)['jobs'][job_name]
        where = f'{workflow}/{job_name}'
        (step,) = (step for step in job['steps'] if step.get('name') == name)
        assert uses(step, 'actions/cache/restore'), f'{where} restores a compiler cache'
        restore = step['with']
        cache_path = '${{ runner.temp }}/crysta-ccache'
        assert restore['path'] == cache_path, f'{where} restores the Crysta cache directory'
        fallbacks = [key.strip() for key in restore['restore-keys'].splitlines() if key.strip()]
        assert fallbacks and all(
            key.startswith(current_prefix) for key in [restore['key'], *fallbacks]
        ), f'{where} restores only the current cache generation'
        assert list(source_publishers.caches(where, job)) == []

        retired_key = RETIRED_CRYSTA_CACHE_PREFIX + suffix
        restore['restore-keys'] += '\n' + retired_key
        assert list(source_publishers.caches(where, job)) == [
            f'{where}: {name!r} uses the cache {cache_path} with the key {retired_key}'
        ], f'{where} must reject its own retired fallback'


@pytest.mark.parametrize(
    ('workflow', 'job', 'publisher', 'kind'),
    [
        ('ci.yml', 'system-time', 'system-time', 'actions/upload-artifact'),
        ('ci.yml', 'system-durations', 'test-durations-', 'actions/cache/save'),
        (
            'installer-accessibility.yml',
            'macos',
            'installer-accessibility-macos',
            'actions/upload-artifact',
        ),
        ('installers.yml', 'installer-pages', 'installer-pages-', 'actions/upload-artifact'),
        (
            'installers.yml',
            'qualify-release',
            'qualified-release-plan-',
            'actions/upload-artifact',
        ),
        ('release-plan.yml', 'plan', 'release-plan-', 'actions/upload-artifact'),
    ],
    ids=['system-time', 'durations', 'accessibility', 'installer-pages', 'qualified-plan', 'plan'],
)
def test_existing_publisher_rejects_an_unchecked_path(
    policy_checkout, workflow, job, publisher, kind
):
    root, check = policy_checkout
    target = WORKFLOWS / workflow
    document = yaml_file(root, target)
    step = next(
        step
        for step in document['jobs'][job]['steps']
        if uses(step, kind)
        and (step['with'].get('name') or step['with']['key']).startswith(publisher)
    )
    step['with']['path'] += '\nunverified/publisher-payload'
    rewrite_policy_file(root, target, document)
    refused = check()
    assert refused.returncode == 1 and f'{workflow}/{job}:' in refused.stderr, (
        'Keeping the approved publication action and name must not authorize additional paths'
    )
