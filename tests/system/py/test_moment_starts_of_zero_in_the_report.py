# SPDX-License-Identifier: BSD-3-Clause
"""The report names the free moments a fit started anew, because they were exactly 0.

The row is asked for the atoms and the values typed here, not for its wording.
"""

import json
import re
import shutil
from pathlib import Path

import edi

EXAMPLES = Path(__file__).resolve().parents[2] / 'fixtures/projects'
POWDER = 'pd-neut-cwl_nio-d20_synthetic'
CRYSTALS = 'sc-neut-cwl_cosio-heidi'  # three crystals, each fitted on its own


def opened(folder, example):
    """The example, its free moment components set to 0."""
    shutil.copytree(EXAMPLES / example / 'project', folder)
    project = edi.Project.load(str(folder))
    changed = 0
    for structure in project.structures:
        for site in structure.atom_site_moment:
            for axis in 'xyz':
                part = getattr(site, f'crystalaxis_{axis}')
                if part.free:
                    part.value = 0
                    changed += 1
    assert changed > 0, 'The example has free moments'
    assert not report_rows(project), 'Nothing is told before a fit'
    return project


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


def test_crystals_fitted_on_their_own_name_each_atom_once(tmp_path):
    project = opened(tmp_path / 'project', CRYSTALS)
    project.analysis.fit(verbosity='off')
    (row,) = report_rows(project)
    for atom in ('Co1', 'Co2'):
        assert len(re.findall(rf'\b{atom}\b', row)) == 1, 'Each atom has its start once'
        row = re.sub(rf'\b{atom}\b', '', row)
    assert numbers(row) == {0, 1}, 'The typed value and the new one are given'


def test_auto_fit_that_holds_a_value_and_fits_again_keeps_the_row(tmp_path):
    # These data ask for a broadening below 0, so Auto fit holds it at 0 and fits the rest again.
    project = opened(tmp_path / 'project', POWDER)
    project.experiments[0].instrument_profile.broad_lorentz_x.free = True
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'Auto fit ends with a result'
    assert 'Held at 0' in [note['title'] for note in report['notes']], 'A value is held'
    (row,) = report_rows(project)
    assert 'Ni' in row, 'The atom is named'
    assert numbers(row) == {0, 1}, 'The typed value and the new one are given'


def test_a_changed_start_of_a_term_held_at_the_end_is_not_told(tmp_path):
    # The pattern has no axial divergence in it, so S/L starts just above 0 and is then held at 0.
    project = opened(tmp_path / 'project', POWDER)
    project.experiments[0].peak_profile.function = 'cwl_tch_pseudo_voigt_fcj'
    term = project.experiments[0].instrument_profile.asym_fcj_sl
    term.value = 0
    term.free = True
    assert project.fit_sequence()['status'] == 'completed', 'Auto fit ends with a result'
    term = project.experiments[0].instrument_profile.asym_fcj_sl
    assert (term.free, term.value) == (False, 0), 'Auto fit holds the term at 0'
    (row,) = report_rows(project)
    assert 'asym_fcj_sl' not in row, 'The result has no such start'
    assert 'Ni' in row, 'The start of the moments, still free, is told'
