# SPDX-License-Identifier: BSD-3-Clause
"""The web app takes the data file names the desktop takes, such as .5K.dat, and no hidden one."""

import json
import re
import subprocess
from pathlib import Path

from tests.fixtures.node_runtime import NODE_SECONDS

ROOT = Path(__file__).resolve().parents[3]
TAKEN = ['scan.dat', '.5K.dat', '.05T_2K.xye', 'a..b', '5.dat']
REFUSED = ['', '.', '..', '.hidden', '..5K.dat', 'a/b.dat', '.5K/b.dat', '/5K.dat']


def run_in_node(program):
    result = subprocess.run(
        ['node', '-e', program], capture_output=True, text=True, timeout=NODE_SECONDS, check=False
    )
    assert result.returncode == 0, 'The function of the web app runs: ' + result.stderr
    return json.loads(result.stdout)


def test_the_data_cache_takes_a_name_with_a_dot_and_a_digit():
    source = (ROOT / 'app/src/web_data_cache.cpp').read_text(encoding='utf-8')
    found = re.findall(r'C\.safeName = (name => .+);\n', source)
    assert len(found) == 1, 'The web app has one rule for the name of a data file'
    names = json.dumps(TAKEN + REFUSED)
    answers = run_in_node(f'console.log(JSON.stringify({names}.map({found[0]})))')
    taken = dict(zip(TAKEN + REFUSED, answers, strict=True))
    assert [name for name in TAKEN if not taken[name]] == [], 'These are names of data files'
    assert [name for name in REFUSED if taken[name]] == [], (
        'A hidden name, an empty one and a path are refused'
    )


def test_a_project_folder_named_with_a_dot_and_a_digit_is_found():
    source = (ROOT / 'app/src/web_storage.cpp').read_text(encoding='utf-8')
    start = source.index('S.projectIn = ')
    body = source[start : source.index('\n    };\n', start) + len('\n    };\n')]
    program = (
        'const S = {error: (...said) => new Error(said.join(" "))};\n' + body + 'const answer = '
        'paths => { try { return S.projectIn("copy", paths); } catch (error) { return null; } };\n'
        'console.log(JSON.stringify(['
        'answer([".5K/project.edi", ".5K/analysis/analysis.edi"]), '
        'answer([".git/config", "cold/project.edi"]), '
        'answer([".trash/project.edi"])]));'
    )
    assert run_in_node(program) == ['.5K', 'cold', None], (
        'A folder such as .5K holds the project, and a hidden folder never does'
    )
