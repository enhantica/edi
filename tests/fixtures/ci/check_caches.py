# SPDX-License-Identifier: BSD-3-Clause
"""Which caches a run may save, and which the next one replaces."""

from pathlib import Path

import pytest

from tests.fixtures.e09_t75_workflow import active, load_workflow
from tools.ci.prune_caches import kind, over_limit, superseded

WORKFLOWS = Path(__file__).resolve().parents[3] / '.github/workflows'
PIN, LOCK, SHA = '9a7dca458405', 'b8e40b128ffc', 'c' * 64
DESKTOP_BUILDS = {
    f'{role}-{platform}'
    for role in ('build', 'native')
    for platform in ('linux', 'macos', 'windows')
}

BROWSER_CACHE_KEYS = {
    '${{ steps.wasm-cache.outputs.objects }}',
    '${{ steps.wasm-cache.outputs.toolchain }}',
}


def entry(number: int, key: str, ref: str = 'refs/heads/dev') -> dict:
    return {'id': number, 'key': key, 'ref': ref, 'created_at': f'2026-12-17T{number:02}:00:00Z'}


@pytest.mark.parametrize(
    ('key', 'expected'),
    [
        (
            f'ccache2-app-Linux-X64-crysta-{PIN}-lock-{LOCK}-dev-50075159515-1',
            'ccache2-app-Linux-X64-crysta-lock-dev',
        ),
        (
            f'ccache2-app-windows-Windows-X64-crysta-{PIN}-lock-{LOCK}-{SHA}-50042950625-2',
            'ccache2-app-windows-Windows-X64-crysta-lock',
        ),
        (
            f'ccache2-wasm-Linux-X64-crysta-{PIN}-lock-{LOCK}-{SHA}-50042950625-1-build-webassembly',
            'ccache2-wasm-Linux-X64-crysta-lock-build-webassembly',
        ),
        (f'crysta-sdk-v5-linux-64-{"a" * 40}-{SHA}', 'crysta-sdk-v5-linux-64'),
        ('test-durations-macOS-50042950625', 'test-durations-macOS'),
    ],
)
def test_kind_names_the_build_and_platform(key, expected):
    assert kind(key) == expected


def test_older_copies_are_pruned_within_each_branch():
    app = f'ccache2-app-Linux-X64-crysta-{PIN}-lock-{LOCK}'
    caches = [
        entry(3, f'{app}-dev-50000000003-1'),
        entry(1, f'{app}-dev-50000000001-1'),
        entry(2, app.replace(PIN, 'd' * 12) + '-dev-50000000002-1'),
        entry(4, f'ccache2-app-macOS-ARM64-crysta-{PIN}-lock-{LOCK}-dev-50000000001-1'),
        entry(5, f'{app}-459/merge-50000000004-1', 'refs/pull/459/merge'),
        entry(6, f'pixi-linux-64-{SHA}', 'refs/heads/main'),
        entry(7, f'{app}-50000000007-1', 'refs/heads/next-one'),
        entry(8, f'{app}-50000000008-1', 'refs/heads/next-two'),
        entry(9, f'{app}-50000000009-1', 'refs/heads/next-one'),
    ]
    assert [cache['id'] for cache in superseded(caches)] == [1, 2, 7], (
        'Only older copies of the same kind on the same eligible branch may be pruned'
    )


def test_cache_budget_keeps_dev_and_drops_the_oldest_next_branch_cache():
    caches = [
        entry(1, 'dev-objects', 'refs/heads/dev') | {'size_in_bytes': 7_000_000_000},
        entry(2, 'older-next-objects', 'refs/heads/next-one') | {'size_in_bytes': 1_000_000_000},
        entry(3, 'newer-next-objects', 'refs/heads/next-two') | {'size_in_bytes': 2_000_000_000},
    ]
    for cache in caches:
        cache['last_accessed_at'] = cache['created_at']
    assert [cache['id'] for cache in over_limit(caches)] == [2], (
        'Cache eviction must keep dev and remove only enough next-branch bytes, oldest first'
    )


def savers() -> list:
    found = []
    for path in sorted(WORKFLOWS.glob('*.yml')):
        for key, job in load_workflow(path)['jobs'].items():
            outputs = {
                (step['id'], 'outcome'): 'success' for step in job.get('steps', ()) if 'id' in step
            } | {
                ('wasm-cache', 'toolchain-hit'): 'false',
                ('warm-cache', 'cache-hit'): 'false',
                ('have', 'sdk'): 'false',
            }
            for step in job.get('steps') or []:
                uses = str(step.get('uses', ''))
                if uses.startswith(('actions/cache/save@', 'actions/cache@')) or (
                    uses == './.github/actions/store' and 'key' in (step.get('with') or {})
                ):
                    cache = step['with']['key']
                    allows_next = (
                        path.name == 'ci.yml'
                        and key in DESKTOP_BUILDS
                        and cache.startswith(('ccache2-app-', 'ccache2-core-'))
                    )
                    browser_save = (
                        path.name == 'ci.yml'
                        and key == 'build-webassembly'
                        and cache in BROWSER_CACHE_KEYS
                    )
                    found.append(
                        pytest.param(
                            step,
                            outputs,
                            allows_next,
                            browser_save,
                            id=f'{path.stem}-{key}-{step.get("name")}',
                        )
                    )
    return found


@pytest.mark.parametrize(('step', 'outputs', 'allows_next', 'browser_save'), savers())
def test_cache_saves_follow_branch_policy(step, outputs, allows_next, browser_save):
    next_ref = 'refs/heads/next-probe'
    next_enabled = allows_next or (
        browser_save and active(step, 'push', ref=next_ref, outputs=outputs)
    )
    for event, ref, expected in (
        ('push', 'refs/heads/dev', True),
        ('workflow_dispatch', 'refs/heads/dev', True),
        ('push', next_ref, next_enabled),
        ('workflow_dispatch', next_ref, next_enabled),
        ('push', 'refs/heads/next-other', next_enabled),
        ('workflow_dispatch', 'refs/heads/next-other', next_enabled),
        ('pull_request', 'refs/pull/42/merge', False),
        ('pull_request', 'refs/heads/dev', False),
        ('pull_request', 'refs/heads/next-probe', False),
        ('push', 'refs/heads/main', False),
        ('workflow_dispatch', 'refs/heads/probe-next-test', False),
        ('workflow_dispatch', 'refs/tags/next-probe', False),
    ):
        assert active(step, event, ref=ref, outputs=outputs) is expected, (
            f'{event} on {ref} must {"save" if expected else "skip"} this cache when ready'
        )
    if allows_next:
        assert '${{ github.ref_name }}' in step['with']['key'], (
            'The desktop compiler cache key must include the branch name'
        )
