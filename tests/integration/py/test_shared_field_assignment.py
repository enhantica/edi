# SPDX-License-Identifier: BSD-3-Clause
"""What is assigned to the field of a shared parameter reaches every experiment (ADR-0116).

A shared group has one value and one free flag, so `scale = 0.9` and `scale.value = 0.9` are the
same edit. Every expected number is the one the test assigns.
"""

import re
from pathlib import Path

import edi
import pytest

_CLI = Path(__file__).resolve().parents[3] / 'tests/fixtures/projects'


@pytest.fixture
def joint():
    """A joint fit of two experiments, each with a scale and a peak shape of its own."""
    project = edi.Project.load(str(_CLI / 'pd-neut-xray-cwl_pbso4-d1a-lab' / 'project'))
    assert project.analysis.fitting_mode == 'joint', 'only a joint fit shares parameters'
    return project


def _scales(project):
    return [experiment.linked_structures[0].scale for experiment in project.experiments]


@pytest.mark.parametrize('written', [0, 1])
def test_a_number_reaches_every_copy(joint, written):
    _scales(joint)[0].shared = True

    joint.experiments[written].linked_structures[0].scale = 0.9

    assert [scale.value for scale in _scales(joint)] == [0.9, 0.9], 'a shared scale has one value'
    assert [scale.free for scale in _scales(joint)] == [True, True], (
        'a number leaves the free flag'
    )


def test_a_whole_parameter_gives_every_copy_its_value_and_free_flag(joint):
    _scales(joint)[0].shared = True

    joint.experiments[1].linked_structures[0].scale = edi.Parameter(1.3)
    assert [scale.value for scale in _scales(joint)] == [1.3, 1.3], 'a shared scale has one value'
    assert [scale.free for scale in _scales(joint)] == [False, False], 'both copies are fixed'

    joint.experiments[0].linked_structures[0].scale = edi.Parameter(1.4, free=True)
    assert [scale.value for scale in _scales(joint)] == [1.4, 1.4], 'a shared scale has one value'
    assert [scale.free for scale in _scales(joint)] == [True, True], 'both copies are free'


def test_an_optional_field_reaches_every_copy(joint):
    peaks = [experiment.peak_profile for experiment in joint.experiments]
    peaks[0].mixing_eta_0.shared = True

    peaks[1].mixing_eta_0 = 0.25

    assert [peak.mixing_eta_0.value for peak in peaks] == [0.25, 0.25], (
        'a field that can be empty follows the group too'
    )

    # Cleared and set again, it is still the shared one, as free as the group.
    peaks[0].mixing_eta_0.free = True
    peaks[1].mixing_eta_0 = None
    peaks[1].mixing_eta_0 = 0.3

    assert [peak.mixing_eta_0.shared for peak in peaks] == [True, True], 'both stay in the group'
    assert [peak.mixing_eta_0.value for peak in peaks] == [0.3, 0.3], 'the group has one value'
    assert [peak.mixing_eta_0.free for peak in peaks] == [True, True], 'the group stays free'


def test_a_parameter_that_is_not_shared_stays_the_experiments_own(joint):
    joint.experiments[0].linked_structures[0].scale = 0.9
    joint.experiments[1].linked_structures[0].scale = edi.Parameter(0.002)

    assert [scale.value for scale in _scales(joint)] == [0.9, 0.002], (
        'without sharing each experiment keeps its own value'
    )
    assert [scale.free for scale in _scales(joint)] == [True, False], (
        'without sharing each experiment keeps its own free flag'
    )


def test_a_value_another_experiment_refuses_changes_no_copy():
    project = edi.Project.load(str(_CLI / 'pd-xray-cwl_pbso4-lab' / 'project'))
    path = _CLI / 'pd-xray-cwl_pbso4-lab' / 'project' / 'experiments' / 'lab.edi'
    text = re.sub(r'(?m)^data_lab$', 'data_single', path.read_text(encoding='utf-8'))
    ratio = '_instrument.setup_wavelength_2_to_1_ratio'
    text = re.sub(rf'(?m)^{re.escape(ratio)} .*$', f'{ratio} 0', text)
    project.experiments.add_from_cif_str(text)
    project.analysis.fitting_mode = 'joint'
    lab, single = project.experiments['lab'], project.experiments['single']
    lab.instrument.setup_wavelength_2.shared = True
    before = lab.instrument.setup_wavelength_2.value
    assert before > 0, 'the shared second wavelength starts with a length'

    # `single` has one line and could take 0; `lab` has a second line and needs its wavelength.
    with pytest.raises(ValueError, match='needs the second wavelength'):
        single.instrument.setup_wavelength_2 = 0.0

    assert lab.instrument.setup_wavelength_2.value == before, 'the other copy is unchanged'
    assert single.instrument.setup_wavelength_2.value == before, 'the copy written is unchanged'
