"""Acceptance gates for the monorepo scaffold contracts."""

from __future__ import annotations

import json
import re
import subprocess
import sys
import tomllib
from pathlib import Path

import pytest
import yaml

from tests.fixtures.e09_t75_workflow import CI_ROUTES, active, ci_jobs, ci_route, load_workflow
from tests.integration.py.ci_runner_contract import self_hosted_runners

ROOT = Path(__file__).resolve().parents[3]


def run(
    *args: str, cwd: Path = ROOT, env: dict[str, str] | None = None
) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        args,
        cwd=cwd,
        env=env,
        check=False,
        text=True,
        capture_output=True,
    )


def assert_ok(result: subprocess.CompletedProcess[str]) -> None:
    assert result.returncode == 0, result.stdout + result.stderr


def test_surface_tree_matches_adr_0002() -> None:
    expected = {'core', 'lib', 'app', 'cli', 'docs', 'tests'}
    missing = sorted(name for name in expected if not (ROOT / name).is_dir())
    assert not missing, f'missing ADR-0002 surfaces: {missing}'
    assert not (ROOT / 'shared').exists(), (
        'ADR-0002 keeps the session layer in app and retires the empty shared surface'
    )
    assert (ROOT / 'tests/hidden-surface.txt').is_file()
    assert any(path.is_file() for path in (ROOT / 'tests/unit').rglob('*'))
    assert not list((ROOT / 'tests').rglob('*_hidden.py'))
    assert (ROOT / 'tests/fixtures').is_dir()


def test_checkout_imports_edi_without_path_injection() -> None:
    result = run(sys.executable, '-c', 'import edi')
    assert_ok(result)


@pytest.mark.parametrize('surface', ['core', 'lib'])
def test_core_and_lib_are_qt_free(surface: str) -> None:
    forbidden = re.compile(r'PySide|\bimport\s+Qt\b|#\s*include\s*[<\"]Qt')
    offenders = [
        str(path.relative_to(ROOT))
        for path in (ROOT / surface).rglob('*')
        if path.is_file() and forbidden.search(path.read_text(errors='ignore'))
    ]
    assert not offenders, f'Qt leaked into {surface}: {offenders}'


def test_verify_requires_core_build() -> None:
    config = tomllib.loads((ROOT / 'pixi.toml').read_text())
    # : `verify` IS the merge-time full chain (`verify-full`); no wall-clock wrapper.
    assert config['tasks']['verify']['depends-on'] == ['verify-full'], (
        'the canonical verification task must delegate to the full entry point'
    )
    dependencies = config['tasks']['verify-full']['depends-on']
    assert 'core-build' in dependencies, (
        'the full verification chain must build the core before running gates'
    )


@pytest.mark.live_examples('The search for QML files covers the whole app folder.')
def test_app_is_one_option_gated_cpp_qml_host() -> None:
    root_cmake = (ROOT / 'CMakeLists.txt').read_text()
    app_cmake = (ROOT / 'app/CMakeLists.txt').read_text()
    assert re.search(
        r'option\s*\(\s*EDI_BUILD_APP\s+[^)]*\bOFF\b',
        root_cmake,
        re.IGNORECASE | re.DOTALL,
    )
    assert re.search(r'if\s*\(\s*EDI_BUILD_APP\s*\)', root_cmake, re.IGNORECASE)
    assert root_cmake.count('add_subdirectory(app)') == 1
    assert len(re.findall(r'\bqt_add_qml_module\s*\(', app_cmake)) == 1

    qml_files = list((ROOT / 'app').rglob('*.qml'))
    assert qml_files, 'the app host must declare one QML source tree'
    # Separately built benchmark resources are tooling; product QML keeps one root.
    benchmarks = {
        'ChartBench.qml': ('edi_app_chart_bench', 'chart_bench.cpp'),
        'ScanBench.qml': ('edi_app_scan_bench', 'scan_bench.cpp'),
        'PlotBench.qml': ('edi_app_plot_bench', 'plot_bench.cpp'),
    }
    tooling = {ROOT / 'app/tools' / name for name in benchmarks}
    assert all(path.is_relative_to(ROOT / 'app/qml') or path in tooling for path in qml_files), (
        'ADR-0002/0015: product QML stays in app/qml; only explicitly named benchmarks are tooling'
    )
    for name, (target, source) in benchmarks.items():
        assert (ROOT / 'app/tools' / name).is_file() and re.search(
            rf'qt_add_resources\s*\(\s*{target}\b[^)]*\bFILES\s+tools/{re.escape(name)}\b',
            app_cmake,
            re.DOTALL,
        ), 'Every named benchmark QML is an explicit resource of its separate executable: ' + name
        assert re.search(
            rf'qt_add_executable\s*\(\s*{target}\s+tools/{re.escape(source)}\s*\)', app_cmake
        ), 'Each tooling QML resource has its own declared benchmark host: ' + name

    forbidden = re.compile(r'PySide|pyside', re.IGNORECASE)
    offenders = [
        str(path.relative_to(ROOT))
        for path in (ROOT / 'app').rglob('*')
        if path.is_file() and forbidden.search(path.read_text(errors='ignore'))
    ]
    assert not offenders, f'PySide app path found: {offenders}'


