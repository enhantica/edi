"""What the constraints of a GSAS-II project become in the imported project.

The job is the committed two-site P 2/m project. Each test turns on refine flags and adds
constraint rows as GSAS-II stores them, so the expected flags follow from the rows by hand.
"""

from __future__ import annotations

import gzip
import pickle  # noqa: S403 - trusted committed GSAS-II fixture
import re
import sys
from io import BytesIO
from itertools import starmap
from pathlib import Path
from types import ModuleType

import edi
import pytest

FIXTURES = Path(__file__).resolve().parents[2] / 'fixtures'
JOB = FIXTURES / 'sample_broadening' / 'gsas' / 'cw-uniaxial-isotropic-0.5.gpx.gz'


def _places(phase, pattern):
    """The phase, histogram and atom ids of each place a constraint can name."""
    own = phase['ranId']
    measured = pattern[0][1][0]['ranId']
    sites = {atom[0]: atom[-1] for atom in phase['Atoms']}
    return {
        'Ca1': (own, None, sites['Ca1']),
        'O1': (own, None, sites['O1']),
        'phase': (own, None, None),
        'link': (own, measured, None),
        'pattern': (None, measured, None),
        'unknown site': (own, None, 1),
        'unknown phase': (1, None, None),
        'unknown pattern': (None, 1, None),
        'site alone': (None, None, sites['Ca1']),
    }


def _load(tmp_path, monkeypatch, rows, *, scope='Phase', edit=None):
    """Load the job with `rows`, each (kind, (multiplier, name, place), ...), under `scope`."""
    module = ModuleType('GSASIIobj')
    module.G2VarObj = type('G2VarObj', (), {'__module__': 'GSASIIobj'})
    monkeypatch.setitem(sys.modules, 'GSASIIobj', module)
    source = BytesIO(gzip.decompress(JOB.read_bytes()))
    blocks = {}
    while source.tell() < len(source.getbuffer()):
        block = pickle.load(source)  # noqa: S301 - committed GPX from the pinned generator
        blocks[block[0][0]] = block
    phase = blocks['Phases'][1][1]
    pattern = blocks['PWDR pattern']
    if edit is not None:
        edit(phase, dict(pattern[1:]))
    places = _places(phase, pattern)

    def term(multiplier, name, place):
        variable = module.G2VarObj()
        variable.phase, variable.histogram, variable.atom = places[place]
        variable.name = name
        return [multiplier, variable]

    blocks['Constraints'][0][1][scope] = [
        [*starmap(term, terms), None, None, kind] for kind, *terms in rows
    ]
    path = tmp_path / 'job.gpx'
    with path.open('wb') as target:
        for block in blocks.values():
            pickle.dump(block, target, protocol=1)
    return edi.Project.load(path)


def _site_flags(**flags):
    def edit(phase, _sections):
        for atom in phase['Atoms']:
            atom[2] = flags.get(atom[0], '')

    return edit


def _sites(project):
    return {atom.id: atom for atom in project.structures[0].atom_sites}


def test_gsas_equivalence_scales_the_second_occupancy_from_the_first(tmp_path, monkeypatch):
    rows = [('e', (1.0, 'Afrac', 'Ca1'), (2.0, 'Afrac', 'O1'))]
    project = _load(tmp_path, monkeypatch, rows, edit=_site_flags(Ca1='F', O1='F'))
    sites = _sites(project)
    # 1 x occupancy(Ca1) = 2 x occupancy(O1), and Ca1 is fully occupied.
    assert sites['O1'].occupancy.value == pytest.approx(0.5, rel=1e-12), (
        'The multipliers of the equivalence give the second occupancy'
    )
    assert sites['Ca1'].occupancy.free is True, 'The first value of an equivalence stays refined'
    assert sites['O1'].occupancy.free is False, 'The second value follows the first'
    aliases = {alias.parameter_unique_name: alias.id for alias in project.analysis.aliases}
    block = project.structures[0].name
    leader = aliases[f'{block}.atom_site.Ca1.occupancy']
    follower = aliases[f'{block}.atom_site.O1.occupancy']
    (relation,) = project.analysis.constraints
    assert relation.expression == f'{follower} = 0.5 * {leader}', (
        'The occupancy tie is a half-scale relation with no offset'
    )


