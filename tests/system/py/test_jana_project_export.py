"""Jana powder layout checks from the published Cookbook jobs and seam table."""

import math
import re
from pathlib import Path

import edi
import gemmi
import numpy as np
import pytest

from tests.fixtures.project_exports import powder, surface

PROGRAM = 'Jana2020'
PROJECT_FILES = {'project.m40', 'project.m41', 'project.m50', 'project.m90'}
CW_NEUTRON = {'_instrument.setup_wavelength': 2.52}
M41_HEAD = {'proffun': '3', 'asymm': '0', 'strain': '0', 'bckgtype': '1', 'manbckg': '0'}


def jana_source(
    directory, *, overrides=None, sections='', background='1 0 10', links='salt 0.4()'
):
    experiment = powder.experiment_text(
        'neutron',
        overrides={**CW_NEUTRON, **(overrides or {})},
        sections=sections,
        background=background,
        links=links,
    )
    if not background:
        experiment = experiment.replace(
            'loop_\n_background.id\n_background.order\n_background.coef\n\n', ''
        )
    return powder.write_project(directory, experiment=experiment)


def jana_copy(source, folder):
    main = Path(edi.Project.load(source).export(PROGRAM, folder))
    assert main.parent == folder and main.name in PROJECT_FILES, (
        'Jana reports a member of its four-file project in the export folder'
    )
    assert {path.name for path in folder.glob('project.m*')} == PROJECT_FILES, (
        'A complete Jana powder project contains its m40, m41, m50 and m90'
    )
    return folder


def _records(text):
    return [line.strip() for line in text.splitlines() if line.strip()]


def test_jana_m90_neutron_head_and_data_follow_the_cookbook_layout(tmp_path):
    original = jana_source(tmp_path / 'Powder salt')
    copy = jana_copy(original, tmp_path / 'jana')
    records = _records((copy / 'project.m90').read_text())
    points = powder.observations('neutron')
    head = [
        'datblock Block1',
        f'nref {len(points)}',
        'radtype 2 dattype 2 pwdmethod 0',
        'lambda 2.52 lpfactor 3',
        'end',
        'Data Block1',
    ]
    assert [' '.join(line.split()) for line in records[: len(head)]] == head, (
        'The m90 records identify the neutron powder experiment before the point table'
    )
    rows = [[float(token) for token in line.split()] for line in records[len(head) :]]
    np.testing.assert_array_equal(
        rows, points, err_msg='Jana receives the measured angle, counts and standard uncertainty'
    )
    notes = (copy / 'export_notes.txt').read_text().casefold()
    assert 'profile' in notes and 'scale' in notes and 'unchecked' in notes, (
        'Jana export notes disclose that profile and scale lack a target calculation'
    )


def test_jana_m41_keeps_width_bases_flags_and_profile_header(tmp_path):
    source = jana_source(
        tmp_path / 'source',
        overrides={'_instrument.calib_twotheta_offset': 0.03},
        background='1 0 10\n2 1 10',
    )
    copy = jana_copy(source, tmp_path / 'jana')
    lines = (copy / 'project.m41').read_text().splitlines()
    end = next(index for index, line in enumerate(lines) if line.strip() == 'end')
    tokens = ' '.join(lines[:end]).split()
    declared = dict(zip(tokens[::2], tokens[1::2], strict=True))
    assert {key: declared[key] for key in M41_HEAD} == M41_HEAD, (
        'The m41 explicitly declares TCH and the Legendre basis'
    )
    assert declared['bckgnum'] == '2', 'The Legendre change of basis preserves exactly two terms'
    rows = []
    for line in lines:
        flags = line[60:].strip()
        if re.fullmatch(r'[01]+', flags):
            fields = [line[start : start + 9].strip() for start in range(0, 54, 9)]
            if all(re.fullmatch(r'[-+\d.eE]+', field) for field in fields if field):
                rows.append(([float(value) for value in fields if value], flags))
    expected = (
        ([3, 0, 0], '000'),
        ([10 * math.sqrt(2), 10 * math.sqrt(2 / 3)], '00'),
        ([powder.CELL] * 3 + [90.0] * 3, '000000'),
        ([1000 / (8 * math.log(2)), -200 / (8 * math.log(2)), 400 / (8 * math.log(2)), 0], '0000'),
        ([3, 0, 5, 0], '0000'),
    )
    assert len(rows) >= len(expected), (
        'The five ordered powder coefficient blocks have fixed-column keys'
    )
    for (numbers, keys), (target, flags) in zip(rows, expected, strict=False):
        assert numbers == pytest.approx(target, rel=1e-6), (
            'The powder block has the hand-worked angular, basis or width conversion'
        )
        assert keys == flags, 'Fixed source coefficients stay fixed in their own Jana slots'


