# SPDX-License-Identifier: BSD-3-Clause
"""Which caches a run may save, and which the next one replaces."""

import re
from pathlib import Path

import pytest

from tests.fixtures.e09_t75_workflow import active, ci_route, load_workflow
from tools.ci.prune_caches import kind, superseded

WORKFLOWS = Path(__file__).resolve().parents[3] / '.github/workflows'
PIN, LOCK, SHA = '9a7dca458405', 'b8e40b128ffc', 'c' * 64
DEV = "github.event_name != 'pull_request' && github.ref == 'refs/heads/dev'"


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


def test_only_devs_older_copies_go():
    app = f'ccache2-app-Linux-X64-crysta-{PIN}-lock-{LOCK}'
    caches = [
        entry(3, f'{app}-dev-50000000003-1'),
        entry(1, f'{app}-dev-50000000001-1'),
        entry(2, app.replace(PIN, 'd' * 12) + '-dev-50000000002-1'),
        entry(4, f'ccache2-app-macOS-ARM64-crysta-{PIN}-lock-{LOCK}-dev-50000000001-1'),
        entry(5, f'{app}-459/merge-50000000004-1', 'refs/pull/459/merge'),
        entry(6, f'pixi-linux-64-{SHA}', 'refs/heads/main'),
    ]
    assert [cache['id'] for cache in superseded(caches)] == [1, 2]


def savers() -> list:
    found = []
    for path in sorted(WORKFLOWS.glob('*.yml')):
        for key, job in load_workflow(path)['jobs'].items():
            for step in job.get('steps') or []:
                uses = str(step.get('uses', ''))
                if uses.startswith(('actions/cache/save@', 'actions/cache@')) or (
                    uses == './.github/actions/store' and 'key' in (step.get('with') or {})
                ):
                    found.append(pytest.param(step, id=f'{path.stem}-{key}-{step.get("name")}'))
    return found


@pytest.mark.parametrize('step', savers())
def test_only_dev_saves_a_cache(step):
    assert re.sub(r'\s+', ' ', str(step.get('if', ''))).count(DEV) == 1


@pytest.mark.parametrize(
    ('event', 'base', 'ref', 'expected'),
    [
        ('push', '', 'refs/heads/dev', True),
        ('workflow_dispatch', '', 'refs/heads/dev', True),
        ('workflow_dispatch', '', 'refs/heads/a-branch', False),
        ('pull_request', 'dev', None, False),
        ('push', '', 'refs/heads/main', False),
    ],
)
def test_the_linux_build_saves_on_dev_alone(event, base, ref, expected):
    jobs = load_workflow(WORKFLOWS / 'ci.yml')['jobs']
    steps = jobs['build-linux']['steps']
    (save,) = (step for step in steps if step.get('name') == 'Save the compiler cache')
    route = ci_route(jobs, event, base, ref=ref)
    route['bindings'] |= {'steps.ccache.outcome': 'success', 'steps.build.outcome': 'success'}
    assert active(save, event, **route) is expected
