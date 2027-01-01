"""Owner GUI review build/CI contracts, independent of application code and Python API."""

from __future__ import annotations

import hashlib
import itertools
import json
import os
import re
import runpy
import shlex
import shutil
import subprocess
import sys
import tomllib
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path

import pytest
import yaml

from tests.fixtures import wish_banks
from tests.fixtures.cwl_family.historical import original_tokens
from tests.fixtures.e04_t2 import reflections
from tests.fixtures.e09_t75_workflow import active, ci_route, expression_value, load_workflow
from tests.fixtures.metadata_transition import schema_six_inputs
from tests.fixtures.metadata_transition.source_bytes import read_previous
from tests.fixtures.native_process import environment_bash, fixture_program
from tests.fixtures.table_display.metadata_bytes import pre_catalogue_bytes
from tests.integration.py.test_e04_t1_app_contract import (
    APP_IMAGE_UPLOAD_TITLE,
    APP_OUTPUTS,
    CADENCE_ROUTES,
    cadence_route,
    producer_runs,
)
from tools.ci import ci_shard

ROOT = Path(__file__).resolve().parents[3]
MANIFEST = tomllib.loads((ROOT / 'pixi.toml').read_text())
CHECKS = ('app-lint', 'app-format-check', 'app-test', 'app-ui-test', 'group-app')
ASSISTANT_PARTS = {
    'assistant_ui': ("Check the assistant's interface", 'ordinary'),
    'assistant_ui_slow': ('Check the slow shown Auto fit cases', 'shown'),
    'assistant_ui_sequence': ('Check the shown Auto fit sequence cases', 'sequence'),
}
SCAN_CHECKS = ('app-test-scan-refresh', 'app-test-scan-save')
APP_BUILD_OUTCOMES = APP_OUTPUTS | {('build', 'outcome'): 'success'}
# Local aggregators omit both app tiers; desktop CI runs them on schedule/manual only.
AUTOMATIC_CHECKS = ('app-lint', 'app-format-check', 'group-app')


def copy_app_expectations(tmp_path):
    # The Qt runner's declared committed expectations, not unrelated scientific
    # fixtures. This orchestration witness substitutes the runner itself.
    for relative in ('tests/fixtures/e04_t1/reference', 'tests/fixtures/e04_t2'):
        shutil.copytree(ROOT / relative, tmp_path / relative)


def tasks():
    result = dict(MANIFEST.get('tasks', {}))
    for feature in MANIFEST.get('feature', {}).values():
        result.update(feature.get('tasks', {}))
    return result


def command(task):
    spec = tasks()[task]
    cmd = spec if isinstance(spec, str) else spec.get('cmd', '')
    return shlex.join(cmd) if isinstance(cmd, list) else cmd


def dependencies(name, visited=None):
    visited = set() if visited is None else visited
    assert name not in visited, 'note 20: check task dependency graph is acyclic'
    visited.add(name)
    spec = tasks().get(name, {})
    result = set()
    for item in spec.get('depends-on', []) if isinstance(spec, dict) else []:
        dep = item if isinstance(item, str) else item['task']
        result.add(dep)
        result.update(dependencies(dep, visited.copy()))
    return result


def sandbox(tmp_path):
    """Copy visible launch/check scripts; fake executables record forbidden side effects."""

    shutil.copytree(ROOT / 'tools', tmp_path / 'tools')
    bin_dir = tmp_path / 'bin'
    bin_dir.mkdir()
    for name in ('pixi', 'python', 'python3', 'cmake', 'ninja', 'git', 'curl', 'wget'):
        spy = bin_dir / name
        spy.write_text(
            '#!/bin/sh\nprintf "%s\\n" "' + name + ' $*" >> "$E04_CALLS"\nexit 97\n', newline='\n'
        )
        spy.chmod(0o755)
    return {
        **os.environ,
        'PATH': str(bin_dir) + os.pathsep + os.environ['PATH'],
        'E04_CALLS': str(tmp_path / 'calls'),
        'EDI_APP_TEST_RUNNER': '',
        'FIXTURE_NATIVE_BASH': environment_bash(),
    }


def test_app_run_launches_existing_binary_without_build_or_network(tmp_path):
    assert 'app-run' in tasks(), 'note 15: app environment declares app-run'
    assert not dependencies('app-run'), 'note 15: app-run has no build/check dependencies'
    env = sandbox(tmp_path)
    binary = tmp_path / 'build/app/app/edi_app'
    binary.parent.mkdir(parents=True)
    binary.write_text('#!/bin/sh\necho LAUNCHED\n', newline='\n')
    binary.chmod(0o755)
    run = subprocess.run(
        [environment_bash(), '-c', command('app-run')],
        cwd=tmp_path,
        env=env,
        capture_output=True,
        text=True,
        timeout=10,
        check=False,
    )
    assert run.returncode == 0 and 'LAUNCHED' in run.stdout, (
        f'note 15: app-run executes the existing host: {run.stdout} {run.stderr}'
    )
    assert not (tmp_path / 'calls').exists(), (
        'note 15: launching cannot invoke network/build/Python tools'
    )


def test_app_run_missing_binary_is_one_line_hint(tmp_path):
    assert 'app-run' in tasks(), 'note 15: app-run exists independently of app-build'
    env = sandbox(tmp_path)
    run = subprocess.run(
        [environment_bash(), '-c', command('app-run')],
        cwd=tmp_path,
        env=env,
        capture_output=True,
        text=True,
        timeout=10,
        check=False,
    )
    lines = (run.stdout + run.stderr).strip().splitlines()
    assert run.returncode != 0 and len(lines) == 1 and 'app-build' in lines[0], (
        'note 15: a missing app produces one actionable app-build hint'
    )
    assert not (tmp_path / 'calls').exists(), (
        'note 15: missing artifacts never trigger a build or fetch'
    )


def test_qt_check_reads_committed_expectations_without_python_or_build(tmp_path):
    env = sandbox(tmp_path)
    runner = tmp_path / 'build/app/app/edi_app_tests'
    runner.parent.mkdir(parents=True)
    runner.write_text(
        '#!/bin/sh\necho "Totals: 1 passed, 0 failed, 0 skipped, 0 blacklisted"\n', newline='\n'
    )
    runner.chmod(0o755)
    env['EDI_APP_TEST_RUNNER'] = str(runner)
    cases = tmp_path / 'tests/unit/app'
    cases.mkdir(parents=True)
    (cases / 'tst_witness.qml').write_text('// collection witness\n')
    # Copy committed reference files only: this test never manufactures app values.

    copy_app_expectations(tmp_path)

    def check(**sources):
        return subprocess.run(
            [environment_bash(), 'tools/ci/app-test.sh'],
            cwd=tmp_path,
            env=env | sources,
            capture_output=True,
            text=True,
            timeout=10,
            check=False,
        )

    # Before: no Python in any run. After: none once the examples have a source; without one the
    # check first writes the fixed examples' collection, and nothing else.
    run = check(EDI_ONLINE_SOURCES='cod=unused;easydiffraction=unused')
    assert run.returncode == 0 and 'Totals: 1 passed, 0 failed' in run.stdout, (
        'note 16: the Qt check actually consumes its committed expectations and runs its runner; '
        f'{run.stdout} {run.stderr}'
    )
    assert not (tmp_path / 'calls').exists(), (
        'note 16: the Qt runtime never launches Python, builds or fetches'
    )
    fixed = tmp_path / 'tests/fixtures/projects'
    for folder in (fixed, tmp_path / 'docs/user/tutorials'):
        folder.mkdir(parents=True, exist_ok=True)
    stopped = check()
    collection = f'{tmp_path}/build/app/fixed-collection.new'
    assert stopped.returncode == 97 and (tmp_path / 'calls').read_text().splitlines() == [
        f'python tools/data/build_collection.py populate {collection} --fixed'
    ], 'Without a source of examples the check starts by writing the fixed collection'


def expanded_jobs(workflow_jobs=None):
    if workflow_jobs is None:
        from tests.fixtures.e09_t75_workflow import ci_jobs  # noqa: PLC0415

        document = yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())
        workflow_jobs = ci_jobs(document['jobs'])
    rows = []
    for key, job in workflow_jobs.items():
        matrix = job.get('strategy', {}).get('matrix', {})
        if isinstance(matrix.get('shard'), str):
            # The table-backed matrices are replayed against changed counts in the shard gate.
            rows.append((key, job['name'], job))
            continue
        include = matrix.get('include')
        if include:
            variants = include
        elif matrix:
            axes = {
                name: values
                for name, values in matrix.items()
                if name not in {'exclude', 'include'}
            }
            variants = [
                dict(zip(axes, values, strict=True))
                for values in itertools.product(*axes.values())
            ]
        else:
            variants = [{}]
        for variant in variants:
            name = job.get('name', key)
            for field, value in variant.items():
                if isinstance(value, (str, int)):
                    name = re.sub(
                        r'\$\{\{\s*matrix\.' + re.escape(field) + r'\s*\}\}', str(value), name
                    )
            rows.append((key, name, job))
    return rows