def test_jana_m50_operators_and_m40_atom_cells(tmp_path):
    source = jana_source(tmp_path / 'source')
    folder = jana_copy(source, tmp_path / 'jana')
    model = _records((folder / 'project.m50').read_text())
    cell = next(line for line in model if line.startswith('cell '))
    assert list(map(float, cell.split()[1:])) == pytest.approx(
        [powder.CELL] * 3 + [90] * 3, abs=1e-5
    ), 'The m50 structure holds the complete independent NaCl cell'
    operations = gemmi.find_spacegroup_by_name('F m -3 m').operations()
    expected = {op.triplet() for op in operations}
    operations = [line.split(' ', 1)[1] for line in model if line.startswith('symmetry ')]
    operators = [gemmi.Op(op if ',' in op else ','.join(op.split())) for op in operations]
    actual = {
        op.translated(centre).wrap().triplet()
        for op in operators
        for centre in gemmi.find_spacegroup_by_name('F m -3 m').operations().cen_ops
    }
    assert actual == expected, 'The Jana symmetry rows and lattice preserve the full operator set'
    atoms = (folder / 'project.m40').read_text().splitlines()
    assert int(atoms[0].split()[0]) == len(powder.ATOMS), (
        'The fixed-column m40 states the number of NaCl sites'
    )
    assert float(atoms[1][:9]) == pytest.approx(1), 'The unchecked Jana phase scale starts at one'
    assert atoms[1][60:].strip().startswith('1'), (
        'The Jana scale flag remains free for its first fit'
    )
    for i, (label, _, x, uiso) in enumerate(powder.ATOMS):
        line, displacement = atoms[5 + 2 * i : 7 + 2 * i]
        assert line[:8].strip() == label, 'The atom label occupies the first eight columns'
        assert [float(line[start : start + 9]) for start in (27, 36, 45)] == pytest.approx(
            [x] * 3, abs=1e-5
        ), 'The atom coordinates occupy the fixed fields read by GSAS-II'
        assert float(line[18:27]) == pytest.approx(4 / 192, abs=1e-5), (
            'The Jana site occupation is chemical occupancy times site over general multiplicity'
        )
        assert float(displacement[:9]) == pytest.approx(uiso, abs=1e-5), (
            'Jana2006 displacement stays in U units'
        )


def test_jana_writes_beta_as_u_with_the_source_keys(tmp_path):
    source = powder.beta_source(tmp_path / 'source')
    folder = jana_copy(source, tmp_path / 'jana')
    atoms = (folder / 'project.m40').read_text().splitlines()
    index = next(i for i, line in enumerate(atoms) if line[:8].strip() == 'Na1')
    position, displacement = atoms[index : index + 2]
    assert int(position[11:14]) == 2, 'The beta site uses the anisotropic Jana atom layout'
    assert [float(displacement[i : i + 9]) for i in range(0, 54, 9)] == pytest.approx(
        powder.beta_as_u(), abs=1e-5
    ), 'The six Jana slots keep the triclinic beta tensor in U units'
    assert displacement[60:].strip() == '0000100100', (
        'Jana preserves the two free tensor keys in their own slots'
    )


