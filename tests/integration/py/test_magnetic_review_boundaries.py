"""Magnetic fit and input boundaries against grammar and differential invariants."""

import re
import warnings
from fractions import Fraction

import edi as api
import gemmi
import numpy as np
import pytest

from tests.fixtures.magnetic_pnma import commensurate as cases
from tests.fixtures.magnetic_pnma import reference as ref
from tests.fixtures.magnetic_pnma.parent_setting import (
    child_document,
    doubled_c_child,
    quotient_child,
)


def project(root, text=None):
    return api.Project.load(ref.project(root, text))


@pytest.mark.parametrize('route', ['factory', 'project'])
@pytest.mark.parametrize('loop', ['operation', 'centering'])
@pytest.mark.parametrize('token', ['x+1/2*x', 'x+0junk', 'x+1/0', 'x+nan', 'x+1/2junk'])
def test_complete_operator_grammar_refuses(tmp_path, route, loop, token):
    text = cases.structure()
    tag = '_space_group_symop_magn_' + loop + '.xyz\n1 x,y,z,+1\n'
    text = text.replace(tag, tag + '2 ' + token + ',y,z,+1\n')
    reader = (
        (lambda: api.StructureFactory.from_cif_str(text))
        if route == 'factory'
        else (lambda: project(tmp_path / 'input', text))
    )
    with pytest.raises((ValueError, RuntimeError)):
        reader()


@pytest.mark.parametrize('mode', ['j0', 'dipole', 'beyond_dipole'])
@pytest.mark.parametrize('order', [2, 4, 6])
@pytest.mark.parametrize('route', ['assignment', 'load'])
def test_radial_free_boundary_agrees_with_active_terms(tmp_path, mode, order, route):
    text = cases.structure()
    text = text.replace(
        '_magnetic_form_factor.j2_coefficient\nCo Co2+ 0',
        '_magnetic_form_factor.j2_coefficient\n_magnetic_form_factor.approximation\n'
        '_magnetic_form_factor.j4_coefficient\n_magnetic_form_factor.j6_coefficient\n'
        'Co Co2+ '
        + ('0()' if route == 'load' and order == 2 else '0')
        + ' '
        + mode
        + ' '
        + ('0()' if route == 'load' and order == 4 else '0')
        + ' '
        + ('0()' if route == 'load' and order == 6 else '0'),
    )
    p = project(tmp_path / 'input', text)
    coefficient = getattr(p.structure.magnetic_form_factor[0], f'j{order}_coefficient')
    allowed = (mode == 'dipole' and order == 2) or (mode == 'beyond_dipole' and order in {2, 4})
    if route == 'assignment':
        if allowed:
            coefficient.free = True
        else:
            with pytest.raises(
                ValueError, match=r'(?i)fit|coefficient|radial|approximation|capability'
            ):
                coefficient.free = True
    assert coefficient.free == allowed, (
        'Only active radial terms with a tabulated Co2+ integral enter the free set'
    )
    assert coefficient.value == 0, 'Eligibility checks preserve the supplied coefficient'
    if allowed:
        p.analysis.fit()


@pytest.mark.parametrize('family', ['moment', 'coefficient', 'within', 'across'])
def test_multiphase_magnetic_correspondence_and_relations(tmp_path, family):
    root = ref.project(tmp_path / 'input')
    (root / 'structures/other.edi').write_text(
        (root / 'structures/cosio.edi').read_text().replace('data_cosio', 'data_other')
    )
    bank = root / 'experiments/d20.edi'
    bank.write_text(bank.read_text().replace('cosio 1.817226', 'cosio 1.817226\nother .7'))
    p = api.Project.load(root)
    first = p.structures['cosio']
    second = p.structures['other']
    source = (
        first.magnetic_form_factor[0].j2_coefficient
        if family == 'coefficient'
        else first.atom_site_moment[0].crystalaxis_y
    )
    source.free = True
    if family in {'within', 'across'}:
        target_structure = first if family == 'within' else second
        target = target_structure.atom_site_moment[1].crystalaxis_y
        p.analysis.aliases.create(id='a', param=source)
        p.analysis.aliases.create(id='b', param=target)
        p.analysis.constraints.create(expression='b = 2*a + .17')
    p.analysis.fit()
    assert np.isfinite(source.value), (
        'Both magnetic families retain their phase-owned fit counterpart'
    )
    if family in {'within', 'across'}:
        assert target.value == pytest.approx(2 * source.value + 0.17, abs=1e-10), (
            'Within and across-phase magnetic dependents follow the declared affine relation'
        )


