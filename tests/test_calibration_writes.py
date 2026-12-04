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


def _with_offset(text: str, offset: float) -> str:
    return re.sub(
        r'(?m)^_instrument\.calib_twotheta_offset .*$',
        f'_instrument.calib_twotheta_offset {offset}',
        text,
    )


def _stored_groups(order: tuple[str, ...]):
    """Two groups stored while the fit is single: the offset, which both experiments accept,
    and the second wavelength, whose 0 the first experiment refuses once sharing takes effect."""
    project = edi.Project.load(str(_PROJECT))
    text = _LAB.read_text(encoding='utf-8')
    single = _with_offset(re.sub(r'(?m)^data_lab$', 'data_single', text), 0.01)
    project.experiments.add_from_cif_str(_with_pair(single, 0.0, 0.0))
    first, second = project.experiments['lab'], project.experiments['single']
    for name in order:
        getattr(second.instrument, name).shared = True
    return project, first, second


@pytest.mark.parametrize(
    'order',
    [
        ('calib_twotheta_offset', 'setup_wavelength_2'),
        ('setup_wavelength_2', 'calib_twotheta_offset'),
    ],
)
def test_activation_keeps_the_accepted_group_and_drops_the_refused_one(order):
    project, first, second = _stored_groups(order)
    project.fitting_mode = 'joint'
    assert first.instrument.calib_twotheta_offset.shared
    assert first.instrument.calib_twotheta_offset.value == pytest.approx(0.01)
    assert not first.instrument.setup_wavelength_2.shared
    assert first.instrument.setup_wavelength_2.value == pytest.approx(1.5444)
    assert second.instrument.setup_wavelength_2.value == 0.0


def test_reopening_a_joint_project_drops_only_the_refused_group(tmp_path):
    project, _, _ = _stored_groups(('setup_wavelength_2', 'calib_twotheta_offset'))
    project.save_as(str(tmp_path / 'project'))
    analysis = tmp_path / 'project' / 'analysis' / 'analysis.edi'
    text = analysis.read_text(encoding='utf-8')
    analysis.write_text(text.replace('_fitting_mode.type single', '_fitting_mode.type joint'))

    reopened = edi.Project.load(str(tmp_path / 'project'))
    first = reopened.experiments['lab']
    assert reopened.fitting_mode == 'joint'
    assert first.instrument.calib_twotheta_offset.shared
    assert first.instrument.calib_twotheta_offset.value == pytest.approx(0.01)
    assert not first.instrument.setup_wavelength_2.shared
    assert first.instrument.setup_wavelength_2.value == pytest.approx(1.5444)


def test_sharing_a_zero_first_wavelength_changes_nothing():
    project = edi.Project.load(str(_PROJECT))
    text = _LAB.read_text(encoding='utf-8')
    project.experiments.add_from_cif_str(re.sub(r'(?m)^data_lab$', 'data_single', text))
    first, second = project.experiments['lab'], project.experiments['single']
    project.fitting_mode = 'joint'
    # A model built in Python may hold a first wavelength of 0 while it is set up.
    first.instrument.setup_wavelength.value = 0.0

    with pytest.raises(ValueError, match='above 0'):
        first.instrument.setup_wavelength.shared = True
    assert not first.instrument.setup_wavelength.shared
    assert not second.instrument.setup_wavelength.shared
    assert second.instrument.setup_wavelength.value == pytest.approx(1.54056)


_DOUBLET_ORDERS = [
    ('setup_wavelength_2', 'setup_wavelength_2_to_1_ratio'),
    ('setup_wavelength_2_to_1_ratio', 'setup_wavelength_2'),
]


def _stored_doublet(order: tuple[str, ...]):
    """The X-ray pair of the first experiment stored as two groups while the fit is single, in
    `order`; the second experiment is a single line (both fields 0). Together the two groups
    give the second experiment a valid pair; the ratio alone would not."""
    project = edi.Project.load(str(_PROJECT))
    text = _LAB.read_text(encoding='utf-8')
    single = re.sub(r'(?m)^data_lab$', 'data_single', text)
    project.experiments.add_from_cif_str(_with_pair(single, 0.0, 0.0))
    first = project.experiments['lab']
    for name in order:
        getattr(first.instrument, name).shared = True
    return project


def _assert_doublet_shared(project):
    second = project.experiments['single']
    assert second.instrument.setup_wavelength_2.shared
    assert second.instrument.setup_wavelength_2_to_1_ratio.shared
    assert second.instrument.setup_wavelength_2.value == pytest.approx(1.5444)
    assert second.instrument.setup_wavelength_2_to_1_ratio.value == pytest.approx(0.5)


@pytest.mark.parametrize('order', _DOUBLET_ORDERS)
def test_activation_admits_a_valid_pair_in_either_order(order):
    project = _stored_doublet(order)
    project.fitting_mode = 'joint'
    _assert_doublet_shared(project)


@pytest.mark.parametrize('order', _DOUBLET_ORDERS)
def test_reopening_admits_a_valid_pair_in_either_order(order, tmp_path):
    project = _stored_doublet(order)
    project.save_as(str(tmp_path / 'project'))
    analysis = tmp_path / 'project' / 'analysis' / 'analysis.edi'
    text = analysis.read_text(encoding='utf-8')
    analysis.write_text(text.replace('_fitting_mode.type single', '_fitting_mode.type joint'))
    reopened = edi.Project.load(str(tmp_path / 'project'))
    assert reopened.fitting_mode == 'joint'
    _assert_doublet_shared(reopened)