@pytest.mark.parametrize(
    ('group', 'code', 'diagnostic'),
    [
        ('F d -3 m', '1', r'F d -3 m.*\(1\).*several settings share'),
        ('P 1 1 21/a', 'c1', r'P 1 1 21/a.*unique axis must be b'),
        ('R -3 m', 'r', r'rhombohedral axes'),
        ('P 21 n m', '-cba', r'P 21 n m.*another setting'),
    ],
    ids=['first-origin', 'unique-c', 'rhombohedral', 'ambiguous-reader-symbol'],
)
def test_jana_refuses_a_setting_its_reference_reader_cannot_preserve(
    tmp_path, group, code, diagnostic
):
    source = jana_source(tmp_path / 'source')
    structure = powder.phase_text(group=group, extras=f'_space_group.coord_system_code {code}')
    structure = re.sub(r'(?m)^_atom_site.wyckoff_letter\n', '', structure)
    structure = structure.replace(' a 1 ', ' 1 ').replace(' b 1 ', ' 1 ')
    (source / 'structures/salt.edi').write_text(structure)
    surface.refusal(source, tmp_path / 'jana', PROGRAM, diagnostic)


def test_jana_diamond_uses_the_second_origin_operators_and_multiplicity(tmp_path):
    source = jana_source(tmp_path / 'source')
    structure = powder.phase_text(group='F d -3 m', extras='_space_group.coord_system_code 2')
    structure = structure.replace('_atom_site.wyckoff_letter\n', '')
    structure = structure.replace(' a 1 ', ' 1 ').replace('0.5 0.5 0.5 b 1', '0.125 0.125 0.125 1')
    (source / 'structures/salt.edi').write_text(structure)
    folder = jana_copy(source, tmp_path / 'jana')
    model = _records((folder / 'project.m50').read_text())
    reference = gemmi.find_spacegroup_by_name('F d -3 m:2').operations()
    rotations = [
        gemmi.Op(','.join(line.split()[1:])) for line in model if line.startswith('symmetry ')
    ]
    operators = {op.translated(c).wrap().triplet() for op in rotations for c in reference.cen_ops}
    assert 'spgroup Fd-3m 227' in model and 'lattice F' in model, (
        'The confirmed origin uses the Jana symbol and face-centring declaration'
    )
    assert operators == {op.triplet() for op in reference}, (
        'The explicit Jana operators select the full second-origin diamond setting'
    )
    atoms = (folder / 'project.m40').read_text().splitlines()
    for label, x in [('Na1', 0), ('Cl1', 0.125)]:
        line = next(row for row in atoms if row[:8].strip() == label)
        sites = {tuple(round(v % 1, 6) for v in op.apply_to_xyz([x] * 3)) for op in reference}
        assert float(line[18:27]) == pytest.approx(len(sites) / len(reference), abs=1e-5), (
            'The Jana occupation keeps the site multiplicity of the second origin'
        )


def test_jana_equal_uiso_keeps_one_free_displacement(tmp_path):
    source = jana_source(tmp_path / 'source')
    structure = source / 'structures/salt.edi'
    uiso = powder.ATOMS[0][3]
    structure.write_text(structure.read_text().replace(f'{uiso} Uiso', f'{uiso}() Uiso'))
    surface.constrain(
        source, 'salt.atom_site.Cl1.adp_iso', 'salt.atom_site.Na1.adp_iso', 'target = source'
    )
    folder = jana_copy(source, tmp_path / 'jana')

    # Jana's restric 12 relation also appears in the legacy powder fixture one.m50.
    restrictions = [
        row.split()
        for row in _records((folder / 'project.m50').read_text())
        if row.startswith('restric ')
    ]
    assert restrictions == [['restric', 'Na1', '12', 'Cl1']], (
        'Jana holds the equal Uiso tie between the Na and Cl sites'
    )
    atoms = (folder / 'project.m40').read_text().splitlines()
    displacement_rows = [atoms[6], atoms[8]]
    assert [float(row[:9]) for row in displacement_rows] == pytest.approx(
        [uiso, uiso], abs=1e-6
    ), 'Both sites start with the source leader displacement in U units'
    assert [row[60:].strip() for row in displacement_rows] == ['0000100000', '0000000000'], (
        'Only the leader retains a free Uiso key'
    )