def assert_declared_site_start(root, fixed_site):
    # ADR-0109 supplies the start from its table. The native info diagnostic
    # is not a Python warning: observe the applied value before any descent step.
    started = api.Project.load(root)
    cancelled = started.analysis.fit(should_cancel=lambda: True)
    assert cancelled.status.name == 'CANCELLED' and cancelled.iterations == 0, (
        'The startup witness cancels before any magnetic descent iteration'
    )
    moment = started.structure.atom_site_moment[0]
    assert moment.crystalaxis_x.value == 1, (
        'ADR-0109 every all-free-zero site starts its free component at exactly one Bohr magneton'
    )
    assert (moment.crystalaxis_y.value, moment.crystalaxis_z.value) == (
        (1.3, -0.4) if fixed_site == 'same' else (0, 0)
    ), 'The site start preserves both supplied fixed sibling components'
    if fixed_site != 'same':
        fixed = started.structure.atom_site_moment[1]
        assert (
            fixed.crystalaxis_x.value,
            fixed.crystalaxis_y.value,
            fixed.crystalaxis_z.value,
        ) == ((0.5 * 1 + 0.7 if fixed_site == 'dependent' else 0.7), 1.3, -0.4), (
            'The applied start preserves fixed interference and the declared affine dependent'
        )


@pytest.mark.parametrize('fixed_site', ['same', 'other', 'dependent'])
def test_partial_zero_uses_ordinary_local_covariance(tmp_path, fixed_site, capfd):  # noqa: PLR0914 — explicit differential witness
    text = cases.structure(gamma=75, moment='0 1.3 -0.4' if fixed_site == 'same' else '0 0 0')
    if fixed_site in {'other', 'dependent'}:
        text = text.replace(
            'A Co a 0 0 0 1 .17 Biso', 'A Co a 0 0 0 1 .17 Biso\nB Co a .13 .21 .32 1 .17 Biso'
        )
        text += 'B .7 1.3 -.4\n'
    p = project(tmp_path / 'input', text)
    free = p.structure.atom_site_moment[0].crystalaxis_x
    free.free = True
    if fixed_site == 'dependent':
        p.analysis.aliases.create(id='a', param=free)
        p.analysis.aliases.create(id='b', param=p.structure.atom_site_moment[1].crystalaxis_x)
        p.analysis.constraints.create(expression='b = .5*a + .7')
    p.analysis.calculate()
    baseline = np.asarray(p.experiment.data.intensity_calc).copy()
    step = 1e-5
    profiles = []
    for value in (step, -step, 1):
        free.value = value
        p.analysis.calculate()
        profiles.append(np.asarray(p.experiment.data.intensity_calc).copy())
    selected = np.isfinite(baseline) & np.all(np.isfinite(profiles), axis=0)
    grid = np.asarray(p.experiment.data.two_theta)[selected]
    baseline = baseline[selected]
    profiles = [values[selected] for values in profiles]
    derivative = (profiles[0] - profiles[1]) / (2 * step)
    quadratic = profiles[2] - baseline - derivative
    assert np.linalg.norm(derivative) > 1e-6, (
        'Fixed transverse amplitudes give a nonzero interference derivative at the free zero'
    )
    # I(t)=I(0)+L*t+Q*t², so the central difference is exactly L.
    noise = np.sin(np.arange(len(baseline)))
    basis = np.column_stack([derivative, quadratic])
    noise -= basis @ np.linalg.lstsq(basis, noise, rcond=None)[0]
    free.value = 0
    root = tmp_path / 'measured'
    p.save_as(root)
    bank = root / 'experiments/d20.edi'
    original = bank.read_text()
    start = original.index('loop_\n_data.')
    bank.write_text(
        original[:start]
        + 'loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n'
        + ''.join(f'{x:.16g} {y:.16g} 1\n' for x, y in zip(grid, baseline + noise, strict=True))
    )
    assert_declared_site_start(root, fixed_site)
    p = api.Project.load(root)
    free = p.structure.atom_site_moment[0].crystalaxis_x
    capfd.readouterr()
    p.analysis.fit()
    assert abs(free.value) < 2e-4, (
        'An orthogonal residual keeps the stationary free component at zero'
    )
    expected = np.linalg.norm(noise) / np.sqrt(len(noise) - 1) / np.linalg.norm(derivative)
    assert free.uncertainty == pytest.approx(expected, rel=2e-3), (
        'A partial-zero state uses the ordinary inverse local Fisher information, not an M² bound'
    )


