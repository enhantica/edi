"""Every Python test file below tests/ is collected by at least one CI job."""

import os
import re
import shlex
import subprocess
import sys
import tempfile
import tomllib
from concurrent.futures import ThreadPoolExecutor
from fnmatch import fnmatch
from functools import cache
from pathlib import Path

import yaml

from tests.fixtures.native_process import environment_bash

ROOT = Path(__file__).resolve().parents[3]
CORE = 'tools/ci/core-tests.sh'
SYSTEM = 'tools/ci/system-tests-part.sh'
# These two build their pytest command as they run, so they are run with a pytest that prints its
# arguments.
RUNS = [
    ([CORE], {'RUNNER_OS': 'Linux'}),
    ([CORE], {'RUNNER_OS': 'Linux', 'EDI_RUN_NIGHTLY_ONLY': 'true'}),
    ([CORE], {'RUNNER_OS': 'Windows'}),
    ([SYSTEM, '1', '1', 'all'], {'EDI_RUN_NIGHTLY_ONLY': 'true'}),
]
SELECTOR = 'tools/ci/selector-tests.sh'


def tracked_files():
    listing = subprocess.run(
        ['git', 'ls-files', 'tests'], cwd=ROOT, capture_output=True, text=True, check=True
    )
    return listing.stdout.splitlines()


def is_test_file(path):
    name = Path(path).name
    if fnmatch(name, 'check_*.py'):  # some are programs, which hold no test function
        return bool(
            re.search(r'^\s*def test_', (ROOT / path).read_text(encoding='utf-8'), re.MULTILINE)
        )
    return fnmatch(name, 'test_*.py') or fnmatch(name, '*_test.py')


def workflow_commands():
    """The commands of every workflow step."""
    texts = []
    for path in sorted((ROOT / '.github/workflows').glob('*.yml')):
        jobs = yaml.safe_load(path.read_text(encoding='utf-8')).get('jobs', {})
        texts += [step.get('run', '') for job in jobs.values() for step in job.get('steps', [])]
    return '\n'.join(texts)


def pixi_tasks():
    manifest = tomllib.loads((ROOT / 'pixi.toml').read_text(encoding='utf-8'))
    tasks = dict(manifest.get('tasks', {}))
    for feature in manifest.get('feature', {}).values():
        tasks |= feature.get('tasks', {})
    return tasks


def task_text(task):
    if isinstance(task, str):
        return task
    command = task.get('cmd', '')
    text = command if isinstance(command, str) else shlex.join(command)
    needs = task.get('depends-on', [])
    names = [need if isinstance(need, str) else need['task'] for need in needs]
    return '\n'.join([text, *(f'pixi run {name}' for name in names)])


def reached_commands(text, tasks):
    """The given commands and those of each pixi task and CI script they start."""
    texts, todo, seen = [], [text], set()
    while todo:
        # A command continued on the next line is one command.
        text = re.sub(r'\\\n\s*', ' ', todo.pop())
        texts.append(text)
        for call in re.findall(r'\bpixi run ([^\n;|&)]*)', text):
            words = iter(call.split())
            for word in words:
                if word in {'-e', '--environment', '--manifest-path'}:
                    next(words, None)
                elif not word.startswith('-'):
                    if word in tasks and word not in seen:
                        seen.add(word)
                        todo.append(task_text(tasks[word]))
                    break
        for script in re.findall(r'\btools/ci/[\w-]+\.sh\b', text):
            if script not in seen and (ROOT / script).is_file():
                seen.add(script)
                todo.append((ROOT / script).read_text(encoding='utf-8'))
    return texts, seen


def selected(arguments, files):
    """The files one pytest command collects."""
    names, wanted, ignored = ['test_*.py', '*_test.py'], [], []
    for word in arguments:
        path = word[word.find('tests/') :].split('::')[0].rstrip('/') if 'tests/' in word else ''
        if word.startswith('--ignore='):
            ignored.append(path)
        elif word.startswith('python_files='):
            names = [word.split('=', 1)[1]]
        elif path and not word.startswith('-'):
            wanted.append(path)

    def holds(paths, file):
        return any(file.startswith(path + '/') for path in paths)

    return {
        file
        for file in files
        if not holds(ignored, file)
        and file not in ignored
        and (
            any(fnmatch(file, path) for path in wanted)
            or (holds(wanted, file) and any(fnmatch(Path(file).name, name) for name in names))
        )
    }


def pytest_commands(text):
    """The arguments of each pytest command written out in a text."""
    for line in text.splitlines():
        for command in re.split(r'&&|\|\||;', line):
            match = re.search(r'\bpytest\s(.*)', command)
            if match and not line.lstrip().startswith('#'):
                yield match[1].replace('"', '').replace("'", '').split()


@cache
def script_arguments():
    """The pytest arguments that the scripts of the two large tiers settle on."""

    def run(numbered):
        number, (command, settings) = numbered
        folder = shims / str(number)
        folder.mkdir()
        shim = folder / 'python'
        shim.write_text(
            f'#!{environment_bash()}\n'
            f'if [ "$1 $2" = "-m pytest" ]; then printf "%s\\n" "$@"; exit 0; fi\n'
            f'exec "{sys.executable}" "$@"\n',
            encoding='utf-8',
        )
        shim.chmod(0o755)
        clean = {key: value for key, value in os.environ.items() if not key.startswith('EDI_')}
        path = f'{folder}{os.pathsep}{os.environ["PATH"]}'
        result = subprocess.run(
            [environment_bash(), *command],
            cwd=ROOT,
            env=clean | {'PATH': path, 'EDI_TEST_LIST': 'listed'} | settings,
            capture_output=True,
            text=True,
            timeout=20,
            check=False,
        )
        assert result.returncode == 0, 'A CI script selects its tests: ' + result.stderr
        return result.stdout.splitlines()

    with tempfile.TemporaryDirectory() as temporary:
        shims = Path(temporary)
        with ThreadPoolExecutor(len(RUNS)) as pool:
            return list(pool.map(run, enumerate(RUNS)))


@cache
def ci_commands():
    texts, reached = reached_commands(workflow_commands(), pixi_tasks())
    return [arguments for text in texts for arguments in pytest_commands(text)], reached


def uncollected(files):
    """The test files no CI job collects."""
    commands, _ = ci_commands()
    selector = subprocess.run(
        [sys.executable, 'tools/ci/selector_files.py'],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=True,
    )
    tests = {file for file in files if is_test_file(file)}
    collected = tests & set(selector.stdout.split())
    for arguments in [*commands, *script_arguments()]:
        collected |= selected(arguments, tests)
    return tests - collected


def test_ci_starts_the_scripts_whose_selection_is_read():
    _, reached = ci_commands()
    assert {CORE, SYSTEM, SELECTOR} <= reached, (
        'The selections read here count only while a workflow starts the scripts that make them'
    )


def test_every_test_file_is_collected_by_a_ci_job():
    missing = sorted(uncollected(tracked_files()))
    assert not missing, (
        f'No CI job collects these {len(missing)} test files. '
        'Put them in a folder that a job runs, or name them in the script that runs them:\n'
        + '\n'.join(missing)
    )


def test_a_new_file_outside_the_collected_folders_is_named():
    kept = {
        'tests/unit/py/test_new.py',
        'tests/system/py/new_test.py',
        'tests/system/app/test_new.py',
    }
    forgotten = {'tests/test_new.py', 'tests/new_folder/test_new.py', 'tests/fixtures/new_test.py'}
    assert uncollected(kept | forgotten) == forgotten, (
        'A file is collected by its folder; one beside the collected folders is reported'
    )