@pytest.mark.parametrize(
    ('terms', 'reason', 'load_refusal'),
    [
        ({'_instrument.setup_wavelength': '2.52()'}, r'(?i)wavelength|lambda', False),
        (
            {
                '_instrument.setup_wavelength_2': 2.53,
                '_instrument.setup_wavelength_2_to_1_ratio': 0.4,
            },
            r'_instrument\.setup_wavelength_2\b.*X-ray only',
            True,
        ),
        ({'_experiment_type.radiation_probe': 'xray'}, r'(?i)neutron|x.ray', False),
        (
            {'_instrument.setup_polarization_coefficient': 0.2},
            r'_instrument\.setup_polarization_coefficient\b.*X-ray only',
            True,
        ),
        (
            {
                '_peak_profile.function': 'cwl_tch_pseudo_voigt_fcj',
                '_instrument_profile.asym_fcj_sl': 0.01,
                '_instrument_profile.asym_fcj_dl': 0.01,
            },
            r'(?i)FCJ|asymmetry|aperture',
            False,
        ),
        ({'_instrument.calib_sample_displacement': 0.03}, r'(?i)displacement', False),
        (
            {'_absorption.type': 'cylinder-hewat', '_absorption.mu_r': 0.3},
            r'(?i)absorption',
            False,
        ),
    ],
    ids=[
        'free-wavelength',
        'second-wavelength',
        'x-rays',
        'polarised',
        'fcj',
        'displacement',
        'absorption',
    ],
)
def test_jana_refusals_name_the_unsupported_instrument_item(tmp_path, terms, reason, load_refusal):
    source = jana_source(tmp_path / 'source', overrides=terms)
    if load_refusal:
        with pytest.raises(edi.SchemaValidationError, match=reason):
            edi.Project.load(source)
    else:
        surface.refusal(source, tmp_path / 'jana', PROGRAM, reason)


@pytest.mark.parametrize('fixed', [False, True], ids=['fixed-source', 'fixed-request'])
def test_jana_needs_a_free_scale(tmp_path, fixed):
    source = jana_source(tmp_path / 'source', links='salt 0.4()' if fixed else 'salt 0.4')
    surface.refusal(source, tmp_path / 'jana', PROGRAM, r'(?i)scale|fixed', fixed=fixed)


def test_jana_cannot_hold_excluded_powder_points(tmp_path):
    source = jana_source(
        tmp_path / 'source',
        sections=(
            'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n1 30 31\n'
        ),
    )
    surface.refusal(source, tmp_path / 'jana', PROGRAM, r'(?i)excl|mask')


@pytest.mark.parametrize('interface', ['native', 'python'])
def test_jana_cli_writes_the_same_four_files(tmp_path, interface):
    source = jana_source(tmp_path / 'Powder salt')
    before = powder.snapshot(source)
    model = jana_copy(source, tmp_path / 'api')
    output = tmp_path / 'command'
    call = surface.command_export(source, output, PROGRAM, interface)
    assert call.returncode == 0, 'Both CLI surfaces route to the Jana exporter: ' + call.stderr
    for name in sorted(PROJECT_FILES):
        assert (output / name).read_bytes() == (model / name).read_bytes(), (
            'The corresponding Jana file has identical bytes from both interfaces: ' + name
        )
    assert powder.snapshot(source) == before, (
        'Jana writes its project without modifying the source files'
    )


def test_jana_refuses_time_of_flight(tmp_path):
    source = powder.write_project(tmp_path / 'source', 'tof')
    surface.refusal(
        source, tmp_path / 'jana', PROGRAM, r'(?i)time.of.flight|TOF|constant.wavelength'
    )


@pytest.mark.parametrize('method', ['le_bail', 'pawley'])
def test_jana_names_the_unsupported_extracted_intensity_mode(tmp_path, method):
    source = powder.write_project(
        tmp_path / 'source',
        structure=powder.phase_text(
            extras=f'_structure.calc_method {method}',
        ),
    )
    surface.refusal(source, tmp_path / 'jana', PROGRAM, '(?i)' + method.replace('_', r'[\s_-]+'))


@pytest.mark.parametrize('variation', ['two-phases', 'two-patterns'])
def test_jana_needs_one_phase_and_one_pattern(tmp_path, variation):
    source = jana_source(
        tmp_path / 'source',
        links='salt 0.4()\nsecond 0.1' if variation == 'two-phases' else 'salt 0.4()',
    )
    if variation == 'two-phases':
        (source / 'structures/second.edi').write_text(powder.phase_text('second'))
    else:
        text = powder.experiment_text('neutron', name='second', overrides=CW_NEUTRON)
        (source / 'experiments/second.edi').write_text(text)
    surface.refusal(source, tmp_path / 'jana', PROGRAM, r'(?i)phase|pattern|one')