def parent_identity_structure(kind, dialect):
    """Author the P1 parent of the closed-form period-two signed translation."""
    text = cases.structure(**cases.VALID['anti-translation-in-centring']).replace(
        'A Co a 0 0 0', 'A Co a .094061728 .23 .31'
    )
    if dialect == 'magcif':
        text = cases.magnetic_cif(text)
    if kind == 'absent':
        return text
    # The child transform doubles a, so the exact parent x is twice the child x.
    parent = """data_parent_identity
_edi.schema_version 3
_space_group.name_h_m 'P 1'
_space_group.it_number 1
_cell.length_a 4
_cell.length_b 5
_cell.length_c 6
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
A Co a .188123456 .23 .31 1 .17
"""
    transform = '3a,b,c;0,0,0' if kind == 'wrong-transform' else '2a,b,c;0,0,0'
    if kind == 'different-parent':
        parent = parent.replace('.188123456', '.288123456')
    elif kind == 'two-blocks':
        parent += parent.replace('data_parent_identity', 'data_extra_parent')
    elif kind == 'bad-site':
        parent = parent.replace('.188123456', 'unreadable')
    elif kind == 'wrong-group':
        parent = (
            parent
            .replace("'P 1'", "'P -1'")
            .replace('_space_group.it_number 1', '_space_group.it_number 2')
            .replace('A Co a', 'A Co i')
        )
    field = f'_edi_parent_identity.record\n;\n{transform}\n{parent};\n'
    return text + (2 * field if kind == 'duplicate-record' else field)


@pytest.mark.parametrize('route', ['factory-text', 'factory-path', 'project'])
@pytest.mark.parametrize('dialect', ['native', 'magcif'])
def test_load_validates_the_embedded_parent_document(tmp_path, route, dialect):
    def read(kind):
        source = parent_identity_structure(kind, dialect)
        if route == 'factory-text':
            return api.StructureFactory.from_cif_str(source)
        if route == 'factory-path':
            path = tmp_path / (kind + ('.mcif' if dialect == 'magcif' else '.edi'))
            path.write_text(source)
            return api.StructureFactory.from_cif_path(path)
        return project(tmp_path / kind, source).structure

    for kind in ('absent', 'valid', 'different-parent'):
        assert len(read(kind).atom_sites) == 1, (
            f'Optional or well-formed parent records remain loadable: {kind}'
        )

    if route == 'project':
        retained = project(tmp_path / 'recorded', parent_identity_structure('valid', dialect))
        destination = tmp_path / 'retained'
        retained.save_as(destination)
        written = (destination / 'structures/cosio.edi').read_text()
        assert '_edi_parent_identity.record' in written, (
            'The valid parent record is actually read and saved within the magnetic child'
        )
        assert '.188123456' in written, (
            'The saved record retains the independent parent coordinate'
        )

    problems = []
    for kind in ('two-blocks', 'bad-site', 'wrong-transform', 'wrong-group', 'duplicate-record'):
        try:
            read(kind)
        except (ValueError, RuntimeError) as error:
            message = str(error).lower()
            if 'parent' not in message or not any(
                word in message for word in ('record', 'identity', 'snapshot')
            ):
                problems.append((kind, message))
        else:
            problems.append((kind, 'admitted'))
    assert problems == [], 'Load identifies invalid embedded parent records: ' + str(problems)


@pytest.mark.parametrize('uncertain', [False, True], ids=['fixed', 'uncertain'])
def test_crystal_cif_bridge_preserves_known_parent_values(uncertain):
    coordinate, occupancy, length = 0.188123456, 0.812345678, 4.123456789
    suffix = '(37)' if uncertain else ''
    source = f"""data_recorded_crystal
_cell_length_a {length}{suffix}
_cell_length_b 5
_cell_length_c 6
_cell_angle_alpha 90
_cell_angle_beta 90
_cell_angle_gamma 90
_space_group_name_H-M_alt 'P 1'
loop_
_atom_site_label
_atom_site_type_symbol
_atom_site_fract_x
_atom_site_fract_y
_atom_site_fract_z
_atom_site_occupancy
_atom_site_B_iso_or_equiv
Fe1 Fe {coordinate}{suffix} .23 .31 {occupancy}{suffix} .2
"""
    with warnings.catch_warnings(record=True) as captured:
        warnings.simplefilter('always', UserWarning)
        parent = api.StructureFactory.from_cif_str(source)
    notices = [str(item.message) for item in captured]
    if uncertain:
        assert len(notices) == 1 and 'published s.u.' in notices[0], (
            'Import names the uncertainties it discards when it fixes the supplied model'
        )
        assert all(
            field in notices[0]
            for field in ('_cell_length_a', '_atom_site_fract_x', '_atom_site_occupancy')
        ), 'The import names each supplied uncertainty that it cannot carry'
    else:
        assert notices == [], (
            'A fixed value kept at its authored precision needs no rounding notice'
        )
    iron = parent.atom_sites[0]
    assert (iron.fract_x.value, iron.occupancy.value, parent.cell.length_a.value) == (
        coordinate,
        occupancy,
        length,
    ), 'The Crystal CIF bridge keeps the exact authored sites and parent cell'
    assert all(
        parameter.uncertainty is None and not parameter.free
        for parameter in (iron.fract_x, iron.occupancy, parent.cell.length_a)
    ), 'Imported CIF values start fixed and do not claim a fitted uncertainty'


