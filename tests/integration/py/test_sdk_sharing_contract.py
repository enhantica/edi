"""Local producer sequencing and immutable run transport, independent of remote builds."""

from __future__ import annotations

import copy
import json
import re
from pathlib import Path

import pytest
import yaml

from tests.fixtures.e09_t75_workflow import (
    download_attempts,
)

ROOT = Path(__file__).resolve().parents[3]
ARCHIVES = '.github/workflows/crysta-archives.yml'


def document(path):
    return yaml.safe_load((ROOT / path).read_text())


def current_run_download(action):
    steps = action['runs']['steps']
    downloads = download_attempts(steps)
    selected = downloads[0]['with']
    assert all(step['with'] == selected for step in downloads), (
        'Each retry downloads the same SDK artifact'
    )
    wait = steps[0]
    platform = '${{ inputs.platform }}'
    assert (
        wait.get('env', {}).get('GH_TOKEN') == '${{ github.token }}'
        and f'crysta_sdk_wait.py "{selected["name"]}" "{platform}"' in wait.get('run', '')
        and wait.get('if') == "inputs.already-ready != 'true'"
        and action['inputs']['already-ready']['default'] == 'false'
        and not wait.get('continue-on-error')
    ), 'SDK downloads wait for the same run and platform unless readiness was already proved'
    assert not any('cache' in step.get('uses', '') for step in steps), (
        'A consumer uses its producer artifact rather than cache availability'
    )
    assert selected.get('name') == 'edi-crysta-sdk-${{ inputs.platform }}', (
        'Consumers select the exact platform SDK artifact'
    )
    assert selected.get('path') == 'crysta-sdk-archives', (
        'Consumers download SDK archives into their declared directory'
    )
    assert selected.get('run-id') in {None, '${{ github.run_id }}'}, (
        'Ordinary consumers cannot take an SDK from a foreign run'
    )
    assert selected.get('repository') in {None, '${{ github.repository }}'}, (
        'Ordinary consumers use artifacts from the current repository'
    )
    assert not selected.get('pattern') and not selected.get('merge-multiple'), (
        'Exact SDK downloads cannot merge wildcard artifact selections'
    )
    assert any(
        'CRYSTA_SDK_ARCHIVES=$GITHUB_WORKSPACE/crysta-sdk-archives' in step.get('run', '')
        and not step.get('if')
        and not step.get('continue-on-error')
        for step in steps[steps.index(downloads[-1]) + 1 :]
    ), 'The actual reader receives the downloaded archive directory'


def test_sdk_producer_serializes_platform_pin_and_recipe_without_cancelling_waiters():
    workflow = document(ARCHIVES)
    resolve = workflow['jobs']['resolve']
    assert not workflow.get('concurrency') and not resolve.get('concurrency'), (
        'Independent edi runs consuming the same pin cannot cancel each other'
    )
    step = next(s for s in resolve['steps'] if 'crysta_archives.py take' in s.get('run', ''))
    assert step['env']['SHA'] == '${{ inputs.crysta-sha }}' and (
        step['env']['PLATFORMS'] == '${{ inputs.platforms }}'
    ), 'The archive reader uses the requested pin and platform selection'


def test_sdk_cold_and_warm_producers_publish_required_artifacts_only_after_success():
    steps = document(ARCHIVES)['jobs']['resolve']['steps']
    take = next(step for step in steps if 'crysta_archives.py take' in step.get('run', ''))
    assert not take.get('if') and not take.get('continue-on-error'), (
        'Every attempt runs the public verification before handing on the SDK'
    )
    uploads = [
        step for step in steps if step.get('uses', '').startswith('actions/upload-artifact@')
    ]
    assert uploads and all(steps.index(take) < steps.index(upload) for upload in uploads), (
        'No consumer artifact is available before verification'
    )


@pytest.mark.parametrize(
    'platform', ['linux-64', 'osx-arm64', 'win-64', 'wasm32', 'linux-64-tsan']
)
def test_sdk_producer_rejects_missing_empty_changed_and_misdirected_outputs(platform):
    steps = document(ARCHIVES)['jobs']['resolve']['steps']
    (upload,) = (
        step for step in steps if step.get('with', {}).get('name') == f'edi-crysta-sdk-{platform}'
    )
    assert upload['with']['path'] == f'archives/{platform}' and (
        upload['with']['if-no-files-found'] == 'error' and not upload.get('continue-on-error')
    ), 'The handoff refuses absent files and names the checked platform directory'


def test_sdk_recipe_invalidates_every_local_producer_build_input():
    job = document(ARCHIVES)['jobs']['resolve']
    reader = next(
        step for step in job['steps'] if 'crysta_archives.py take' in step.get('run', '')
    )
    assert '--sha "$SHA"' in reader['run'] and '--archives archives' in reader['run'], (
        'The consumer accepts the qualified release for its pin without a local recipe override'
    )


