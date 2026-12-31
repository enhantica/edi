# SPDX-License-Identifier: BSD-3-Clause
"""edi: a project naming a former descent opens as Combined and is saved as ``combined``.

Needs an edi built with a crysta that has the three descents. With an older crysta every test
here fails, which is the red run.
"""

import json
import re
import shutil
from pathlib import Path

import edi
import pytest

ROOT = next(
    p
    for p in (Path.cwd(), *Path(__file__).resolve().parents)
    if (p / 'app/data/labels.tsv').is_file()
)
EXAMPLE = ROOT / 'tests/fixtures/projects/pd-xray-cwl_lif_single/project'
THREE = ['fast_descent', 'ladder', 'combined']
FORMER = ('auto', 'fast_descent_and_ladder', 'multistart_prune')


def copy_with(tmp_path, word):
    project = tmp_path / f'in-{word}'
    shutil.copytree(EXAMPLE, project)
    analysis = project / 'analysis/analysis.edi'
    kept = [
        line
        for line in analysis.read_text(encoding='utf-8').splitlines()
        if not line.startswith('_minimizer.descent')
    ]
    analysis.write_text('\n'.join(kept) + f'\n_minimizer.descent {word}\n', encoding='utf-8')
    return project


def label_of(token):
    labels = (ROOT / 'app/data/labels.tsv').read_text(encoding='utf-8').splitlines()
    (row,) = [
        line.split('\t') for line in labels if line.split('\t')[0] == f'minimizer.descent={token}'
    ]
    return row[1]


def test_the_list_has_three_entries_in_order():
    assert list(edi._descent_ids()) == THREE
    assert [label_of(token) for token in edi._descent_ids()] == [
        'Fast descent',
        'Ladder',
        'Combined',
    ]
    assert edi._default_descent() == 'fast_descent'


@pytest.mark.parametrize('word', FORMER)
def test_a_former_word_opens_shows_combined_is_saved_and_opens_again(tmp_path, word):
    project = edi.Project.load(str(copy_with(tmp_path, word)))
    assert project.analysis.descent == 'combined'
    assert label_of(project.analysis.descent) == 'Combined'
    saved = tmp_path / 'saved'
    project.save_as(str(saved))
    analysis = (saved / 'analysis/analysis.edi').read_text(encoding='utf-8')
    assert '_minimizer.descent combined\n' in analysis
    assert word not in analysis
    assert edi.Project.load(str(saved)).analysis.descent == 'combined'


@pytest.mark.parametrize('word', FORMER)
def test_python_takes_a_former_word_and_keeps_combined(tmp_path, word):
    project = edi.Project.load(str(copy_with(tmp_path, 'ladder')))
    project.analysis.descent = word
    assert project.analysis.descent == 'combined'


def test_an_unknown_word_is_refused_as_before(tmp_path):
    with pytest.raises(edi.IoError, match=r"unknown _minimizer\.descent 'both'"):
        edi.Project.load(str(copy_with(tmp_path, 'both')))
    project = edi.Project.load(str(copy_with(tmp_path, 'ladder')))
    with pytest.raises(ValueError, match='fast_descent, ladder, combined'):
        project.analysis.descent = 'both'


def test_a_fit_under_combined_gives_the_numbers_of_auto(tmp_path):
    # The example named `auto` until the rename; its expected.json (not changed with it) holds
    # the reduced chi-square that `auto` gave, a regression pin as that file says. The number of
    # steps is not compared: another processor may take one step more to the same end.
    example = ROOT / 'tests/fixtures/projects/pd-xray-cwl_pbso4-lab'
    pinned = json.loads((example / 'expected.json').read_text(encoding='utf-8'))['quantities']
    # A copy: the fit writes its result tables beside the project.
    copied = shutil.copytree(example / 'project', tmp_path / 'project')
    project = edi.Project.load(str(copied))
    assert project.analysis.descent == 'combined'
    result = project.analysis.fit()
    chi = pinned['reduced_chi_square']
    assert result.reduced_chi_square == pytest.approx(chi['value'], abs=chi['tol_abs']), (
        'The fit ends where it ended under the former word'
    )
    project.save()
    analysis = (copied / 'analysis/analysis.edi').read_text(encoding='utf-8')
    assert re.search(r'(?m)^_fit_result\.descent +combined$', analysis), (
        'The saved fit names the descent that made it'
    )
