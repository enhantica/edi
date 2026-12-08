# SPDX-License-Identifier: BSD-3-Clause
"""Use a verified Linux Tests build as the starting point for a focused replay."""

import importlib
import os
import re
import subprocess
import sys
import tarfile
from decimal import Decimal
from pathlib import Path
from types import ModuleType

ROOT = Path.cwd()
BUILD = Path('build/ci')
ARCHIVES = ROOT / 'build/edi-native-artifact'
TEST_BINARIES = {
    'unit': 'build/ci/core/edi_tests',
    'integration': 'build/ci/core/edi_integration_tests',
}
APP_TEST_BINARIES = {
    'app': 'build/app/app/edi_app_tests',
    'assistant': 'build/app/app/edi_assistant_ui_tests',
}
TEST_DATA = {
    '.py',
    '.cif',
    '.mcif',
    '.edi',
    '.json',
    '.toml',
    '.yaml',
    '.yml',
    '.txt',
    '.csv',
    '.tsv',
    '.hkl',
    '.dat',
    '.xye',
    '.xy',
    '.prf',
    '.pcr',
    '.zip',
}


def git(*args: str) -> bytes:
    return subprocess.check_output(['git', *args], timeout=30)


def native() -> bool:
    return os.environ['EDI_REPLAY_NATIVE'] == 'true'


def native_code() -> ModuleType:
    sys.path.insert(0, str(ROOT / 'tools/ci'))
    return importlib.import_module('edi_native')


def paths(raw: bytes) -> list[Path]:
    return [Path(os.fsdecode(path)) for path in raw.split(b'\0') if path]


def age_inputs() -> None:
    # The runner checked these files out after the producer built them. Git writes
    # changed files again when it switches to the requested head. Ninja treats zero as missing.
    for path in paths(git('ls-files', '-z')):
        os.utime(path, times=(1, 1), follow_symlinks=False)


def restore_ninja_times(build: Path, payload: Path, *, root: Path = Path()) -> None:
    """Keep archived output times no newer than Ninja's dependency records."""
    deps = subprocess.check_output(
        ['ninja', '-C', str(root / build), '-t', 'deps'], text=True, timeout=30
    )
    deps_times = dict(
        re.findall(r'^(.+): #deps \d+, deps mtime (\d+) \(\w+\)$', deps, re.MULTILINE)
    )
    with tarfile.open(payload) as archive:
        for member in archive:
            if member.isfile():
                timestamp = Decimal(member.pax_headers.get('mtime', str(member.mtime)))
                ns = int(timestamp * 1_000_000_000)
                path = Path(member.name)
                recorded = deps_times.get(path.relative_to(build).as_posix())
                if recorded is not None:
                    ns = min(ns, int(recorded))
                os.utime(root / path, ns=(ns, ns))


def validate_test_only() -> None:
    base = os.environ['EDI_REPLAY_BASE']
    head = os.environ['EDI_REPLAY_HEAD']
    changed = paths(git('diff', '--name-only', '--no-renames', '-z', base, head))
    if any(
        path.parts[0] != 'tests' or path.suffix not in TEST_DATA or path.name == 'CMakeLists.txt'
        for path in changed
    ):
        raise ValueError(
            'test-only replay requires a dev producer with the same product and C++ tests'
        )


def restore() -> None:
    base = os.environ['EDI_REPLAY_BASE']
    head = os.environ['EDI_REPLAY_HEAD']
    if not native():
        validate_test_only()
    if git('diff', '--name-only', base, head, '--', 'pixi.lock', 'pixi.toml', 'pyproject.toml'):
        raise ValueError('choose a dev producer with the same Pixi environment and SDK pin')

    git('switch', '--detach', base)
    if native():
        age_inputs()
    native_code().restore(ARCHIVES)
    if native():
        restore_ninja_times(BUILD, ARCHIVES / 'edi-native.tar')
        (BUILD / '.edi-native.json').unlink()
    git('switch', '--detach', head)


def doctest_passed(tier: str, case: str) -> bool:
    """Check that the requested filter actually ran one native case."""
    result = subprocess.run(
        [TEST_BINARIES[tier], f'--test-case={case}', '--no-colors=true'],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        check=False,
    )
    print(result.stdout, end='', flush=True)
    matched_one = bool(re.search(r'test cases:\s+1\s*\|', result.stdout))
    if not matched_one:
        print(f'Doctest selector must match exactly one {tier} case')
    return result.returncode == 0 and matched_one


def replay_tests(*, app: bool = False) -> None:
    nodes = os.environ['EDI_REPLAY_NODES'].splitlines()
    pytest_nodes = []
    doctest_nodes = []
    qt_nodes = []
    for node in filter(None, map(str.strip, nodes)):
        if app and node.startswith('qttest:'):
            tier, sep, case = node.removeprefix('qttest:').partition(':')
            if (
                tier not in APP_TEST_BINARIES
                or not sep
                or not re.fullmatch(r'\w+(?::[\w-]+)?', case)
            ):
                raise ValueError('use qttest:app:function or qttest:assistant:function')
            qt_nodes.append((tier, case))
        elif not app and node.startswith('doctest:'):
            tier, sep, case = node.removeprefix('doctest:').partition(':')
            if tier not in TEST_BINARIES or not sep or not case or ',' in case:
                raise ValueError('use doctest:unit:case name or doctest:integration:case name')
            doctest_nodes.append((tier, case))
        elif node.startswith(('tests/', 'lib/')) and '..' not in Path(node.split('::')[0]).parts:
            pytest_nodes.append(node)
        else:
            raise ValueError('pytest nodes must start with tests/ or lib/')
    if not pytest_nodes and not doctest_nodes and not qt_nodes:
        raise ValueError('name at least one test')

    failed = False
    if pytest_nodes:
        pytest = [sys.executable, '-m', 'pytest', '-o', 'addopts=', '-q']
        if os.environ.get('EDI_REPLAY_NO_CONFTEST') == 'true':
            pytest.append('--noconftest')
        failed = subprocess.run([*pytest, '--', *pytest_nodes], check=False).returncode != 0
    for tier, case in doctest_nodes:
        failed |= not doctest_passed(tier, case)
    for tier, case in qt_nodes:
        failed |= subprocess.run([APP_TEST_BINARIES[tier], case], check=False).returncode != 0
    raise SystemExit(int(failed))


if __name__ == '__main__':
    {
        'restore': restore,
        'prove': lambda: native_code().prove(),
        'test': replay_tests,
        'app-test': lambda: replay_tests(app=True),
        'validate-tests': validate_test_only,
    }[sys.argv[1]]()
