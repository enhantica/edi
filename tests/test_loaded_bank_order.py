# SPDX-License-Identifier: BSD-3-Clause
"""The order in which the banks of one time-of-flight measurement are loaded."""

import shutil

import edi
import pytest

from tools.testing.project_fixtures import fixture_project

PLACE = '# Total flight path 42.2222m, tth {angle}deg, DIFC {difc}\n'
# The banks of a file as (number, angle, DIFC), and the numbers in the order they are kept.
FILES = {
    'highest angle first': (
        [(1, 58.3, 10398.8), (2, 152.9, 20752.1), (3, 90.0, 15000)],
        [2, 3, 1],
    ),
    'the angle outweighs DIFC': (
        [(1, 58.3, 30000), (2, 90.0, 25000), (3, 152.9, 20000)],
        [3, 2, 1],
    ),
    'one without an angle: DIFC': ([(1, 152.9, 10000), (2, 0, 20000)], [2, 1]),
    'one without either: the name': ([(10, 152.9, 20000), (2, 0, 0)], [2, 10]),
    'the same angle: as given': ([(2, 90.5, 20000), (1, 90.5, 30000)], [2, 1]),
}


@pytest.mark.parametrize(('banks', 'kept'), FILES.values(), ids=FILES)
def test_the_banks_of_a_gsas_file(tmp_path, banks, kept):
    path = tmp_path / 'sample.gsa'
    text = f'{"title":<80}\n'
    for number, angle, difc in banks:
        text += PLACE.format(angle=angle, difc=difc)
        text += f'BANK {number} 3 3 SLOG 1000 1300 0.1 0 FXYE\n'
        text += ''.join(f'{1000 + 100 * i:15.4f}{50:15.4f}{7:15.4f}\n' for i in range(3))
    path.write_text(text)
    loaded = edi.ExperimentFactory.banks_from_data_path(
        name='s', data_path=path, beam_mode='time-of-flight'
    )
    assert [bank.name.removeprefix('s_bank') for bank in loaded] == [str(k) for k in kept]


def banks(project):
    return [bank.name for bank in project.experiments['wish'].datasets[0].banks]


def test_the_banks_of_a_project_file(tmp_path):
    saved = fixture_project('pd-neut-tof_ncaf-wish-2bank_start-3')
    root = tmp_path / 'project'
    shutil.copytree(saved, root)
    # The project is saved with the lower angle first, and opening it moves nothing.
    assert banks(edi.Project.load(str(root))) == ['wish_4_7', 'wish_5_6']
    project = edi.Project.load(str(root))
    for name in ('wish_4_7', 'wish_5_6'):
        project.experiments.remove(name)
    project.experiments.add_from_edi_path(root / 'experiments/wish.edi')
    assert banks(project) == ['wish_5_6', 'wish_4_7']
