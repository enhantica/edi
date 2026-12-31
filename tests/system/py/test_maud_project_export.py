"""MAUD FilePar fields from the worked one-pattern X-ray reference."""

import hashlib
import json
import math
import re
from pathlib import Path

import gemmi
import numpy as np
import pytest

from tests.fixtures.project_exports import maud_reference, powder, surface

PROGRAM = 'MAUD'
MAIN = 'project.par'
XRAY = {
    '_instrument.setup_polarization_coefficient': 0.5,
    '_instrument.setup_monochromator_twotheta': 0,
    '_instrument_profile.broad_lorentz_x': 0,
    '_instrument_profile.broad_lorentz_y': 0,
}
DOUBLE = {
    '_instrument.setup_wavelength_2': 1.54439,
    '_instrument.setup_wavelength_2_to_1_ratio': 0.5,
}
REGIONS = (
    'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
    '1 10 11.95\n2 30 31\n3 90.05 110\n'
)


def maud_values(text, tag):
    """Use CIF tokenization inside the FilePar object boundaries."""
    pieces = re.split(r'(?mi)^#\s*(?:end_)?(?:subordinateObject|custom_object).*$\n?', text)
    tokens = []
    for index, piece in enumerate(pieces):
        document = piece if re.search(r'(?mi)^data_', piece) else f'data_object_{index}\n' + piece
        for block in gemmi.cif.read_string(document):
            tokens.extend(block.find_values(tag))
    return tokens


def maud_numbers(text, tag):
    return [gemmi.cif.as_number(token) for token in maud_values(text, tag)]


def xray_source(root, *, overrides=None, sections='', background='1 0 10', links='salt 0.4()'):
    settings = {**XRAY, **(overrides or {})}
    experiment = powder.experiment_text(
        'xray', overrides=settings, sections=sections, background=background, links=links
    )
    if not background:
        experiment = experiment.replace(
            'loop_\n_background.id\n_background.order\n_background.coef\n\n', ''
        )
    return powder.write_project(root, 'xray', experiment=experiment)


def test_maud_points_scales_size_strain_zero_and_background(tmp_path):
    source = xray_source(
        tmp_path / 'Powder salt',
        overrides={
            '_instrument_profile.broad_lorentz_y': 0.05,
            '_instrument.calib_twotheta_offset': 0.03,
            '_background.type': 'polynomial',
            '_background.origin': 60,
            '_background.x_min': None,
            '_background.x_max': None,
        },
        background='1 0 0\n2 1 12',
        sections='loop_\n_microstructure.structure_id\n_microstructure.strain_model\n'
        '_microstructure.strain_gauss\nsalt isotropic 0.01\n',
    )
    text = surface.export(source, tmp_path / 'maud', PROGRAM, MAIN).read_text()
    expected = {
        '_riet_par_2-theta_offset': -0.03,
        '_riet_par_cryst_size': 2 * 1.54056 * 180 / (math.pi**1.5 * 0.05),
        '_riet_par_rs_microstrain': 0.1 * math.pi / (360 * math.sqrt(8 * math.log(2))),
        '_riet_par_phase_scale_factor': 0.4 * powder.CELL**6 / 4,
    }
    for tag, value in expected.items():
        assert any(
            math.isclose(found, value, rel_tol=1e-6) for found in maud_numbers(text, tag)
        ), 'MAUD holds the independently converted parameter: ' + tag
    assert maud_numbers(text, '_riet_par_caglioti_value')[:3] == pytest.approx([
        0.04,
        -0.02,
        0.1,
    ]), 'The Caglioti polynomial holds W, V and U in degrees squared'
    # 12 (x / 60 - 1) = -12 + 0.2 x, and MAUD's angle is u = x - 0.03: -12 + 0.2 (u + 0.03).
    assert maud_numbers(text, '_riet_par_background_pol') == pytest.approx([-11.994, 0.2]), (
        'The polynomial in x over 60 minus one is expressed in the angle that MAUD corrects'
    )
    x, observed, sigma = np.asarray(powder.observations('xray')).T
    positions = maud_numbers(text, '_pd_meas_position') or maud_numbers(
        text, '_pd_meas_2theta_scan'
    )
    np.testing.assert_array_equal(
        positions, x, err_msg='MAUD carries the unchanged measured positions'
    )
    np.testing.assert_array_equal(
        maud_numbers(text, '_pd_meas_intensity_total'),
        observed,
        err_msg='MAUD carries each input observation',
    )
    np.testing.assert_allclose(
        maud_numbers(text, '_pd_meas_intensity_sigma'),
        1 / sigma,
        rtol=1e-6,
        err_msg='MAUD stores inverse standard uncertainties',
    )


