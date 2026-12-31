# SPDX-License-Identifier: BSD-3-Clause
"""A value assigned to an experiment of several banks or datasets is refused (ADR-0134).

Each bank keeps its own values, so the group takes none. The two patterns and their
weights are written here; every expected value is one of them.
"""

import shutil

import edi
import pytest

WEIGHTS = {'north': 1.0, 'south': 0.5}

CIF = """data_cubic
_cell.length_a 4.0
_cell.length_b 4.0
_cell.length_c 4.0
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_H-M_alt 'P m -3 m'
loop_
_atom_site.label
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.B_iso_or_equiv
Si Si 0 0 0 1 0.5
"""

# Every attribute a bank lets a script assign; the group's own name is not among them.
WRITABLE = sorted(
    name
    for name in dir(edi.BraggPdExperiment)
    if name != 'name' and getattr(getattr(edi.BraggPdExperiment, name), 'fset', None)
)


@pytest.fixture(scope='module')
def folder(tmp_path_factory):
    """A saved project of two time-of-flight patterns, one experiment file each."""
    root = tmp_path_factory.mktemp('banks')
    project = edi.Project(name='two')
    project.structures.add_from_cif_str(CIF)
    for name, weight in WEIGHTS.items():
        rows = root / f'{name}.xye'
        rows.write_text(
            ''.join(f'{1000 + 10 * i} {50 + i} 5\n' for i in range(20)), encoding='utf-8'
        )
        experiment = edi.ExperimentFactory.from_data_path(
            name=name,
            data_path=str(rows),
            sample_form='powder',
            beam_mode='time-of-flight',
            radiation_probe='neutron',
        )
        experiment.instrument.calib_d_to_tof_linear = 5000.0
        experiment.dataset_weight = weight
        experiment.excluded_regions = [(1000.0, 1010.0)]
        project.experiments.add(experiment)
    project.analysis.fitting_mode = 'joint'  # its weights are saved
    project.save_as(str(root / 'saved'))
    return root / 'saved'


@pytest.fixture(params=['banks', 'datasets'])
def group(request, folder, tmp_path):
    """The two patterns in one experiment file, as two banks of a dataset or as two datasets."""
    target = tmp_path / 'project'
    shutil.copytree(folder, target)
    files = [target / 'experiments' / f'{name}.edi' for name in WEIGHTS]
    blocks = [file.read_text(encoding='utf-8') for file in files]
    for file in files:
        file.unlink()
    if request.param == 'banks':
        blocks = [
            text.replace(f'data_{name}\n', f'data_{name}\n\n_edi.dataset_id pair\n', 1)
            for name, text in zip(WEIGHTS, blocks, strict=True)
        ]
    (target / 'experiments' / 'pair.edi').write_text('\n'.join(blocks), encoding='utf-8')
    project = edi.Project.load(str(target))
    experiment = project.experiments['pair']
    assert isinstance(experiment, edi.ExperimentGroup), 'one file of two patterns is one group'
    return project, experiment, request.param


def _model(project):
    """What the model holds for each pattern, read from the patterns themselves."""
    return {
        name: (
            project.experiments[name].dataset_weight,
            tuple(project.experiments[name].excluded_regions),
            project.experiments[name].background_type,
            len(project.experiments[name].data.time_of_flight),
        )
        for name in WEIGHTS
    }


UNTOUCHED = {
    name: (weight, ((1000.0, 1010.0),), 'line-segment', 20) for name, weight in WEIGHTS.items()
}


def test_an_assignment_is_refused_and_says_where_to_set_the_value(group):
    project, experiment, kind = group
    path = 'experiment.datasets[0].banks[0]' if kind == 'banks' else 'experiment.datasets[0]'
    assert {'dataset_weight', 'excluded_regions', 'background_type', 'data'} < set(WRITABLE), (
        'the attributes a bank lets a script assign are found'
    )
    for attribute in WRITABLE:
        with pytest.raises(
            AttributeError, match=r"experiment 'pair' .*\(north, south\)"
        ) as refused:
            setattr(experiment, attribute, 7.0)
        assert f'{path}.{attribute} = ...' in str(refused.value), (
            'the refusal shows the assignment that works'
        )
    assert _model(project) == UNTOUCHED, 'a refused assignment changes no pattern'
    assert experiment.dataset_weight == 1.0, "the group still shows its first pattern's value"


def test_a_category_and_an_unknown_name_are_refused(group):
    _, experiment, _ = group
    with pytest.raises(AttributeError, match=r'cannot be assigned; .*\(north, south\)'):
        experiment.peak_profile = None
    with pytest.raises(AttributeError, match="has no attribute 'wieght' to set"):
        experiment.wieght = 7.0
    for own in ('name', 'datasets'):
        with pytest.raises(AttributeError, match=own):
            setattr(experiment, own, ())
    assert experiment.name == 'pair', 'the group keeps its name'


def test_the_place_the_message_names_takes_the_value(group):
    project, experiment, kind = group
    if kind == 'banks':
        dataset = experiment.datasets[0]
        with pytest.raises(AttributeError, match=r'dataset\.banks\[0\]\.dataset_weight = '):
            dataset.dataset_weight = 7.0
        with pytest.raises(AttributeError, match='to set'):
            dataset.wieght = 7.0
        dataset.banks[0].dataset_weight = 7.0
    else:
        experiment.datasets[0].dataset_weight = 7.0
    assert [project.experiments[name].dataset_weight for name in WEIGHTS] == [7.0, 0.5], (
        'the pattern written takes the value and the other keeps its own'
    )
