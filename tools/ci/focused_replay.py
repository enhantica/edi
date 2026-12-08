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


def restore_ninja_times() -> None:
    # Keep outputs no newer than the dependency records in the verified dev build.
    deps = subprocess.check_output(
        ['ninja', '-C', str(BUILD), '-t', 'deps'], text=True, timeout=30
    )
    deps_times = dict(
        re.findall(r'^(.+): #deps \d+, deps mtime (\d+) \(\w+\)$', deps, re.MULTILINE)
    )
    with tarfile.open(ARCHIVES / 'edi-native.tar') as archive:
        for member in archive:
            if member.isfile():
                timestamp = Decimal(member.pax_headers.get('mtime', str(member.mtime)))
                ns = int(timestamp * 1_000_000_000)
                path = Path(member.name)
                recorded = deps_times.get(path.relative_to(BUILD).as_posix())
                if recorded is not None:
                    ns = min(ns, int(recorded))
                os.utime(path, ns=(ns, ns))


def restore() -> None:
    base = os.environ['EDI_REPLAY_BASE']
    head = os.environ['EDI_REPLAY_HEAD']
    changed = paths(git('diff', '--name-only', '--no-renames', '-z', base, head))
    if not native() and any(
        path.parts[0] != 'tests' or path.suffix not in TEST_DATA or path.name == 'CMakeLists.txt'
        for path in changed
    ):
        raise ValueError(
            'test-only replay requires a dev producer with the same product and C++ tests'
        )
    if git('diff', '--name-only', base, head, '--', 'pixi.lock', 'pixi.toml', 'pyproject.toml'):
        raise ValueError('choose a dev producer with the same Pixi environment and SDK pin')

    git('switch', '--detach', base)
    if native():
        age_inputs()
    native_code().restore(ARCHIVES)
    if native():
        restore_ninja_times()
        (BUILD / '.edi-native.json').unlink()
    git('switch', '--detach', head)


def replay_tests() -> None:
    nodes = os.environ['EDI_REPLAY_NODES'].splitlines()
    pytest_nodes = []
    doctest_nodes = []
    for node in filter(None, map(str.strip, nodes)):
        if node.startswith('doctest:'):
            tier, sep, case = node.removeprefix('doctest:').partition(':')
            if tier not in TEST_BINARIES or not sep or not case or ',' in case:
                raise ValueError('use doctest:unit:case name or doctest:integration:case name')
            doctest_nodes.append((tier, case))
        elif node.startswith(('tests/', 'lib/')) and '..' not in Path(node.split('::')[0]).parts:
            pytest_nodes.append(node)
        else:
            raise ValueError('pytest nodes must start with tests/ or lib/')
    if not pytest_nodes and not doctest_nodes:
        raise ValueError('name at least one test')

    failed = False
    if pytest_nodes:
        pytest = [sys.executable, '-m', 'pytest', '-o', 'addopts=', '-q']
        if os.environ.get('EDI_REPLAY_NO_CONFTEST') == 'true':
            pytest.append('--noconftest')
        failed = subprocess.run([*pytest, '--', *pytest_nodes], check=False).returncode != 0
    for tier, case in doctest_nodes:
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
        failed |= result.returncode != 0 or not matched_one
    raise SystemExit(int(failed))


if __name__ == '__main__':
    {'restore': restore, 'prove': lambda: native_code().prove(), 'test': replay_tests}[
        sys.argv[1]
    ]()