def test_maud_doublet_and_the_three_measured_exclusion_regions(tmp_path):
    source = xray_source(tmp_path / 'source', overrides=DOUBLE, sections=REGIONS)
    text = surface.export(source, tmp_path / 'maud', PROGRAM, MAIN).read_text()
    assert maud_numbers(text, '_diffrn_radiation_wavelength') == pytest.approx([
        1.54056,
        1.54439,
    ]), 'A MAUD doublet without sample broadening keeps both wavelengths'
    assert maud_numbers(text, '_diffrn_radiation_wavelength_wt') == pytest.approx([1, 0.5]), (
        'The second wavelength preserves its intensity relative to the first'
    )
    assert maud_numbers(text, '_riet_excl_2theta_range_min') == pytest.approx([
        9.95,
        29.975,
        90.025,
    ]), 'Interior and endpoint masks start beyond the last point that must be kept'
    assert maud_numbers(text, '_riet_excl_2theta_range_max') == pytest.approx([
        11.975,
        31.025,
        110.05,
    ]), 'The MAUD Region bounds retain precisely the specified excluded rows'


def object_paths(text):
    """The names of the enclosing objects and of the object itself, per object in file order."""
    paths, stack = [], []
    for end, name in re.findall(r'(?m)^#(end_)?subordinateObject_(.+)$', text):
        if end:
            assert stack.pop() == name, 'Each MAUD object closes inside the one that holds it'
        else:
            stack.append(name)
            paths.append(tuple(stack))
    assert not stack, 'Every MAUD object is closed'
    return paths


def test_maud_objects_nest_as_in_an_analysis_maud_saves(tmp_path):
    source = xray_source(tmp_path / 'source', overrides=DOUBLE, sections=REGIONS)
    text = surface.export(source, tmp_path / 'maud', PROGRAM, MAIN).read_text()
    # The refinement method comes before the sample, which holds layers, data sets and phases. A
    # data set holds its excluded regions, its instrument and its data file. The instrument's parts
    # are those of the MAUD analysis tests/fixtures/legacy_powder_projects/maud/one.par.
    pattern = ('DataFileSet_x',)
    instrument = (*pattern, 'Diffraction Instrument')
    tube = (*instrument, 'X-ray tube')
    atoms = ('salt', 'Atomic Structure')
    assert object_paths(text) == [
        ('Marqardt Least Squares',),
        ('layer1',),
        pattern,
        (*pattern, 'Region 1'),
        (*pattern, 'Region 2'),
        (*pattern, 'Region 3'),
        instrument,
        (*instrument, 'none cal'),
        (*instrument, 'Instrument disalignment'),
        (*instrument, 'Bragg-Brentano'),
        (*instrument, 'Theta-2Theta'),
        tube,
        (*tube, '1'),
        (*tube, '2'),
        (*instrument, 'Scintillation'),
        (*instrument, 'Caglioti PV'),
        (*instrument, 'none abs'),
        (*pattern, 'bank.xy'),
        ('salt',),
        ('salt', 'Delft'),
        ('salt', 'Isotropic'),
        atoms,
        (*atoms, 'Na1'),
        (*atoms, 'Cl1'),
    ], 'Every object of the analysis stands inside the object MAUD reads it from'


