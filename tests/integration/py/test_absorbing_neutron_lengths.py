"""A strong neutron absorber is named once, with the share of its scattering that is left out.

A calculation uses only the real part of a scattering length. The shares below come from the
published lengths b' - ib'' in fm, b''^2 over b'^2 + b''^2, not from the program: V. F. Sears,
Neutron News 3 (1992) No. 3, 26-37, and for gadolinium of the default table H. Rauch and
W. Waschkowski, Neutron Data Booklet (2003): b' = 9.5 fm. Its b'' is not in that table: it follows
from the absorption cross-section of 49700 barn at 1.798 angstrom as sigma / (2 lambda) = 13.82 fm.
"""

import json
import re

import edi
import pytest

# The table each length is published in, by the name an experiment gives it.
LENGTHS = {
    'sears1992': {
        'Cd': (4.87, 0.70),
        'Sm': (0.80, 1.65),
        'Eu': (7.22, 1.26),
        'Gd': (6.5, 13.82),
        '113Cd': (-8.0, 5.73),
        'B': (5.30, 0.213),
        'La': (8.24, 0),
    },
    'rauch2003ext': {'Gd': (9.5, 49700 / (2 * 1.798) / 1000)},
}


def share(atom, table='sears1992'):
    real, imaginary = LENGTHS[table][atom]
    return 100 * imaginary**2 / (real**2 + imaginary**2)


def named(text):
    """The atoms a sentence or a report row gives a share of, with the share."""
    found = re.findall(r'(\d+) % for (\w+)', text) or [
        (share, atom) for atom, share in re.findall(r'(\w+) \((\d+) %', text)
    ]
    shares = {atom: int(share) for share, atom in found}
    assert len(shares) == len(found), 'No atom is named twice'
    return shares


def published(atoms, table='sears1992'):
    """The shares from the published lengths, shown in whole percent."""
    return pytest.approx({atom: share(atom, table) for atom in atoms}, abs=1)


def write_project(
    root, atoms, *, probe='neutron', declared=None, table='sears1992', method='rietveld'
):
    """One cubic phase with an atom of each type, and one pattern to calculate."""
    for folder in ('structures', 'experiments'):
        (root / folder).mkdir(parents=True)
    (root / 'project.edi').write_text('_edi.schema_version 3\n_metadata.name absorber\n')
    own = ''.join(f'{atom} {length}\n' for atom, length in (declared or {}).items())
    (root / 'structures/phase.edi').write_text(
        f'data_phase\n_edi.schema_version 3\n_structure.calc_method {method}\n'
        '_cell.length_a 5\n_cell.length_b 5\n_cell.length_c 5\n'
        '_cell.angle_alpha 90\n_cell.angle_beta 90\n_cell.angle_gamma 90\n'
        '_space_group.name_h_m "P 1"\n'
        'loop_\n_atom_site.id\n_atom_site.type_symbol\n_atom_site.wyckoff_letter\n'
        '_atom_site.adp_type\n_atom_site.fract_x\n_atom_site.fract_y\n_atom_site.fract_z\n'
        '_atom_site.occupancy\n_atom_site.adp_iso\n'
        + ''.join(
            f'X{number} {atom} a Biso 0.{number} 0.2 0.3 1 0.5\n'
            for number, atom in enumerate(atoms, start=1)
        )
        + (own and 'loop_\n_scattering_length.type_symbol\n_scattering_length.length_fm\n' + own)
    )
    source = f'neutron_scattering_length {table}' if probe == 'neutron' and table else ''
    (root / 'experiments/pattern.edi').write_text(
        'data_pattern\n_edi.schema_version 6\n_calculator.type crysta\n'
        '_experiment_type.sample_form powder\n_experiment_type.beam_mode "constant wavelength"\n'
        f'_experiment_type.radiation_probe {probe}\n_experiment_type.scattering_type bragg\n'
        + (source and f'_scattering_source.{source}\n')
        + '_peak_profile.function cwl_tch_pseudo_voigt\n_instrument_profile.broad_gauss_u 0\n'
        '_instrument_profile.broad_gauss_v 0\n_instrument_profile.broad_gauss_w 0.1\n'
        '_instrument_profile.broad_lorentz_x 0\n_instrument_profile.broad_lorentz_y 0\n'
        '_instrument.setup_wavelength 1.5\n_instrument.calib_twotheta_offset 0\n'
        '_peak_profile.cutoff_widths 5\n'
        'loop_\n_linked_structure.structure_id\n_linked_structure.scale\nphase 1\n'
        '_data_range.two_theta_min 20\n_data_range.two_theta_max 60\n'
        '_data_range.two_theta_step 0.1\n'
    )
    return root


@pytest.fixture
def told(capfd):
    """What the action warns of a scattering length, and its result."""

    def run(action):
        capfd.readouterr()
        result = action()
        lines = capfd.readouterr().err.splitlines()
        return [line for line in lines if 'scattering length' in line], result

    return run


