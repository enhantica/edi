# SPDX-License-Identifier: BSD-3-Clause
"""A fit says once that it started moments anew which the data could not tell from zero.

The notes and the report are asked for the atoms and the values typed here, not for their wording.
"""

import json
import re
import shutil
from pathlib import Path

import edi
import pytest

EXAMPLES = Path(__file__).resolve().parents[2] / 'fixtures/projects'
POWDER = 'pd-neut-cwl_nio-d20_synthetic'
CRYSTALS = 'sc-neut-cwl_cosio-heidi'  # three crystals, each fitted on its own
MODES = 'pd-neut-cwl_ceb6-d20'  # two structures, the magnetic one described by two modes


def copied(folder, example):
    shutil.rmtree(folder, ignore_errors=True)
    shutil.copytree(EXAMPLES / example / 'project', folder)


def opened(folder, example, start=None):
    """The example, its free moment components or mode amplitudes set to one value."""
    copied(folder, example)
    project = edi.Project.load(str(folder))
    changed = 0
    for structure in project.structures:
        for site in structure.atom_site_moment:
            for axis in 'xyz':
                part = getattr(site, f'crystalaxis_{axis}')
                if start is not None and part.free:
                    part.value = start
                    changed += 1
    for part in project.free_parameters:
        if start is not None and example == MODES and part.name == 'value':
            part.value = start
            changed += 1
    assert (changed > 0) == (start is not None), 'The example has free moments'
    return project


def fit(project):
    project.analysis.fit(verbosity='off')


def auto_fit(project):
    assert project.fit_sequence()['status'] == 'completed', 'Auto fit ends with a result'


def notes_of(project):
    """The lines below the fit results that speak of moments."""
    lines = edi._edi._fit_notes_text(project).splitlines()
    return [line for line in lines if 'moment' in line]


def report_rows(project):
    """The report's rows of changed starting values."""
    found = []

    def walk(part):
        if isinstance(part, dict):
            if 'tarting values' in str(part.get('label')):
                found.append(part['text'])
            part = list(part.values())
        if isinstance(part, list):
            for one in part:
                walk(one)

    walk(json.loads(project.report.model().to_json()))
    return found


def numbers(text):
    return {float(number) for number in re.findall(r'(?<![\w.])\d+(?:\.\d+)?(?![\w.])', text)}


@pytest.mark.parametrize(
    ('example', 'run', 'atoms'),
    [
        (POWDER, fit, ['Ni']),
        (POWDER, auto_fit, ['Ni']),
        (CRYSTALS, fit, ['Co1', 'Co2']),
    ],
    ids=[
        'powder-fit',
        'powder-auto-fit',
        'three-crystals-fit',
    ],
)
def test_the_fit_that_changed_small_moments_says_so_once(tmp_path, example, run, atoms):
    project = opened(tmp_path / 'project', example, 0.01)
    assert not notes_of(project), 'Nothing is said before a fit'
    run(project)
    (note,) = notes_of(project)
    (row,) = report_rows(project)
    for text in (note, row):
        assert all(atom in text for atom in atoms), 'Every atom is named'
        assert numbers(text) == {0.01, 1}, 'The typed value and the new one are given'
    # A test may fit an example only from its own files, and the fit has written its results there.
    # The open project keeps the fitted values.
    copied(tmp_path / 'project', example)
    run(project)
    assert not notes_of(project), 'The next fit starts from fitted moments and changes none'
    assert not report_rows(project), 'Its report has no such row'


def test_auto_fit_names_the_modes_it_started_anew_and_their_structure(tmp_path):
    project = opened(tmp_path / 'project', MODES, 0.01)
    auto_fit(project)
    (note,) = notes_of(project)
    (row,) = report_rows(project)
    for text in (note, row):
        for name in ('mode 1', 'mode 2'):
            assert name in text, 'Every mode is named'
            text = text.replace(name, '')  # noqa: PLW2901
        assert 'ceb6_55_360' in text, 'The magnetic structure of the two is named'
        assert numbers(text) == {0.01, 1}, 'The typed value and the new one are given'


def test_auto_fit_that_holds_a_value_and_fits_again_keeps_what_it_says(tmp_path):
    # These data ask for a broadening below 0, so Auto fit holds it at 0 and fits the rest again.
    project = opened(tmp_path / 'project', POWDER, 0.01)
    project.experiments[0].instrument_profile.broad_lorentz_x.free = True
    report = project.fit_sequence()
    assert 'Held at 0' in [note['title'] for note in report['notes']], 'A value is held'
    notes, rows = notes_of(project), report_rows(project)
    assert len(notes) == 1, f'The start of the moments is still said: {notes}'
    assert len(rows) == 1, f'The report still has its row: {rows}'
    for text in (*notes, *rows):
        assert 'Ni' in text, 'The atom is named'
        assert numbers(text) == {0.01, 1}, 'The typed value and the new one are given'


def test_a_changed_start_of_a_term_held_at_the_end_is_not_told(tmp_path):
    # The pattern has no axial divergence in it, so S/L starts just above 0 and is then held at 0.
    project = opened(tmp_path / 'project', POWDER, 0.01)
    project.experiments[0].peak_profile.function = 'cwl_tch_pseudo_voigt_fcj'
    project.experiments[0].instrument_profile.asym_fcj_sl.value = 0
    project.experiments[0].instrument_profile.asym_fcj_sl.free = True
    auto_fit(project)
    term = project.experiments[0].instrument_profile.asym_fcj_sl
    assert (term.free, term.value) == (False, 0), 'Auto fit holds the term at 0'
    (row,) = report_rows(project)
    assert 'asym_fcj_sl' not in row, 'The result has no such start'
    assert 'Ni moments from' in row, 'The start of the moments, still free, is told'
    assert len(notes_of(project)) == 1, 'So is its note'


def test_crystals_fitted_on_their_own_report_moments_of_exactly_zero(tmp_path):
    project = opened(tmp_path / 'project', CRYSTALS, 0)
    fit(project)
    (row,) = report_rows(project)
    for atom in ('Co1', 'Co2'):
        assert row.count(f'{atom} moments from 0 to 1') == 1, 'Each atom has its start once'
    assert not notes_of(project), 'An exact 0 is no mistake in typing, so it has no note'


@pytest.mark.parametrize(
    'example',
    [POWDER, CRYSTALS, 'pd-neut-cwl_ceb6-d20', 'pd-neut-cwl_cosio-d20_2k'],
)
def test_the_examples_start_where_they_say(tmp_path, example):
    project = opened(tmp_path / 'project', example)
    fit(project)
    assert not notes_of(project), 'No shipped start has moments too small for its data'
    assert not any('moments from (' in row for row in report_rows(project)), (
        'The report names no such start'
    )