@pytest.mark.parametrize('zero', ['0.03', '0()'], ids=['nonzero', 'free'])
def test_maud_refuses_calibrated_zero_with_a_measured_mask(tmp_path, zero):
    source = xray_source(
        tmp_path / 'source',
        overrides={'_instrument.calib_twotheta_offset': zero},
        sections=REGIONS,
    )
    surface.refusal(source, tmp_path / 'maud', PROGRAM, r'(?i)zero.*excl|excl.*zero')


@pytest.mark.parametrize('term', ['size', 'instrument', 'strain'])
def test_maud_refuses_a_doublet_with_wavelength_dependent_widths(tmp_path, term):
    overrides = dict(DOUBLE)
    sections = ''
    if term == 'instrument':
        overrides['_instrument_profile.broad_lorentz_y'] = 0.05
    else:
        sections = (
            f'loop_\n_microstructure.structure_id\n_microstructure.{term}_model\n'
            f'_microstructure.{term}_lorentz\nsalt isotropic 0.05\n'
        )
    source = xray_source(tmp_path / 'source', overrides=overrides, sections=sections)
    surface.refusal(source, tmp_path / 'maud', PROGRAM, r'(?i)doublet|wavelength')


@pytest.mark.parametrize('mode', ['tof', 'neutron'])
def test_maud_names_unsupported_beam_modes(tmp_path, mode):
    source = powder.write_project(tmp_path / 'source', mode)
    surface.refusal(source, tmp_path / 'maud', PROGRAM, r'(?i)neutron|TOF|time.of.flight|X.ray')


@pytest.mark.parametrize(
    ('terms', 'reason'),
    [
        (
            {
                '_peak_profile.function': 'cwl_tch_pseudo_voigt_fcj',
                '_instrument_profile.asym_fcj_sl': 0.01,
                '_instrument_profile.asym_fcj_dl': 0.01,
            },
            r'(?i)FCJ|asymmetry|aperture',
        ),
        ({'_instrument_profile.broad_lorentz_x': 0.05}, r'(?i)Lorentz|tan'),
        ({'_instrument.calib_sample_displacement': 0.03}, r'(?i)displacement'),
        ({'_instrument.setup_polarization_coefficient': 0.75}, r'(?i)polari'),
        ({'_absorption.type': 'cylinder-hewat', '_absorption.mu_r': 0.3}, r'(?i)absorption'),
    ],
    ids=['fcj', 'lorentz-tan', 'displacement', 'polarisation', 'absorption'],
)
def test_maud_refuses_terms_its_instrument_cannot_represent(tmp_path, terms, reason):
    source = xray_source(tmp_path / 'source', overrides=terms)
    surface.refusal(source, tmp_path / 'maud', PROGRAM, reason)


def test_maud_refuses_two_pattern_scales_for_one_phase(tmp_path):
    source = xray_source(tmp_path / 'source', links='salt 0.01')
    (source / 'experiments/second.edi').write_text(
        powder.experiment_text(
            'xray',
            name='second',
            links='salt 0.02',
            overrides=XRAY,
        )
    )
    surface.refusal(source, tmp_path / 'maud', PROGRAM, r'(?i)multiple|two|one pattern')


def test_maud_preserves_distinct_phase_scales_and_flags(tmp_path):
    source = xray_source(tmp_path / 'source', links='salt 0.01()\nsecond 0.02')
    (source / 'structures/second.edi').write_text(powder.phase_text('second'))
    text = surface.export(source, tmp_path / 'maud', PROGRAM, MAIN).read_text()
    values = maud_values(text, '_riet_par_phase_scale_factor')
    assert [gemmi.cif.as_number(value) for value in values] == pytest.approx(
        [0.01 * powder.CELL**6 / 4, 0.02 * powder.CELL**6 / 4], rel=1e-6
    ), 'Both phases have separate volume-squared scales'
    assert ['(' in value for value in values] == [True, False], (
        'The first phase scale is free and the second phase scale is held'
    )