@pytest.mark.parametrize('values', ['1 10 15()\n2 110 30()', '1 10 15\n2 110 30()'])
def test_jana_refuses_free_line_background(tmp_path, values):
    sections = (
        'loop_\n_background.id\n_background.position\n_background.intensity\n' + values + '\n'
    )
    source = jana_source(
        tmp_path / 'source',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
        sections=sections,
        background='',
    )
    surface.refusal(source, tmp_path / 'jana', PROGRAM, r'(?i)background|segment|fixed')


def _projected_background_errors(angle, expected, sigma, coefficients):
    count = len(coefficients)
    legendre = np.polynomial.legendre.Legendre
    domain = [angle[0], angle[-1]]
    for lower_count in range(1, count):
        best = legendre.fit(angle, expected, lower_count - 1, w=1 / sigma, domain=domain)
        assert np.sqrt(np.mean(((best(angle) - expected) / sigma) ** 2)) > 0.5, (
            'Even the best polynomial with fewer terms exceeds the RMS bound'
        )
    ordinary_coefficients = coefficients * np.sqrt((2 * np.arange(count) + 1) / 2)
    best = legendre.fit(angle, expected, count - 1, w=1 / sigma, domain=domain)
    np.testing.assert_allclose(
        ordinary_coefficients,
        best.coef,
        rtol=1e-6,
        err_msg='Jana stores the independently fitted coefficients in its normalised basis',
    )
    curve = legendre(ordinary_coefficients, domain=domain)
    residual = (curve(angle) - expected) / sigma
    return np.sqrt(np.mean(residual**2)), np.max(np.abs(residual))


def test_jana_fixed_line_background_uses_the_minimum_number_of_terms(tmp_path):
    source = jana_source(
        tmp_path / 'source',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
        sections=(
            'loop_\n_background.id\n_background.position\n_background.intensity\n'
            '1 25 20\n2 62 57\n3 95 24\n'
        ),
        background='',
    )
    folder = jana_copy(source, tmp_path / 'jana')
    records = (folder / 'project.m41').read_text().splitlines()
    header = ' '.join(records[: records.index('end')]).split()
    count = int(header[header.index('bckgnum') + 1])
    assert count == 3, 'This line-segment background needs three fixed Legendre terms'
    row = records[records.index('# Background parameters') + 1]
    assert row[60:].strip() == '000', 'No fitted background direction is enabled in Jana'

    # I9 measures on the source points, with the endpoint heights held beyond the anchors.
    angle, _, sigma = np.asarray(powder.observations('neutron')).T
    expected = np.interp(angle, [25, 62, 95], [20, 57, 24])
    coefficients = np.array([float(row[start : start + 9]) for start in range(0, 9 * count, 9)])
    rms, maximum = _projected_background_errors(angle, expected, sigma, coefficients)
    assert rms <= 0.5 and maximum <= 3, 'The emitted curve meets both fitted-point bounds'
    notes = (folder / 'export_notes.txt').read_text()
    errors = re.search(
        r'differs by ([\d.eE+-]+) \N{GREEK SMALL LETTER SIGMA} rms and at most '
        r'([\d.eE+-]+) \N{GREEK SMALL LETTER SIGMA}',
        notes,
    )
    assert errors is not None, 'The notes disclose both approximation errors in sigma'
    assert list(map(float, errors.groups())) == pytest.approx([rms, maximum], abs=1e-6), (
        'Both reported errors describe the emitted background curve'
    )


def test_jana_refuses_a_polynomial_outside_the_background_bound(tmp_path):
    values = '\n'.join(f'{i} {10 + i} {200 * (i % 2)}' for i in range(101))
    sections = (
        'loop_\n_background.id\n_background.position\n_background.intensity\n' + values + '\n'
    )
    source = jana_source(
        tmp_path / 'source',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
        sections=sections,
        background='',
    )
    surface.refusal(source, tmp_path / 'jana', PROGRAM, r'(?i)background|segment|polynomial')
