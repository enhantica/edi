"""Fixed values keep the spelling supplied by the file, the user or a completed fit."""

import math
import re
import shutil
from decimal import Decimal
from pathlib import Path

import edi
import gemmi
import numpy as np
import pytest

ROOT = Path(__file__).resolve().parents[3]
LBCO = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'
BEER = ROOT / 'tests/fixtures/projects/pd-neut-tof_ferrite-austenite-beer/project'
STEPHENS = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lamn-3t2/project'
CELL = 'structures/lbco.edi'
INSTRUMENT = 'experiments/hrpt.edi'


def block(directory, path=CELL):
    return gemmi.cif.read_file(str(directory / path)).sole_block()


def site_value(model, atom, name):
    matches = [row[1] for row in model.find('_atom_site.', ['id', name]) if row[0] == atom]
    assert len(matches) == 1, 'The independently named atom and its column occur exactly once'
    return matches[0]


@pytest.mark.parametrize(
    ('route', 'given', 'key'),
    [
        pytest.param('cell', '3.8908745', '_cell.length_a', id='cubic-cell'),
        pytest.param('wavelength', '1.4940560', '_instrument.setup_wavelength', id='wavelength'),
        pytest.param('adp', '0.45000001', 'adp_iso', id='adp-long'),
        pytest.param('adp', '0.50', 'adp_iso', id='adp-trailing-zero'),
        pytest.param('occupancy', '1.000', 'occupancy', id='occupancy-trailing-zeros'),
        pytest.param('adp', '1.50e-3', 'adp_iso', id='scientific-spelling'),
        pytest.param('adp', '0.123456789012345678901', 'adp_iso', id='more-digits-than-double'),
        pytest.param('adp', '+0.50', 'adp_iso', id='explicit-plus'),
        pytest.param('wavelength', '1.494', '_instrument.setup_wavelength', id='short-control'),
    ],
)
def test_fixed_file_token_survives_two_saves_and_reopen(tmp_path, route, given, key):
    source = shutil.copytree(LBCO, tmp_path / 'authored')
    part = INSTRUMENT if route == 'wavelength' else CELL
    path = source / part
    scalar = route in {'cell', 'wavelength'}
    if scalar:
        text, count = re.subn(
            rf'(?m)^({re.escape(key)}) [^\n]+$', rf'\g<1> {given}', path.read_text()
        )
        assert count == 1, 'The published input supplies exactly one scalar to replace'
    else:
        text = path.read_text()
        old = 'Co Co 0.5 0.5 0.5 b 1 0.5() Biso'
        assert text.count(old) == 1, 'The authored witness supplies the independent Co site'
        token = f'{given} 0.5()' if route == 'occupancy' else f'1 {given}'
        text = text.replace(old, f'Co Co 0.5 0.5 0.5 b {token} Biso')
    path.write_text(text)
    saved = tmp_path / 'saved'
    edi.Project.load(source).save_as(saved)
    model = block(saved, part)
    actual = model.find_value(key) if scalar else site_value(model, 'Co', key)
    assert actual == given, (
        f'The project must write the authored token {given!r}, found {actual!r}'
    )
    if route == 'cell':
        assert [model.find_value(f'_cell.length_{axis}') for axis in 'bc'] == [given, given], (
            'A simple cubic symmetry copy keeps the spelling of its authored source'
        )
    before = (saved / part).read_bytes()
    edi.Project.load(saved).save()
    assert (saved / part).read_bytes() == before, (
        'Reading and saving the same model again preserves the model file byte for byte'
    )


@pytest.mark.parametrize('value', [0.1234567891, 0.1 + 0.2], ids=['decimal', 'binary-sum'])
def test_python_fixed_value_writes_its_shortest_round_trip(tmp_path, value):
    project = edi.Project.load(LBCO)
    parameter = project.structures['lbco'].atom_sites['Co'].adp_iso
    parameter.free = False
    parameter.value = value
    destination = tmp_path / 'saved'
    project.save_as(destination)
    expected = repr(value)
    actual = site_value(block(destination), 'Co', 'adp_iso')
    assert actual == expected, f'Python supplies {expected!r}, found {actual!r}'
    reopened = edi.Project.load(destination).structures['lbco'].atom_sites['Co'].adp_iso
    assert (reopened.value, reopened.free, reopened.uncertainty) == (value, False, None), (
        'The shortest decimal reloads to the same fixed binary value without an uncertainty'
    )