def test_report_bridge_keeps_ionic_crystal_site_type(tmp_path):
    parent_text = """data_ion
_edi.schema_version 3
_space_group.name_h_m 'P 1'
_cell.length_a 4
_cell.length_b 5
_cell.length_c 6
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Fe1 Fe3+ a .188123456 .23 .31 1 .17 Biso
"""
    parent = api.StructureFactory.from_cif_str(parent_text)
    assert parent.atom_sites[0].type_symbol == 'Fe3+', (
        'The independently authored native Crystal retains the ionic scattering key'
    )
    model = api.Project(name='ionic')
    model.structures.add(parent)
    path = tmp_path / 'ionic.cif'
    model.report.save_cif(path)
    crystal = gemmi.cif.read_file(str(path)).find_block('ion')
    assert crystal is not None, 'The actual report contains the original Crystal block'
    site_types = list(crystal.find_values('_atom_site_type_symbol')) or list(
        crystal.find_values('_atom_site.type_symbol')
    )
    assert [gemmi.cif.as_string(value) for value in site_types] == ['Fe3+'], (
        'Gemmi reads the independently authored ionic type in the actual report'
    )
    path.write_text(crystal.as_string())
    reopened = (
        api.StructureFactory.from_cif_str(crystal.as_string()),
        api.StructureFactory.from_cif_path(path),
    )
    assert [loaded.atom_sites[0].type_symbol for loaded in reopened] == ['Fe3+', 'Fe3+'], (
        'The public CIF bridge preserves the same ionic type through text and path'
    )


def read_recorded_child(tmp_path, source, route, *, native=False):
    if route == 'text':
        return api.StructureFactory.from_cif_str(source)
    if route == 'project':
        return project(tmp_path, source).structure
    tmp_path.mkdir(parents=True, exist_ok=True)
    path = tmp_path / ('child.edi' if native else 'child.mcif')
    path.write_text(source)
    return api.StructureFactory.from_cif_path(path)


@pytest.mark.parametrize('route', ['text', 'path', 'project'])
@pytest.mark.parametrize(
    'parent', ['centred-numeric', 'centred-named', 'centred-recordless', 'primitive']
)
@pytest.mark.parametrize('written', [True, False], ids=['written', 'inferred'])
def test_signed_child_infers_the_parent_reciprocal_class(tmp_path, route, parent, written):

    centred = parent.startswith('centred')
    target = (0, 0, 1) if centred else (Fraction(1, 2), 0, 0)
    child = read_recorded_child(
        tmp_path / str(written),
        child_document(parent, written=written),
        route,
    )
    waves = list(child.parent_propagation_vector.values())
    assert len(waves) == 1, 'The signed translations specify exactly one reciprocal class'
    wave = tuple(Fraction(component) for component in waves[0].kxkykz.split(','))
    difference = tuple(a - b for a, b in zip(wave, target, strict=True))
    assert all(x.denominator == 1 for x in difference), (
        'The wave is equivalent on the child lattice'
    )
    phase = sum(wave) / 2 if centred else wave[0]
    assert phase % 1 == Fraction(1, 2), (
        'The reversing translation has phase -1 and cannot be identified with Gamma'
    )


@pytest.mark.parametrize('route', ['text', 'path', 'project'])
@pytest.mark.parametrize('native', [False, True], ids=['magcif', 'native'])
@pytest.mark.parametrize(
    ('name', 'claim', 'admitted'),
    [
        pytest.param('origin-one', None, True, id='standard-absent'),
        pytest.param('origin-two', None, True, id='alternate-absent'),
        pytest.param('origin-two', 'a,b,c;1/4,1/4,1/4', True, id='alternate-correct'),
        pytest.param('origin-two', 'a,b,c;1/8,0,0', False, id='alternate-wrong-shift'),
        pytest.param('origin-one', 'a,b,c;0,0,0', True, id='standard-identity'),
        pytest.param('origin-two', 'a,b,c;0,0,0', True, id='alternate-identity'),
        pytest.param(
            'origin-two', ' a , b , c ; 0 , 0 , 0 ', True, id='alternate-spaced-identity'
        ),
    ],
)
def test_recorded_origin_checks_explicit_identity(tmp_path, route, native, name, claim, admitted):
    # Origin choice 2 is the standard, so the identity states it. Older files started from
    # choice 1, a quarter shift away, and are still read. No choice lies at an eighth.
    source = child_document(name, native=native, setting_claim=claim)
    if admitted:
        child = read_recorded_child(tmp_path, source, route, native=native)
        waves = [row.kxkykz for row in child.parent_propagation_vector.values()]
        assert waves == ['1/2,0,0'], (
            'The correct transform or absent declaration retains the authored half-wave'
        )
    else:
        with pytest.raises((ValueError, RuntimeError), match=r'(?i)parent|setting'):
            read_recorded_child(tmp_path, source, route, native=native)