def require_report(jobs):
    from tests.integration.py.test_e09_t75_native_workflow import (  # noqa: PLC0415
        native_ancestors,
    )

    reports = [name for name, job in jobs.items() if job.get('name') == 'Report']
    assert len(reports) == 1, 'The Tests run has one final Report job'
    report = reports[0]
    assert native_ancestors(jobs, report) == jobs.keys() - {report}, (
        'Report waits for every platform and auxiliary job to finish'
    )
    for outcome in ('success', 'failure', 'skipped', 'cancelled'):
        assert active(
            jobs[report], 'push', states=dict.fromkeys(jobs[report]['needs'], outcome)
        ), 'Report runs after successful, failed, skipped and cancelled prerequisites'
    assert not jobs[report].get('continue-on-error'), (
        'A failed report retains its required outcome'
    )


def assert_cif_matrices(rows, workflow_jobs):
    required = set()
    for key, platform, count, minutes in (
        ('cif', 'Linux', 20, 90),
        ('cif-macos', 'macOS', 36, 120),
    ):
        cif_names = {f'CIF · {platform} · {part}/{count}' for part in range(1, count + 1)}
        assert {name for job_key, name, _ in rows if job_key == key} == cif_names, (
            f'{platform} expands every planned CIF part with the right job name'
        )
        cif_job = workflow_jobs[key]
        assert cif_job['env']['SYSTEM_PARTS'] == count, (
            f'{platform} splits the cases into the same number of parts as the matrix'
        )
        assert cif_job['timeout-minutes'] == cif_job['env']['JOB_MINUTES'] == minutes, (
            f'{platform} keeps the CIF timeout and outcome deadline aligned at {minutes} minutes'
        )
        required.update(cif_names)
    return required


def test_ci_job_names_state_area_and_platform_and_share_matrices():
    from tests.integration.py.test_e09_t75_native_workflow import (  # noqa: PLC0415
        jobs,
        public_profile,
    )

    workflow_jobs = jobs()
    rows = expanded_jobs(workflow_jobs)
    names = {
        name
        for _, name, _ in rows
        if not name.startswith(('build · ', 'test · ', 'static · ', 'report · '))
    }
    required = {
        'crysta-sdk',
        'cli-native · Linux',
        'cli-native · macOS',
        'notebooks',
        'docs',
        'lint',
        'audit',
        'changes',
    }
    if public_profile(workflow_jobs):
        desktop_platforms = ('Linux', 'macOS', 'Windows')
        required |= {f'native · {platform}' for platform in desktop_platforms}
        for platform, count in (('Linux', 44), ('macOS', 24)):
            required |= {f'system · {platform} · {part}/{count}' for part in range(1, count + 1)}
        required |= assert_cif_matrices(rows, workflow_jobs)
        # The night builds of the app's own test programs, in parts of their own.
        required |= {f'app builders · Linux · {part}/5' for part in range(1, 6)}
        required |= {
            'system time',
            'system durations · Linux',
            'app inputs · Linux · onboarding',
            'app inputs · Linux · watchdog',
            'two threads · Linux',
            'motif · Linux',
            'performance · Linux',
            'compile · Linux',
            'compile · Windows',
            'Fast gate',
            'Report',
            'older caches',
            'wheel · Linux',
            'wheelhouse · Linux',
            'selector · Linux',
            'selector receipt · Linux · desktop',
            'selector receipt · Linux · browser',
            'selector receipt · Linux · screen',
        }
        replay_names = {f'replay · {platform}' for platform in desktop_platforms}
        required |= replay_names | {'Qualify App cases · Linux'}
        replay_rows = [(key, name, job) for key, name, job in rows if name.startswith('replay · ')]
        assert sorted(name for _, name, _ in replay_rows) == sorted(replay_names), (
            'ADR-0121 requires one separately named replay per desktop platform'
        )
        assert len({key for key, _, _ in replay_rows}) == 1, (
            'The desktop replay jobs share one dispatch matrix'
        )
        replay = replay_rows[0][2]
        event = 'workflow_dispatch'
        replay_route = ci_route(workflow_jobs, event, bindings={'inputs.replay_app_from': '123/1'})
        assert active(replay, event, **replay_route), 'A dev dispatch can replay a named attempt'
        assert_linux_qualification(workflow_jobs, replay)
        for route_name in CADENCE_ROUTES:
            event, route, _ = cadence_route(workflow_jobs, route_name)
            assert not active(replay, event, **route), (
                f'{route_name} leaves replay idle when it names no producer attempt'
            )
        require_report(workflow_jobs)
        pages = yaml.safe_load((ROOT / '.github/workflows/pages.yml').read_text())
        assert {job.get('name') for job in pages['jobs'].values() if 'name' in job} == {
            'build documentation',
            'publish documentation',
            'build WebAssembly',
            'publish WebAssembly',
        }, 'the separate Pages workflow retains the named build and deployment jobs'
    else:
        required.add('pages')
    assert names == required, (
        f'note 18: CI job display names identify area/platform: {names ^ required}'
    )
    for key, platform in (('linux', 'Linux'), ('macos', 'macOS'), ('windows', 'Windows')):
        title = f'build · {platform}'
        assert [(ident, name) for ident, name, _ in rows if name == title] == [
            (f'build-{key}', title)
        ], f'note 18: {platform} has one producer job identity'
    assert_platform_routes(workflow_jobs)
    cli_keys = {key for key, name, _ in rows if name.startswith('cli-native · ')}
    assert cli_keys == {'cli-native'}, 'The native CLI placeholders share their dispatch matrix'


def assert_linux_qualification(jobs, replay):
    event = 'workflow_dispatch'
    focused = jobs['qualify-app-linux']
    ordinary = ci_route(jobs, event, bindings={'inputs.replay_app_from': '123/1'})
    selected = ci_route(
        jobs,
        event,
        bindings={'inputs.replay_app_from': '123/1', 'inputs.qualify_app_cases': True},
    )
    assert active(focused, event, **selected) and not active(replay, event, **selected), (
        'An explicitly focused replay selects Linux qualification alone'
    )
    assert not active(focused, event, **ordinary), (
        'An ordinary replay does not run Linux qualification'
    )


def assert_platform_routes(workflow_jobs):
    for route_name in CADENCE_ROUTES:
        event, route, full = cadence_route(workflow_jobs, route_name)
        mode = route['bindings']['needs.changes.outputs.mode']
        assert active(workflow_jobs['fast-gate'], event, **route) is (mode == 'fast'), (
            f'Only the fast cadence has the Fast gate on {route_name}'
        )
        for key in ('linux', 'macos', 'windows', 'webassembly'):
            build = f'build-{key}'
            test = workflow_jobs[f'test-{key}']
            expected = full or (mode == 'fast' and key == 'linux')
            builds = producer_runs(workflow_jobs, build, event, route)
            assert builds is expected, f'{build} has the prescribed scope on {route_name}'
            assert build in test['needs'], f'{test["name"]} waits for its own platform build'
            assert (
                active(test, event, states={build: 'success' if builds else 'skipped'}, **route)
                is expected
            ), f'{test["name"]} follows its own build on {route_name}'
            assert not active(test, event, states={build: 'failure'}, **route), (
                f'{test["name"]} cannot test a failed native build'
            )


def test_native_cli_placeholder_is_dispatch_only_and_honest():
    rows = [(name, job) for _, name, job in expanded_jobs() if name.startswith('cli-native · ')]
    assert rows, 'note 18: disabled native CLI placeholder is declared now'
    for _, job in rows:
        for event in ('push', 'pull_request', 'schedule', 'workflow_dispatch'):
            assert active(job, event) is (event == 'workflow_dispatch'), (
                'note 18: native CLI placeholder executes only on manual dispatch'
            )
        assert not active(job, 'workflow_dispatch', bindings={'inputs.qualify_app_cases': True}), (
            'A focused Linux App qualification omits the native CLI placeholder'
        )
        scripts = '\n'.join(step.get('run', '') for step in job['steps'])
        assert re.search(r'not yet|placeholder|not.*exercis', scripts, re.IGNORECASE), (
            'note 18: placeholder states that native CLI coverage is not exercised'
        )