@pytest.mark.parametrize('fixed', [False, True])
def test_maud_background_segments_have_the_expected_fixed_projection(tmp_path, fixed):
    markers = '1 10 10\n2 110 110' if not fixed else '1 10 10()\n2 110 110'
    sections = (
        'loop_\n_background.id\n_background.position\n_background.intensity\n' + markers + '\n'
    )
    source = xray_source(
        tmp_path / 'source',
        sections=sections,
        background='',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
    )
    path = surface.export(source, tmp_path / 'maud', PROGRAM, MAIN, fixed=fixed)
    values = maud_values(path.read_text(), '_riet_par_background_pol')
    assert [gemmi.cif.as_number(value) for value in values] == pytest.approx([0, 1], abs=1e-6), (
        'The least-degree polynomial reproduces the fixed line in degrees'
    )
    assert all('(' not in value for value in values), (
        'A projected segment never creates a free polynomial term'
    )


def test_maud_refuses_background_projection_over_the_error_bound(tmp_path):
    segments = '\n'.join(f'{i} {10 + i} {200 * (i % 2)}' for i in range(101))
    sections = (
        'loop_\n_background.id\n_background.position\n_background.intensity\n' + segments + '\n'
    )
    source = xray_source(
        tmp_path / 'source',
        sections=sections,
        background='',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
    )
    surface.refusal(source, tmp_path / 'maud', PROGRAM, r'(?i)background|segment|polynomial')


def maud_background(text, x):
    """The background as MAUD 3.06 draws it over the measured angles.

    AngularDisalignment.calibrateX adds the polynomial of the offsets to the measured angle, and
    DiffrDataFile.computeBackground evaluates its power series at the angle that gives.
    """
    offsets = maud_numbers(text, '_riet_par_2-theta_offset')
    corrected = x + sum(value * x**power for power, value in enumerate(offsets))
    terms = maud_numbers(text, '_riet_par_background_pol')
    return sum(value * corrected**power for power, value in enumerate(terms))


# Each background in edi's own terms, and the same curve in closed form over the measured angle.
SEGMENTS = {'_background.type': 'line-segment', '_background.x_min': None}
CURVED_BACKGROUNDS = {
    'polynomial': (
        {'_background.type': 'polynomial', '_background.origin': 50, '_background.x_min': None},
        '1 0 175\n2 1 50\n3 2 -25',
        lambda x: 100 + 2 * x - 0.01 * x**2,
    ),
    'chebyshev': (
        {},
        '1 0 400\n2 1 -60\n3 2 35\n4 3 -20',
        lambda x: np.polynomial.chebyshev.chebval((x - 60) / 50, [400, -60, 35, -20]),
    ),
    'line': (SEGMENTS, '1 10 50\n2 110 250', lambda x: 30 + 2 * x),
    'bent-line': (
        SEGMENTS,
        '1 10 100\n2 60 130\n3 110 240',
        lambda x: np.interp(x, [10, 60, 110], [100, 130, 240]),
    ),
}


def curved_background_source(root, kind, zero):
    settings, points, _ = CURVED_BACKGROUNDS[kind]
    overrides = {**settings, '_instrument.calib_twotheta_offset': zero}
    if '_background.x_min' in settings:
        overrides['_background.x_max'] = None
    if settings is not SEGMENTS:
        return xray_source(root, overrides=overrides, background=points)
    sections = (
        'loop_\n_background.id\n_background.position\n_background.intensity\n' + points + '\n'
    )
    return xray_source(root, overrides=overrides, background='', sections=sections)


