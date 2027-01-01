"""A parameter object that Python keeps outlives its row (ADR-0012).

A calculation, a fit or an edit can take a row out of a project. The objects a user listed before
keep their name and last value and refuse to be written.
"""

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures.kept_parameters.projects import write_project

ROOT = Path(__file__).parents[3]
SCRIPT = ROOT / 'tests' / 'fixtures' / 'kept_parameters' / 'keep.py'
EXAMPLES = ROOT / 'tests' / 'fixtures' / 'projects'
AUTOMATIC = 'pd-neut-cwl_cosio-d20_2k'  # its background is estimated anew by each calculation
POINTS = 'pd-neut-tof_si-sepd'
ATOM = ['adp_iso', 'fract_x', 'fract_y', 'fract_z', 'occupancy']
CASES = {
    'automatic background': AUTOMATIC,
    'automatic background, free ones': AUTOMATIC,
    'background cleared': POINTS,
    'background cleared, list of the experiment': POINTS,
    'another background type': POINTS,
    'atom removed': POINTS,
    'atom removed, list of the structure': POINTS,
    'second Pawley fit': 'pawley',
}


LET_GO = {
    'sc-neut-cwl_pr2nio4-5c2': {'AtomSiteAniso', 'LinkedStructure', 'CwlPdNeutronInstrument'},
    AUTOMATIC: {'AtomSiteMoment', 'MagneticFormFactor', 'CwlTchPseudoVoigtFcj', 'LineSegment'},
    POINTS: {'TofJorgensenVonDreele', 'TofPdInstrument', 'LineSegment', 'LinkedStructure'},
}


def answer(tmp_path, case, source):
    folder = tmp_path / 'project'
    if source == 'pawley':
        write_project(folder, source)
    else:
        shutil.copytree(EXAMPLES / source / 'project', folder)
    done = subprocess.run(
        [sys.executable, '-X', 'faulthandler', str(SCRIPT), case, str(folder)],
        capture_output=True,
        encoding='utf-8',
        errors='replace',
        timeout=60,
        check=False,
    )
    assert done.returncode == 0, (
        f'The kept objects can be read; Python ended with {done.returncode}: {done.stderr[-600:]}'
    )
    return json.loads(done.stdout.splitlines()[-1])


@pytest.mark.parametrize('case', CASES)
def test_a_kept_parameter_outlives_its_row(tmp_path, case):
    told = answer(tmp_path, case, CASES[case])
    if case.startswith('atom'):
        expected = ATOM
    elif 'Pawley' in case:
        expected = ['f_squared'] * 5
    else:
        assert told['points'] > 0, 'The project starts with background points'
        expected = ['intensity'] * told['points']
    assert sorted(told['gone']) == expected, 'Exactly the parameters of the lost rows left'
    assert told['unchanged'], 'Each keeps its name and its last value'
    assert told['attached'] == [False], 'Each says that it belongs to no project'
    for written in ('free', 'value'):
        assert told[written], f'Writing {written} was tried'
        for text in told[written]:
            assert 'its row was removed, so it is detached' in text, (
                f'Writing {written} is refused with the reason'
            )
    assert told['still unchanged'], 'A refused write changes nothing'


def test_two_lists_give_the_same_objects_while_they_are_kept(tmp_path):
    told = answer(tmp_path, 'project released', POINTS)
    assert told['kept'] > 0, 'The project has parameters'
    assert told['same objects'], 'A parameter has one object, however often it is listed'


def test_a_kept_parameter_outlives_its_project(tmp_path):
    told = answer(tmp_path, 'project released', POINTS)
    assert len(told['gone']) == told['kept'] > 0, 'Every parameter was kept'
    assert told['unchanged'], 'Each keeps its name and its last value'


@pytest.mark.parametrize('example', LET_GO)
def test_listed_parameters_may_go_before_their_project(tmp_path, example):
    # The first parameter of a cell or an atom lies at the address of that object itself. It must
    # not be released together with a list that nobody keeps.
    folder = tmp_path / 'project'
    shutil.copytree(EXAMPLES / example / 'project', folder)
    done = subprocess.run(
        [sys.executable, '-X', 'faulthandler', str(SCRIPT.with_name('let_go.py')), str(folder)],
        capture_output=True,
        encoding='utf-8',
        errors='replace',
        timeout=60,
        check=False,
        # Freed memory is overwritten, so a wrong release shows at once (glibc, macOS).
        env={**os.environ, 'MALLOC_PERTURB_': '165', 'MallocScribble': '1'},
    )
    assert done.returncode == 0, (
        f'The project can be released; Python ended with {done.returncode}: {done.stderr[-600:]}'
    )
    told = json.loads(done.stdout.splitlines()[-1])
    expected = LET_GO[example] | {'AtomSite', 'Cell', 'Structure', 'Project'}
    assert expected <= set(told['kinds']), 'Every kind of object of the example was asked'
    assert told['changed'] == [], 'Listing parameters changes no name, value or free mark'