@pytest.mark.live_examples('The recorded loops are those of the shipped files.')
@pytest.mark.parametrize(
    'source',
    sorted({
        case['file']
        for case in json.loads((ROOT / 'tests/fixtures/e04_t2/loops.json').read_text())['loops']
    }),
)
def test_loop_expectations_cover_fixture_bytes(source):
    from tests.fixtures.background_estimate import manual_bytes as estimate_bytes  # noqa: PLC0415

    generator = runpy.run_path(str(ROOT / 'tests/fixtures/e04_t2/generate.py'))
    frozen = json.loads((ROOT / 'tests/fixtures/e04_t2/loops.json').read_text())
    cases = [case for case in frozen['loops'] if case['file'] == source]
    path = ROOT / source
    assert cases, 'gate 3: independent per-file loop inventory is nonempty'
    modes = {case.get('source_bytes') for case in cases}
    assert len(modes) == 1 and modes <= {None, 'current'}, (
        'Gate 3 all loops in one file must share one exact current or archived input identity'
    )
    # Read and authenticate the complete source once, not once per loop. The
    # archived data is still checked in full; large ASCII tables are not omitted.
    contents = (
        read_previous(path) if modes == {'current'} else original_tokens(pre_catalogue_bytes(path))
    )
    if source == 'docs/user/cli/pd-neut-cwl_lbco-hrpt_start-2/project/experiments/hrpt.edi':
        # Before: whole input equals the original loop witness. After: only the
        # declared manual category is added; every loop byte keeps the old pin.
        receipt = json.loads((estimate_bytes.HERE / 'manual-bytes.json').read_text())
        estimate_bytes.require_bytes(
            contents, cases[0]['sha256'], receipt['after']['input_sha256']
        )
        contents = estimate_bytes.without_category(contents)
    if source in schema_six_inputs.rows():
        # Authenticate the whole schema-six file, including its new phase loop,
        # before comparing the archived loop topology.
        schema_six_inputs.previous_bytes(
            source, wish_banks.read_source(path), require_current=True
        )
    parsed = generator['parse_loops'](contents.decode(), path)
    actual_digest = hashlib.sha256(contents).hexdigest()
    replacement = json.loads((ROOT / 'tests/fixtures/e04_t2/replacement-input.json').read_text())
    assert len(cases) == len(parsed), (
        'gate 3: no input-file loop is omitted from the frozen inventory'
    )
    for case in cases:
        digest = case['sha256']
        if source == replacement['file']:
            assert replacement['before_sha256'] == digest, (
                'Gate 3 retains the exact original retired-model input receipt'
            )
            assert re.search(
                r'^_peak_profile\.function\s+'
                + re.escape(replacement['after_selector'].replace('-', '_'))
                + r'$',
                path.read_text(),
                re.MULTILINE,
            ), 'Gate 3 replacement input must declare the owner-selected Npr5 shape'
            digest = replacement['after_sha256']
        assert actual_digest == digest, (
            'Gate 3 frozen loop oracle retains exact input provenance at the selector seam'
        )
        assert {k: case[k] for k in ('category', 'columns', 'rows')} in parsed, (
            'gate 3: every table expectation comes from an actual file declaration'
        )
    listed = json.loads((ROOT / 'tests/fixtures/e04_t2/reflections.json').read_text())
    assert (source in listed) == any(case['category'] == 'refln' for case in cases), (
        'Each file with a reflection table has its counted number of reflections, and no other'
    )
    if source in listed:
        assert listed[source] == reflections.count(source), (
            'The stored number of listed reflections is the one counted from the file'
        )


def test_analysis_inputs_have_no_calculator_category():
    for path in (ROOT / 'tests/fixtures/e04_t1').glob('*-project/analysis/*.edi'):
        categories = set(re.findall(r'^_(\w+)\.', path.read_text(), re.MULTILINE))
        assert 'calculator' not in categories, (
            'note 11: committed analysis.edi has no calculator category'
        )


def test_desktop_ci_builds_once_and_recovery_is_change_scoped():
    app = next((job for _, name, job in expanded_jobs() if name == 'build · Linux'), None)
    assert app is not None, 'notes 20/21: desktop app job exists'
    apphost = next(step for step in app['steps'] if step.get('id') == 'apphost')
    expression = r'^\s*(?:EDI_APP_TARGETS="\$app_targets" )?pixi run -e app app-build\s*$'
    assert len(re.findall(expression, apphost['run'], re.MULTILINE)) == 1, (
        'The cold App producer has one full app-build command'
    )
    recovery = [step for step in app['steps'] if 'app-build-recovery' in step.get('run', '')]
    assert len(recovery) == 1 and 'needs.changes.outputs.app_build' in recovery[0]['if'], (
        'Build recovery remains guarded by changes to the build script'
    )
    assert 'EDI_APP_CONFIGURE_ONLY=1 pixi run -e app app-build' in recovery[0]['run'], (
        'A reused artifact without a CMake cache configures for recovery without recompiling'
    )
    workflow = (ROOT / '.github/workflows/ci.yml').read_text()
    assert 'tools/ci/app-build.sh' in workflow, 'The recovery change filter names its input'
    checks = next(job for key, _, job in expanded_jobs() if key == 'test-linux')
    commands = '\n'.join(step.get('run', '') for step in checks['steps'])
    assert any(
        step.get('id') == 'app-lint' and 'app-lint' in step['run'] for step in app['steps']
    ), 'The build producer checks lint before publishing the artifact for the shards'
    for check in ('app-format-check', 'app-test', 'app-ui-test', 'group-app'):
        assert re.search(r'\b' + check + r'\s*$', commands, re.MULTILINE), (
            f'Each Linux test shard has an independently guarded {check} route'
        )
    assert_app_group_prerequisites(checks['steps'])
    targets = subprocess.check_output(
        [sys.executable, str(ROOT / 'tools/ci/app_test_artifact.py'), 'targets'],
        text=True,
        timeout=5,
    ).split()
    assert {
        'assistant_independent_lock',
        'assistant_misfit_probe',
        'assistant_research_probe',
        'edi_scan_save_tests',
    } <= set(targets), (
        'The transferred app provides the assistant probes and the native scan/save executable'
    )


def assert_app_group_prerequisites(steps):
    fetch, configure, recover, restore = (
        next((step for step in steps if step.get('id') == name), None)
        for name in ('app-artifact', 'app-configure', 'app-group-configure', 'apphost')
    )
    assert all(step is not None for step in (fetch, configure, recover, restore)), (
        'The app group attempts consumer configuration and handles its result before restoration'
    )
    voice = next(
        step for step in steps if step.get('run') == 'pixi run --skip-deps voice-models --test'
    )
    group = next(step for step in steps if step.get('run') == 'pixi run --skip-deps group-app')
    positions = [steps.index(step) for step in (fetch, configure, recover, restore, voice, group)]
    assert positions == sorted(positions), (
        'The app group handles configuration before restoring the app and staging voice models'
    )
    assert (
        configure['run'] == 'pixi run -e app --skip-deps app-configure'
        and command('app-configure') == 'EDI_APP_CONFIGURE_ONLY=1 bash tools/ci/app-build.sh'
    ), 'The consumer configures the app without building its own test executables'
    assert all(
        not step.get('continue-on-error') for step in (fetch, configure, recover, restore, group)
    ), 'An artifact, configuration, recovery or app test failure must keep the shard red'
    assert recover.get('env', {}).get('PREPARED') == '${{ steps.app-configure.outcome }}', (
        'App recovery observes the raw configuration outcome'
    )
    bindings = {
        'env.APP_PLATFORM': 'Linux',
        'runner.os': 'Linux',
        'steps.shard.outputs.voice': 'false',
        'steps.shard.outputs.assistant': 'false',
    }
    for selected in (False, True):
        bindings['steps.shard.outputs.app_tiers'] = str(selected).lower()
        for outcome in ('success', 'failure', 'skipped'):
            assert active(
                configure,
                'push',
                outputs={('app-artifact', 'outcome'): outcome},
                bindings=bindings,
            ) is (selected and outcome == 'success'), (
                'Configuration is owed only by the app group after downloading its artifact'
            )
            for preparation in ('success', 'failure', 'skipped'):
                for cancelled in (False, True):
                    outputs = {
                        ('app-artifact', 'outcome'): outcome,
                        ('app-configure', 'outcome'): preparation,
                    }
                    states = {'configuration': preparation}
                    assert active(
                        recover,
                        'push',
                        outputs=outputs,
                        states=states,
                        bindings=bindings,
                        cancelled=cancelled,
                    ) is (selected and outcome == 'success' and not cancelled), (
                        'Recovery must run after a selected configuration even when it fails'
                    )
                    outputs['app-configure', 'outcome'] = 'failure'
                    outputs['app-group-configure', 'outcome'] = preparation
                    assert active(
                        restore,
                        'push',
                        outputs=outputs,
                        states={'earlier': 'failure'},
                        bindings=bindings,
                        cancelled=cancelled,
                    ) is (
                        outcome == 'success'
                        and (not selected or preparation == 'success')
                        and not cancelled
                    ), 'Restoration needs its archive and successful recovery where selected'
            # 58a33ec37 gave the long cases a part of their own, which needs the model as well.
            for parts in itertools.product((False, True), repeat=3):
                names = ('assistant_ui', 'assistant_ui_long', 'assistant_ui_slow')
                assert active(
                    voice,
                    'push',
                    outputs={('apphost', 'outcome'): outcome},
                    bindings={
                        **bindings,
                        **{
                            f'steps.shard.outputs.{name}': str(due).lower()
                            for name, due in zip(names, parts, strict=True)
                        },
                    },
                ) is ((selected or any(parts)) and outcome == 'success'), (
                    'The app group and the three assistant UI parts stage voice fixtures'
                )

    capture, recovery = (
        next(item for item in steps if item.get('id') == name)
        for name in ('onboarding-capture', 'onboarding')
    )
    assert (
        steps.index(restore) < steps.index(capture) < steps.index(recovery) < steps.index(group)
    ), 'Onboarding is attempted and its missing inputs are marked before the app test group'
    assert not capture.get('continue-on-error') and not recovery.get('continue-on-error'), (
        'A failed onboarding preparation or recovery keeps the job red'
    )
    assert recovery.get('env', {}).get('PREPARED') == '${{ steps.onboarding-capture.outcome }}', (
        'Onboarding recovery observes the raw capture outcome'
    )
    for host in ('Linux', 'macOS'):
        route = {
            'env.APP_PLATFORM': host,
            'runner.os': host,
            'steps.shard.outputs.app_tiers': 'true',
            'needs.changes.outputs.mode': 'full',
        }
        for preparation in ('success', 'failure', 'skipped'):
            outputs = {
                ('apphost', 'outcome'): 'success',
                ('onboarding-capture', 'outcome'): preparation,
            }
            assert active(
                recovery, 'push', outputs=outputs, states={'capture': preparation}, bindings=route
            ), 'App tests can recover after a failed or skipped capture on either platform'
            for handled in ('success', 'failure', 'skipped'):
                outputs['onboarding', 'outcome'] = handled
                assert active(
                    group, 'push', outputs=outputs, states={'capture': preparation}, bindings=route
                ) is (handled == 'success'), (
                    'The app tests run after successful handling even when capture fails'
                )