@pytest.mark.parametrize('zero', ['0.3', '-0.4', '0.3()'], ids=['plus', 'minus', 'free'])
@pytest.mark.parametrize('kind', CURVED_BACKGROUNDS)
def test_maud_draws_the_same_background_with_a_zero(tmp_path, kind, zero):
    from edi import Project  # noqa: PLC0415

    x, _, sigma = np.asarray(powder.observations('xray')).T
    expected = CURVED_BACKGROUNDS[kind][2](x)
    source = curved_background_source(tmp_path / 'source', kind, zero)
    project = Project.load(source)
    project.analysis.calculate()
    np.testing.assert_allclose(
        project.experiments['bank'].data.intensity_bkg,
        expected,
        rtol=1e-9,
        err_msg='The background is a function of the measured angle, whatever the zero',
    )
    text = surface.export(source, tmp_path / 'maud', PROGRAM, MAIN).read_text()
    offset = maud_values(text, '_riet_par_2-theta_offset')
    assert gemmi.cif.as_number(offset[0]) == -float(zero.removesuffix('()')), (
        'MAUD adds its offset to the measured angle, so it is the zero with the other sign'
    )
    assert ('(' in offset[0]) == zero.endswith('()'), 'A free zero stays free in MAUD'
    drawn = maud_background(text, x)
    if kind == 'bent-line':
        # A bend is only fitted by the polynomial: the zero must not change the fitted curve.
        level = curved_background_source(tmp_path / 'level', kind, '0')
        fitted = surface.export(level, tmp_path / 'level-maud', PROGRAM, MAIN).read_text()
        assert np.max(np.abs(drawn - expected) / sigma) <= 3, (
            'The polynomial stays within three standard uncertainties of the segments'
        )
        expected = maud_background(fitted, x)
    np.testing.assert_allclose(
        drawn,
        expected,
        rtol=1e-6,
        err_msg='MAUD draws the background of the project at every measured angle',
    )


# Sucrose, C12 H22 O11, in the order of the formula.
SUCROSE = {'C': 12, 'H': 22, 'O': 11}
# Its mass absorption coefficient at Mo K-alpha (17.445 keV) in cm2/g, from the NIST X-Ray Mass
# Attenuation Coefficients (Hubbell and Seltzer) of the elements, interpolated between 15 and
# 20 keV on logarithmic scales and added by mass.
MO_K_ALPHA = 0.71073
NIST_15_20_KEV = {'C': (0.8071, 0.4420), 'H': (0.3764, 0.3695), 'O': (1.836, 0.8651)}
MASS = {'C': 12.011, 'H': 1.008, 'O': 15.999}


def sucrose_absorption():
    energy = 12.398419843 / MO_K_ALPHA
    share = math.log(energy / 15) / math.log(20 / 15)
    total = sum(MASS[element] * count for element, count in SUCROSE.items())
    return sum(
        MASS[element] * count / total * low * (high / low) ** share
        for element, count in SUCROSE.items()
        for low, high in [NIST_15_20_KEV[element]]
    )


def test_maud_layer_keeps_the_intensity_of_a_weak_absorber(tmp_path):
    header, _ = powder.phase_text(group='P 1').split('\nNa1 ', 1)
    elements = [element for element, count in SUCROSE.items() for _ in range(count)]
    atoms = '\n'.join(
        f'{element}{i} {element} {0.05 + 0.2 * (i % 5)} {0.05 + 0.2 * (i // 5 % 5)} '
        f'{0.1 + 0.4 * (i // 25)} a 1 0.02 Uiso'
        for i, element in enumerate(elements)
    )
    experiment = powder.experiment_text(
        'xray', overrides={**XRAY, '_instrument.setup_wavelength': MO_K_ALPHA}
    )
    source = powder.write_project(
        tmp_path / 'source', 'xray', structure=f'{header}\n{atoms}\n', experiment=experiment
    )
    text = surface.export(source, tmp_path / 'maud', PROGRAM, MAIN).read_text()
    absorption = sucrose_absorption()
    assert absorption == pytest.approx(0.908, abs=5e-4), (
        'The tables of the elements give 0.908 cm2/g for sucrose'
    )
    # MAUD 3.06 multiplies a peak of a flat sample by 1 - exp(-2 t m / sin(theta)), with the
    # thickness t in units of 1e7 angstroms (Layer.getThicknessValue) and the mass absorption m
    # (Sample.getLayerAbsorption_new); from an exponent of 200 on the factor is exactly 1.
    (thickness,) = maud_numbers(text, '_riet_par_spec_layer_thickness')
    angles = np.asarray(powder.observations('xray'))[:, 0]
    exponent = 2 * thickness * 1e-7 * absorption / np.sin(np.radians(angles / 2))
    np.testing.assert_allclose(
        1 - np.exp(-exponent),
        1,
        rtol=1e-6,
        err_msg='The layer in MAUD must not lower a peak of a weak absorber at any angle',
    )


