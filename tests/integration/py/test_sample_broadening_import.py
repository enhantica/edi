"""Import the original GSAS-II model and compare its fixed-parameter calculation."""

from __future__ import annotations

import gzip
import hashlib
import json
import math
from io import BytesIO
from pathlib import Path

import edi
import numpy as np
import pytest

FIXTURE = Path(__file__).resolve().parents[2] / 'fixtures' / 'sample_broadening' / 'gsas'
SIZE_MODELS = {
    'isotropic': 'isotropic',
    'uniaxial': 'uniaxial',
    'ellipsoidal': 'ellipsoid',
}
STRAIN_MODELS = {'isotropic': 'isotropic', 'generalized': 'stephens'}


GSAS_MODELS = [
    ('isotropic', 'isotropic'),
    ('uniaxial', 'isotropic'),
    ('ellipsoidal', 'isotropic'),
    ('isotropic', 'generalized'),
    ('ellipsoidal', 'generalized'),
]


@pytest.mark.parametrize('mode', ['cw', 'tof'])
@pytest.mark.parametrize('mixing', ['1', '0.5'])
@pytest.mark.parametrize(('size', 'strain'), GSAS_MODELS)
def test_gsas_sample_broadening_matches_source_pattern(tmp_path, mode, size, strain, mixing):
    case = f'{mode}-{size}-{strain}-{mixing}'
    project_bytes, reference = _gsas_case(case)
    source = tmp_path / 'source.gpx'
    source.write_bytes(project_bytes)
    project = edi.Project.load(source)
    experiment = project.experiments[0]
    sample = experiment.microstructure[experiment.linked_structures[0].structure_id]
    assert sample.strain_model == STRAIN_MODELS[strain], (
        'Imported GSAS-II microstrain resides in the phase sample model.'
    )
    if strain == 'generalized':
        s400 = next(
            row.value
            for row in experiment.microstructure_strain_coefficients
            if row.basis_label == 'S400'
        )
        # The source recipe puts 14400 in the first GSAS-II monoclinic strain slot.
        scale = 1e-12 if mode == 'cw' else 4e-12
        assert s400.value == pytest.approx(14400 * scale, rel=1e-10, abs=0), (
            'GSAS-II S400 reaches the plain fourth-power unit with the factor for its beam'
        )
        assert s400.units == 'Å⁻⁴', 'Python names the plain Stephens strain unit'

    project.calculate()
    _compare_gsas_pattern(experiment.data, reference, case)
    assert sample.size_model == SIZE_MODELS[size], (
        f'GSAS-II {size} imports as the declared model {SIZE_MODELS[size]}.'
    )
    if size == 'uniaxial':
        assert sample.size_axial_form == 'spheroid', (
            'A GSAS-II uniaxial ellipsoid imports as the selectable Spheroid form.'
        )


@pytest.mark.parametrize('mode', ['cw', 'tof'])
@pytest.mark.parametrize('mixing', ['1', '0.5'])
def test_manually_selected_spheroid_matches_gsas_import(tmp_path, mode, mixing):
    case = f'{mode}-uniaxial-isotropic-{mixing}'
    source_bytes, reference = _gsas_case(case)
    source = tmp_path / 'uniaxial.gpx'
    source.write_bytes(source_bytes)
    imported = edi.Project.load(source)
    imported.calculate()
    imported_data = imported.experiments[0].data
    imported_curve = np.asarray(imported_data.intensity_calc).copy()

    # The generator uses the same phase, instrument and isotropic strain for
    # these two inputs. Begin with the isotropic source so no imported axis,
    # basis or anisotropic size coefficients can supply the manual choice.
    start = tmp_path / 'isotropic.gpx'
    start.write_bytes(_gsas_case(f'{mode}-isotropic-isotropic-{mixing}')[0])
    manual = edi.Project.load(start)
    experiment = manual.experiments[0]
    phase = experiment.linked_structures[0].structure_id
    sample = experiment.microstructure[phase]
    assert sample.size_model == 'isotropic' and not experiment.microstructure_size_coefficients, (
        'Select Spheroid from a project without imported directional size coefficients.'
    )
    sample.size_model = 'uniaxial'
    sample.size_axial_form = 'spheroid'
    assert (sample.size_model, sample.size_axial_form) == ('uniaxial', 'spheroid'), (
        'The ordinary size and form setters select Spheroid.'
    )

    # GSAS-II Size lists equatorial first, axial second, in micrometres.
    # These are the non-equal dimensions and unique b axis in generate_gsas.py.
    sample.axis = (0, 1, 0)
    sample.size_mixing.value = float(mixing)
    coefficients = {
        row.basis_label: row.value
        for row in experiment.microstructure_size_coefficients
        if row.structure_id == phase
    }
    assert coefficients.keys() == {'D_perp', 'D_par'}, (
        'The selected Spheroid exposes its equatorial and parallel sizes.'
    )
    coefficients['D_perp'].value = 0.043
    coefficients['D_par'].value = 0.017
    manual.calculate()
    np.testing.assert_array_equal(
        experiment.data.axis(),
        imported_data.axis(),
        err_msg='Manual and imported Spheroids use the same observation coordinates.',
    )
    manual_curve = np.asarray(experiment.data.intensity_calc)
    difference = np.linalg.norm(manual_curve - imported_curve) / np.linalg.norm(imported_curve)
    assert difference <= 1e-8, (
        f'Manual and imported Spheroid give the same {mode} pattern, relative L2 {difference}.'
    )
    _compare_gsas_pattern(imported_data, reference, case)
    _compare_gsas_pattern(experiment.data, reference, case)