def source_rows(project):
    """The report's rows of Scattering source, by their label."""
    model = json.loads(project.report.model().to_json())
    return {
        row['label']: row['text']
        for experiment in model['experiments']
        for category in experiment['categories']
        if category['id'] == 'scattering_source'
        for row in category['rows']
    }


def report_shares(project):
    """The atoms and shares in the report's row of the part that is not used."""
    texts = [text for label, text in source_rows(project).items() if 'maginary' in label]
    return named(', '.join(texts))


@pytest.mark.parametrize(
    'atoms', [('Cd', 'La'), ('Gd',), ('113Cd',), ('Gd', 'Cd'), ('Sm', 'Eu', 'B')], ids='-'.join
)
def test_an_absorber_is_named_once_with_its_share(told, tmp_path, atoms):
    absorbers = [atom for atom in atoms if share(atom) >= 1]
    notes, project = told(lambda: edi.Project.load(write_project(tmp_path / 'project', atoms)))
    assert len(notes) == 1, f'All absorbers are named in one sentence at the opening: {notes}'
    assert named(notes[0]) == published(absorbers), 'Each has the published share, and no other'
    for _ in range(2):
        again, _ = told(project.calculate)
        assert not again, 'A calculation does not say it again'
    assert report_shares(project) == published(absorbers), 'The report gives the same shares'


@pytest.mark.parametrize('table', ['rauch2003ext', ''], ids=['by-name', 'by-default'])
def test_the_share_is_of_the_table_the_experiment_uses(told, tmp_path, table):
    path = write_project(tmp_path / 'project', ('Gd',), table=table)
    notes, _ = told(lambda: edi.Project.load(path))
    assert len(notes) == 1, f'The absorber is named: {notes}'
    assert named(notes[0]) == published(['Gd'], 'rauch2003ext'), (
        'The share is of the Neutron Data Booklet length, not of the one of Sears'
    )


@pytest.mark.parametrize(
    ('atoms', 'options'),
    [
        (('B', 'La'), {}),
        (('Cd',), {'probe': 'xray'}),
        (('Cd',), {'declared': {'Cd': 4.9}, 'table': ''}),
        (('Gd3+',), {'declared': {'Gd': 6.5}, 'table': ''}),
        (('Cd',), {'method': 'le_bail'}),
        (('Cd',), {'method': 'pawley'}),
    ],
    ids=['weak-absorber', 'x-rays', 'own-length', 'own-length-of-an-ion', 'le-bail', 'pawley'],
)
def test_nothing_is_said_where_nothing_that_matters_is_left_out(told, tmp_path, atoms, options):
    notes, project = told(
        lambda: edi.Project.load(write_project(tmp_path / 'project', atoms, **options))
    )
    notes += told(project.calculate)[0]
    assert not notes, f'No atom is named: {notes}'
    assert not report_shares(project), 'The report has no such row'


def test_an_extracted_phase_does_not_silence_a_calculated_one(told, tmp_path):
    root = write_project(tmp_path / 'project', ('Gd',), method='le_bail')
    phase = (root / 'structures/phase.edi').read_text()
    second = phase.replace('data_phase', 'data_second').replace('le_bail', 'rietveld')
    (root / 'structures/second.edi').write_text(second)
    pattern = root / 'experiments/pattern.edi'
    text = pattern.read_text()
    assert text.count('\nphase 1\n') == 1, 'The pattern links one phase'
    pattern.write_text(text.replace('\nphase 1\n', '\nphase 1\nsecond 1\n'))
    notes, project = told(lambda: edi.Project.load(root))
    assert len(notes) == 1, f'The atom of the calculated phase is named: {notes}'
    assert named(notes[0]) == published(['Gd']), 'It has the published share'
    assert report_shares(project) == published(['Gd']), 'The report names it too'


def test_nothing_is_said_where_one_of_two_absorbers_has_its_own_length(told, tmp_path):
    # Own lengths replace the table for the whole structure, so the other atom has none at all.
    root = write_project(tmp_path / 'project', ('Cd', 'Gd'), declared={'Cd': 4.9}, table='')
    notes, project = told(lambda: edi.Project.load(root))
    assert not notes, f'No share of a table is named: {notes}'
    with pytest.raises(RuntimeError, match='Gd'):
        project.calculate()


def test_an_absorber_set_later_is_named_by_the_next_calculation(told, tmp_path):
    notes, project = told(lambda: edi.Project.load(write_project(tmp_path / 'p', ('La', 'B'))))
    assert not notes, 'The project opens without an absorber'
    project.structures['phase'].atom_sites['X1'].type_symbol = 'Gd'
    notes, _ = told(project.calculate)
    assert len(notes) == 1, 'The first calculation with the absorber says so once'
    assert named(notes[0]) == published(['Gd']), 'It names the atom with its published share'
    assert not told(project.calculate)[0], 'The next calculation does not repeat it'