def test_crysta_build_and_prefix_are_isolated_by_environment(tmp_path):
    env = sandbox(tmp_path)
    locations = []
    for environment in ('default', 'app'):
        run = subprocess.run(
            [environment_bash(), '-x', 'tools/ci/build-crysta.sh'],
            cwd=tmp_path,
            env={
                **env,
                'PIXI_ENVIRONMENT_NAME': environment,
                'CONDA_PREFIX': str(tmp_path / 'envs' / environment),
                'CRYSTA_SRC': str(tmp_path / 'absent-sibling'),
                'CRYSTA_CONSUMER_SRC': '',
                'GITHUB_TOKEN': '',
            },
            capture_output=True,
            text=True,
            timeout=10,
            check=False,
        )
        # Observe the production shell's evaluated paths before our git refusal.
        # This is a shell convention gate, not a claim to run a real compiler.
        values = {}
        # Before: separate source build and install. After ADR-0017: SDK-only prefixes.
        for key in ('PREFIX',):
            matches = re.findall(r'^\+ ' + key + r'=(.+)$', run.stderr, re.MULTILINE)
            assert matches, (
                f'note 19: build script exposes its evaluated {key} path before fetching'
            )
            values[key] = matches[-1]
        locations.append(values)
    assert locations[0]['PREFIX'] != locations[1]['PREFIX'], (
        'note 19: default and app environments cannot overwrite the same crysta install prefix'
    )


def test_owner_note_captures_are_registered_in_the_shared_image_set():
    path = ROOT / 'docs/dev/design/app-review-captures.json'
    assert path.is_file(), (
        'capture rule: note-to-image evidence map is committed for visual review'
    )
    data = json.loads(path.read_text())
    captures = data['captures']
    assert captures, 'capture rule: the evidence map is nonempty'
    notes = {note for capture in captures for note in capture['notes']}
    assert set(range(1, 15)) <= notes, (
        'capture rule: every visible owner note has an image to review'
    )
    assert {'light', 'dark', 'system'} <= {capture['theme'] for capture in captures}, (
        'capture rule: demo switches light/dark/system, with system injected through the app seam'
    )
    expanded = {group for capture in captures for group in capture.get('expanded', [])}
    assert {'instrument', 'linked_structure'} <= expanded, (
        'capture rule: instrument and linked structures are expanded in their evidence images'
    )
    report = [capture for capture in captures if 13 in capture['notes']]
    assert report and all(capture.get('timestamp') for capture in report), (
        'note 13: Report Text captures declare their pinned timestamp'
    )
    for capture in captures:
        image = ROOT / 'docs/dev/design/app-screenshots/edi' / capture['image']
        assert image.is_file() and image.read_bytes().startswith(b'\x89PNG\r\n\x1a\n'), (
            'capture rule: each note points to a real shared-baseline PNG checked by app-ui-test'
        )
    # This inventory does NOT certify appearance; reviewer/conductor inspect these images.


def sequence_sandbox(tmp_path, *, copy_fixtures=True):
    """Execute real orchestration scripts, substituting only builders and terminal tools."""
    env = sandbox(tmp_path)
    for key in tuple(env):
        if key.startswith('EDI_APP_'):
            env.pop(key)
    # A local task or fresh producer has not verified a transferred app.
    env.pop('EDI_CI_APP_TRANSFER', None)
    shutil.copyfile(ROOT / 'pixi.toml', tmp_path / 'pixi.toml')
    if copy_fixtures:
        for name in (
            'docs/user/cli/projects.yml',
            'app/examples/metadata.json',
            'tests/fixtures/projects/metadata.json',  # the app tests' own collection
        ):
            target = tmp_path / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / name, target)
        shutil.copytree(ROOT / 'app/tutorials/files', tmp_path / 'app/tutorials/files')
        for source in (ROOT / 'docs/user/cli', ROOT / 'app/examples'):
            for project in source.glob('*/project'):
                for child in ('', 'experiments', 'structures', 'analysis'):
                    for path in (project / child).glob('*.edi'):
                        target = tmp_path / path.relative_to(ROOT)
                        target.parent.mkdir(parents=True, exist_ok=True)
                        shutil.copyfile(path, target)
    dispatcher = ROOT / 'tests/fixtures/e04_t2/task_spy.py'
    shutil.copyfile(dispatcher, tmp_path / 'task_spy.py')
    env['CONDA_PREFIX'] = str(tmp_path / 'prefix')
    env['PIXI_ENVIRONMENT_NAME'] = 'default'
    env['PYTHONPATH'] = ''
    env['FIXTURE_NATIVE_BASH'] = environment_bash()

    def script(path, body):
        target = tmp_path / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text('#!/bin/bash\nset -eu\n' + body + '\n', newline='\n')
        target.chmod(0o755)

    for task in ('app-build', 'core-build'):
        script(
            f'tools/ci/{task}.sh',
            'if [ "$#" -ne 0 ]; then echo query >> "$E04_CALLS"; exit 97; fi\n'
            f'echo build:{task} >> "$E04_CALLS"\nexit "${{E04_BUILD_RC:-0}}"',
        )
    # CMake is a spy here, so there is no Ninja build to ask for the large files.
    (tmp_path / 'tools/ci/compile_large.py').write_text('', encoding='utf-8')
    # The dispatcher uses only stdlib; editable-package startup is outside this witness.
    script('bin/pixi', f'exec {shlex.quote(Path(sys.executable).as_posix())} -S task_spy.py "$@"')
    script(
        'bin/python',
        'if [ "${1:-}" = -m ] && [ "${2:-}" = pytest ]; then\n'
        'echo check:group-app >> "$E04_CALLS"\nexit 0\nfi\n'
        'if [ "${1:-}" = tests/integration/cmake/check_gui_base.py ]; then\n'
        'echo check:gui-base >> "$E04_CALLS"\nexit "${BASE_CHECK_RC:-0}"\nfi\n'
        f'exec {shlex.quote(Path(sys.executable).as_posix())} "$@"',
    )
    shutil.copyfile(tmp_path / 'bin/python', tmp_path / 'bin/python3')
    script('prefix/lib/qt6/bin/qmllint', 'echo check:app-lint >> "$E04_CALLS"')
    script(
        'prefix/lib/qt6/bin/qmlformat',
        'echo check:app-format-check >> "$E04_CALLS"\n'
        'cat "$1"\n'
        'if [ "${E04_BAD_QML_FORMAT:-false}" = true ]; then echo "// changed"; fi',
    )
    script(
        'build/app/app/edi_app_tests',
        'echo check:app-test >> "$E04_CALLS"\n'
        'echo "Totals: 1 passed, 0 failed, 0 skipped, 0 blacklisted"',
    )
    script('build/app/app/edi_app', 'echo check:app-ui-test >> "$E04_CALLS"')
    script('build/app/app/edi_app_ui_compare', 'echo compare >> "$E04_CALLS"')
    script(
        'bin/cmake',
        'test "$*" = "--build build/app --target edi_scan_save_tests -j 4"\n'
        'echo build:edi_scan_save_tests >> "$E04_CALLS"',
    )
    # Listing its cases is not the check: only the run that follows is recorded.
    script(
        'build/app/app/edi_scan_save_tests',
        'if [ "${1:-}" = -datatags ]; then\n'
        'echo "ScanSaveTests saves"; echo "SetAsideFolderTests keeps"\nexit 0\nfi\n'
        'echo check:app-test-scan-save >> "$E04_CALLS"\n'
        'echo "PASS   : ScanSaveTests::saves()"\n'
        'echo "********* Finished testing of ScanSaveTests *********"\n'
        'echo "PASS   : SetAsideFolderTests::keeps()"\n'
        'echo "********* Finished testing of SetAsideFolderTests *********"',
    )
    script(
        'tools/ci/app-platform.sh', 'app_capture_platform() { export QT_QPA_PLATFORM=offscreen; }'
    )
    for directory in ('build/app/qml/edi/app', 'tests/unit/app', 'app/qml'):
        (tmp_path / directory).mkdir(parents=True, exist_ok=True)
    (tmp_path / 'app/qml/Witness.qml').write_text('import QtQuick\nItem {}\n')
    (tmp_path / 'tests/unit/app/tst_witness.qml').write_text('// collection witness\n')
    record = tmp_path / 'build/app/app/meta_types/qt6edi_app_module_metatypes.json'
    record.parent.mkdir()
    record.write_text(
        json.dumps([
            {
                'classes': [
                    {
                        'qualifiedClassName': 'Witness',
                        'properties': [{'name': 'value', 'notify': 'valueChanged'}],
                    }
                ]
            }
        ])
    )
    if copy_fixtures:
        copy_app_expectations(tmp_path)
    return env


