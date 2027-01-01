# SPDX-License-Identifier: BSD-3-Clause
"""Opening a project names each item edi does not read, with its file and line (ADR-0137)."""

import re
import shutil

import edi
import pytest

from tools.testing.project_fixtures import fixture_project

PROJECT = fixture_project('pd-neut-cwl_lbco-hrpt')
ANALYSIS = 'analysis/analysis.edi'
EXPERIMENT = 'experiments/hrpt.edi'
STRUCTURE = 'structures/lbco.edi'


@pytest.fixture
def project(tmp_path):
    folder = tmp_path / 'project'
    shutil.copytree(PROJECT, folder)
    return folder


def _said(folder, capfd):
    """Each file that opening names, with what it says of its unread items."""
    capfd.readouterr()
    edi.Project.load(folder)
    said = {}
    for line in capfd.readouterr().err.splitlines():
        found = re.fullmatch(r'Warning: (.+) holds (.+), which a save does not keep', line)
        if found:
            said[found[1]] = found[2]
    return said


def _add(folder, file, lines):
    """Writes `lines` near the top of the file, and gives the first one's line number."""
    path = folder / file
    text = path.read_text().splitlines()
    at = next(index for index, line in enumerate(text) if line.startswith(('data_', '_edi.'))) + 1
    path.write_text('\n'.join([*text[:at], *lines, *text[at:]]) + '\n')
    return at + 1


@pytest.mark.parametrize(
    ('file', 'item'),
    [
        (ANALYSIS, '_minimizer.max_iteration 7'),
        (ANALYSIS, '_Minimizer.Max_Iteration 7'),
        (ANALYSIS, '_fitting_mode.typ joint'),
        (ANALYSIS, '_fit_result.my_note good'),
        (EXPERIMENT, '_background_estimate.widht 2'),
        (EXPERIMENT, '  _background_estimate.widht 2'),
        (EXPERIMENT, '_reflns.threshold_sigm 3'),
        (STRUCTURE, '_geom.distance_max 3'),
        (STRUCTURE, '_diffrn.ambient_pressure 100'),
    ],
)
def test_an_item_edi_does_not_read_is_named_with_its_line(project, capfd, file, item):
    line = _add(project, file, [item])
    name = item.split()[0]
    assert _said(project, capfd) == {file: f'items edi does not read ({name} in line {line})'}


@pytest.mark.parametrize('ending', ['\n', '\r\n', '\r'], ids=['unix', 'windows', 'old-mac'])
def test_the_line_is_right_with_every_line_ending(project, capfd, ending):
    line = _add(project, ANALYSIS, ['_minimizer.max_iteration 7'])
    path = project / ANALYSIS
    path.write_bytes(path.read_text().replace('\n', ending).encode())
    said = _said(project, capfd)
    assert said == {ANALYSIS: f'items edi does not read (_minimizer.max_iteration in line {line})'}


def test_a_column_edi_does_not_read_is_named(project, capfd):
    path = project / ANALYSIS
    text = path.read_text()
    assert '_alias.id\n' in text
    text = text.replace('_alias.id\n', '_alias.remark\n_alias.id\n')
    lines = text.splitlines()
    first = lines.index('_alias.parameter_unique_name') + 1
    for index in range(first, len(lines)):
        if not lines[index].strip():
            break
        lines[index] = f'note {lines[index]}'
    path.write_text('\n'.join(lines) + '\n')
    line = lines.index('_alias.remark') + 1
    assert _said(project, capfd) == {
        ANALYSIS: f'items edi does not read (_alias.remark in line {line})'
    }


def test_a_missing_value_says_nothing(project, capfd):
    _add(project, ANALYSIS, ['_minimizer.max_iteration ?', '_minimizer.max_iterationz .'])
    assert _said(project, capfd) == {}


def test_the_setting_spelt_right_is_used_and_not_named(project, capfd):
    _add(project, ANALYSIS, ['_minimizer.max_iterations 7'])
    assert _said(project, capfd) == {}


def test_a_setting_is_named_before_the_results_of_another_program(project, capfd):
    results = [f'_fit_result.other_{index} {index}' for index in range(4)]
    line = _add(project, ANALYSIS, [*results, '_minimizer.max_iteration 7']) + 4
    said = _said(project, capfd)[ANALYSIS]
    assert said.startswith(f'items edi does not read (_minimizer.max_iteration in line {line}, ')
    assert said.endswith(' and 2 more)')