def _gsas_case(case):
    manifest = json.loads((FIXTURE / 'gsas-reference.json').read_text(encoding='ascii'))
    evidence = next(profile for profile in manifest['profiles'] if profile['case'] == case)
    project_bytes = gzip.decompress((FIXTURE / f'{case}.gpx.gz').read_bytes())
    published = gzip.decompress((FIXTURE / f'{case}.tsv.gz').read_bytes())
    assert hashlib.sha256(project_bytes).hexdigest() == evidence['gpx_sha256'], (
        'The imported GPX must preserve the project used by the independent pattern generator.'
    )
    assert hashlib.sha256(published).hexdigest() == evidence['profile_sha256'], (
        'The separate published-convolution and CW witnesses retain their original provenance.'
    )
    reference_bytes = published
    stock = None
    if case.startswith('tof-'):
        corrected = FIXTURE / 'corrected-tof'
        correction = json.loads((corrected / 'reference.json').read_text(encoding='ascii'))
        assert correction['gsas_ii_commit'] == manifest['gsas_ii_commit'], (
            'The stock and sign-corrected calculations use the same pinned GSAS-II revision.'
        )
        reference_bytes = gzip.decompress((corrected / f'{case}.tsv.gz').read_bytes())
        assert (
            hashlib.sha256(reference_bytes).hexdigest()
            == correction['profiles'][case]['profile_sha256']
        ), 'TOF parity uses the zero-cycle profile with the rising Lorentzian sign corrected.'

        stock_bytes = gzip.decompress((FIXTURE / 'stock-tof' / f'{case}.tsv.gz').read_bytes())
        assert hashlib.sha256(stock_bytes).hexdigest() == evidence['stock_profile_sha256'], (
            'The stock comparison retains the unmodified GSAS-II zero-cycle profile.'
        )
        regression = manifest['stock_tof_edi_regression']
        stock = (
            np.loadtxt(BytesIO(stock_bytes), unpack=True),
            regression['residuals'][case],
            regression['absolute_tolerance'],
        )
    reference_x, reference_y = np.loadtxt(BytesIO(reference_bytes), unpack=True)
    assert reference_x.size == evidence['points'] and np.linalg.norm(reference_y) > 0, (
        'The reference must cover the recorded grid and contain a nonzero powder signal.'
    )

    return project_bytes, (reference_x, reference_y, stock)


def _compare_gsas_pattern(pattern, reference, case):
    reference_x, reference_y, stock = reference
    np.testing.assert_allclose(
        pattern.axis(),
        reference_x,
        rtol=2e-8,
        atol=1e-8,
        err_msg='GSAS-II import retains the source instrument grid.',
    )
    candidate = np.asarray(pattern.intensity_calc)
    assert candidate.shape == reference_y.shape and np.isfinite(candidate).all(), (
        'Every point of the independent GSAS-II pattern is covered by the imported calculation.'
    )
    relative_l2 = np.linalg.norm(candidate - reference_y) / np.linalg.norm(reference_y)
    engine = 'sign-corrected GSAS-II' if stock is not None else 'GSAS-II'
    assert relative_l2 <= 0.01, (
        f'{case} must reproduce the {engine} forward pattern within 1% relative L2.'
    )
    if stock is not None:
        (stock_x, stock_y), measured_residual, tolerance = stock
        np.testing.assert_array_equal(stock_x, reference_x)
        stock_residual = np.linalg.norm(candidate - stock_y) / np.linalg.norm(stock_y)
        assert stock_residual == pytest.approx(measured_residual, abs=tolerance, rel=0), (
            f'{case} retains the recorded relative L2 residual against unmodified GSAS-II '
            'with its known TOF rising Lorentzian sign defect.'
        )


