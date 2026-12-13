"""All native hosts cross the same producer, test and artifact-consumer boundaries."""

import copy
import subprocess
import sys
from pathlib import Path

import pytest
import yaml

from tests.fixtures.e09_t75_workflow import CI_ROUTES, active, ci_jobs, ci_route
from tests.integration.py.ci_runner_contract import self_hosted_runners
from tests.integration.py.test_e09_t75_native_workflow import (
    APP_JOBS,
    SDK_JOBS,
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


def boundary(jobs):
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
    assert not any(step.get('uses') == './.github/actions/edi-native' for step in steps), (
        'Core work uses the same-job native build without a download'
    )
    assert any(s.get('uses') == 'ilammy/msvc-dev-cmd@v1' for s in steps), (
        'Windows core uses its own SDK, native shell and completed build.'
    )
    assert any(s.get('run') == 'pixi run core-build' for s in steps), (
        'Windows core uses its own SDK, native shell and completed build.'
    )
    assert all(
        step.get('id') in {'previous-app', 'previous-app-fetch', 'previous-app-verify'}
        or (
            platform != 'win-64'
            and (
                step.get('id') == 'app-lint'
                or step.get('name') == 'Check assistant UI witnesses before app artifact transfer'
            )
        )
        for step in steps
        if step.get('continue-on-error')
    ), 'Native SDK, compilation and artifact qualification remain mandatory'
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
        and s.get('with', {}).get('path') == '~/.cache/edi-ccache'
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
        fast = base == 'dev' or event == 'schedule'
        selected = ci_jobs(raw, event, base)
        expected = {'Linux': PLATFORMS['Linux']} if fast else PLATFORMS
        app_boundary(selected)
        route = ci_route(raw, event, base)
        runners = self_hosted_runners(selected['crysta-sdk'])
        assert {runner[1] for runner in runners} == set(expected), (
            'The SDK producer follows the consumer platform set on each CI route'
        )
        for name in ('crysta-sdk', 'crysta'):
            assert selected[name]['with']['linux-only'] is fast, (
                'Both reusable workflows receive the route scope selected at the caller'
            )
        for sdk in ('osx-arm64', 'win-64'):
            os_key = 'macos' if sdk == 'osx-arm64' else 'windows'
            states = {
                'changes': 'success',
                f'sdk-{os_key}': 'skipped' if fast else 'success',
                f'build-{os_key}': 'skipped' if fast else 'success',
                f'moc-{os_key}': 'skipped' if fast else 'success',
            }
            for key in (f'sdk-{os_key}', f'build-{os_key}', f'test-{os_key}', f'static-{os_key}'):
                assert active(selected[key], event, states=states, **route) is (not fast), (
                    f'{key} remains exclusive to the full platform routes'
                )
    for key in ('sdk-macos', 'sdk-windows'):
        assert not active(
            raw[key],
            'push',
            states={'changes': 'success'},
            **ci_route(raw, 'push', ref='refs/heads/dev'),
        ), 'Dev pushes cannot release macOS or Windows native prerequisites'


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
    key = 'build-windows'
    win = changed[key]
    if damage == 'omitted':
        changed.pop(key)
    elif damage == 'foreign-sdk':
        step = next(s for s in win['steps'] if s.get('uses') == './.github/actions/crysta-sdk')
        step['with']['platform'] = 'linux-64'
    else:
        win['runs-on'] = 'ubuntu-24.04'
    with pytest.raises(AssertionError):
        public_build_boundary(changed, name, 'win-64')
    if damage == 'foreign-sdk':
        changed = copy.deepcopy(data)
        changed[key]['needs'] = ['changes', SDK_JOBS['linux-64'], 'lint']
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