def run_task(tmp_path, env, name):
    return subprocess.run(
        [*fixture_program(tmp_path / 'bin/pixi'), 'run', name],
        cwd=tmp_path,
        env=env,
        capture_output=True,
        text=True,
        timeout=10,
        check=False,
    )


def calls(tmp_path):
    path = tmp_path / 'calls'
    return path.read_text().splitlines() if path.exists() else []


@pytest.mark.live_examples('The build checks read the shipped registry and catalogue.')
@pytest.mark.parametrize('name', [*CHECKS, *SCAN_CHECKS])
def test_standalone_step_builds_first_every_time(tmp_path, name):
    env = sequence_sandbox(tmp_path)
    for _ in range(2):
        (tmp_path / 'calls').unlink(missing_ok=True)
        result = run_task(tmp_path, env, name)
        observed = calls(tmp_path)
        assert result.returncode == 0, (
            f'corrected note 20: standalone {name} builds and checks: {result.stderr}'
        )
        assert observed.count('build:app-build') == 1, (
            f'corrected note 20: standalone always builds once: {observed}'
        )
        assert f'check:{name}' in observed, (
            f'corrected note 20: standalone {name} reaches its actual checker: {observed}'
        )
        assert observed.index('build:app-build') < observed.index(f'check:{name}'), (
            f'corrected note 20: standalone {name} builds before its checker: {observed}'
        )


@pytest.mark.live_examples('The build checks read the shipped registry and catalogue.')
@pytest.mark.parametrize('name', [*CHECKS, *SCAN_CHECKS, 'app-build-recovery'])
def test_standalone_failed_build_prevents_checks(tmp_path, name):
    env = sequence_sandbox(tmp_path)
    result = run_task(tmp_path, {**env, 'E04_BUILD_RC': '23'}, name)
    observed = calls(tmp_path)
    assert result.returncode != 0 and any(item.startswith('build:') for item in observed), (
        f'corrected note 20: standalone {name} propagates the failed build: {observed}'
    )
    assert not any(item.startswith('check:') for item in observed), (
        f'corrected note 20: {name} cannot run a check after its build failed: {observed}'
    )


def assert_sequence(observed, checks=AUTOMATIC_CHECKS):
    assert observed.count('build:app-build') == 1, (
        f'corrected note 20: a full sequence builds the app exactly once: {observed}'
    )
    for name in checks:
        assert observed.count(f'check:{name}') == 1, (
            f'corrected note 20: sequence retains each check once: {name}: {observed}'
        )
        assert observed.index('build:app-build') < observed.index(f'check:{name}'), (
            f'corrected note 20: the shared app build precedes every check: {name}: {observed}'
        )


@pytest.mark.live_examples('The build checks read the shipped registry and catalogue.')
@pytest.mark.parametrize(
    'name', ['app-verify', 'app-gates', 'verify-quick', 'verify-full', 'verify', 'merge-tasks']
)
def test_full_sequence_builds_once_before_checks(tmp_path, name):
    env = sequence_sandbox(tmp_path)
    result = run_task(tmp_path, env, name)
    assert result.returncode == 0, (
        f'corrected note 20: {name} completes its shell sequence: {result.stderr}'
    )
    observed = calls(tmp_path)
    checks = tuple(
        check for check in AUTOMATIC_CHECKS if name != 'app-gates' or check != 'group-app'
    )
    assert_sequence(observed, checks)
    assert not {'check:app-test', 'check:app-ui-test'} & set(observed), (
        ' owner decisions: automatic local sequences execute neither disabled app tier'
    )


def assert_core_choice(job, shard_step):
    core = "needs.changes.outputs.mode != 'fast' || needs.changes.outputs.fast_core == 'true'"
    assert shard_step['env'] == {'CORE': '${{ ' + core + ' }}'}, (
        'The planner hears whether this run has core tests'
    )
    core_steps = [
        step for step in job['steps'] if str(step.get('run', '')).endswith(' core-tests')
    ]
    assert [step['if'] for step in core_steps] == [
        '${{ (' + core + ") && !cancelled() && steps.build.outcome == 'success' }}"
    ], 'The core tests run exactly when the planner hears that they do'


def app_shard_outputs(jobs, job, platform, event, route, full):
    settings = job['env']
    assert settings['APP_PLATFORM'] == platform and settings['SHARD'] == '${{ matrix.shard }}', (
        'Each App shard receives its own platform and matrix row'
    )
    matrix_output = f'shards_{platform.lower()}'
    changes = jobs['changes']
    assert job['strategy']['matrix']['shard'] == (
        '${{ fromJSON(needs.changes.outputs.' + matrix_output + ') }}'
    ) and changes['outputs'][matrix_output] == ('${{ steps.shards.outputs.' + platform + ' }}'), (
        'The App matrix uses the platform shard inventory from the changes job'
    )
    matrix_step = next(step for step in changes['steps'] if step.get('id') == 'shards')
    assert (
        'echo "$platform=$(python3 tools/ci/ci_shard.py matrix "$platform" "$cadence")"'
        in matrix_step['run']
    ), 'The changes job emits a matrix from the committed planner for each platform'
    shard_step = next(step for step in job['steps'] if step.get('id') == 'shard')
    planner_command = (
        'python3 tools/ci/ci_shard.py steps "$APP_PLATFORM" "$SHARD" "$CI_CADENCE" "$CORE" '
        '>> "$GITHUB_OUTPUT"'
    )
    assert shard_step['run'].splitlines() == [
        planner_command,
        'echo "k=${SHARD%%/*}" >> "$GITHUB_OUTPUT"',
    ], 'The shard calls the planner with the workflow platform, row, cadence and core choice'
    assert_core_choice(job, shard_step)
    cadence = expression_value(settings['CI_CADENCE'], event, **route)
    assert cadence == (('platform' if platform == 'macOS' else 'night') if full else 'pr'), (
        'The workflow passes full or fast cadence to the actual shard planner'
    )
    with redirect_stdout(StringIO()) as output:
        assert ci_shard.main(['matrix', platform, cadence]) == 0, (
            'The platform planner publishes its matrix'
        )
    matrix = json.loads(output.getvalue())
    assert matrix and len(matrix) == len(set(matrix)), (
        'The platform planner publishes distinct shard rows'
    )
    linux_night = full and platform == 'Linux'
    assistant_parts = {'assistant_ui': {'1/6'}} if platform == 'Linux' else {}
    if linux_night:
        assert matrix == [f'{part}/110' for part in range(1, 111)], (
            'Linux night has all 108 base parts and two final app hand-backs in order'
        )
        # ADR-0147: nine parts of ordinary cases, four of slow shown fits, five of fit sequences.
        assistant_parts = {
            unit: {f'{part}/110' for part in parts}
            for unit, parts in zip(
                ASSISTANT_PARTS, (range(89, 98), range(98, 102), range(102, 107)), strict=True
            )
        }
    observed_long_nodes = []
    for index, shard in enumerate(matrix):
        with redirect_stdout(StringIO()) as output:
            result = ci_shard.main(['steps', platform, shard, cadence])
        assert result == 0, f'The actual App planner publishes steps for shard {shard}'
        switches = dict(line.split('=', 1) for line in output.getvalue().splitlines())
        # Actions evaluates an undeclared step output as an empty string.
        switches.setdefault('tsan', '')
        assert [unit for unit in ASSISTANT_PARTS if switches[unit] == 'true'] == [
            unit for unit, parts in assistant_parts.items() if shard in parts
        ], f'Each assistant interface group has exactly its planned parts on {platform} {shard}'
        if long_node := switches['long_app_node']:
            assert index >= len(matrix) - 2, 'The long app hand-backs stay in the last parts'
            observed_long_nodes.append(long_node)
            assert switches['app'] == 'true'
            assert switches['app_nightly'] == switches['scan_save'] == 'false'
        yield {f'steps.shard.outputs.{key}': value for key, value in switches.items()}
    groups = json.loads((ROOT / 'tests/test-groups.json').read_text(encoding='utf-8'))['groups']
    expected_long_nodes = groups['app-long']['nodes'] if linux_night else []
    assert observed_long_nodes == expected_long_nodes, (
        'Each long app case runs once, in declaration order, on the full Linux route'
    )


