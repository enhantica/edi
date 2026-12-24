#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""A CI job runs every Qt Quick test file and every native test program, or a dated list names it.

A Qt Quick file (tst_*.qml) runs when it is in a folder the app tier takes (tools/ci/qt_tier.py,
which passes over the files listed here), in a group of tests/test-groups.json that CI's scripts
name, or when a test or script beside it names it. A native program is an edi_*_tests target of
app/CMakeLists.txt or a CMake project under tests/fixtures; it runs when a workflow reaches its
name through the pixi tasks and scripts it starts, or when a Python test builds the project. A
script that only mentions a task or another script does not start it.

tests/app-tests-without-a-job.toml lists what no job runs yet. Its date is the last day it holds.
The list only gets shorter: a name may leave it, and none may join that the parent commit's list
does not have. In CI the parent is the base branch.

Usage: app_test_programs.py               check the tree
       app_test_programs.py --self-test   plants a file of each kind to be refused
"""

from __future__ import annotations

import datetime
import json
import re
import subprocess
import sys
import tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LIST = 'tests/app-tests-without-a-job.toml'
TIER = 'tests/unit/app/'
# The tier takes these too, but for the files the list holds back.
CASES = ('tests/fixtures/app_cases/', 'tests/fixtures/window_geometry/')
GROUPS = 'tests/test-groups.json'
# It names the programs a build hands on, which says nothing about who runs them.
HANDED_ON = 'tools/ci/app_test_artifact.py'
TARGET = re.compile(r'\bqt_add_executable\((edi_\w+_tests)\b')
# A script behind the program that starts it, in a shell line or in a Python list of arguments.
SCRIPT = re.compile(
    r"""(?:\b(?:bash|sh|python3?|source)|sys\.executable)['"]?,?(?:\s+-\w+)*\s+['"]?"""
    r"""(?:\$\{?\{?[ \w.]+\}?\}?/)*((?:tools|tests)/[\w./-]+\.(?:sh|py))\b"""
)


def commands(entry: object) -> tuple[str, set[str]]:
    """A pixi task's command text, and the tasks it depends on."""
    if not isinstance(entry, dict):
        return ' '.join(entry) if isinstance(entry, list) else str(entry), set()
    command = entry.get('cmd', '')
    text = ' '.join(command) if isinstance(command, list) else command
    needs = entry.get('depends-on', [])
    return text, {need if isinstance(need, str) else need['task'] for need in needs}


def reached(files: dict[str, str]) -> str:
    """The text of the workflows and of every task and script they lead to."""
    pixi = tomllib.loads(files['pixi.toml'])
    tasks = dict(pixi.get('tasks', {}))
    for feature in pixi.get('feature', {}).values():
        tasks |= feature.get('tasks', {})
    waiting = [(name, text) for name, text in files.items() if name.startswith('.github/')]
    seen, found = set(), []
    while waiting:
        origin, text = waiting.pop()
        text = '\n'.join(line for line in text.splitlines() if line.strip()[:1] != '#')
        found.append(text)
        for script in set(SCRIPT.findall(text)) - seen - {HANDED_ON}:
            seen.add(script)
            waiting.append((script, files.get(script, '')))
        # A Python file names tasks in its help and comments; none starts one.
        for line in () if origin.endswith('.py') else text.splitlines():
            if 'pixi run' not in line and 'run ' not in line:
                continue
            for word in set(re.findall(r'[\w-]+', line)) & tasks.keys() - seen:
                seen.add(word)
                command, needs = commands(tasks[word])
                waiting += [(word, command), *((word, f'pixi run {need}') for need in needs)]
    return '\n'.join(found)


def quoted(word: str) -> re.Pattern[str]:
    """The word as a string or a path part of its own."""
    return re.compile(rf"""['"/]{re.escape(word)}['"/]""")


def without_a_job(files: dict[str, str], waiting: set[str]) -> set[str]:
    """The Qt Quick files and native programs that nothing in CI runs."""
    ci = reached(files)
    groups = json.loads(files[GROUPS])['groups']
    grouped = {
        path
        for name, group in groups.items()
        if re.search(rf'\b{re.escape(name)}\b', ci)
        for path in group.get('paths', ())
    }
    users = {
        name: text
        for name, text in files.items()
        if name.startswith('tests/') and name.endswith(('.py', '.mjs', '.txt', '.cmake'))
    }

    def named(path: Path) -> bool:
        """A test names the file and its folder, or drives tst_x beside it as x or test_x.py."""
        folder = path.parent
        alone = sum(folder == Path(name).parent and name.endswith('.qml') for name in files) == 1
        whole = quoted(folder.name)
        short = quoted(path.stem.removeprefix('tst_'))
        return any(
            (path.name in text and (folder.name in text or Path(name).parent == folder))
            or (Path(name).parent == folder and 'tst_' in text and short.search(text))
            or (alone and whole.search(text))
            or name.startswith(f'{folder}/test_{path.stem.removeprefix("tst_")}')
            for name, text in users.items()
        )

    found = set()
    for name in files:
        path = Path(name)
        if name.startswith('tests/') and re.fullmatch(r'tst_\w+\.qml', path.name):
            tier = name.startswith(TIER) or (name.startswith(CASES) and name not in waiting)
            if not (tier or name in grouped or named(path)):
                found.add(name)
        elif name.startswith('tests/fixtures/') and path.name == 'CMakeLists.txt':
            folder = path.parent
            word = quoted(folder.name)
            if folder.as_posix() not in ci and not any(
                word.search(text) and user != name for user, text in users.items()
            ):
                found.add(folder.as_posix())
    programs = set(TARGET.findall(files['app/CMakeLists.txt']))
    return found | {name for name in programs if not re.search(rf'\b{name}\b', ci)}