def test_sdk_consumers_bind_same_run_artifacts_and_refuse_foreign_transport():
    for filename, routes in (
        ('installers.yml', {'installers': {'pin', 'preview-version', 'crysta-sdk'}}),
        ('pages.yml', {'docs': {'pin', 'crysta-sdk'}, 'wasm': {'pin', 'crysta-sdk'}}),
        ('coverage.yml', {'coverage': {'pin', 'crysta-sdk'}}),
    ):
        jobs = document('.github/workflows/' + filename)['jobs']
        assert jobs['crysta-sdk']['uses'] == './.github/workflows/crysta-archives.yml', (
            'Each SDK-dependent workflow starts the same qualified build'
        )
        for name, needs in routes.items():
            assert set(jobs[name]['needs']) == needs, (
                'Each SDK consumer waits for its own workflow SDK call before allocation'
            )
    action = document('.github/actions/crysta-sdk/action.yml')
    current_run_download(action)
    for mutation in ('run-id', 'repository', 'name', 'cache', 'optional', 'always-retry'):
        changed = copy.deepcopy(action)
        download = download_attempts(changed['runs']['steps'])[-1]
        if mutation == 'cache':
            download['uses'] = 'actions/cache/restore@v4'
        elif mutation == 'optional':
            download['continue-on-error'] = True
        elif mutation == 'always-retry':
            download.pop('if')
        else:
            download['with'][mutation] = 'foreign'
        with pytest.raises(AssertionError):
            current_run_download(changed)


def test_release_sdk_download_uses_the_exact_qualified_installer_run():
    steps = document('.github/workflows/release-publish.yml')['jobs']['publish']['steps']
    promotion = next(step for step in steps if 'tools/release/promote.py' in step.get('run', ''))
    download = next(
        step
        for step in steps
        if step.get('uses') == 'actions/download-artifact@v4'
        and step.get('with', {}).get('pattern') == '*crysta-sdk-[low]*'
    )
    assert steps.index(promotion) < steps.index(download), (
        'Installer promotion is validated before downloading qualified SDK artifacts'
    )
    assert promotion['env']['INSTALLER_RUN'] == '${{ inputs.installer_run }}', (
        'Promotion validation receives the explicitly selected installer run'
    )
    assert download['with']['run-id'] == '${{ inputs.installer_run }}', (
        'Release SDK downloads use the explicitly qualified installer run'
    )
    assert download['with']['github-token'] == '${{ github.token }}', (
        'Qualified artifact downloads authenticate with the current repository token'
    )
    assert download['with']['merge-multiple'] is True, (
        'Release downloads merge the qualified platform archives into one directory'
    )
    assert download['with']['path'] == 'crysta-sdk-archives', (
        'Release SDK archives arrive in the declared consumer directory'
    )
    assert not any('cache' in step.get('uses', '') for step in steps), (
        'Publication must not substitute an opportunistic cache for qualified run artifacts'
    )


def test_native_sdk_matrix_and_windows_compiler_match_the_declared_platform_contract():
    job = document(ARCHIVES)['jobs']['resolve']
    assert job['runs-on'] == 'ubuntu-24.04' and not job.get('strategy'), (
        'Windows and macOS SDKs need no compiler or matrix in edi archive acquisition'
    )
    uploads = {
        step['with']['name']
        for step in job['steps']
        if step.get('uses', '').startswith('actions/upload-artifact@')
    }
    expected = {'edi-crysta-sdk-' + p for p in ('linux-64', 'osx-arm64', 'win-64')}
    assert expected <= uploads, 'All native installer hosts have a published archive handoff'


def test_minimal_producer_checkout_does_not_remove_engine_qualification_inputs():
    steps = document(ARCHIVES)['jobs']['resolve']['steps']
    checkout = next(step for step in steps if step.get('uses', '').startswith('actions/checkout@'))
    includes = set(checkout['with']['sparse-checkout'].splitlines())
    assert includes == {'.github', 'tools/ci'}, (
        'The sparse resolver has the archive reader and record verifier without a source checkout'
    )


def test_compiler_cache_precedes_install_and_is_keyed_by_actual_engine_lock():
    job = document(ARCHIVES)['jobs']['resolve']
    assert not any('actions/cache' in step.get('uses', '') for step in job['steps']), (
        'The consumer uses the qualified archive bytes independently of build cache state'
    )


def test_future_sdk_publication_retains_all_promoted_platform_artifacts():
    publisher = document('.github/workflows/release-publish.yml')['jobs']['publish']['steps']
    copy = next(
        step['run']
        for step in publisher
        if 'publication/assets' in step.get('run', '') and 'crysta-sdk-' in step['run']
    )
    assert 'win-64' in copy and 'linux-64' in copy and 'osx-arm64' in copy, (
        'Future publication carries all qualified platform SDKs from the promoted run'
    )


