# SPDX-License-Identifier: BSD-3-Clause
"""Which caches a run may save, and which the next one replaces."""

import functools
import importlib
import json
import os
import shutil
import subprocess
import time
from pathlib import Path

import pytest

from tests.fixtures.e09_t75_workflow import active, load_workflow
from tools.ci import prune_caches
from tools.ci.prune_caches import closed, kind, over_limit, superseded

WORKFLOWS = Path(__file__).resolve().parents[3] / '.github/workflows'
PIN, LOCK, SHA = '9a7dca458405', 'b8e40b128ffc', 'c' * 64
DESKTOP_BUILDS = {
    f'{role}-{platform}'
    for role in ('build', 'native')
    for platform in ('linux', 'macos', 'windows')
}

# The steps that save on a pull request too, by name.
SDK, PREPARED = 'Save the SDK compiler cache', 'Save the exact prepared cache for later runs'
STOPPED = 'Save what a stopped preparation compiled'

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
        entry(10, f'{app}-50000000010-1', 'refs/heads/test-one'),
        entry(11, f'{app}-50000000011-1', 'refs/heads/test-one'),
    ]
    assert [cache['id'] for cache in superseded(caches)] == [1, 2, 7, 10], (
        'Only older copies of the same kind on the same branch may be pruned'
    )


def test_caches_no_run_can_read_again_are_pruned():
    refs = [
        'refs/heads/dev',
        'refs/heads/main',
        'refs/heads/next-one',
        'refs/heads/deleted',
        'refs/pull/7/merge',
        'refs/pull/77/merge',
        'refs/tags/v1',
    ]
    caches = [entry(number, 'objects', ref) for number, ref in enumerate(refs)]
    # dev and main stay even when GitHub's list of branches lacks them.
    assert [cache['ref'] for cache in closed(caches, {'refs/heads/next-one'}, {7})] == [
        'refs/heads/deleted',
        'refs/pull/77/merge',
    ]


def test_two_environments_of_main_both_stay():
    environments = [entry(n, f'pixi-linux-64-{n}{SHA[1:]}', 'refs/heads/main') for n in (1, 2)]
    assert superseded(environments) == []


def test_a_pull_request_removes_only_its_own_older_copies(monkeypatch):
    sdk, own, other = 'ccache3-crysta-sdk-linux-64', 'refs/pull/7/merge', 'refs/pull/77/merge'
    caches = [
        entry(1, f'{sdk}-{LOCK}-{"a" * 40}-50000000001-1', own),
        entry(2, f'{sdk}-{LOCK}-{"b" * 40}-50000000002-1', own),
        entry(3, f'ccache2-crysta-python-full-v3-ubuntu22-{SHA}-{LOCK}-{"a" * 40}', own),
        entry(4, f'{sdk}-{LOCK}-{"a" * 40}-50000000001-1', other),
        entry(5, f'{sdk}-{LOCK}-{"b" * 40}-50000000002-1', other),
        entry(6, f'{sdk}-{LOCK}-{"a" * 40}-50000000001-1'),
        entry(7, f'{sdk}-{LOCK}-{"b" * 40}-50000000002-1'),
    ]
    listed = '\n'.join(json.dumps(cache | {'size_in_bytes': 10**10}) for cache in caches)
    deleted = []

    def gh(*args):
        if 'DELETE' in args:
            deleted.append(int(args[-1].rpartition('/')[2]))
        return listed

    monkeypatch.setattr(prune_caches, 'gh', gh)
    monkeypatch.setattr('sys.argv', ['prune_caches.py', '--repo', 'o/r', '--ref', own])
    prune_caches.main()
    assert deleted == [1]


@pytest.mark.parametrize(
    ('workflow', 'name'),
    [('crysta-sdk.yml', SDK), ('crysta.yml', PREPARED), ('crysta.yml', STOPPED)],
)
def test_a_cache_that_cannot_be_saved_fails_no_pull_request(workflow, name):
    """Every test waits for these builds, and the next push only takes longer without it."""
    jobs = load_workflow(WORKFLOWS / workflow)['jobs'].values()
    (step,) = [s for job in jobs for s in job.get('steps', []) if s.get('name') == name]
    assert step.get('continue-on-error') == "${{ github.event_name == 'pull_request' }}"


def test_every_run_that_saves_on_a_pull_request_ends_by_pruning_its_own_ref():
    """The writers' run removes what they replaced, also when a newer push stopped it."""
    jobs = load_workflow(WORKFLOWS / 'crysta-pin.yml')['jobs']
    (job,) = [job for job in jobs.values() if 'prune_caches.py' in str(job.get('steps'))]
    (step,) = [step for step in job['steps'] if 'prune_caches.py' in step.get('run', '')]
    assert '--ref "$GITHUB_REF"' in step['run']
    assert {'crysta-sdk', 'crysta'} <= set(job['needs'])
    assert job['permissions']['actions'] == 'write'
    assert job['continue-on-error'] is True
    condition = job['if']
    assert 'always()' in condition
    assert "github.event_name == 'pull_request'" in condition