def assistant_steps(steps, event, route, platform, full):
    cadence = ('platform' if platform == 'macOS' else 'night') if full else 'pr'
    checks = {}
    for unit, (name, selection) in ASSISTANT_PARTS.items():
        matches = [step for step in steps if step.get('name') == name]
        assert len(matches) == 1, f'The workflow names exactly one {name} step'
        checks[unit] = matches[0]
        configured = checks[unit]['env']['EDI_ASSISTANT_UI_CASES']
        if unit == 'assistant_ui':
            configured = expression_value(
                configured,
                event,
                **(
                    route
                    | {
                        'bindings': route['bindings']
                        | {
                            'env.APP_PLATFORM': platform,
                            'env.CI_CADENCE': cadence,
                        },
                    }
                ),
            )
        expected = 'all' if unit == 'assistant_ui' and cadence != 'night' else selection
        assert configured == expected, f'{name} runs its assigned interface cases'
    return checks


def assert_app_shard_cadence(jobs, job, platform, event, route, full):
    steps = job['steps']
    checks = {}
    for task in (*CHECKS, 'app-test-scan-save', 'tsan-worker'):
        matches = [step for step in steps if step.get('run', '').endswith(' ' + task)]
        assert len(matches) == 1, f'The desktop test job declares one {task} step'
        checks[task] = matches[0]
    checks['images'] = next(step for step in steps if step.get('name') == APP_IMAGE_UPLOAD_TITLE)
    checks.update(assistant_steps(steps, event, route, platform, full))
    checks['long app'] = next(
        step for step in steps if step.get('name') == 'Long app history case'
    )
    assert (
        checks['long app']['env']['EDI_LONG_APP_NODE']
        == '${{ steps.shard.outputs.long_app_node }}'
    )
    assert '"$EDI_LONG_APP_NODE"' in checks['long app']['run'], (
        'The dedicated workflow step runs the exact node assigned to its part'
    )
    group_env = checks['group-app']['env']
    assert (
        group_env['EDI_APP_TEST_SHARD'] == '${{ matrix.shard }}'
        and group_env['EDI_APP_TEST_PLATFORM'] == '${{ env.APP_PLATFORM }}'
        and '-p tools.ci.app_test_shard' in group_env['PYTEST_ADDOPTS']
    ), 'Every Python App invocation runs its own slice for this platform'
    cohorts = qml_cohorts = scan_save_cohorts = 0
    for switches in app_shard_outputs(jobs, job, platform, event, route, full):
        bindings = {
            **route['bindings'],
            'runner.os': platform,
            'env.APP_PLATFORM': platform,
            'env.CI_CADENCE': ('platform' if platform == 'macOS' else 'night') if full else 'pr',
            **switches,
        }
        long_node = switches['steps.shard.outputs.long_app_node']
        dedicated = bool(long_node) or (
            full
            and platform == 'Linux'
            and any(
                switches[f'steps.shard.outputs.{unit}'] == 'true'
                for unit in (
                    'replay',
                    'replay_lessons',
                    'assistant_load_night',
                    *ASSISTANT_PARTS,
                )
            )
        )
        app_tiers = full and not dedicated
        assert switches['steps.shard.outputs.app_tiers'] == str(app_tiers).lower(), (
            'Ordinary full app parts must run the app tiers, and dedicated parts skip those tiers'
        )
        if dedicated:
            assert switches['steps.shard.outputs.core_shard'] == 'none', (
                'A dedicated nightly unit does not share a part with the core tests'
            )
        native_due = switches['steps.shard.outputs.app_nightly'] == 'true'
        cohorts += native_due
        scan_due = switches['steps.shard.outputs.scan_save'] == 'true'
        scan_save_cohorts += scan_due
        assert not (native_due and scan_due), 'Native scan/save runs apart from the Qt Quick tier'
        qml_shard = switches['steps.shard.outputs.qml'] == 'true'
        qml_cohorts += qml_shard
        expected = {
            'app-lint': full and qml_shard,
            'app-format-check': full and qml_shard,
            'group-app': app_tiers,
            'app-test': app_tiers,
            'app-ui-test': native_due,
            'app-test-scan-save': scan_due,
            'tsan-worker': False,
            'images': native_due,
            'long app': bool(long_node) and full and platform == 'Linux',
            **{
                unit: switches[f'steps.shard.outputs.{unit}'] == 'true' for unit in ASSISTANT_PARTS
            },
        }
        for task, step in checks.items():
            assert (
                active(step, event, outputs=APP_BUILD_OUTCOMES, bindings=bindings)
                is expected[task]
            ), f'{task} follows its own shard, cadence and producer condition'
            assert not active(
                step,
                event,
                outputs=APP_BUILD_OUTCOMES,
                bindings={**bindings, 'runner.os': 'Windows'},
            ), f'{task} stays on its hosted Unix platform'
    assert qml_cohorts == int(platform == 'Linux'), 'Only the Linux planner assigns the QML lint'
    assert scan_save_cohorts == int(full and platform == 'Linux'), (
        'One nightly Linux shard exercises native scan and save'
    )
    assert cohorts == int(full and platform == 'Linux'), (
        'The full Linux route runs the UI image test and stores its images'
    )


@pytest.mark.parametrize(
    ('route_name', 'platform'),
    [
        (route_name, platform)
        for route_name, (*_, full) in CADENCE_ROUTES.items()
        for platform in (('Linux', 'macOS') if full else ('Linux',))
    ],
)
def test_desktop_ci_sequence_builds_once_before_checks(tmp_path, platform, route_name):
    env = sequence_sandbox(tmp_path, copy_fixtures=False)
    jobs = load_workflow(ROOT / '.github/workflows/ci.yml')['jobs']
    producer = f'build-{platform.lower()}'
    producer_steps = jobs[producer]['steps']
    shard = jobs[producer.replace('build-', 'test-')]
    assert producer in shard['needs'], 'App checks wait for the producer on their own platform'
    event, route, full = cadence_route(jobs, route_name)
    if route['bindings']['needs.changes.outputs.mode'] == 'content':
        assert not producer_runs(jobs, producer, event, route), (
            'The release merge pull request leaves the tested candidate artifacts untouched'
        )
        return
    assert producer_runs(jobs, producer, event, route), 'The witnessed producer is selected'
    bindings = {
        **route['bindings'],
        'runner.os': platform,
        'env.APP_PLATFORM': platform,
    }
    outcomes = APP_BUILD_OUTCOMES
    native = next(step for step in producer_steps if step.get('id') == 'build')
    assert 'EDI_NATIVE_ARTIFACT=1 pixi run core-build' in native['run'], (
        'The app build restores native output without recompiling it'
    )
    apphost = next(step for step in producer_steps if step.get('id') == 'apphost')
    lint = next(step for step in producer_steps if step.get('id') == 'app-lint')
    assert (
        producer_steps.index(apphost) < producer_steps.index(native) < producer_steps.index(lint)
    ), 'The app build and native artifact restore both precede the QML lint'
    assert all(
        active(step, event, outputs=outcomes, bindings=bindings)
        for step in (
            native,
            apphost,
            lint,
        )
    ), 'The owed App build and its lint run with their preceding outputs'
    assert active(
        apphost, event, outputs={**outcomes, ('build', 'outcome'): 'failure'}, bindings=bindings
    ), 'The independent app build reports even when the native build fails'
    assert not active(
        apphost, event, outputs={**outcomes, ('inputs', 'run'): 'false'}, bindings=bindings
    ), 'The App producer keeps the changed-input guard'

    assert_app_shard_cadence(jobs, shard, platform, event, route, full)
    fast = expression_value(apphost['env']['FAST'], event, **route)
    assert fast is (not full), 'The App producer takes the cold branch for the selected cadence'
    fast_checks = assert_fast_qml_producer(producer_steps, lint, event, outcomes, bindings, fast)
    assert_cold_desktop_order(tmp_path, env, platform, fast, (apphost, native, lint, *fast_checks))