@pytest.mark.parametrize('interface', ['native', 'python'])
def test_maud_fixed_cli_matches_the_python_copy(tmp_path, interface):
    source = xray_source(tmp_path / 'Powder salt')
    before = powder.snapshot(source)
    model = surface.export(source, tmp_path / 'api', PROGRAM, MAIN, fixed=True)
    output = tmp_path / 'command'
    call = surface.command_export(source, output, PROGRAM, interface, fixed=True)
    assert call.returncode == 0, (
        'Both CLI surfaces route to MAUD with the fixed flag: ' + call.stderr
    )
    assert (output / model.name).read_bytes() == model.read_bytes(), (
        'MAUD bytes are the same through all export surfaces'
    )
    assert powder.snapshot(source) == before, (
        'MAUD copies the source project without editing its files'
    )


def test_maud_refuses_a_fixed_scale_with_a_moving_cell(tmp_path):
    source = xray_source(tmp_path / 'source', links='salt 0.4')
    (source / 'structures/salt.edi').write_text(powder.phase_text(cell_a='5.6402()'))
    surface.refusal(
        source, tmp_path / 'maud', PROGRAM, r'(?i)scale.*(cell|volume)|(cell|volume).*scale'
    )


@pytest.mark.parametrize('model', ['free-zero-size', 'gaussian-size'])
def test_maud_names_unsupported_crystallite_size_directions(tmp_path, model):
    if model == 'free-zero-size':
        tag, value = '_microstructure.size_lorentz', '0()'
    else:
        tag, value = '_microstructure.size_gauss', '0.000025'
    sections = (
        'loop_\n_microstructure.structure_id\n_microstructure.size_model\n'
        f'{tag}\nsalt isotropic {value}\n'
    )
    source = xray_source(tmp_path / 'source', sections=sections)
    surface.refusal(source, tmp_path / 'maud', PROGRAM, r'(?i)size|Gaussian')


def test_maud_retains_the_lead_ion_in_its_table_spelling(tmp_path):
    source = powder.lead_ion_project(tmp_path / 'source')
    text = surface.export(source, tmp_path / 'maud', PROGRAM, MAIN).read_text()
    assert 'Pb2+' in maud_values(text, '_atom_site_type_symbol'), (
        'MAUD uses the charged lead entry in its scattering table'
    )


@pytest.mark.parametrize('case', maud_reference.CASES)
def test_maud_zero_cycle_readback_and_conversion(tmp_path, case):
    path = Path(maud_reference.__file__).with_name('maud_matched_profiles.json')
    receipt = json.loads(path.read_text())
    row = receipt['cases'][case]
    assert row['cycles'] == 0 and row['monochromator'] == 26.35, (
        'The FilePar receipt uses the same fixed optical settings and zero cycles'
    )
    assert row['release_sha256'] == maud_reference.RELEASE_SHA256, (
        'The same pinned MAUD release calculates both jobs'
    )
    assert row['replay']['max_over_peak'] <= 1e-4, (
        'The emitted analysis reproduces its independently authored MAUD profile'
    )
    values = json.dumps(row['ycalc'], separators=(',', ':')).encode()
    assert hashlib.sha256(values).hexdigest() == row['ycalc_sha256'], (
        'The stored curve is the independent FilePar result for this model'
    )
    x = np.asarray(powder.observations('xray'))[:, 0]
    source = maud_reference.native_source(tmp_path / 'source', case)
    metrics = maud_reference.compare(
        (x, np.asarray(row['ycalc'])), maud_reference.native_control(source)
    )
    assert metrics['rms_over_peak'] <= 0.01, 'Native profile RMS stays inside the approved bound'
    assert metrics['net_area_relative_error'] <= 0.01, (
        'Native background-subtracted area stays inside the approved bound'
    )