def test_gsas_equal_displacements_stay_one_refined_value(tmp_path, monkeypatch):
    def edit(phase, _sections):
        for atom in phase['Atoms']:
            atom[2] = 'U'
            atom[10] = 0.007

    rows = [('e', (1.0, 'AUiso', 'Ca1'), (1.0, 'AUiso', 'O1'))]
    project = _load(tmp_path, monkeypatch, rows, edit=edit)
    sites = _sites(project)
    assert sites['Ca1'].adp_iso.free is True, 'The first displacement stays refined'
    assert sites['O1'].adp_iso.free is False, 'The second displacement follows the first'
    aliases = {alias.parameter_unique_name: alias.id for alias in project.analysis.aliases}
    block = project.structures[0].name
    leader = aliases[f'{block}.atom_site.Ca1.adp_iso']
    follower = aliases[f'{block}.atom_site.O1.adp_iso']
    (relation,) = project.analysis.constraints
    assert relation.expression == f'{follower} = {leader}', (
        'An equality of displacements needs only the two alias names'
    )


@pytest.mark.parametrize(
    ('rows', 'flags', 'free'),
    [
        ([('h', (1.0, 'Afrac', 'Ca1'))], {'Ca1': 'F', 'O1': 'F'}, {'O1'}),
        # GSAS-II drops an equivalence that names a value it does not refine and holds the rest.
        (
            [('e', (1.0, 'Afrac', 'Ca1'), (1.0, 'Afrac', 'O1'))],
            {'Ca1': 'F', 'O1': ''},
            set(),
        ),
        (
            [
                ('h', (1.0, 'Afrac', 'O1')),
                ('e', (1.0, 'Afrac', 'Ca1'), (1.0, 'Afrac', 'O1')),
            ],
            {'Ca1': 'F', 'O1': 'F'},
            set(),
        ),
    ],
    ids=['hold', 'equivalence-with-a-fixed-value', 'equivalence-with-a-held-value'],
)
def test_gsas_held_occupancies_are_fixed_without_a_relation(
    tmp_path, monkeypatch, rows, flags, free
):
    project = _load(tmp_path, monkeypatch, rows, edit=_site_flags(**flags))
    refined = {label for label, site in _sites(project).items() if site.occupancy.free}
    assert refined == free, 'Only the occupancies GSAS-II still varies are refined'
    assert len(project.analysis.constraints) == 0, 'A held value needs no relation'


def test_gsas_holds_on_every_coordinate_fix_the_position(tmp_path, monkeypatch):
    rows = [('h', (1.0, name, 'Ca1')) for name in ('dAx', 'dAy', 'dAz')]
    sites = _sites(_load(tmp_path, monkeypatch, rows, edit=_site_flags(Ca1='X', O1='X')))
    for axis in 'xyz':
        assert getattr(sites['Ca1'], f'fract_{axis}').free is False, 'The held site is fixed'
        assert getattr(sites['O1'], f'fract_{axis}').free is True, 'The other site is refined'


@pytest.mark.parametrize(
    ('names', 'free'),
    [
        # In 2/m with b unique GSAS-II varies A0, A1, A2 and A4, so A3 is never in its fit.
        (('A0', 'A1', 'A2', 'A4'), False),
        (('A3',), True),
    ],
    ids=['every-term', 'a-term-symmetry-fixes'],
)
def test_gsas_cell_holds_follow_the_laue_class(tmp_path, monkeypatch, names, free):
    def edit(phase, _sections):
        phase['General']['Cell'][0] = True

    rows = [('h', (1.0, name, 'phase')) for name in names]
    cell = _load(tmp_path, monkeypatch, rows, edit=edit).structures[0].cell
    for key in ('length_a', 'length_b', 'length_c', 'angle_beta'):
        assert getattr(cell, key).free is free, 'The cell is refined unless every term is held'


@pytest.mark.parametrize('place', ['pattern', 'link'])
@pytest.mark.parametrize('held', [False, True], ids=['refined', 'held'])
def test_gsas_scale_hold_clears_the_flag_of_its_own_scale(tmp_path, monkeypatch, place, held):
    def edit(phase, sections):
        holder = {
            'pattern': sections['Sample Parameters'],
            'link': phase['Histograms']['PWDR pattern'],
        }[place]
        holder['Scale'][1] = True

    rows = [('h', (1.0, 'Scale', place))] if held else []
    project = _load(tmp_path, monkeypatch, rows, scope='HAP', edit=edit)
    scale = project.experiments[0].linked_structures[0].scale
    assert scale.free is not held, 'A refined scale is fixed by its hold and by nothing else'