@pytest.mark.parametrize(
    ('case', 'family'),
    [
        ('harmonic', 'size'),
        ('platelet', 'size'),
        ('needle', 'size'),
        ('quadratic', 'size'),
        ('quadratic_cross', 'size'),
        ('stephens', 'strain'),
        *((f'harmonic_{code}', 'size') for code in (15, 16, 17, 19, 20, 21, 22)),
    ],
)
def test_fullprof_sample_broadening_matches_source_pattern(tmp_path, case, family):
    base = FIXTURE.parent / 'fullprof'
    manifest = json.loads((base / 'fullprof-reference.json').read_text(encoding='ascii'))
    evidence = next(profile for profile in manifest if profile['case'] == case)
    observed = (
        FIXTURE.parents[3] / 'knowledge/verification/fullprof/pd-neut-cwl_pbso4_basic/pbso4.dat'
    ).read_bytes()
    control = (base / case / f'{case}.pcr').read_bytes()
    reference_bytes = gzip.decompress((base / case / 'reference.tsv.gz').read_bytes())
    assert hashlib.sha256(observed).hexdigest() == evidence['inputs']['pbso4.dat'], (
        'The FullProf control and importer use the same measured-data companion.'
    )
    assert hashlib.sha256(control).hexdigest() == evidence['inputs'][f'{case}.pcr'], (
        'The imported PCR must be the fixed-parameter PCR used by the reference calculation.'
    )
    assert hashlib.sha256(reference_bytes).hexdigest() == evidence['profile_sha256'], (
        'The reference profile must contain the pinned FullProf calculation.'
    )
    source = tmp_path / f'{case}.pcr'
    source.write_bytes(control)
    (tmp_path / 'pbso4.dat').write_bytes(observed)
    project = edi.Project.load(source)
    experiment = project.experiments[0]
    sample = experiment.microstructure[experiment.linked_structures[0].structure_id]
    model = {
        'platelet': 'uniaxial',
        'needle': 'uniaxial',
        'quadratic': 'ellipsoid',
        'quadratic_cross': 'ellipsoid',
    }.get(case, 'harmonic' if case.startswith('harmonic_') else case)
    project.calculate()
    compare_fullprof_pattern(experiment.data, reference_bytes, case)
    assert getattr(sample, f'{family}_model') == model, (
        f'FullProf {case} imports as the declared model {model}.'
    )
    if case == 'stephens':
        _fullprof_stephens_boundary(project, tmp_path / 'exported')


def _fullprof_stephens_boundary(project, output):
    exported = Path(project.export('FullProf', output, fixed=True))
    lines = exported.read_text(encoding='utf-8').splitlines()
    names = ['S400', 'S040', 'S004', 'S220', 'S202', 'S022']
    headings = [
        i
        for i, line in enumerate(lines)
        if line.startswith('!') and line[1:].replace('_', '').split() == names
    ]
    assert len(headings) == 1, 'FullProf export retains the single ordered orthorhombic strain row'
    assert [float(token) for token in lines[headings[0] + 1].split()] == pytest.approx(
        [0.115, 0.219, 0.161, 0.042, 0.067, 0.089], rel=1e-9, abs=0
    ), 'Export writes the six original FullProf coefficients in the external convention'
    s400 = next(
        row.value
        for row in project.experiments[0].microstructure_strain_coefficients
        if row.basis_label == 'S400'
    )
    assert s400.value == pytest.approx(0.115 * (8 * math.log(2) * 1e-8), rel=1e-10, abs=0), (
        'The FullProf control S400 uses its own width convention at import'
    )


def compare_fullprof_pattern(pattern, reference_bytes, case):
    reference_x, reference_y = np.loadtxt(BytesIO(reference_bytes), unpack=True)
    np.testing.assert_allclose(
        pattern.axis(),
        reference_x,
        rtol=0,
        atol=0.0005,
        err_msg='FullProf import preserves the fixed-parameter reference grid.',
    )
    actual = np.asarray(pattern.intensity_calc)
    included = (reference_x > 10.0) & (reference_x < 155.45)
    assert np.isfinite(actual[included]).all() and np.count_nonzero(included) > 2000, (
        'The comparison covers the included FullProf profile from both low and high angles.'
    )
    expected = reference_y[included]
    relative_l2 = np.linalg.norm(actual[included] - expected) / np.linalg.norm(expected)
    assert relative_l2 <= 0.01, (
        f'FullProf {case} must reproduce the source forward pattern within 1% relative L2.'
    )