def test_a_hit_keeps_a_compiler_cache_entry_and_an_unused_one_goes(tmp_path, monkeypatch):
    ccache, compiler = shutil.which('ccache'), shutil.which('c++') or shutil.which('g++')
    if not ccache or not compiler:
        pytest.skip('needs ccache and a C++ compiler')
    monkeypatch.setenv('CCACHE_DIR', str(tmp_path / 'cache'))
    monkeypatch.syspath_prepend(WORKFLOWS.parents[1] / 'tools/ci')
    entries = importlib.import_module('ccache_entries')

    def build(name: str) -> None:
        source = tmp_path / f'{name}.cpp'
        source.write_text(f'int {name}() {{ return 1; }}\n')
        made = tmp_path / f'{name}.o'
        subprocess.run([ccache, compiler, '-c', source, '-o', made], check=True)

    def hits(name: str) -> bool:
        subprocess.run([ccache, '--zero-stats'], check=True, capture_output=True)
        build(name)
        stats = subprocess.run([ccache, '--print-stats'], check=True, capture_output=True)
        return b'cache_miss\t0' in stats.stdout

    build('used')
    build('unused')
    day_ago = time.time() - 86400
    for path in (tmp_path / 'cache').rglob('*'):
        os.utime(path, (day_ago, day_ago))
    started = tmp_path / 'event.json'
    started.touch()
    os.utime(started, (time.time() - 60, time.time() - 60))
    build('used')
    build('fresh')
    assert entries.results(tmp_path / 'cache') == 3, 'one for each source, no manifest'
    entries.drop_unused(tmp_path / 'cache', started)
    assert entries.results(tmp_path / 'cache') == 2
    assert [hits(name) for name in ('used', 'fresh', 'unused')] == [True, True, False]


def test_unused_results_are_counted_from_a_file_no_later_step_writes():
    """The runner writes its event file again before every step, so each result looked unused."""
    steps = load_workflow(WORKFLOWS.parent / 'actions/store/action.yml')['runs']['steps']
    check = next(step for step in steps if step.get('id') == 'entries')
    assert '--used-since "${CRYSTA_SOURCE_MARK_LIST:?' in check['run']
    assert 'event' not in check['run'] + str(check['env'])
    (save,) = [step for step in steps if step.get('uses', '').startswith('actions/cache/save@')]
    assert "steps.entries.outputs.save != 'false'" in save['if']


@pytest.mark.parametrize(('used', 'saved'), [(0, False), (3, False), (4, True), (40, True)])
def test_a_cache_that_lost_nearly_all_its_results_is_named_and_not_saved(
    used, saved, tmp_path, monkeypatch, capsys
):
    monkeypatch.syspath_prepend(WORKFLOWS.parents[1] / 'tools/ci')
    entries = importlib.import_module('ccache_entries')
    cache, started, output = tmp_path / 'cache', tmp_path / 'started', tmp_path / 'output'
    for number in range(40):
        path = cache / '0' / f'{number:x}'[-1] / f'{number:030}R'
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b'\xcc\xac\x01\x00')
        path.with_name(f'{number:030}M').write_bytes(b'\xcc\xac\x01\x01')
    started.touch()

    def drop(root: Path, _since: Path) -> None:
        for path in sorted(root.rglob('*R'))[used:]:
            path.unlink()

    class Source:
        blobs = frozenset()

    monkeypatch.setattr(entries, 'drop_unused', drop)
    monkeypatch.setattr(entries, 'safe', lambda _entry, _source: True)
    monkeypatch.setattr(entries.source_lists, 'Source', Source)
    monkeypatch.setenv('GITHUB_OUTPUT', str(output))
    monkeypatch.setattr('sys.argv', ['ccache_entries', str(cache), '--used-since', str(started)])
    assert entries.main() == 0
    said = capsys.readouterr().out
    assert (f'NOT SAVED: {used} of 40 compiler results are left' in said) is not saved
    assert (output.read_text() if output.exists() else '') == ('' if saved else 'save=false\n')


@pytest.mark.parametrize('mark', ['', 'missing'])
def test_a_missing_time_mark_refuses_and_drops_nothing(mark, tmp_path, monkeypatch, capsys):
    monkeypatch.syspath_prepend(WORKFLOWS.parents[1] / 'tools/ci')
    entries = importlib.import_module('ccache_entries')
    monkeypatch.setattr(entries, 'drop_unused', lambda *_: pytest.fail('the cache was changed'))
    monkeypatch.setattr('sys.argv', ['ccache_entries', str(tmp_path), '--used-since', mark])
    assert entries.main() == 1
    assert f'REFUSED: {Path(mark)} cannot be read' in capsys.readouterr().err