@pytest.mark.parametrize('route', ['text', 'path', 'project'])
@pytest.mark.parametrize(
    'written', ['1/26,0,0', '1/2,0,0', None], ids=['short', 'half', 'omitted']
)
def test_long_primitive_cell_requires_an_explicit_wave(tmp_path, route, written):
    source = quotient_child('long-primitive', written=written)
    if written is None:
        with pytest.raises((ValueError, RuntimeError), match=r'propagation vectors?') as caught:
            read_recorded_child(tmp_path, source, route)
        message = str(caught.value)
        assert '1/26' in message, 'The ambiguity names the admissible denominator-26 class'
        assert '1/2' in message, 'The ambiguity also names the distinct half-order class'
    else:
        child = read_recorded_child(tmp_path, source, route)
        waves = [row.kxkykz for row in child.parent_propagation_vector.values()]
        assert waves == [written], 'Either explicit odd wave is admitted without ambiguity'


@pytest.mark.parametrize('route', ['text', 'path', 'project'])
@pytest.mark.parametrize('shear', [False, True], ids=['primitive', 'sheared'])
@pytest.mark.parametrize('written', [True, False], ids=['written', 'omitted'])
def test_face_centred_primitive_cell_infers_a_quarter_wave(tmp_path, route, written, shear):
    reference = (Fraction(-1, 4), Fraction(1, 4), Fraction(1, 4))
    source = quotient_child(
        'face-centred', written='-1/4,1/4,1/4' if written else None, shear=shear
    )
    child = read_recorded_child(tmp_path, source, route)
    waves = list(child.parent_propagation_vector.values())
    assert len(waves) == 1, 'The four primitive cells yield one reciprocal class up to sign'
    wave = tuple(Fraction(value) for value in waves[0].kxkykz.split(','))

    def equivalent(sign):
        difference = [a - sign * b for a, b in zip(wave, reference, strict=True)]
        return (
            all(d.denominator == 1 for d in difference)
            and len({d.numerator % 2 for d in difference}) == 1
        )

    assert equivalent(1) or equivalent(-1), (
        'Adding any F reciprocal vector preserves the quarter wave in the parent primitive basis'
    )
    assert (wave[1] + wave[2]) % 1 == Fraction(1, 2), (
        'The half-child translation is 2e1 and reverses the inferred wave'
    )


@pytest.mark.parametrize('route', ['text', 'path', 'project'])
@pytest.mark.parametrize('alias', [False, True], ids=['canonical', 'alias'])
@pytest.mark.parametrize('record', [False, True], ids=['named', 'recorded'])
@pytest.mark.parametrize('written', [True, False], ids=['written', 'omitted'])
def test_half_wave_inference_uses_the_effective_child_transform(
    tmp_path, route, alias, record, written
):
    source = quotient_child(
        'half-primitive',
        alias=alias,
        record=record,
        written='1/2,0,0' if written else None,
    )
    child = read_recorded_child(tmp_path, source, route)
    waves = list(child.parent_propagation_vector.values())
    assert len(waves) == 1, 'The declared doubled child has one reversing class'
    wave = tuple(Fraction(value) for value in waves[0].kxkykz.split(','))
    assert tuple(value % 1 for value in wave) == (Fraction(1, 2), 0, 0), (
        'The documented child transform puts the reversing translation on the parent a axis'
    )


def check_doubled_c_wave(child, z):
    vectors = list(child.parent_propagation_vector.values())
    assert len(vectors) == 1, 'The half-child translation has one reversing class'
    wave = tuple(Fraction(value) % 1 for value in vectors[0].kxkykz.split(','))
    assert wave == (0, 0, Fraction(1, 2)), (
        'The doubled parent c direction carries the reversing wave'
    )
    assert child.cell.length_c.value == 12, 'The accepted affine setting has two parent c periods'
    transform = child.parent_space_group['child_transform_pp_abc'].replace(' ', '')
    _, origin_text = transform.split(';')
    origin = tuple(
        sum(Fraction(term) for term in re.findall(r'[+-]?[^+-]+', component))
        for component in origin_text.split(',')
    )
    assert origin == (0, 0, Fraction(3, 8) - 2 * Fraction(z)), (
        'The retained affine origin maps the outer Co site to the independently authored parent'
    )
    assert child.atom_sites[0].fract_z.value == pytest.approx(z), (
        'The parent-origin offset leaves the independently placed outer site unchanged'
    )
    assert child.atom_site_moment[0].crystalaxis_z.value == 1, (
        'The signed setting keeps the moment on the as-written site'
    )