def test_product_checkout_has_no_embedded_process_plane() -> None:
    tracked = set(run('git', 'ls-files').stdout.splitlines())
    forbidden_prefixes = (
        '.claude/',
        '.codex/',
        '.agents/',
        'tools/agent-os/',
        'knowledge/roadmap/',
        'knowledge/issues/',
        'knowledge/milestones/',
        'knowledge/process/',
        'knowledge/reviews-internal/',
        'knowledge/reviews-external/',
        'knowledge/_repo/',
    )
    forbidden_files = {
        'AGENTS.md',
        'CLAUDE.md',
        'TURN.md',
        'COORDINATION.md',
        'CHECKLIST.md',
        '.copier-answers.agent-os.yml',
        'tools/checks/roadmap-consistency.py',
        'knowledge/book/adrs/0004-shared-agent-os-and-sync.md',
    }
    offenders = sorted(
        path for path in tracked if path in forbidden_files or path.startswith(forbidden_prefixes)
    )
    assert not offenders, f'process-plane paths remain in product checkout: {offenders}'


def test_ci_routes_surfaces_and_uses_strict_self_hosted_jobs() -> None:
    workflow = (ROOT / '.github/workflows/ci.yml').read_text()

    def job_body(name: str) -> str:
        match = re.search(
            rf'^  {re.escape(name)}:\n(?P<body>.*?)(?=^  \S|\Z)',
            workflow,
            re.MULTILINE | re.DOTALL,
        )
        assert match, f'missing CI job: {name}'
        return match.group('body')

    def condition_outputs(name: str) -> set[str]:
        condition = re.search(r'^\s*if:\s*(.+)$', job_body(name), re.MULTILINE)
        assert condition, f'missing condition for CI job: {name}'
        return set(re.findall(r'needs\.changes\.outputs\.(\w+)', condition.group(1)))

    jobs = ci_jobs(yaml.safe_load(workflow)['jobs'])
    assert jobs, 'E01: CI has concrete jobs whose runners can be checked'
    runners = [runner for job in jobs.values() for runner in self_hosted_runners(job)]
    from tests.integration.py.test_e09_t75_native_workflow import (  # noqa: PLC0415 - defer cross-module test wiring
        public_build_boundary,
        public_profile,
    )

    public = public_profile(jobs)
    family = 'github-hosted' if public else 'self-hosted'
    assert [family, 'Linux', 'X64'] in runners, 'E01: Linux runner remains scheduled'
    assert [family, 'macOS', 'ARM64'] in runners, 'E01: macOS runner remains scheduled'

    # Before: path-filtered core/lib/cli jobs. After  I1: all required jobs
    # execute; only the non-gate app recovery remains change-scoped.
    filters = workflow.split('filters: |', 1)[1].split('\n\n', 1)[0]
    assert "app_build: ['tools/ci/app-build.sh']" in filters, (
        'E01/ only the app recovery exercise retains its script filter'
    )
    for name in ('native', 'core', 'app', 'audit', 'notebooks', 'docs', 'cli-python'):
        if public:
            public_build_boundary(jobs, name)
        else:
            for event in ('push', 'pull_request', 'workflow_dispatch'):
                assert active(jobs[name], event), (
                    f'required {name} runs on every changed surface in full CI'
                )
                assert active(jobs[name], event, core_only=True) == (name in {'native', 'core'}), (
                    f'only explicit core-only repair skips downstream {name}'
                )
    if public:
        assert_docs_collection_uses_the_candidate_checkout(jobs['docs'])
    native = 'build-linux' if public else 'native'
    assert 'pixi run core-build' in job_body(native), (
        'E01/ the native jobs produce the core once per platform'
    )
    if not public:
        assert 'native' in jobs['core']['needs'], (
            'E01/ private core consumes the native producer rather than rebuilding'
        )
    assert 'pixi run crysta-pin-check' not in workflow, (
        'E01/ the retired source-pin policing remains absent'
    )
    core = 'test-linux' if public else 'core'
    assert 'pixi run crysta-consumer' in job_body(core), (
        'E01/ the installed crysta consumer proof remains required'
    )

    browser_build = 'build-webassembly' if 'build-webassembly' in jobs else 'app-wasm'
    assert all(
        active(
            jobs[browser_build],
            event,
            states={'changes': 'success', 'core': 'success'},
            **ci_route(jobs, event, base),
        )
        == (not public or event == 'workflow_dispatch')
        for event, base in CI_ROUTES
    ), 'WebAssembly runs on full events and stays outside ordinary PRs'
    if public:
        assert not active(
            jobs[browser_build],
            'push',
            wasm_build=True,
            states={'changes': 'success'},
            **ci_route(jobs, 'push', ref='refs/heads/dev'),
        ), 'Changed browser inputs leave dev pushes on the fast Linux route'

    assert 'wasm-build' in job_body(browser_build) and 'wasm-check' in job_body(
        'test-webassembly' if browser_build == 'build-webassembly' else browser_build
    ), 'the WebAssembly workflow builds and checks the real site'
    assert 'agent-os-drift' not in workflow
    assert 'tools/agent-os/' not in json.dumps(jobs), (
        'E01/ executable passenger jobs must not run re\x6cay-owned machinery'
    )
    assert 'roadmap-consistency.py' not in workflow


