# SPDX-License-Identifier: BSD-3-Clause
"""The native command line names a bad argument, prints the usage and leaves with code 2."""

import subprocess
from importlib.util import find_spec
from pathlib import Path

import pytest

# The expected texts are pins of the command line's present messages, not values from outside it.


def _native_cli():
    extension = find_spec('edi._edi')
    assert extension is not None and extension.origin is not None
    cli = Path(extension.origin).resolve().parents[2] / 'cli' / 'easydiffraction'
    return cli if cli.is_file() else cli.with_suffix('.exe')


def _run(*arguments):
    return subprocess.run(
        [str(_native_cli()), *arguments],
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
    )


@pytest.mark.parametrize(
    ('arguments', 'message'),
    [
        (['fit'], 'expected a fit or download command'),
        (['fit', 'p', '--threads'], 'missing value for --threads'),
        (['fit', 'p', '--verbosity', 'loud'], 'invalid value for --verbosity'),
        (['fit', 'p', 'q'], 'unexpected argument q'),
        (
            ['fit', 'p', '--dry', '--output', 'o'],
            'give a project and choose either --dry or --output',
        ),
        (['fit', 'p', '--threads', '0'], '--threads requires a positive integer'),
        (['fit', 'p', '--threads=x'], '--threads requires a positive integer'),
    ],
)
def test_native_fit_names_a_bad_argument(arguments, message):
    result = _run(*arguments)
    assert result.returncode == 2
    assert result.stderr.startswith(f'edi: {message}\nUsage: edi fit PROJECT')
    assert not result.stdout


@pytest.mark.parametrize(
    ('arguments', 'first_line'),
    [
        (['bonds'], 'Usage: edi bonds list PROJECT STRUCTURE'),
        (['bonds', 'set', 'p', 's', 'Ni', 'O', '1'], 'Usage: edi bonds list PROJECT STRUCTURE'),
        (
            ['instrument', 'save', 'p'],
            'Usage: edi instrument load PROJECT EXPERIMENT FILE [--bank N]',
        ),
        (['export', 'GSAS-II', 'p'], 'Usage: edi export PROGRAM PROJECT DIRECTORY [--fixed]'),
        (['export-fullprof', 'p'], 'Usage: edi export-fullprof PROJECT DIRECTORY [--fixed]'),
    ],
)
def test_native_subcommand_prints_its_usage_on_a_wrong_count(arguments, first_line):
    result = _run(*arguments)
    assert result.returncode == 2
    assert result.stderr.splitlines()[0] == first_line
    assert not result.stdout


@pytest.mark.parametrize(
    ('command', 'first_line'),
    [
        ('bonds', 'Usage: edi bonds list PROJECT STRUCTURE'),
        ('instrument', 'Usage: edi instrument load PROJECT EXPERIMENT FILE [--bank N]'),
        ('export', 'Usage: edi export PROGRAM PROJECT DIRECTORY [--fixed]'),
        ('export-fullprof', 'Usage: edi export-fullprof PROJECT DIRECTORY [--fixed]'),
    ],
)
def test_native_subcommand_help_goes_to_stdout(command, first_line):
    result = _run(command, '--help')
    assert result.returncode == 0
    assert result.stdout.splitlines()[0] == first_line