def test_fixed_coefficients_keep_the_exact_legacy_unit_product(tmp_path):
    source = shutil.copytree(STEPHENS, tmp_path / 'old')
    relative = 'experiments/pattern.edi'
    bank = source / relative
    text = bank.read_text()
    text, schema_count = re.subn(r'(?m)^_edi\.schema_version \d+$', '_edi.schema_version 6', text)
    text, strain_count = re.subn(r'(?m)^LaMnO3 S040 \S+$', 'LaMnO3 S040 1656.1781234', text)
    text, offset_count = re.subn(
        r'(?m)^_instrument\.calib_twotheta_offset \S+$',
        '_instrument.calib_twotheta_offset 0.0000500',
        text,
    )
    assert (schema_count, strain_count, offset_count) == (1, 1, 1), (
        'The legacy fixture authors exactly one version, strain and offset'
    )
    bank.write_text(text)
    product = Decimal('1656.1781234') * Decimal('4e-12')
    saved = tmp_path / 'saved'
    edi.Project.load(source).save_as(saved)
    written = block(saved, relative)
    values = {
        row[1]: row[2]
        for row in written.find(
            '_microstructure_strain_coefficient.',
            ['structure_id', 'basis_label', 'value'],
        )
        if row[0] == 'LaMnO3'
    }
    assert written.find_value('_edi.schema_version') == '8', (
        'The converted file declares the new units version'
    )
    assert values['S040'] == format(product, 'e'), 'The fixed coefficient keeps the full product'
    assert written.find_value('_instrument.calib_twotheta_offset') == '5.00e-5', (
        'The marked file gives other small fixed numbers an exponent and keeps their zeros'
    )
    model = edi.Project.load(saved)
    (parameter,) = [
        row.value
        for row in model.experiments['pattern'].microstructure_strain_coefficients
        if row.basis_label == 'S040'
    ]
    assert (parameter.value, parameter.free, parameter.uncertainty) == (
        float(product),
        False,
        None,
    ), 'Opening reads the exact converted parameter still fixed without uncertainty'
    contents = (saved / relative).read_bytes()
    model.save()
    assert (saved / relative).read_bytes() == contents, 'Reloading does not scale the value again'


def test_computed_displacement_conversion_keeps_six_digits(tmp_path):
    project = edi.Project.load(LBCO)
    site = project.structures['lbco'].atom_sites['Co']
    site.adp_iso.free = False
    site.adp_iso.value = 0.5
    site.adp_type = 'Uiso'
    target = tmp_path / 'saved'
    project.save_as(target)
    assert site_value(block(target), 'Co', 'adp_iso') == '0.00633257', (
        'The computed U is 0.5 divided by 8 pi squared, written to six digits'
    )


@pytest.mark.parametrize(('axis', 'given'), [('a', '5.3611234'), ('b', '5.4316')])
def test_cif_import_and_first_save_keep_given_fixed_cell_digits(tmp_path, axis, given):
    cif = tmp_path / 'given.cif'
    cif.write_text("""data_given
_cell_length_a 5.3611234
_cell_length_b 5.4316(12)
_cell_length_c 5.6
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
C1 C 0.1 0.2 0.3
""")
    project = edi.Project.load(LBCO)
    project.structures.add_from_cif_path(cif)
    structure = list(project.structures)[-1]
    live = getattr(structure.cell, f'length_{axis}')
    assert (live.value, live.free, live.uncertainty) == (float(given), False, None), (
        'CIF import keeps the given fixed value in the live model immediately'
    )
    target = tmp_path / 'saved'
    project.save_as(target)
    assert (
        block(target, f'structures/{structure.name}.edi').find_value(f'_cell.length_{axis}')
        == given
    ), 'The first EDI save writes exactly the CIF digits without the imported uncertainty bracket'


def test_a_fitted_value_fixed_before_save_keeps_its_last_uncertainty_digit(tmp_path):
    source = shutil.copytree(LBCO, tmp_path / 'fit-input')
    project = edi.Project.load(source)
    result = project.analysis.fit()
    assert result.converged, 'The published LBCO input reaches its real fitted state'
    structure = project.structures['lbco']
    length, adp = structure.cell.length_a, structure.atom_sites['La'].adp_iso
    assert length.uncertainty > 0 and adp.uncertainty > 0, (
        'The real fit supplies both uncertainties before the user fixes the values'
    )
    length.free = adp.free = False
    target = tmp_path / 'saved'
    project.save_as(target)
    model = block(target)
    actual = {
        **{axis: model.find_value(f'_cell.length_{axis}') for axis in 'abc'},
        **{atom: site_value(model, atom, 'adp_iso') for atom in ('La', 'Ba')},
    }
    assert actual == {**dict.fromkeys('abc', '3.890790'), 'La': '0.515', 'Ba': '0.515(28)'}, (
        'Fixing keeps the last digits of the fitted lattice and La values. The declared '
        'Ba equals La constraint still publishes the propagated uncertainty (ADR-0024).'
    )


