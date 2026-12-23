"""A cryspy job gives cryspy the number of atoms the site's Wyckoff letter declares."""

import re
from pathlib import Path

import edi
import gemmi
import pytest

from tests.fixtures.project_exports.powder import experiment_text, phase_text, write_project

GRID = 3_000_000  # cryspy holds a fractional coordinate as an integer number of these steps
THIRDS = {999_999: 1_000_000, 1_999_998: 2_000_000, 2_000_001: 2_000_000}


def line_segment_bank():
    bank = experiment_text(
        'neutron',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
    )
    return bank.replace(
        '_background.order\n_background.coef\n1 0 10',
        '_background.position\n_background.intensity\n1 10 530\n2 110 530',
    )


@pytest.mark.parametrize(
    ('group', 'site', 'declared', 'exports'),
    [
        # x = 0.5004 with s.u. 0.02 rounds to 0.500(20), the 3-atom position of 1/2,0,0.
        pytest.param('P m -3 m', '0.5004(200) 0 0 e', 6, None, id='rounded-onto-special'),
        # The same value with s.u. 0.002 keeps its last digit and the six atoms of x,0,0.
        pytest.param('P m -3 m', '0.5004(20) 0 0 e', 6, True, id='su-keeps-the-offset'),
        pytest.param('P n m a', '0.279 0.2500004 0.015 d', 8, None, id='close-to-the-mirror'),
        pytest.param('P n m a', '0.279 0.25 0.015 c', 4, True, id='on-the-mirror'),
    ],
)
def test_cryspy_job_keeps_the_declared_number_of_atoms(tmp_path, group, site, declared, exports):
    header, _ = phase_text(group=group).split('\nNa1 ', 1)
    source = write_project(
        tmp_path / 'native',
        structure=f'{header}\nA Si {site} 1 0.013 Uiso\n',
        experiment=line_segment_bank(),
    )
    project = edi.Project.load(source)
    atom = project.structures[0].atom_sites['A']
    assert atom.wyckoff_letter == site.split()[-1], 'Opening keeps the declared Wyckoff letter'
    assert abs(atom.fract_x.value - float(site.split('(')[0].split()[0])) < 1e-9, (
        'Opening keeps the coordinate digits that the s.u. would round away'
    )
    try:
        job = Path(project.export('cryspy', tmp_path / 'cryspy'))
    except (ValueError, RuntimeError) as error:
        message = str(error)
        assert not exports, f'A coordinate that keeps its atom count must export: {message}'
        assert re.search(r'\batom A\b', message), 'The refusal names the site'
        numbers = set(re.findall(r'(?<![\w.])\d+', message))
        reduced = {6: '3', 8: '4'}[declared]
        assert {str(declared), reduced} <= numbers, (
            'The refusal gives the declared count and the count cryspy would read'
        )
        return
    assert atoms_read(job, group) == declared, (
        'The orbit of the coordinates in the written file has the declared number of atoms'
    )


def atoms_read(job, group):
    """Count the orbit of the written tokens in exact integer steps of cryspy's grid."""
    if job.is_dir():
        job /= 'project.rcif'
    # The file starts with items outside any block, which gemmi does not read.
    text = job.read_text()
    block = gemmi.cif.read_string(text[text.index('data_') :])[0]
    row = block.find('_atom_site_', ['label', 'fract_x', 'fract_y', 'fract_z']).find_row('A')
    point = [steps(token) for token in list(row)[1:]]
    images = set()
    images.update(
        tuple(
            (
                sum(op.rot[i][j] * point[j] for j in range(3)) // op.DEN
                + op.tran[i] * GRID // op.DEN
            )
            % GRID
            for i in range(3)
        )
        for op in gemmi.SpaceGroup(group).operations()
    )
    return len(images)


def steps(token):
    count = round(float(token.split('(')[0]) * GRID)
    return THIRDS.get(count, count)