def assert_fast_qml_producer(producer_steps, lint, event, outcomes, bindings, fast):
    fast_checks = [step for step in producer_steps if 'app-format-check' in step.get('run', '')]
    assert len(fast_checks) == 1, 'The desktop producer has one fast QML format step'
    [fast_check] = fast_checks
    assert producer_steps.index(lint) < producer_steps.index(fast_check), (
        'The fast App verdict follows the producer QML lint'
    )
    assert not fast_check.get('continue-on-error'), 'Fast QML failures fail the producer'
    assert active(fast_check, event, outputs=outcomes, bindings=bindings) is fast, (
        'Only the fast App route runs the producer QML format check'
    )
    assert not active(
        fast_check,
        event,
        outputs=outcomes,
        bindings={**bindings, 'needs.changes.outputs.fast_app': 'false'},
    ), 'Fast format checking follows the selected App area'
    assert not active(
        fast_check,
        event,
        outputs={**outcomes, ('apphost', 'outcome'): 'failure'},
        bindings=bindings,
    ), 'Fast format checking requires a successful App build'
    assert not active(fast_check, event, outputs=outcomes, bindings=bindings, cancelled=True), (
        'A cancelled workflow stops the fast App checks'
    )
    return (fast_check,) if fast else ()


def assert_cold_desktop_order(tmp_path, env, platform, fast, steps):
    env.update(
        APP_PLATFORM=platform,
        FAST=str(fast).lower(),
        REUSED='false',
        GITHUB_WORKSPACE=str(tmp_path),
        GITHUB_ENV=str(tmp_path / 'github-env'),
    )
    (tmp_path / 'bin/cmake').write_text('#!/bin/sh\ntest "$1" = --install\n')
    for step in steps:
        result = subprocess.run(
            [
                environment_bash(),
                '-e',
                '-c',
                step['run'].replace('${{ steps.app-lint.outcome }}', 'success'),
            ],
            cwd=tmp_path,
            env=env,
            capture_output=True,
            text=True,
            timeout=10,
            check=False,
        )
        assert result.returncode == 0, (
            f'The cold producer executes its declared step: {result.stderr}'
        )
    observed = calls(tmp_path)
    assert observed.count('build:core-build') == 1 and observed.index(
        'build:app-build'
    ) < observed.index('build:core-build'), 'The app build runs before the app job restores native'
    assert_sequence(observed, ('app-lint', 'app-format-check') if fast else ('app-lint',))
    result = subprocess.run(
        [environment_bash(), '-e', '-c', steps[0]['run']],
        cwd=tmp_path,
        env={**env, 'REUSED': 'true'},
        capture_output=True,
        text=True,
        timeout=10,
        check=False,
    )
    assert result.returncode == 0 and calls(tmp_path) == observed, (
        'A verified earlier App takes the reuse branch without invoking a second build'
    )
    if fast:
        fast_check = steps[-1]['run']
        for lint_outcome, bad_format in (('failure', 'false'), ('success', 'true')):
            result = subprocess.run(
                [
                    environment_bash(),
                    '-e',
                    '-c',
                    fast_check.replace('${{ steps.app-lint.outcome }}', lint_outcome),
                ],
                cwd=tmp_path,
                env={**env, 'E04_BAD_QML_FORMAT': bad_format},
                capture_output=True,
                text=True,
                timeout=10,
                check=False,
            )
            assert result.returncode == 1, (
                'Either a lint failure or a format difference fails the fast App verdict'
            )


@pytest.mark.parametrize(
    'damage', ['missing-build', 'double-build', 'late-build', 'missing-check']
)
def test_sequence_observer_rejects_wrong_order_or_cardinality(damage):
    observed = ['build:app-build', *(f'check:{name}' for name in CHECKS)]
    assert_sequence(observed)
    if damage == 'missing-build':
        observed.pop(0)
    elif damage == 'double-build':
        observed.insert(1, 'build:app-build')
    elif damage == 'late-build':
        observed.append(observed.pop(0))
    else:
        observed.pop()
    with pytest.raises(AssertionError, match='corrected note 20:'):
        assert_sequence(observed)


@pytest.mark.live_examples('The build checks read the shipped registry and catalogue.')
@pytest.mark.parametrize('qualified', [False, True])
def test_dispatcher_preserves_explicit_and_inherited_build_identity(tmp_path, qualified):
    env = sequence_sandbox(tmp_path)
    dependency = '{ task = "app-build", environment = "app" }' if qualified else '"app-build"'
    # Independent replay of review-7's real-run defect: direct explicit build,
    # then a check with either that same identity or the inherited spelling.
    (tmp_path / 'pixi.toml').write_text(
        '[tasks]\n'
        'app-build = { cmd = ["bash", "tools/ci/app-build.sh"] }\n'
        'app-lint = { cmd = "echo check:app-lint >> $E04_CALLS", '
        f'depends-on = [{dependency}] }}\n'
        'app-verify = { depends-on = [{ task = "app-build", environment = "app" }, '
        '{ task = "app-lint", environment = "app" }] }\n'
    )
    result = run_task(tmp_path, env, 'app-verify')
    assert result.returncode == 0, 'note 20: identity control must execute both dependency edges'
    observed = calls(tmp_path)
    assert observed.count('build:app-build') == (1 if qualified else 2), (
        'note 20: inherited and explicit environment references cannot collapse into one build'
    )
    if qualified:
        assert_sequence(observed, ('app-lint',))
    else:
        with pytest.raises(AssertionError, match='exactly once'):
            assert_sequence(observed, ('app-lint',))


@pytest.mark.live_examples('The build checks read the shipped registry and catalogue.')
@pytest.mark.parametrize('options', [[], ['-e', 'app'], ['--environment', 'app']])
@pytest.mark.parametrize('skip_first', [False, True])
def test_dispatcher_skip_deps_keeps_checker_and_environment(tmp_path, options, skip_first):
    env = sequence_sandbox(tmp_path)
    flags = ['--skip-deps', *options] if skip_first else [*options, '--skip-deps']
    # Include recovery: its dedicated CI invocation skips the initial build,
    # while retaining the recovery command (whose own rebuild is intentional).
    for task in (*CHECKS, 'app-build-recovery'):
        (tmp_path / 'calls').unlink(missing_ok=True)
        (tmp_path / 'pixi.toml').write_text(
            '[tasks]\n'
            'app-build = { cmd = ["bash", "tools/ci/app-build.sh"] }\n'
            f'{task} = {{ cmd = "echo check:{task}:$PIXI_ENVIRONMENT_NAME >> $E04_CALLS", '
            'depends-on = [{ task = "app-build", environment = "app" }] }\n'
        )
        result = subprocess.run(
            [*fixture_program(tmp_path / 'bin/pixi'), 'run', *flags, task],
            cwd=tmp_path,
            env={**env, 'E04_BUILD_RC': '23'},
            capture_output=True,
            text=True,
            timeout=10,
            check=False,
        )
        expected_env = 'app' if options else 'default'
        assert result.returncode == 0 and calls(tmp_path) == [f'check:{task}:{expected_env}'], (
            'note 20: skip-deps omits even a failing dependency but retains the selected checker'
        )


@pytest.mark.live_examples('The build checks read the shipped registry and catalogue.')
def test_sequence_retains_the_source_checker_failure_barrier(tmp_path):
    env = sequence_sandbox(tmp_path)
    result = run_task(tmp_path, {**env, 'BASE_CHECK_RC': '23'}, 'app-lint')
    observed = calls(tmp_path)
    assert result.returncode != 0 and observed == ['build:app-build', 'check:gui-base'], (
        'The real lint sequence must build first, execute the source checker and '
        'refuse Qt lint after that checker fails'
    )


@pytest.mark.parametrize(
    'rows',
    [
        'a 1\nb 2\n',
        '"a b" 1\n\'c d\' 2\n',
        'a 1 # ignored words\nb 2 # ignored words\n',
        'a\\ b 1\nc\\ d 2\n',
    ],
    ids=['plain', 'quoted', 'commented', 'escaped'],
)
def test_loop_row_count_preserves_unquoted_quoted_comment_and_escape_boundaries(rows, tmp_path):
    path = tmp_path / 'input.edi'
    path.write_text('data_input\nloop_\n_sample.id\n_sample.value\n' + rows)
    producer = runpy.run_path(str(ROOT / 'tests/fixtures/e04_t2/generate.py'))
    assert producer['loops'](path) == [
        {'category': 'sample', 'columns': ['id', 'value'], 'rows': 2}
    ], 'Gate 3 loop row counting must preserve quoting, escaped whitespace and comment arity'


