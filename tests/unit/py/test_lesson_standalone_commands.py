# SPDX-License-Identifier: BSD-3-Clause
"""The Command line pages offer `edi ...` exactly where the standalone program has the command."""

import re
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(ROOT / 'website'), str(ROOT / 'tools/docs')]
import render_lessons  # noqa: E402 - website is put on the path above

NO = 'The standalone executable has no equivalent for '


def standalone_tab(*block: str) -> str:
    """What the page shows under "Standalone executable" for one block of a lesson."""
    out: list[str] = []
    render_lessons._flush(out, list(block), '')
    page = '\n'.join(out)
    return page.split('=== "Standalone executable"')[1].split('=== "Python package"')[0]


# The commands `edi --help` of the released program 26.20 lists, and `export`, added after it.
@pytest.mark.parametrize(
    'arguments',
    [
        'fit lbco',
        'list-data --kind project',
        'download-data pd-neut-cwl_lbco_simulation -d downloads',
        'list-tutorials',
        'download-tutorial 1 --py',
        'download-all-tutorials -d tutorials',
        'instrument save ceo2 standard lemans.irf',
        'bonds list lbco lbco',
        'export GSAS-II lbco lbco-gsas-ii --fixed',
        '--help',
    ],
)
def test_a_command_of_the_standalone_program_is_shown(arguments: str) -> None:
    tab = standalone_tab(f'python -m edi {arguments}')
    assert f'    edi {arguments}\n' in tab, 'the page shows the standalone form of the command'
    assert NO not in tab, 'the page does not deny a command the program has'


@pytest.mark.parametrize(
    ('block', 'missing'),
    [
        (['python -m edi report lbco'], '`report`'),
        (['python -m edi download-data 1', 'python -m edi calc lbco'], '`calc`'),
        (['python -m edi magnetic peaks cosio'], '`magnetic`'),
        (['python -m edi fit lbco --report machine --stream'], '`fit --stream`'),
        (['python -m edi export lbco -o lbco.h5'], '`export --output`'),
        (['python -m edi export lbco \\', '  --output lbco.zip'], '`export --output`'),
        (['python -m edi download-data 1', "python - <<'PY'", 'import edi', 'PY'], '`import edi`'),
    ],
)
def test_what_only_the_python_package_has_is_named(block: list[str], missing: str) -> None:
    assert f'{NO}{missing}. Use the Python package.' in standalone_tab(*block), (
        'the page names what the standalone program cannot do'
    )


def test_the_standalone_tab_does_not_ask_for_python() -> None:
    tab = standalone_tab(
        '# Run the commands in bash, in a new empty folder, with the python that has edi '
        'installed (lesson 1.1).',
        'python -m edi download-data 1',
    )
    assert '# Run the commands in bash, in a new empty folder.\n' in tab, (
        'the standalone program needs no Python, so its tab asks for none'
    )


def test_every_command_the_program_answers_to_is_known() -> None:
    main = (ROOT / 'cli/main.cpp').read_text(encoding='utf-8')
    downloads = (ROOT / 'cli/downloads.cpp').read_text(encoding='utf-8')
    answered = set(re.findall(r'argv\[1\]\) [!=]= "([a-z][a-z-]*)"', main))
    table = re.search(r'kCommands\[\] = \{(.*?)\}', downloads, re.DOTALL)
    answered |= set(re.findall(r'"([a-z-]+)"', table[1]))
    assert {'fit', 'export', 'bonds', 'instrument', 'download-data'} <= answered, (
        'the commands are found in the sources of the program'
    )
    for command in sorted(answered):
        assert NO not in standalone_tab(f'python -m edi {command} x'), (
            'every command the program answers to is offered'
        )


def test_the_written_pages_deny_no_command_the_program_has() -> None:
    denied = {
        (page.name, name)
        for page in (ROOT / 'website/surfaces/docs/cli').glob('*.md')
        for name in re.findall(
            r'The standalone executable has no `([^`]+)`', page.read_text(encoding='utf-8')
        )
    }
    assert ('reports.md', 'report') in denied, 'the pages still say what the program lacks'
    wrong = {
        (page, name)
        for page, name in denied
        if NO not in standalone_tab(f'python -m edi {name} x')
    }
    assert not wrong, 'a written page denies no command the program has'
