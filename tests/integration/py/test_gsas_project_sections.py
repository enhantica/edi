"""Which sections of a GSAS-II project are read, and as what.

The job is the committed two-site project with one pattern. Each test adds, removes or edits
top-level sections as GSAS-II stores them, so the expected values follow from the edit by hand.
"""

from __future__ import annotations

import gzip
import pickle  # noqa: S403 - trusted committed GSAS-II fixture
import re
from copy import deepcopy
from io import BytesIO
from pathlib import Path

import edi
import numpy as np
import pytest

FIXTURES = Path(__file__).resolve().parents[2] / 'fixtures'
JOB = FIXTURES / 'sample_broadening' / 'gsas' / 'cw-uniaxial-isotropic-0.5.gpx.gz'


def _load(tmp_path, edit):
    """Load the job after `edit` has changed its list of top-level sections."""
    source = BytesIO(gzip.decompress(JOB.read_bytes()))
    sections = []
    while source.tell() < len(source.getbuffer()):
        sections.append(pickle.load(source))  # noqa: S301 - committed GPX from the pinned generator
    edit(sections)
    path = tmp_path / 'job.gpx'
    with path.open('wb') as target:
        for section in sections:
            pickle.dump(section, target, protocol=1)
    return edi.Project.load(path)


def _section(sections, name):
    return next(section for section in sections if section[0][0] == name)


def _add_pattern(sections, name):
    """Add a copy of the measured pattern under `name`, which no phase uses yet."""
    pattern = deepcopy(_section(sections, 'PWDR pattern'))
    pattern[0][0] = name
    sections.append(pattern)
    return pattern


def _use_in_phase(sections, name):
    links = _section(sections, 'Phases')[1][1]['Histograms']
    links[name] = deepcopy(links['PWDR pattern'])


def _name_background(sections, name, multiplier):
    background = dict(_section(sections, 'PWDR pattern')[1:])['Background']
    background[1]['background PWDR'] = [name, multiplier, False]


def test_gsas_fixed_background_pattern_is_no_experiment_of_its_own(tmp_path):
    def edit(sections):
        points = _add_pattern(sections, 'PWDR back')[0][1][1]
        points[1] = np.linspace(10.0, 20.0, len(points[0]))
        _name_background(sections, 'PWDR back', 2.0)

    project = _load(tmp_path, edit)
    assert len(project.experiments) == 1, 'The background pattern belongs to the measured one'
    points = project.experiments[0].background
    # A straight line from 10 to 20 over 18 to 115 degrees, taken twice.
    np.testing.assert_allclose(
        [(point.position, point.intensity.value) for point in points],
        [(18.0, 20.0), (115.0, 40.0)],
        rtol=1e-12,
        err_msg='The background is the named pattern times its multiplier',
    )


def test_gsas_patterns_become_experiments_in_the_order_of_the_file(tmp_path):
    def edit(sections):
        second = _add_pattern(sections, 'PWDR second')
        dict(second[1:])['Sample Parameters']['Scale'] = [500.0, True]
        _use_in_phase(sections, 'PWDR second')

    project = _load(tmp_path, edit)
    first, second = (experiment.linked_structures[0].scale for experiment in project.experiments)
    # The histogram scales are 1000, fixed, and 500, refined.
    assert second.value == pytest.approx(0.5 * first.value, rel=1e-12), (
        'Each experiment has the scale of its own pattern'
    )
    assert (first.free, second.free) == (False, True), 'Each pattern keeps its own refine flag'


def _unknown_section(sections):
    sections.append([['SASD pattern', None]])


def _second_phases(sections):
    sections.append(deepcopy(_section(sections, 'Phases')))


def _second_constraints(sections):
    sections.append(deepcopy(_section(sections, 'Constraints')))


def _no_phases(sections):
    sections.remove(_section(sections, 'Phases'))


def _sequential(sections):
    _section(sections, 'Controls')[0][1]['Seq Data'] = ['PWDR pattern']


def _missing_background(sections):
    _name_background(sections, 'PWDR back', 1.0)


def _own_background(sections):
    _name_background(sections, 'PWDR pattern', 1.0)


def _fitted_background(sections):
    _add_pattern(sections, 'PWDR back')
    _name_background(sections, 'PWDR back', 1.0)
    _use_in_phase(sections, 'PWDR back')


@pytest.mark.parametrize(
    ('edit', 'message'),
    [
        (_unknown_section, 'unsupported GPX tree entry SASD pattern'),
        (_second_phases, 'duplicate GPX phases section'),
        (_second_constraints, 'duplicate GPX constraints'),
        (_no_phases, 'expected at least one phase and powder histogram'),
        (_sequential, 'unsupported GPX sequential setup'),
        (_missing_background, 'missing GSAS-II background pattern PWDR back'),
        (_own_background, 'missing GSAS-II background pattern PWDR pattern'),
        (_fitted_background, "PWDR back is both fitted and another pattern's fixed background"),
    ],
    ids=[
        'unknown-section',
        'second-phases',
        'second-constraints',
        'no-phases',
        'sequential',
        'missing-background',
        'own-background',
        'fitted-background',
    ],
)
def test_gsas_project_sections_that_cannot_be_read_are_refused(tmp_path, edit, message):
    with pytest.raises(edi.IoError, match=re.escape(message)):
        _load(tmp_path, edit)