@pytest.mark.parametrize(
    ('name', 'size_model', 'strain_model', 'axial_form'),
    [
        ('lamn_pol_positive', 'harmonic', 'stephens', None),
        ('tof_harmonic', 'harmonic', 'none', None),
        ('tof_platelet', 'uniaxial', 'none', 'platelet'),
        ('tof_needle', 'uniaxial', 'none', 'needle'),
        ('tof_quadratic', 'ellipsoid', 'none', None),
        ('tof_stephens', 'none', 'stephens', None),
        ('tof_quadratic_cross', 'ellipsoid', 'none', None),
        *(
            (f'tof_harmonic_{code}', 'harmonic', 'none', None)
            for code in (15, 16, 17, 19, 20, 21, 22)
        ),
    ],
)
def test_fullprof_tof_models_match_source_pattern(
    tmp_path, name, size_model, strain_model, axial_form
):
    base = FIXTURE.parent / 'fullprof'
    companion = base / 'lamn_pol_positive'
    manifest = json.loads((base / 'fullprof-reference.json').read_text(encoding='ascii'))
    evidence = next(profile for profile in manifest if profile['case'] == name)
    inputs = {
        f'{name}.pcr': (base / name / f'{name}.pcr').read_bytes(),
        'respol.irf': (companion / 'respol.irf').read_bytes(),
        'lamn_pol.dat': gzip.decompress((companion / 'lamn_pol.dat.gz').read_bytes()),
    }
    assert {key: hashlib.sha256(value).hexdigest() for key, value in inputs.items()} == evidence[
        'inputs'
    ], 'The TOF import uses the same fixed inputs as the FullProf calculation.'
    polaris_rows = [line.split() for line in inputs['lamn_pol.dat'].splitlines() if line.strip()]
    assert all(len(row) == 5 and row[3:] == [b'1', b'0'] for row in polaris_rows), (
        'Every Polaris row contains X, Y, sigma and the same two unused control flags.'
    )
    observations = b''.join(b' '.join(row[:3]) + b'\n' for row in polaris_rows)
    for key, value in {**inputs, 'lamn_pol.dat': observations}.items():
        (tmp_path / key).write_bytes(value)
    project = edi.Project.load(tmp_path / f'{name}.pcr')
    experiment = project.experiments[0]
    sample = experiment.microstructure[experiment.linked_structures[0].structure_id]
    assert (sample.size_model, sample.strain_model) == (size_model, strain_model), (
        'TOF import retains the size and strain models selected in the source PCR.'
    )
    if axial_form is not None:
        assert sample.size_axial_form == axial_form and tuple(sample.axis) == (0, 0, 1), (
            'The FullProf vector selects the intended axial form and c axis.'
        )
    project.calculate()
    reference = gzip.decompress((base / name / 'reference.tsv.gz').read_bytes())
    assert hashlib.sha256(reference).hexdigest() == evidence['profile_sha256'], (
        'The TOF reference is the fixed-parameter FullProf calculation.'
    )
    _compare_fullprof_tof_pattern(experiment.data, reference, observations, name)


def _compare_fullprof_tof_pattern(pattern, reference, observations, name):
    x, y = np.loadtxt(BytesIO(reference), unpack=True)
    observed_x = np.loadtxt(BytesIO(observations), usecols=0)
    native_x = np.asarray(pattern.axis())
    # The PRF starts and ends at the control's calculation limits. Its
    # single-precision coordinates can differ by half a measured bin digit.
    tolerance = 0.0005 + 1e-10
    recorded = (observed_x >= x[0] - tolerance) & (observed_x <= x[-1] + tolerance)
    np.testing.assert_array_equal(
        native_x, observed_x[recorded], err_msg='FullProf TOF preserves the measured range.'
    )
    np.testing.assert_allclose(
        native_x,
        x,
        atol=tolerance,
        rtol=0,
        err_msg='Each calculated point matches its measured time to print precision.',
    )
    included = (x > 3000.0) & (x < 18700.0)
    calculated = np.asarray(pattern.intensity_calc)
    if name == 'lamn_pol_positive':
        # With the fixed PCR and DAT inputs, fp2k's residual responds to the
        # observation at 18687.498 us but ignores the one at 18698.699 us.
        # The latter belongs to the exclusion starting at 18700 us.
        boundary_channel = native_x == 18698.699
        assert np.count_nonzero(boundary_channel) == 1, (
            'The last excluded-side Polaris channel remains in the imported observations.'
        )
        assert np.isnan(calculated[boundary_channel]).all(), (
            'The last excluded-side Polaris channel has no calculated observation value.'
        )
        included &= ~boundary_channel
    actual = calculated[included]
    assert np.isfinite(actual).all() and np.count_nonzero(included) > 2000, (
        'The FullProf TOF comparison covers the included measured profile.'
    )
    expected = y[included]
    assert np.linalg.norm(actual - expected) / np.linalg.norm(expected) <= 0.01, (
        f'{name} TOF must match the independent FullProf pattern within 1% relative L2.'
    )