@pytest.mark.parametrize('row', ['a', 'a 1 extra'])
def test_loop_row_count_rejects_incomplete_or_extra_columns(row, tmp_path):
    path = tmp_path / 'input.edi'
    path.write_text('data_input\nloop_\n_sample.id\n_sample.value\n' + row + '\n')
    producer = runpy.run_path(str(ROOT / 'tests/fixtures/e04_t2/generate.py'))
    with pytest.raises(ValueError, match='malformed fixture loop'):
        producer['loops'](path)


def test_crysta_compiler_cache_binds_pin_recipe_scope_and_attempt():
    jobs = load_workflow(ROOT / '.github/workflows/crysta.yml')['jobs']
    producer = jobs['python-full-cache']
    steps = producer['steps']
    restore = next(step for step in steps if step.get('id') == 'warm-cache')
    key, prefix = (restore['with'][field] for field in ('key', 'restore-keys'))
    assert restore['with']['path'] == '${{ runner.temp }}/crysta-ccache', (
        'The restored cache uses the runner directory that ccache reads'
    )
    assert re.fullmatch(
        r'ccache2-crysta-python-full-v\d+-ubuntu22-'
        r"\$\{\{ hashFiles\('\.github/workflows/crysta\.yml', 'tools/ci/crysta_tasks\.py'\) \}\}-"
        r'\$\{\{ steps\.ccache\.outputs\.lock \}\}-',
        prefix,
    ), 'A prefix match can cross crysta pins within the same runner, recipe and lock'
    assert key == prefix + '${{ inputs.crysta-sha }}', (
        'An exact cache hit still requires the same crysta pin'
    )
    assert producer['outputs']['artifact'] == '${{ steps.cache-artifact.outputs.name }}', (
        'The cache producer exports its own exact run-local artifact identity'
    )
    names = next(step for step in steps if step.get('id') == 'cache-artifact')
    assert '$CRYSTA_SHA-$GITHUB_RUN_ATTEMPT' in names['run'], (
        'A different pin or attempt cannot reuse a run-local cache name'
    )
    download = next(
        step
        for step in jobs['python-full']['steps']
        if step.get('uses') == 'actions/download-artifact@v4'
    )
    assert download['with'] == {
        'name': '${{ needs.python-full-cache.outputs.artifact }}',
        'path': restore['with']['path'],
    } and not download.get('continue-on-error'), (
        'Shards require the exact cache from their producer in the same run and directory'
    )
    assert_crysta_cache_publication(steps, key, restore['with']['path'])


def assert_crysta_cache_publication(steps, key, path):
    stores = [step for step in steps if step.get('uses') == './.github/actions/store']
    assert len(stores) == 3, (
        'The producer publishes one run-local artifact, one persistent cache, and what the '
        'stopped preparation of a pull request compiled'
    )
    share, save, stopped = stores
    assert all(step['with']['path'] == path for step in stores), (
        'Every destination carries the same compiler objects the shards restore'
    )
    checks = [step['with'].get('ccache') for step in (save, stopped)]
    assert checks[0] and checks[0] == checks[1], (
        'Every saved cache is checked entry by entry before it is stored'
    )
    assert stopped['with']['key'] == key + '-${{ github.run_id }}-${{ github.run_attempt }}', (
        'An incomplete cache has a name of its own, which no exact restore can take'
    )
    assert 'drop-unused' not in stopped['with'], (
        'A stopped preparation cannot know which objects are unused'
    )
    assert share['with']['artifact'] == '${{ steps.cache-artifact.outputs.name }}' and (
        share['with']['if-no-files-found'] == 'error' and not share.get('continue-on-error')
    ), 'Missing compiler objects fail the required same-run handoff'
    assert save['with']['key'] == key, 'Persistent save and exact restore use the same identity'
    prepare = next(step for step in steps if '--dependencies-only' in step.get('run', ''))
    install = next(step for step in steps if 'pixi install ' in step.get('run', ''))
    assert install['env']['CACHE_HIT'] == '${{ steps.warm-cache.outputs.cache-hit }}' and (
        'if [ "$CACHE_HIT" = true ]; then options=(--skip crysta); fi' in install['run']
        and '"${options[@]}"' in install['run']
        and '--frozen' in install['run']
    ), 'An exact cache hit can install just the locked cache tooling'
    for hit, event, ref in itertools.product(
        (False, True), ('workflow_dispatch', 'pull_request'), ('refs/heads/dev', 'refs/heads/main')
    ):
        outputs = {('warm-cache', 'cache-hit'): str(hit).lower()}
        assert active(prepare, event, ref, outputs=outputs) is (not hit), (
            'Only a miss warms the full suite dependency graph'
        )
        assert active(share, event, ref, outputs=outputs), (
            'Every successful preparation publishes a run-local artifact'
        )
        assert active(save, event, ref, outputs=outputs) is (
            not hit and (event == 'pull_request' or ref == 'refs/heads/dev')
        ), 'Only a cache miss on dev, or of a pull request, may save the persistent cache'
        for ended in ('success', 'skipped', 'failure', 'cancelled'):
            assert active(
                stopped,
                event,
                ref,
                outputs=outputs | {('prepare', 'outcome'): ended},
                states={'prepare': ended},
                cancelled=ended == 'cancelled',
            ) is (event == 'pull_request' and ended in {'failure', 'cancelled'}), (
                'Only a pull request keeps what its stopped preparation compiled'
            )
    assert not active(
        save,
        'pull_request',
        'refs/pull/42/merge',
        outputs={('warm-cache', 'cache-hit'): 'false'},
        cancelled=True,
    ), 'A stopped preparation never saves under the name of a complete cache'


def test_fast_app_build_makes_the_assistant_witness_executable(tmp_path):
    workflow = load_workflow(ROOT / '.github/workflows/ci.yml')
    steps = workflow['jobs']['build-linux']['steps']
    build = next(step for step in steps if step.get('id') == 'apphost')
    witness = next(
        step
        for step in steps
        if step.get('name') == 'Check assistant UI witnesses before app artifact transfer'
    )
    pixi = tmp_path / 'pixi'
    pixi.write_text(
        '#!/bin/sh\n'
        'set -eu\n'
        'if [ "$*" = "run -e app app-build" ]; then\n'
        '  printf "%s\\n" "$EDI_APP_TARGETS" > built-targets\n'
        '  mkdir -p build/app/app\n'
        '  for target in $EDI_APP_TARGETS; do\n'
        '    printf \'#!/bin/sh\\ntest "$QT_QPA_PLATFORM" = offscreen\\n\' '
        '      > "build/app/app/$target"\n'
        '    chmod +x "build/app/app/$target"\n'
        '  done\n'
        '  exit 0\n'
        'fi\n'
        'test "$1 $2 $3 $4" = "run -e app --skip-deps"\n'
        'shift 4\n'
        'exec "$@"\n',
        encoding='utf-8',
    )
    pixi.chmod(0o755)
    env = {
        **os.environ,
        'PATH': str(tmp_path) + os.pathsep + os.environ['PATH'],
        'LC_ALL': 'C',
        'FAST': 'true',
        'REUSED': 'false',
    }

    def run(script):
        return subprocess.run(
            [environment_bash(), '-e', '-c', script],
            cwd=tmp_path,
            env=env,
            capture_output=True,
            text=True,
            timeout=5,
            check=False,
        )

    previous = build['run'].replace(' edi_assistant_ui_tests', '', 1)
    assert previous != build['run'], 'The fast target list contains the assistant executable'
    prior = run(previous)
    assert prior.returncode == 0, f'The original fast App build is valid: {prior.stderr}'
    executable = 'build/app/app/edi_assistant_ui_tests'
    assert not (tmp_path / executable).exists(), (
        'The original fast build leaves the assistant witness executable absent'
    )
    missing = run(witness['run'])
    assert missing.returncode != 0 and missing.stderr.rstrip().endswith((
        f'{executable}: No such file or directory',
        f'{executable}: not found',
    )), 'Omitting the assistant target refuses the real witness command for its missing executable'

    built = run(build['run'])
    assert built.returncode == 0, f'The corrected fast build emits its targets: {built.stderr}'
    assert (tmp_path / 'built-targets').read_text(encoding='utf-8').split() == [
        'edi_app',
        'edi_app_tests',
        'edi_assistant_ui_tests',
        'edi_scan_save_tests',
    ], 'The fast App build keeps the host and its test runners and builds the assistant witness'
    checked = run(witness['run'])
    assert checked.returncode == 0, (
        f'The real witness command executes the executable just built: {checked.stderr}'
    )
