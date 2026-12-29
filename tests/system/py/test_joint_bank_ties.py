"""The hand-counted two-bank NCAF free set excludes each equality follower."""

import shutil

import edi as engine
import gemmi
import pytest

from tests.fixtures.joint_series import cases, ncaf


def copy_two_banks(root, kept):
    shutil.copytree(ncaf.CASE / 'project', root)
    # The catalogue groups every bank under one dataset. The joint fit
    # requires two independent experiments with their original bank data.
    experiment = root / 'experiments/wish.edi'
    original = gemmi.cif.read_file(str(experiment))
    for bank in kept:
        document = gemmi.cif.Document()
        block = document.add_copied_block(original[bank])
        block.set_pair('_edi.dataset_id', bank)
        (experiment.parent / f'{bank}.edi').write_text(document.as_string(), encoding='utf-8')
    experiment.unlink()
    analysis = root / 'analysis/analysis.edi'
    lines = analysis.read_text(encoding='utf-8').splitlines(keepends=True)
    unused = set(ncaf.BANKS[2:])
    filtered = [line for line in lines if line.partition(' ')[0] not in unused]
    loop = filtered.index('loop_\n')
    filtered.insert(loop, '_minimizer.max_iterations 1\n\n')
    analysis.write_text(''.join(filtered), encoding='utf-8')


@pytest.mark.parametrize('ties', [0, 1, 2])
def test_two_bank_powder_ties_remove_one_joint_column_each(tmp_path, ties):
    root = tmp_path / 'project'
    kept = ncaf.BANKS[:2]
    copy_two_banks(root, kept)
    parameters = ('instrument_profile.broad_gauss_sigma_2', 'instrument.calib_d_to_tof_offset')[
        :ties
    ]
    aliases, expressions = [], []
    for index, name in enumerate(parameters):
        aliases.extend([
            (f'leader{index}', f'wish_5_6.{name}'),
            (f'follower{index}', f'wish_4_7.{name}'),
        ])
        expressions.append(f'follower{index} = leader{index}')
    if ties:
        cases.relations(root, aliases, expressions)
    project = engine.Project.load(root)
    assert set(project.experiments.keys()) == set(kept), (
        'The joint fit loads exactly two authored banks'
    )
    for parameter in list(project.free_parameters):
        parameter.free = False
    project.structure.cell.length_a.free = True
    for bank in kept:
        experiment = project.experiments[bank]
        experiment.linked_structures['ncaf'].scale.free = True
        experiment.instrument_profile.broad_gauss_sigma_2.free = bank == kept[0] or ties < 1
        experiment.instrument.calib_d_to_tof_offset.free = bank == kept[0] or ties < 2
    assert len(project.free_parameters) == 7 - ties, (
        'One cell and two banks with scale, width and zero make seven minus equality followers'
    )
    project.analysis.fit()
    for name in parameters:
        category, item = name.split('.')
        leader = getattr(getattr(project.experiments[kept[0]], category), item)
        follower = getattr(getattr(project.experiments[kept[1]], category), item)
        assert follower.value == leader.value, (
            'A bank equality must evaluate inside the powder fit'
        )
        assert follower.uncertainty == leader.uncertainty, (
            'An equality follower must use its leader joint covariance row'
        )
