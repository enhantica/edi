"""All native hosts cross the same producer, test and artifact-consumer boundaries."""

import copy
import subprocess
import sys
from pathlib import Path

import pytest
import yaml

from tests.fixtures.e09_t75_workflow import CI_ROUTES, active, ci_jobs, ci_route, expression_value
from tests.integration.py.test_e09_t75_native_workflow import (
    APP_JOBS,
    SDK_JOB,
    TEST_JOBS,
    public_build_boundary,
    selects_sdk,
)

ROOT = Path(__file__).resolve().parents[3]
PLATFORMS = {
    'Linux': ('ubuntu-24.04', 'linux-64'),
    'macOS': ('macos-15', 'osx-arm64'),
    'Windows': ('windows-2022', 'win-64'),
}


# The build job may go on without the selector's app; the receipt job may not.
LINK = "Link the selector's app"
# Without this host the scan tests build an app of their own in their set-up.
SCAN_LINK = 'Link the scan host for the system jobs'
RECEIPT_JOB = 'selector-receipt-desktop'


def selector_app_is_required(jobs):
    links = [s for s in jobs[APP_JOBS['linux-64']]['steps'] if s.get('name') == LINK]
    assert len(links) == 1, 'The Linux build job links the desktop app of the selector once'
    receipt = jobs[RECEIPT_JOB]
    assert APP_JOBS['linux-64'] in receipt['needs'] and not receipt.get('continue-on-error'), (
        'The receipt job reads the app of the build job and may fail the run'
    )
    checks = [
        step
        for step in receipt['steps']
        if 'gh run download' in step.get('run', '')
        and 'tests.fixtures.thread_selector.link --check' in step['run']
    ]
    assert len(checks) == 1 and not checks[0].get('continue-on-error') and 'if' not in checks[0], (
        'A selector app that was not linked is a failure of the receipt job'
    )


def boundary(jobs):
    selector_app_is_required(jobs)
    for platform, (runner, sdk) in PLATFORMS.items():
        for area in ('native', 'core', 'cli-python'):
            public_build_boundary(jobs, area, sdk)
        job = jobs[APP_JOBS[sdk]]
        assert job['runs-on'] == runner and job['name'] == f'build · {platform}', (
            'Each desktop job binds the prescribed runner and SDK'
        )
        qualification_steps(job, jobs[TEST_JOBS[sdk]], sdk)


def qualification_steps(job, shard, platform):
    assert job['defaults']['run']['shell'] == 'python3 tools/ci/public_log.py {0}', (
        'Windows core uses its own SDK, native shell and completed build.'
    )
    steps = job['steps']
    source = next(
        index
        for index, step in enumerate(steps)
        if step.get('uses') == './.github/actions/crysta-source'
    )
    assert all(
        step.get('shell') == 'bash' if index < source else 'shell' not in step
        for index, step in enumerate(steps)
        if 'run' in step
    ), 'All native hosts use Bash before fetch and the checked Bash wrapper after fetch'
    sdk = [s for s in steps if s.get('uses') == './.github/actions/crysta-sdk']
    assert len(sdk) == 1 and selects_sdk(sdk[0], platform, env=job.get('env', {})), (
        'Each platform selects its own SDK once'
    )
    assert any(step.get('uses') == './.github/actions/edi-native' for step in shard['steps']), (
        'Each test shard restores its platform native artifact'
    )
    assert any(s.get('uses') == 'ilammy/msvc-dev-cmd@v1' for s in steps), (
        'Windows core uses its own SDK, native shell and completed build.'
    )
    assert any('EDI_NATIVE_ARTIFACT=1 pixi run core-build' in s.get('run', '') for s in steps), (
        'Windows core uses its own SDK, native shell and completed build.'
    )
    assert all(
        step.get('name') in {'Print the machine', 'Print the machine after the build'}
        or step.get('id') in {'previous-app', 'previous-app-fetch', 'previous-app-verify', 'tests'}
        or (
            platform != 'win-64'
            and (
                step.get('id') == 'app-lint'
                or step.get('name') == 'Check assistant UI witnesses before app artifact transfer'
            )
        )
        or (
            platform != 'win-64'
            and step.get('name') == LINK
            and "env.APP_PLATFORM == 'Linux'" in step['if']
        )
        or (
            platform != 'win-64'
            and step.get('name') == SCAN_LINK
            and "(env.APP_PLATFORM == 'Linux' || env.APP_PLATFORM == 'macOS')" in step['if']
        )
        for step in steps
        if step.get('continue-on-error')
    ), 'Native SDK, compilation and artifact qualification remain mandatory'
    assert any(step.get('with', {}).get('artifact', '').startswith('tests-') for step in steps), (
        'The platform test inventory must be handed to the report for the same platform'
    )
    assert any(s.get('run') == 'pixi run --skip-deps cpp-test' for s in shard['steps']), (
        'Windows core uses its own SDK, native shell and completed build.'
    )
    assert any(s.get('run') == 'pixi run --skip-deps cli-stream-parity' for s in shard['steps']), (
        'Windows core uses its own SDK, native shell and completed build.'
    )
    saves = [
        s
        for s in steps
        if s.get('uses') == './.github/actions/store'
        and s.get('with', {}).get('path')
        == ('${{ runner.temp }}/edi-ccache' if platform == 'win-64' else '~/.cache/edi-ccache')
        and s.get('with', {}).get('ccache')
    ]
    assert len(saves) == 1 and '!cancelled()' in saves[0]['if'], (
        'Windows core uses its own SDK, native shell and completed build.'
    )
    assert 'success()' not in saves[0]['if'], (
        'Windows core uses its own SDK, native shell and completed build.'
    )