def test_the_store_step_names_an_unset_time_mark():
    steps = load_workflow(WORKFLOWS.parent / 'actions/store/action.yml')['runs']['steps']
    check = next(step for step in steps if step.get('id') == 'entries')
    script = check['run'].replace('${{ inputs.ccache }}', 'echo')
    given = {'PATH': os.environ['PATH'], 'SCRIPT': 's', 'DIRECTORY': 'd', 'DROP': '1'}
    run = functools.partial(subprocess.run, ['bash', '-c', script], capture_output=True, text=True)
    refused = run(env=given, check=False)
    assert refused.returncode
    assert 'CRYSTA_SOURCE_MARK_LIST' in refused.stderr
    named = run(env=given | {'CRYSTA_SOURCE_MARK_LIST': 'marks'}, check=True)
    assert named.stdout == 's d --used-since marks\n'
    assert run(env=given | {'DROP': ''}, check=True).stdout == 's d\n'


def test_a_pull_request_keeps_the_two_crysta_caches_its_next_push_reads():
    for name, workflow, job in (
        (SDK, 'crysta-sdk.yml', 'build'),
        (PREPARED, 'crysta.yml', 'python-full-cache'),
        (STOPPED, 'crysta.yml', 'python-full-cache'),
    ):
        steps = load_workflow(WORKFLOWS / workflow)['jobs'][job]['steps']
        step = next(step for step in steps if step.get('name') == name)
        restored = next(s for s in steps if s.get('uses', '').startswith('actions/cache/restore'))
        reads = [restored['with']['key'], *restored['with']['restore-keys'].split()]
        assert any(step['with']['key'].startswith(key) for key in reads), f'{name}: never read'


def test_a_stopped_preparation_is_never_taken_for_a_complete_one():
    steps = load_workflow(WORKFLOWS / 'crysta.yml')['jobs']['python-full-cache']['steps']
    part = next(s for s in steps if s.get('name') == STOPPED)
    restored = next(s for s in steps if s.get('id') == 'warm-cache')
    assert part['with']['key'].startswith(restored['with']['key'] + '-')
    assert 'drop-unused' not in part['with']


def test_a_pull_request_saves_no_other_platforms_sdk_and_no_finished_preparation_twice():
    sdk, _, stopped = (
        next(step for step, *_ in (case.values for case in savers()) if step.get('name') == name)
        for name in (SDK, PREPARED, STOPPED)
    )
    done = {
        ('compiler-inputs', 'outcome'): 'success',
        ('compiler-cache', 'outcome'): 'success',
        ('have', 'sdk'): 'false',
        ('prepare', 'outcome'): 'success',
    }
    for platform in ('osx-arm64', 'win-64'):
        given = {'outputs': done, 'bindings': {'matrix.platform': platform}}
        assert not active(sdk, 'pull_request', **given)
        assert active(sdk, 'push', ref='refs/heads/dev', **given)
    assert not active(stopped, 'pull_request', outputs=done)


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
                    # main reads no dev cache, so the release's web build keeps its own.
                    on_main = path.name == 'pages.yml' and cache == (
                        '${{ steps.wasm-cache.outputs.objects }}'
                    )
                    found.append(
                        pytest.param(
                            step,
                            outputs,
                            allows_next,
                            browser_save,
                            on_main,
                            id=f'{path.stem}-{key}-{step.get("name")}',
                        )
                    )
    return found


@pytest.mark.parametrize(('step', 'outputs', 'allows_next', 'browser_save', 'on_main'), savers())
def test_cache_saves_follow_branch_policy(step, outputs, allows_next, browser_save, on_main):
    name = step.get('name')
    pulls, on_dev = name in {SDK, PREPARED, STOPPED}, name != STOPPED
    if name == STOPPED:
        outputs = {**outputs, ('prepare', 'outcome'): 'cancelled'}
    given = {'bindings': {'matrix.platform': 'linux-64'}} if name == SDK else {}
    next_ref = 'refs/heads/next-probe'
    next_enabled = allows_next or (
        browser_save and active(step, 'push', ref=next_ref, outputs=outputs, **given)
    )
    for event, ref, expected in (
        ('push', 'refs/heads/dev', on_dev),
        ('workflow_dispatch', 'refs/heads/dev', on_dev),
        ('push', next_ref, next_enabled),
        ('workflow_dispatch', next_ref, next_enabled),
        ('push', 'refs/heads/next-other', next_enabled),
        ('workflow_dispatch', 'refs/heads/next-other', next_enabled),
        ('pull_request', 'refs/pull/42/merge', pulls),
        ('pull_request', 'refs/heads/dev', pulls),
        ('pull_request', 'refs/heads/next-probe', pulls),
        ('push', 'refs/heads/main', on_main),
        ('workflow_dispatch', 'refs/heads/main', on_main),
        ('workflow_dispatch', 'refs/heads/probe-next-test', False),
        ('workflow_dispatch', 'refs/tags/next-probe', False),
    ):
        assert active(step, event, ref=ref, outputs=outputs, **given) is expected, (
            f'{event} on {ref} must {"save" if expected else "skip"} this cache when ready'
        )
    if allows_next:
        assert '${{ github.ref_name }}' in step['with']['key'], (
            'The desktop compiler cache key must include the branch name'
        )
