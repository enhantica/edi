# SPDX-License-Identifier: BSD-3-Clause
"""Every write of an X-ray pair item is checked against the experiment holding it (ADR-0126).

A ratio above 0 needs a second wavelength above 0, the same rule a saved file is loaded under.
These cases are the two writers review found unchecked: a parameter handle of an experiment that
belongs to no project, and a shared second wavelength whose value is forwarded to another
experiment.
"""

import re
from pathlib import Path

import edi
import pytest

_ROOT = Path(__file__).resolve().parents[1]
_PROJECT = _ROOT / 'docs' / 'user' / 'cli' / 'pd-xray-cwl_pbso4-lab' / 'project'
_LAB = _PROJECT / 'experiments' / 'lab.edi'


def _with_pair(text: str, wavelength_2: float, ratio: float) -> str:
    text = re.sub(
        r'(?m)^_instrument\.setup_wavelength_2 .*$',
        f'_instrument.setup_wavelength_2 {wavelength_2}',
        text,
    )
    return re.sub(
        r'(?m)^_instrument\.setup_wavelength_2_to_1_ratio .*$',
        f'_instrument.setup_wavelength_2_to_1_ratio {ratio}',
        text,
    )


def test_handle_of_an_experiment_outside_a_project_keeps_the_pair():
    experiment = edi.ExperimentFactory.from_cif_str(_LAB.read_text(encoding='utf-8'))
    handle = experiment.instrument.setup_wavelength_2
    assert experiment.instrument.setup_wavelength_2_to_1_ratio.value == pytest.approx(0.5), (
        'The standalone fixture starts with an active second line'
    )

    with pytest.raises(ValueError, match='needs the second wavelength'):
        handle.value = 0.0
    assert handle.value == pytest.approx(1.5444), (
        'A refused clear preserves the standalone second wavelength'
    )

    # A ratio of 0 is a single line, which needs no second wavelength.
    experiment.instrument.setup_wavelength_2_to_1_ratio.value = 0.0
    handle.value = 0.0
    assert handle.value == 0.0, 'A zero ratio permits clearing the second wavelength'


def test_shared_second_wavelength_is_checked_in_every_experiment_it_reaches():
    project = edi.Project.load(str(_PROJECT))
    text = _LAB.read_text(encoding='utf-8')
    project.experiments.add_from_cif_str(
        _with_pair(re.sub(r'(?m)^data_lab$', 'data_single', text), 1.5444, 0.0)
    )
    first, second = project.experiments['lab'], project.experiments['single']
    assert first.instrument.setup_wavelength_2_to_1_ratio.value == pytest.approx(0.5), (
        'The first bank requires the second wavelength'
    )
    assert second.instrument.setup_wavelength_2_to_1_ratio.value == 0.0, (
        'The addressed bank uses only the first wavelength'
    )

    project.fitting_mode = 'joint'  # a shared value takes effect in a joint fit (ADR-0116)
    second.instrument.setup_wavelength_2.shared = True
    assert first.instrument.setup_wavelength_2.shared, (
        'The first bank participates in the shared wavelength edit'
    )

    # Alone, the addressed experiment would accept 0 (its ratio is 0); the shared value also
    # reaches the first experiment, whose ratio is 0.5.
    with pytest.raises(ValueError, match='needs the second wavelength'):
        second.instrument.setup_wavelength_2.value = 0.0
    assert first.instrument.setup_wavelength_2.value == pytest.approx(1.5444), (
        'Refusal preserves the first bank wavelength'
    )
    assert second.instrument.setup_wavelength_2.value == pytest.approx(1.5444), (
        'Refusal preserves the addressed bank wavelength'
    )

    # An accepted shared value reaches both, each then supplied.
    second.instrument.setup_wavelength_2.value = 1.5443
    assert first.instrument.setup_wavelength_2.value == pytest.approx(1.5443), (
        'An admissible shared edit reaches the first bank'
    )


def _two_experiments():
    project = edi.Project.load(str(_PROJECT))
    text = _LAB.read_text(encoding='utf-8')
    single = re.sub(r'(?m)^data_lab$', 'data_single', text)
    project.experiments.add_from_cif_str(_with_pair(single, 0.0, 0.0))
    return project, project.experiments['lab'], project.experiments['single']


def test_sharing_a_value_another_experiment_refuses_is_refused():
    project, first, second = _two_experiments()
    project.fitting_mode = 'joint'
    # The single line's 0 would become the first experiment's second wavelength,
    # under its ratio of 0.5.
    with pytest.raises(ValueError, match='needs the second wavelength'):
        second.instrument.setup_wavelength_2.shared = True
    assert not first.instrument.setup_wavelength_2.shared
    assert first.instrument.setup_wavelength_2.value == pytest.approx(1.5444)


def test_a_stored_group_is_dropped_when_its_activation_is_refused():
    project, first, second = _two_experiments()
    # Stored while the fit is single, where sharing writes no value.
    second.instrument.setup_wavelength_2.shared = True
    project.fitting_mode = 'joint'
    assert not first.instrument.setup_wavelength_2.shared
    assert first.instrument.setup_wavelength_2.value == pytest.approx(1.5444)
    assert second.instrument.setup_wavelength_2.value == 0.0