def beer_chi_square(project):
    project.analysis.calculate()
    result = {}
    for bank in project.experiments['beer'].datasets[0].banks:
        data = bank.data
        x = np.asarray(data.time_of_flight)
        active = (x > 40500) & (x < 130000)
        y, calc, su = (
            np.asarray(column)[active]
            for column in (data.intensity_meas, data.intensity_calc, data.intensity_meas_su)
        )
        assert active.any() and np.all(su > 0), 'Each BEER bank supplies its measured fit interval'
        result[bank.name] = math.fsum(((y - calc) / su) ** 2)
    return result


def test_beer_fixed_calibration_preserves_the_fit_objective_after_reopen(tmp_path):
    given = '54902.1875'
    raw = gemmi.cif.read_file(str(BEER / 'experiments/beer.edi'))
    banks = {'expt_n2': given, 'expt_s2': given}
    assert {
        bank.name: bank.find_value('_instrument.calib_d_to_tof_linear') for bank in raw
    } == banks, 'The published BEER input gives both banks the exact same fixed calibration'
    before = beer_chi_square(edi.Project.load(BEER))
    assert before.keys() == banks.keys(), 'Both named measured banks enter the residual objective'
    target = tmp_path / 'saved'
    edi.Project.load(BEER).save_as(target)
    reopened = beer_chi_square(edi.Project.load(target))
    written = {
        record.name: record.find_value('_instrument.calib_d_to_tof_linear')
        for path in (target / 'experiments').glob('*.edi')
        for record in gemmi.cif.read_file(str(path))
    }
    assert (written, reopened) == (banks, before), (
        f'BEER calibration {written!r}; weighted chi-square before {before!r}, '
        f'reopened {reopened!r}'
    )


def test_converting_b_to_u_and_back_saves_computed_spelling(tmp_path):
    old = 'Co Co 0.5 0.5 0.5 b 1 0.5() Biso'
    pairs = [('0.5000000000', '0.5'), ('0.90', '0.9'), ('0.123456789', '0.123457')]
    for given, computed in pairs:
        case = tmp_path / given
        source = shutil.copytree(LBCO, case / 'authored')
        path = source / CELL
        original = path.read_text()
        assert original.count(old) == 1, 'The independently named Co row contains the original B'
        entered = float(given)
        path.write_text(original.replace(old, f'Co Co 0.5 0.5 0.5 b 1 {given} Biso'))
        project = edi.Project.load(source)
        site = project.structures['lbco'].atom_sites['Co']
        assert (site.adp_type, site.adp_iso.value, site.adp_iso.free) == (
            'Biso',
            entered,
            False,
        ), 'The authored B starts fixed at the given number'
        site.adp_type = 'Uiso'
        assert site.adp_iso.value == pytest.approx(entered / (8 * math.pi**2), rel=1e-14), (
            'The first conversion applies the B-to-U unit factor'
        )
        site.adp_type = 'Biso'
        assert site.adp_type == 'Biso' and not site.adp_iso.free, (
            'The reverse conversion restores a fixed Biso parameter'
        )
        assert site.adp_iso.value == pytest.approx(entered, rel=1e-14), (
            'The reverse conversion restores the value to floating-point precision'
        )
        target = case / 'saved'
        project.save_as(target)
        assert site_value(block(target), 'Co', 'adp_iso') == computed, (
            f'Converting {given} back to B writes the computed spelling {computed}'
        )


def test_a_same_number_constraint_target_uses_the_computed_spelling(tmp_path):
    fixture = ROOT / 'tests/fixtures/loop_parameter_ids/line-segment'
    source = shutil.copytree(fixture, tmp_path / 'authored')
    path = source / 'structures/phase.edi'
    original = path.read_text()
    authored = '0.31 0.7 0.3'
    target = '0.31 0.3 0.8'
    assert original.count(authored) == original.count(target) == 1, (
        'The two known site rows have the independently authored occupancy slots'
    )
    path.write_text(
        original.replace(authored, '0.31 0.25 0.3').replace(target, '0.31 0.5000000000 0.8')
    )
    analysis = source / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text() + '\nloop_\n_alias.id\n_alias.parameter_unique_name\n'
        'a phase.atom_site.A.occupancy\nb phase.atom_site.B.occupancy\n'
        'loop_\n_constraint.expression\n"b = 2 * a"\n'
    )
    project = edi.Project.load(source)
    project.analysis.calculate()
    sites = project.structures['phase'].atom_sites
    assert (sites['A'].occupancy.value, sites['B'].occupancy.value) == (0.25, 0.5), (
        'The calculated target has the same numerical value as the authored target'
    )
    assert sites['B'].occupancy.user_constrained, 'The expression is active on the named target'
    saved = tmp_path / 'saved'
    project.save_as(saved)
    model = block(saved, 'structures/phase.edi')
    assert [site_value(model, atom, 'occupancy') for atom in ('A', 'B')] == ['0.25', '0.5'], (
        'The source stays as given; a general expression writes six-digit computed spelling even '
        'when it returns the same double as the target used to hold'
    )