def jobs():
    return ci_jobs(yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'])


def test_all_three_hosts_share_the_native_qualification_path():
    raw = yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs']
    boundary(ci_jobs(raw))
    for event, base in CI_ROUTES:
        selected = ci_jobs(raw, event, base)
        app_boundary(selected)
        route = ci_route(raw, event, base)
        full = event == 'workflow_dispatch'
        content = event == 'pull_request' and base == 'main'
        assert active(selected[SDK_JOB], event, **route) is not content, (
            'Release merge pulls need no SDK archives'
        )
        archives = expression_value(selected[SDK_JOB]['with']['platforms'], event, **route).split()
        if not content:
            expected = (
                {'linux-64', 'osx-arm64', 'win-64', 'wasm32', 'linux-64-tsan'}
                if full
                else {'linux-64'}
            )
            assert set(archives) == expected and len(archives) == len(expected), (
                'The archive handoff requests each platform required on its route once'
            )
        for os_key in ('macos', 'windows'):
            states = {SDK_JOB: 'success', f'build-{os_key}': 'success' if full else 'skipped'}
            for key in (f'build-{os_key}', f'test-{os_key}'):
                assert active(selected[key], event, states=states, **route) is full, (
                    f'{key} remains exclusive to the full platform routes'
                )


def app_boundary(document):
    names = {f'build · {platform}' for platform in PLATFORMS}
    desktop = {
        key: job
        for key, job in document.items()
        if key in APP_JOBS.values() or job.get('name') in names
    }
    assert {job.get('name') for job in desktop.values()} == names, (
        'Desktop jobs declare each platform name before runner allocation'
    )
    assert len(desktop) == len(names), 'Each desktop platform has one named job'
    assert desktop['build-linux']['steps'] == desktop['build-macos']['steps'], (
        'Linux and macOS share the same app build steps'
    )
    for platform, (runner, sdk) in PLATFORMS.items():
        job = desktop[APP_JOBS[sdk]]
        assert job['name'] == f'build · {platform}' and job['runs-on'] == runner, (
            'Each platform job retains its literal platform name and runner'
        )


@pytest.mark.parametrize('name', ['native', 'core', 'cli-python'])
@pytest.mark.parametrize('damage', ['omitted', 'foreign-sdk', 'foreign-runner'])
def test_native_platform_omission_or_sibling_sdk_cannot_pass(name, damage):
    data = jobs()
    app_boundary(data)
    broken = copy.deepcopy(data)
    if damage == 'omitted':
        broken.pop('build-windows')
    elif damage == 'foreign-sdk':
        broken['build-windows']['name'] = 'build · Linux'
    else:
        broken['build-windows']['name'] = '${{ runner.os }}'
    with pytest.raises(AssertionError):
        app_boundary(broken)
    public_build_boundary(data, name, 'win-64')
    changed = copy.deepcopy(data)
    key = 'native-windows'
    win = changed[key]
    if damage == 'omitted':
        changed.pop(key)
    elif damage == 'foreign-sdk':
        win['steps'] = copy.deepcopy(win['steps'])
        step = next(s for s in win['steps'] if s.get('uses') == './.github/actions/crysta-sdk')
        step['with']['platform'] = 'linux-64'
    else:
        win['runs-on'] = 'ubuntu-24.04'
    with pytest.raises(AssertionError):
        public_build_boundary(changed, name, 'win-64')
    if damage == 'foreign-sdk':
        changed = copy.deepcopy(data)
        changed[key]['needs'] = ['changes', 'build-linux', 'lint']
        with pytest.raises(
            AssertionError,
            match='Native jobs require their own producer and declared source and lint checks',
        ):
            public_build_boundary(changed, name, 'win-64')


def test_windows_checkout_uses_the_existing_installer_reserved_path_policy():
    def windows_checkout(steps):
        index, checkout = next(
            (i, step) for i, step in enumerate(steps) if step.get('uses') == 'actions/checkout@v5'
        )
        assert 'if' not in checkout and 'sparse-checkout' not in checkout.get('with', {}), (
            'The native and installer jobs check out the same full tree with Git protections'
        )
        guards = [
            step
            for step in steps[:index]
            if step.get('run', '').strip() == 'git config --global core.longpaths true'
        ]
        assert len(guards) == 1 and guards[0].get('if') == "runner.os == 'Windows'", (
            'The Windows-only long-path setup precedes Git index population'
        )
        assert all('core.protectntfs' not in step.get('run', '').casefold() for step in steps), (
            'The workflow may not disable Windows reserved-name checks'
        )
        return checkout.get('with', {}), guards[0]['run']

    installer = yaml.safe_load((ROOT / '.github/workflows/installers.yml').read_text())['jobs']
    original = windows_checkout(installer['installers']['steps'])
    for name in APP_JOBS.values():
        assert windows_checkout(jobs()[name]['steps']) == original, (
            'The native and installer jobs share checkout settings and protected long paths'
        )
    result = subprocess.run(
        [sys.executable, 'tools/ci/portable_paths.py'],
        cwd=ROOT,
        capture_output=True,
        check=False,
        timeout=5,
    )
    assert result.returncode == 0, 'The real checkout index has no reserved or aliased path'


def sdk_include_boundary(relative, source):
    import re  # noqa: PLC0415 - one mechanical include boundary, no C++ execution

    shared = r'(?m)^\s*#\s*include\s*"windows_sdk.hpp"\s*$'
    for match in re.finditer(
        r'(?m)^\s*#\s*include\s*[<"](windows|winhttp|winsock2)\.h[>"]', source, re.IGNORECASE
    ):
        if relative == 'core/src/windows_sdk.hpp':
            continue
        assert re.search(shared, source[: match.start()]), (
            'Native Windows headers enter through the existing macro-sanitizing wrapper: '
            + relative
        )


def test_all_product_windows_sdk_imports_use_the_existing_sanitized_boundary():
    for folder in ('cli', 'core/src', 'app/src'):
        for path in (ROOT / folder).rglob('*'):
            if path.is_file() and path.suffix in {'.cpp', '.hpp', '.h'}:
                sdk_include_boundary(
                    path.relative_to(ROOT).as_posix(), path.read_text(encoding='utf-8')
                )


@pytest.mark.parametrize(
    'source',
    [
        '#include <windows.h>\n',
        '#include <Windows.h>\n',
        '// #include "windows_sdk.hpp"\n#include <windows.h>\n',
        '#include <winhttp.h>\n',
        '#include <winsock2.h>\n',
        '#include <windows.h>\n#include "windows_sdk.hpp"\n',
    ],
)
def test_unsanitized_windows_sdk_import_cannot_bypass_the_boundary(source):
    sdk_include_boundary('cli/positive.cpp', '#include "windows_sdk.hpp"\n#include <windows.h>\n')
    with pytest.raises(AssertionError, match='existing macro-sanitizing wrapper'):
        sdk_include_boundary('cli/counterfactual.cpp', source)