@pytest.mark.parametrize(
    ('name', 'place'),
    [
        ('Absorption', 'pattern'),
        ('Polariz.', 'pattern'),
        ('BF mult', 'pattern'),
        # The background has three coefficients, Back;0 to Back;2.
        ('Back;3', 'pattern'),
        ('Extinction', 'link'),
        ('BabA', 'link'),
        ('MD', 'link'),
    ],
)
def test_gsas_hold_on_a_value_outside_the_fit_changes_nothing(tmp_path, monkeypatch, name, place):
    def edit(phase, sections):
        _site_flags(Ca1='F')(phase, sections)
        sections['Background'][0][1] = True

    rows = [('h', (1.0, name, place))]
    project = _load(tmp_path, monkeypatch, rows, scope='Hist', edit=edit)
    assert _sites(project)['Ca1'].occupancy.free is True, 'The refined occupancy stays refined'
    assert len(project.analysis.constraints) == 0, 'The hold leaves no relation'


@pytest.mark.parametrize(
    ('scope', 'rows', 'message'),
    [
        ('Global', [('h', (1.0, 'Afrac', 'Ca1'))], 'unsupported GSAS-II Global constraints'),
        (
            'Phase',
            [('c', (1.0, 'Afrac', 'Ca1'), (1.0, 'Afrac', 'O1'))],
            'unsupported GSAS-II constraint type',
        ),
        ('Phase', [('h', (0.0, 'Afrac', 'Ca1'))], 'invalid GSAS-II constraint multiplier'),
        ('Phase', [('h', (1.0, 'Afrac', 'unknown site'))], 'unresolved GSAS-II constraint site'),
        ('Phase', [('h', (1.0, 'A0', 'unknown phase'))], 'constraint names an unknown phase'),
        ('Hist', [('h', (1.0, 'U', 'unknown pattern'))], 'names an unknown histogram'),
        ('Phase', [('h', (1.0, 'Afrac', 'site alone'))], 'names a site without its phase'),
        ('Phase', [('h', (1.0, 'AMx', 'Ca1'))], 'names a moment of a nuclear phase'),
        (
            'Phase',
            [('e', (1.0, 'Afrac', 'Ca1'), (1.0, 'Afrac', 'Ca1'))],
            'a GSAS-II equivalence names Afrac twice',
        ),
    ],
    ids=[
        'group',
        'kind',
        'multiplier',
        'site',
        'phase',
        'histogram',
        'site-without-phase',
        'moment',
        'repeated-value',
    ],
)
def test_gsas_constraint_rows_that_cannot_be_read_are_refused(
    tmp_path, monkeypatch, scope, rows, message
):
    with pytest.raises(edi.IoError, match=re.escape(message)):
        _load(tmp_path, monkeypatch, rows, scope=scope)


def _refine_all(phase, sections):
    phase['General']['Cell'][0] = True
    for atom in phase['Atoms']:
        atom[2] = 'FXU'
    sections['Background'][0][1] = True


def _joined_coordinates(phase, sections):
    _refine_all(phase, sections)
    # GSAS-II's own table joins x and y for this stored site code, y following x.
    phase['Atoms'][0][phase['General']['AtomPtrs'][2]] = 'm(+-0)'


@pytest.mark.parametrize(
    ('rows', 'edit', 'message'),
    [
        (
            [
                ('e', (1.0, 'Afrac', 'Ca1'), (1.0, 'Afrac', 'O1')),
                ('e', (1.0, 'AUiso', 'Ca1'), (1.0, 'Afrac', 'O1')),
            ],
            _refine_all,
            'GSAS-II equivalences overlap on Afrac',
        ),
        (
            [('e', (1.0, 'dAy', 'Ca1'), (1.0, 'dAy', 'O1'))],
            _joined_coordinates,
            "a GSAS-II equivalence on dAy overlaps GSAS-II's own symmetry equivalence",
        ),
        (
            [('h', (1.0, 'dAx', 'Ca1'))],
            _refine_all,
            'GSAS-II holds dAx of the site Ca1 but refines dAy',
        ),
        ([('h', (1.0, 'A1', 'phase'))], _refine_all, 'GSAS-II holds A1 but refines A0'),
        (
            [('h', (1.0, 'Back;2', 'pattern'))],
            _refine_all,
            'constraint on Back;2 is not read: GSAS-II refines it',
        ),
        (
            [('h', (1.0, 'D11', 'link'))],
            _refine_all,
            'constraint on D11 is not read: EasyDiffraction has no value for it',
        ),
    ],
    ids=['two-sources', 'symmetry', 'one-coordinate', 'one-cell-term', 'background', 'strain'],
)
def test_gsas_constraints_without_an_exact_form_are_refused(
    tmp_path, monkeypatch, rows, edit, message
):
    with pytest.raises(edi.IoError, match=re.escape(message)):
        _load(tmp_path, monkeypatch, rows, edit=edit)