@pytest.mark.parametrize('route', ['text', 'path', 'project'])
@pytest.mark.parametrize('syntax', ['standard', 'basis', 'origin'])
@pytest.mark.parametrize('declaration', ['canonical', 'alias', 'both'])
@pytest.mark.parametrize('record', [False, True], ids=['recordless', 'recorded'])
@pytest.mark.parametrize('written', [False, True], ids=['inferred', 'written'])
def test_child_affine_spelling_keeps_the_same_signed_setting(
    tmp_path, route, syntax, declaration, record, written
):
    source = doubled_c_child(
        syntax=syntax, declaration=declaration, record=record, written=written
    )
    z = 0.0625 if syntax == 'origin' else 0.1875
    check_doubled_c_wave(read_recorded_child(tmp_path / 'input', source, route), z)
    if route == 'project':
        root = tmp_path / 'input'
        model = api.Project.load(root)
        model.save()
        check_doubled_c_wave(api.Project.load(root).structure, z)
        report = tmp_path / 'child-report.cif'
        model.report.save_cif(report)
        block = gemmi.cif.read_file(str(report)).find_block('cosio')
        assert block is not None, 'The actual report contains the doubled-c magnetic child'
        check_doubled_c_wave(api.StructureFactory.from_cif_str(block.as_string()), z)


@pytest.mark.parametrize('route', ['text', 'path', 'project'])
@pytest.mark.parametrize('syntax', ['malformed', 'disagreement'])
def test_child_affine_spelling_refuses_invalid_or_conflicting_declarations(
    tmp_path, route, syntax
):
    source = doubled_c_child(syntax=syntax, declaration='both')
    with pytest.raises((ValueError, RuntimeError), match=r'(?i)transform|basis|setting|divisor'):
        read_recorded_child(tmp_path, source, route)


@pytest.mark.parametrize('route', ['text', 'path', 'project'])
@pytest.mark.parametrize('named', [False, True], ids=['numeric', 'named'])
def test_recordless_primitive_parent_infers_the_same_wave_by_number(tmp_path, route, named):
    source = doubled_c_child(named=named)
    check_doubled_c_wave(read_recorded_child(tmp_path, source, route), 0.1875)


@pytest.mark.parametrize('route', ['text', 'path', 'project'])
@pytest.mark.parametrize('native', [False, True], ids=['cif', 'native'])
@pytest.mark.parametrize('written', [False, True], ids=['inferred', 'written'])
@pytest.mark.parametrize(
    ('claim', 'admitted'),
    [(None, True), ('48:2abc', True), ('48:1abc', False), ('1:abc', False)],
    ids=['absent', 'matching', 'other-origin', 'other-number'],
)
def test_qualified_parent_claim_agrees_with_embedded_origin(
    tmp_path, route, native, written, claim, admitted
):
    source = child_document('origin-two', written=written, native=native)
    source = re.sub(
        r'^_parent_space_group\.reference_setting[^\n]*\n', '', source, flags=re.MULTILINE
    )
    if claim is not None:
        key = '_parent_space_group.IT_number 48\n'
        source = source.replace(key, key + f"_parent_space_group.reference_setting '{claim}'\n")
    if not admitted:
        with pytest.raises((ValueError, RuntimeError), match=r'(?i)parent|setting'):
            read_recorded_child(tmp_path, source, route, native=native)
        return
    child = read_recorded_child(tmp_path, source, route, native=native)
    assert child.parent_space_group['it_number'] == '48', (
        'The accepted outer declaration still identifies the independently recorded group'
    )
    if written or not native:
        assert [row.kxkykz for row in child.parent_propagation_vector.values()] == ['1/2,0,0'], (
            'The signed half-a translation keeps its authored reversing wave'
        )


@pytest.mark.parametrize('route', ['text', 'path', 'project'])
@pytest.mark.parametrize('written', [False, True], ids=['inferred', 'written'])
def test_qualified_setting_alone_declares_parent(tmp_path, route, written):
    source = child_document('origin-two', written=written).split('_edi_parent_identity.record')[0]
    source = re.sub(
        r'^_parent_space_group\.reference_setting[^\n]*\n', '', source, flags=re.MULTILINE
    )
    source = source.replace(
        '_parent_space_group.IT_number 48\n',
        "_parent_space_group.reference_setting '48:2abc'\n",
    )
    child = read_recorded_child(tmp_path, source, route)
    assert [row.kxkykz for row in child.parent_propagation_vector.values()] == ['1/2,0,0'], (
        'The qualified setting alone supplies the independently specified reversing class'
    )