def test_compiler_cache_preserves_absolute_fixture_paths_and_rejects_unsafe_rewrites():
    workflow = document(ARCHIVES)
    assert 'CCACHE_BASEDIR' not in json.dumps(workflow), (
        'The archive consumer never rewrites the producer build paths'
    )


def test_windows_checkout_enables_long_paths_with_ntfs_protection():
    workflow = document('.github/workflows/installers.yml')
    steps = workflow['jobs']['installers']['steps']
    guard = next(
        step for step in steps if 'git config --global core.longpaths true' in step.get('run', '')
    )
    checkout = next(step for step in steps if step.get('uses', '').startswith('actions/checkout@'))
    assert (
        steps.index(guard) < steps.index(checkout) and guard['if'] == "runner.os == 'Windows'"
    ), 'The remaining Windows installer checkout enables long paths before materializing files'
    assert not any('core.protectNTFS false' in step.get('run', '') for step in steps), (
        'The installer checkout retains the default NTFS protection'
    )


def test_actual_sparse_checkout_omits_portable_fixture_and_keeps_producer_inputs():
    steps = document(ARCHIVES)['jobs']['resolve']['steps']
    checkout = next(step for step in steps if step.get('uses', '').startswith('actions/checkout@'))
    included = tuple(Path(part) for part in checkout['with']['sparse-checkout'].splitlines())
    for name in ('crysta_archives.py', 'crysta_sdk_record.py', 'crysta_sdk.py'):
        path = Path('tools/ci') / name
        assert (ROOT / path).is_file() and any(path.is_relative_to(dir) for dir in included), (
            f'Sparse checkout must contain {path}, which the release reader needs'
        )
    assert not any(Path('tests/fixtures').is_relative_to(dir) for dir in included), (
        'A release reader checkout need not copy the portable fixture archive'
    )


def test_compiler_objects_cross_lock_fallback_never_escapes_platform_or_qualified_archive():
    selected = current_run_download(document('.github/actions/crysta-sdk/action.yml'))
    assert selected is None, 'The same-run archive transport passes its identity checks'


def no_ambiguous_windows_platform_environment(node):
    if isinstance(node, dict):
        environment = node.get('env', {})
        if isinstance(environment, dict):
            assert not any(str(name).casefold() == 'platform' for name in environment), (
                'SDK identities must use task-specific names instead of MSVC Platform aliases'
            )
        script = node.get('run', '')
        assert not isinstance(script, str) or not re.search(
            r'\$(?:platform\b|\{platform(?:[}:]))', script, re.IGNORECASE
        ), 'Windows workflow shell cannot read a case-ambiguous inherited Platform identity'
        for value in node.values():
            no_ambiguous_windows_platform_environment(value)
    elif isinstance(node, list):
        for value in node:
            no_ambiguous_windows_platform_environment(value)


@pytest.mark.parametrize(
    'workflow', ['.github/workflows/ci.yml', '.github/workflows/installers.yml']
)
def test_windows_sdk_workflows_refuse_case_ambiguous_platform_environment_routes(workflow):
    source = document(workflow)

    def check(doc):
        windows_routes = {
            name: job
            for name, job in doc['jobs'].items()
            if not str(job.get('runs-on', '')).startswith(('ubuntu-', 'macos-'))
        }
        no_ambiguous_windows_platform_environment({**doc, 'jobs': windows_routes})

    check(source)
    for spelling in ('PLATFORM', 'Platform', 'platform'):
        for scope in ('workflow', 'job', 'step'):
            changed = copy.deepcopy(source)
            job = next(
                job
                for job in changed['jobs'].values()
                if job.get('steps')
                and not str(job.get('runs-on', '')).startswith(('ubuntu-', 'macos-'))
            )
            target = changed if scope == 'workflow' else job if scope == 'job' else job['steps'][0]
            target.setdefault('env', {})[spelling] = '${{ matrix.platform }}'
            with pytest.raises(AssertionError, match='task-specific'):
                check(changed)
        changed = copy.deepcopy(source)
        windows = next(
            job
            for job in changed['jobs'].values()
            if job.get('steps')
            and not str(job.get('runs-on', '')).startswith(('ubuntu-', 'macos-'))
        )
        windows['steps'][0]['run'] = 'printf "%s" "$' + spelling + '"'
        with pytest.raises(AssertionError, match='case-ambiguous'):
            check(changed)


def test_runtime_audit_fetches_the_immutable_source_history_its_collection_reads():
    workflow = document('.github/workflows/ci.yml')
    audit = workflow['jobs']['audit']
    assert any('per-pr-audit' in step.get('run', '') for step in audit['steps']), (
        'Runtime audit fetches the immutable source history its collection reads.'
    )
    checkouts = [step for step in audit['steps'] if step.get('uses') == 'actions/checkout@v5']
    assert len(checkouts) == 1 and checkouts[0].get('with', {}).get('fetch-depth') == 0, (
        'Runtime audit fetches the immutable source history its collection reads.'
    )