def listed(text: str) -> tuple[datetime.date, set[str]]:
    """The list's last day and its names, each with a reason."""
    table = tomllib.loads(text)
    names = [name for group in table['waiting'] if group['reason'] for name in group['names']]
    if len(names) != len(set(names)):
        raise ValueError(f'{LIST}: a name stands there twice')
    return table['until'], set(names)


def problems(files: dict[str, str], before: str | None, today: datetime.date) -> list[str]:
    until, waiting = listed(files[LIST])
    missing = without_a_job(files, waiting)
    found = [f'{name}: no CI job runs it' for name in sorted(missing - waiting)]
    wired = sorted(waiting - missing)
    found += [f'{LIST}: {name} has a job or is gone; take it out' for name in wired]
    if before is not None:
        old_until, old = listed(before)
        new = sorted(waiting - old)
        found += [f'{LIST}: {name} is new; the list only gets shorter' for name in new]
        if until > old_until:
            found.append(f'{LIST}: its date moved from {old_until} to {until}')
    if waiting and today > until:
        found.append(f'{LIST}: {len(waiting)} names are left after its last day, {until}')
    return found


def tree() -> dict[str, str]:
    """The files that define a test program or may run one."""
    kinds = ('*.py', '*.sh', '*.mjs', '*.yml', '*.toml', '*.txt', '*.cmake', GROUPS, '*tst_*.qml')
    command = ['git', 'ls-files', '-z', '--', *kinds]
    done = subprocess.run(command, cwd=ROOT, capture_output=True, text=True, check=True)
    names = [name for name in done.stdout.split('\0') if (ROOT / name).is_file()]
    folders = ('.github/', 'tests/', 'tools/')
    return {
        name: (ROOT / name).read_text(encoding='utf-8', errors='replace')
        for name in names
        if name.startswith(folders) or name in {'pixi.toml', 'app/CMakeLists.txt'}
    }


def parent_list() -> str | None:
    """The parent commit's list, or None before the list exists there."""
    done = subprocess.run(
        ['git', 'show', f'HEAD^1:{LIST}'], cwd=ROOT, capture_output=True, text=True, check=False
    )
    return done.stdout if done.returncode == 0 else None


def self_test() -> int:
    today = datetime.date(2027, 1, 1)
    listing = 'until = 2027-01-31\n[[waiting]]\nreason = "later"\nnames = {}\n'
    base = {
        '.github/workflows/ci.yml': 'run: pixi run app-tests\n# pixi run other\n',
        'pixi.toml': '[tasks]\napp-tests = "bash tools/ci/run.sh"\nother = "edi_other_tests"\n',
        'tools/ci/run.sh': 'EDI_APP_GROUP=chosen x\nbuild/edi_run_tests\n',
        'app/CMakeLists.txt': 'qt_add_executable(edi_run_tests a.cpp)\n',
        GROUPS: '{"groups": {"chosen": {"paths": ["tests/fixtures/a/tst_a.qml"]}}}',
        'tests/fixtures/a/tst_a.qml': '',
        'tests/unit/app/tst_b.qml': '',
        LIST: listing.format('[]'),
    }
    held = f'{CASES[0]}tst_d.qml'
    other = 'tests/fixtures/a/tst_c.qml'
    late = {other: '', LIST: listing.format(f'["{other}"]')}
    cases = {
        'nothing planted': ({}, None, ''),
        'a file no group names': ({other: ''}, None, 'tst_c.qml: no CI job'),
        'a program only a local task runs': (
            {'app/CMakeLists.txt': 'qt_add_executable(edi_other_tests a.cpp)\n'},
            None,
            'edi_other_tests: no CI job',
        ),
        'a program behind a task and a script that are only mentioned': (
            {
                'app/CMakeLists.txt': 'qt_add_executable(edi_other_tests a.cpp)\n',
                'tools/ci/run.sh': 'EDI_APP_GROUP=chosen x\npython3 tools/ci/help.py\n',
                'tools/ci/help.py': '"""`pixi run other` calls this, like tools/ci/b.sh."""\n',
                'tools/ci/b.sh': 'pixi run other\n',
            },
            None,
            'edi_other_tests: no CI job',
        ),
        'a project nothing builds': (
            {'tests/fixtures/alone/CMakeLists.txt': ''},
            None,
            'tests/fixtures/alone: no CI job',
        ),
        'a name that has a job': (
            {LIST: listing.format('["edi_run_tests"]')},
            None,
            'edi_run_tests has a job',
        ),
        'a name added to the list': (
            late,
            listing.format('[]'),
            'tst_c.qml is new',
        ),
        'a case the list holds back': (
            {held: '', LIST: listing.format(f'["{held}"]')},
            None,
            '',
        ),
        'a later date': (
            {LIST: listing.format('[]').replace('01-31', '02-28')},
            listing.format('[]'),
            'its date moved',
        ),
    }
    status = 0
    for name, (planted, before, wanted) in cases.items():
        found = problems(base | planted, before, today)
        if (len(found) != 1 or wanted not in found[0]) if wanted else found:
            print(f'app-test-programs self-test: {name}: {found}')
            status = 1
    found = problems(base | late, None, datetime.date(2027, 2, 1))
    if not any('left after' in line for line in found):
        print('app-test-programs self-test: the last day passed unnoticed')
        status = 1
    return status


def main() -> int:
    if sys.argv[1:] == ['--self-test']:
        return self_test()
    files = tree()
    found = problems(files, parent_list(), datetime.datetime.now(datetime.UTC).date())
    if found:
        print('app-test-programs:\n  ' + '\n  '.join(found))
        return 1
    print(f'app-test-programs: {len(listed(files[LIST])[1])} still wait for a job')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