def _save_magnetic_report(model, _root, path):
    model.report.save_cif(path)
    return path


def _generated_magnetic_block(tmp_path, source, route):
    root = ref.project(tmp_path / 'input', source)
    model = api.Project.load(root)
    if route == 'native':
        model.save()
        return (root / 'structures/cosio.edi').read_text()
    report = _save_magnetic_report(model, root, tmp_path / 'report.mcif')
    block = gemmi.cif.read_file(str(report)).find_block('cosio')
    assert block is not None, 'The actual report contains the magnetic structure'
    return block.as_string()


@pytest.mark.parametrize('route', ['text', 'path'])
@pytest.mark.parametrize('tag', ['name_H-M_alt', 'IT_number'])
@pytest.mark.parametrize('marker', ['?', '.'], ids=['unknown', 'inapplicable'])
def test_report_reopens_legacy_native_parent_declarations(tmp_path, route, tag, marker):
    source = child_document('primitive', native=True).split('_edi_parent_identity.record')[0]
    key = f'_parent_space_group.{tag}'
    source, count = re.subn(rf'(?mi)^{re.escape(key)}[^\n]*', f"{key} '{marker}'", source)
    assert count == 1, 'The native fixture belongs to the selected declaration'
    native = _generated_magnetic_block(tmp_path / 'native', source, 'native')
    held = gemmi.cif.read_string(native).sole_block().find_value(key)
    assert held not in {None, '?', '.'}, 'A save keeps the quoted mark of the parent in quotes'
    assert gemmi.cif.as_string(held) == marker, 'A save keeps the text of the quoted mark'
    assert [
        row.kxkykz
        for row in read_recorded_child(
            tmp_path / 'saved', native, route, native=True
        ).parent_propagation_vector.values()
    ] == ['1/2,0,0'], 'Native reopen keeps the signed half-wave'

    cif = _generated_magnetic_block(tmp_path / 'export', native, 'report')
    # A hand-authored CIF literal still makes an invalid typed claim.
    explicit = re.sub(rf'(?mi)^{re.escape(key)}[^\n]*\n', '', cif)
    explicit += f"\n{key} '{marker}'\n"
    with pytest.raises((ValueError, RuntimeError), match=r'(?i)parent|hermann|number'):
        read_recorded_child(tmp_path / 'invalid', explicit, route)

    child = read_recorded_child(tmp_path / 'report-reopen', cif, route)
    assert gemmi.cif.read_string(cif).sole_block().find_value(key) in {None, '?', '.'}, (
        'The persisted marker does not become a supplied value in the typed CIF field'
    )
    typed_key = 'it_number' if tag == 'name_H-M_alt' else 'name_h_m_alt'
    expected = '1' if tag == 'name_H-M_alt' else 'P1'
    assert child.parent_space_group[typed_key].replace(' ', '') == expected, (
        'Report reopen preserves the one supplied typed parent claim'
    )
    assert [row.kxkykz for row in child.parent_propagation_vector.values()] == ['1/2,0,0'], (
        'The supplied half-wave survives the report in the same parent frame'
    )