def assert_docs_collection_uses_the_candidate_checkout(job):
    steps = job['steps']
    checkouts = [step for step in steps if step.get('uses', '').startswith('actions/checkout@')]
    assert len(checkouts) == 1, 'Docs prepares notebook inputs after one checkout of this run'
    checkout = checkouts[0]
    assert not {'ref', 'repository', 'path'} & checkout.get('with', {}).keys(), (
        'Docs checks out the candidate repository and ref into the job workspace'
    )
    collection = next(step for step in steps if step.get('id') == 'notebook-collection')
    site = next(step for step in steps if step.get('id') == 'site')
    upload = next(
        step
        for step in steps
        if step.get('with', {}).get('artifact') == 'docs-site-${{ github.run_attempt }}'
    )
    assert steps.index(collection) < steps.index(site) < steps.index(upload), (
        'Docs builds and publishes the site after preparing the candidate collection'
    )
    for outcome in ('success', 'failure', 'skipped'):
        assert active(upload, 'workflow_dispatch', outputs={('site', 'outcome'): outcome}) is (
            outcome == 'success'
        ), 'System parts receive the site only when its build succeeds'
    assert steps.index(checkout) < steps.index(collection), (
        'The candidate workspace exists before its collection is populated'
    )
    assert 'working-directory' not in collection and 'working-directory' not in job.get(
        'defaults', {}
    ).get('run', {}), 'The collection builder uses the candidate workspace'


def test_crysta_python_preparation_and_shards_build_the_edi_pin() -> None:
    workflows = ROOT / '.github/workflows'
    assert 'crysta' not in load_workflow(workflows / 'ci.yml')['jobs'], (
        'Edi test runs do not run the Crysta suite'
    )
    caller = load_workflow(workflows / 'crysta-pin.yml')['jobs']['crysta']
    assert caller['uses'] == './.github/workflows/crysta.yml' and caller['with']['crysta-sha'] == (
        '${{ needs.pin.outputs.sha }}'
    ), 'The pin workflow delegates Crysta tests at the exact resolved pin'
    jobs = load_workflow(workflows / 'crysta.yml')['jobs']
    for name in ('python-full-cache', 'python-full'):
        assert name in jobs, f'{name} is declared in the edi reusable Crysta workflow'
        job = jobs[name]
        assert job['environment'] == 'crysta-source' and job['runs-on'] == 'ubuntu-22.04', (
            f'{name} uses the reviewed credential boundary and the same Linux toolchain'
        )
        assert job['env']['CRYSTA_SHA'] == '${{ inputs.crysta-sha }}', (
            f'{name} records the exact Crysta commit'
        )
        assert job['env']['SKBUILD_CMAKE_DEFINE'] == 'CRYSTA_REQUIRE_SIMD=ON', (
            f'{name} compiles with the same SIMD requirement'
        )
        sources = [
            step for step in job['steps'] if step.get('uses') == './.github/actions/crysta-source'
        ]
        assert (
            len(sources) == 1
            and sources[0]['with']['sha'] == '${{ inputs.crysta-sha }}'
            and not sources[0].get('continue-on-error')
        ), f'{name} fetches exactly one required source at the attested Crysta commit'
        assert 'tools/agent-os/' not in json.dumps(job), (
            f'{name} keeps the Crysta build in the product workflow'
        )