@pytest.mark.parametrize('route', ['text', 'path'])
@pytest.mark.parametrize('case', ['parentless', 'identity', 'doubled', 'reversing', 'written'])
def test_report_infers_waves_from_the_signed_parent_lattice(tmp_path, route, case):
    reversing = case in {'reversing', 'written'}
    operations = ('x,y,z,+1', 'x,y,z+1/2,-1') if reversing else ('x,y,z,+1',)
    source = cases.structure(vectors=('0,0,1/2',), operations=operations, moment='0 0 1')
    source = source.replace('1a,b,c;0,0,0', 'a,b,c;0,0,0')
    if case != 'identity':
        source = source.replace('_cell.length_c 6', '_cell.length_c 12')
        source = source.replace(
            '_parent_space_group.child_transform_Pp_abc "a,b,c;',
            '_parent_space_group.child_transform_Pp_abc "a,b,2c;',
        )
    if case != 'written':
        source = source.replace(
            'loop_\n_parent_propagation_vector.id\n_parent_propagation_vector.kxkykz\n1 0,0,1/2\n',
            '',
        )
    if case == 'parentless':
        source = re.sub(r'(?m)^_parent_space_group\.[^\n]*\n', '', source)
    native = _generated_magnetic_block(tmp_path / 'native', source, 'native')
    original = read_recorded_child(tmp_path / 'native-reopen', native, route, native=True)
    expect_written = ['0,0,1/2'] if case == 'written' else []
    assert [row.kxkykz for row in original.parent_propagation_vector.values()] == expect_written, (
        'Native reopen keeps the authored presence or absence of wave rows'
    )

    cif = _generated_magnetic_block(tmp_path / 'export', native, 'report')
    child = read_recorded_child(tmp_path / 'report-reopen', cif, route)
    # External CIF omission calls for inference. A report preserves the source's
    # declared emptiness even when the same physical cell would permit inference.
    external_text = doubled_c_child(named=True, written=case == 'written')
    if not reversing:
        external_text = external_text.replace('2 x,y,z+1/2,-1\n', '').replace(
            '_space_group_magn.number_BNS 1.3\n_space_group_magn.name_BNS P_S1',
            '_space_group_magn.number_BNS 1.1\n_space_group_magn.name_BNS P1',
        )
    if case == 'identity':
        external_text = external_text.replace('_cell_length_c 12', '_cell_length_c 6')
        external_text = external_text.replace('a,b,2c;', 'a,b,c;')
    if case == 'parentless':
        external_text = re.sub(r'(?m)^_parent_space_group\.[^\n]*\n', '', external_text)
    external = read_recorded_child(tmp_path / 'external', external_text, route)
    inferred = ['0,0,1/2'] if reversing else ['0,0,0'] if case == 'identity' else []
    assert [row.kxkykz for row in external.parent_propagation_vector.values()] == inferred, (
        'External CIF inference follows the exact signed translations and parent lattice'
    )
    waves = [row.kxkykz for row in child.parent_propagation_vector.values()]
    assert child.cell.length_c.value == (6 if case == 'identity' else 12), (
        'Report reopen keeps the authored parent-to-child period'
    )
    assert child.atom_site_moment[0].crystalaxis_z.value == 1, (
        'Report reopen keeps the independently authored axial moment'
    )
    assert waves == expect_written, 'The generated report keeps the declared wave rows'
    if case == 'parentless':
        parent = child.parent_space_group
        assert (parent['name_h_m_alt'], parent['it_number']) == ('', ''), (
            'The report keeps the parent symbol and number absent for a BNS-only child'
        )


@pytest.mark.parametrize('uncertain', [False, True], ids=['fixed', 'uncertain'])
def test_standalone_crystal_report_keeps_the_recorded_parent_precision(tmp_path, uncertain):
    target = (0.378123456, 0.812345678, 4.123456789)
    x, occupancy, length = target
    suffix = '(1234)' if uncertain else ''
    signed = child_document('primitive', native=True)
    identity = signed.split('data_parent_identity\n', 1)[1].split('\n;\n', 1)[0]
    identity = identity.replace('_cell.length_a 4', f'_cell.length_a {length}')
    identity = identity.replace(
        'A Co a 0 0 0 1 .17 Biso', f'A Co a {x} .23 .31 {occupancy} .17 Biso'
    )
    assert f'{x} .23 .31 {occupancy}' in identity, (
        'The independently authored site values appear in the child record'
    )
    parent = (
        ('data_cosio\n' + identity + '\n')
        .replace(f'_cell.length_a {length}', f'_cell.length_a {length}{suffix}')
        .replace(f'{x} .23 .31 {occupancy}', f'{x}{suffix} .23 .31 {occupancy}{suffix}')
    )
    signed = (
        signed.split('data_parent_identity\n', 1)[0]
        + 'data_parent_identity\n'
        + identity
        + '\n;\n'
    )
    signed = signed.replace('data_cosio', 'data_child', 1)
    signed = signed.replace('_cell.length_a 8', f'_cell.length_a {2 * length}')
    signed = signed.replace(
        'A Co a 0 0 0 1 .17 Biso', f'A Co a {x / 2} .23 .31 {occupancy} .17 Biso'
    )

    observations = []

    def observe(structure):
        site = structure.atom_sites[0]
        observations.append((
            site.fract_x.value,
            site.occupancy.value,
            structure.cell.length_a.value,
        ))

    for together in (False, True):
        sample = tmp_path / ('joint' if together else 'standalone')
        root = ref.project(sample / 'project', parent)
        if together:
            (root / 'structures/child.edi').write_text(signed)
        model = api.Project.load(root)
        observe(model.structures['cosio'])
        report = _save_magnetic_report(model, root, sample / 'parent.cif')
        block = gemmi.cif.read_file(str(report)).find_block('cosio')
        assert block is not None, 'The actual report contains the original Crystal'
        separate = sample / 'crystal.cif'
        separate.write_text(block.as_string())
        observe(api.StructureFactory.from_cif_str(block.as_string()))
        observe(api.StructureFactory.from_cif_path(separate))
    assert np.asarray(observations) == pytest.approx(
        np.broadcast_to(target, (6, 3)), rel=0, abs=1e-9
    ), 'Both readers keep the standalone and joint report values within the child tolerance'
