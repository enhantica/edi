"""GSAS-II export fields and refusals from the independent powder job."""

import hashlib
import io
import json
import math
import os
import pickle  # noqa: S403 - the observer restricts the product records to data types
import re
import shutil
import subprocess
import sys
from pathlib import Path
from types import SimpleNamespace

import numpy as np
import pytest

from tests.fixtures.project_exports import powder, surface

REFERENCE = Path(powder.__file__).parent
GSAS = 'GSAS-II'
REL = 1e-6


class ExportRecords(pickle.Unpickler):  # noqa: S301 - fixed data-type map below
    """Read only the data types permitted by the GPX contract."""

    @staticmethod
    def find_class(module, name):
        if (
            module in {'numpy.core.multiarray', 'numpy._core.multiarray'}
            and name == '_reconstruct'
        ):
            return np._core.multiarray._reconstruct
        if module == 'numpy' and name in {'ndarray', 'dtype'}:
            return getattr(np, name)
        if module in {'GSASIIobj', 'GSASII.GSASIIobj'} and name == 'G2VarObj':
            return SimpleNamespace
        if (module, name) == ('_codecs', 'encode'):
            return lambda payload, encoding: (
                payload.encode('latin1') if encoding == 'latin1' else None
            )
        raise pickle.UnpicklingError(f'Unexpected GPX data class {module}.{name}')


def records(path):
    stream = io.BytesIO(path.read_bytes())
    result = {}
    while stream.tell() < len(stream.getbuffer()):
        assert stream.read(2) == b'\x80\x02', 'Every GSAS-II record uses pickle protocol two'
        stream.seek(-2, io.SEEK_CUR)
        record = ExportRecords(stream, encoding='latin1').load()
        result[record[0][0]] = {'data': record[0][1], **dict(record[1:])}
    return result


def exported(source, destination, *, fixed=False):
    from edi import Project  # noqa: PLC0415

    project = Project.load(source)
    result = Path(project.export(GSAS, destination, fixed=fixed))
    assert result == destination / 'project.gpx', (
        'GSAS-II reports its main project file in the requested copy'
    )
    assert (destination / 'export_notes.txt').read_text().strip(), (
        'The export includes a receipt of the conversion and differences'
    )
    return result


def bank_and_phase(tree):
    banks = [bank for name, bank in tree.items() if name.startswith('PWDR ')]
    assert len(banks) == 1, 'The single-bank job contains exactly one powder histogram'
    phase = tree['Phases']['salt']
    return banks[0], phase


def assert_observations(bank, mode):
    x, counts, sigma = np.asarray(powder.observations(mode)).T
    observed = bank['data'][1]
    np.testing.assert_array_equal(
        observed[0], x, err_msg='GPX keeps the measured axis, including TOF bin centres'
    )
    np.testing.assert_array_equal(
        observed[1],
        counts,
        err_msg='GPX keeps measured intensities in their source units',
    )
    np.testing.assert_allclose(
        observed[2],
        1 / sigma**2,
        rtol=REL,
        err_msg='GSAS-II weights are inverse variance',
    )


def assert_phase(phase):
    general = phase['General']
    assert general['Cell'][1:7] == pytest.approx([powder.CELL] * 3 + [90.0] * 3, abs=1e-5), (
        'The target phase retains the hand-written NaCl unit cell'
    )
    assert general['SGData']['SpGrp'] == 'F m -3 m', 'The target phase retains its cubic setting'
    assert len(general['SGData']['SGCen']) == 4, 'NaCl keeps all four face-centring translations'
    cx, ct, cs, cia = general['AtomPtrs']
    for atom, (label, element, coord, uiso) in zip(phase['Atoms'], powder.ATOMS, strict=True):
        assert atom[ct - 1 : ct + 1] == [label, element], (
            'NaCl site labels and species stay paired'
        )
        assert atom[cx : cx + 4] == pytest.approx([coord] * 3 + [1], abs=1e-5), (
            'Coordinates and chemical occupancy are preserved in each atom row'
        )
        assert atom[cia + 1] == pytest.approx(uiso, abs=1e-5), (
            'GSAS-II writes the source Uiso in square angstroms'
        )
        assert atom[cs + 1] == 4, 'Each NaCl site has its fourfold Wyckoff multiplicity'


@pytest.mark.parametrize('mode', ['neutron', 'tof'])
@pytest.mark.parametrize('fixed', [False, True], ids=['free-scale', 'fixed'])
def test_gsas_instrument_only_uses_the_hand_job_fields(tmp_path, mode, fixed):
    source = powder.write_project(tmp_path / 'Powder salt', mode)
    bank, phase = bank_and_phase(records(exported(source, tmp_path / 'copy', fixed=fixed)))
    assert_observations(bank, mode)
    assert_phase(phase)
    settings = bank['Instrument Parameters'][0]
    if mode == 'tof':
        expected = {
            'difC': 7476.91,
            'difA': -1.54,
            'difB': 0,
            '2-theta': 144.845,
            'fltPath': 7476.91 / (505.632 * math.sin(math.radians(144.845 / 2))),
            'alpha': 0.5971,
            'beta-0': 0.04,
            'beta-1': 0.01,
            'sig-0': 3,
            'sig-1': 30,
            'sig-2': 0,
            'X': 1.2,
            'Y': 0.75,
            'Z': 0.5,
        }
    else:
        expected = {
            'Lam': 2.4,
            'U': 1000 / (8 * math.log(2)),
            'V': -200 / (8 * math.log(2)),
            'W': 400 / (8 * math.log(2)),
            'X': 3,
            'Y': 5,
            'Z': 0,
        }
    assert {key: settings[key][1] for key in expected} == pytest.approx(expected, rel=REL), (
        'The hand-worked instrument conversion preserves widths, calibration and wavelength'
    )
    sample_scale, scale_free = bank['Sample Parameters']['Scale']
    assert sample_scale == pytest.approx(
        0.4 * powder.CELL**3 * (1 if mode == 'tof' else 100), rel=REL
    ), 'The histogram scale includes cell volume and the constant-wavelength factor'
    assert bool(scale_free) is not fixed, (
        'The histogram scale is the only requested free direction'
    )
    hap = next(iter(phase['Histograms'].values()))
    assert hap['Scale'] == [1, False], (
        'A one-phase conversion fixes the separate phase scale to unity'
    )
    assert hap['Size'][1][::2] == pytest.approx([1e6, 1]), (
        'Instrument-only width uses the finite fixed zero-size representation'
    )
    assert not any(hap['Size'][2]), 'The zero-size representation introduces no free parameters'
    if fixed:
        assert all(not setting[2] for setting in settings.values()), (
            'The fixed export disables instrument flags'
        )


def test_gsas_xray_doublet_fcj_polarisation_and_mask(tmp_path):
    overrides = {
        '_peak_profile.function': 'cwl_tch_pseudo_voigt_fcj',
        '_instrument_profile.asym_fcj_sl': 0.01,
        '_instrument_profile.asym_fcj_dl': 0.01,
        '_instrument.setup_wavelength_2': 1.54439,
        '_instrument.setup_wavelength_2_to_1_ratio': 0.5,
        '_instrument.setup_polarization_coefficient': 0.5,
        '_instrument.setup_monochromator_twotheta': 26.6,
        '_instrument.calib_twotheta_offset': 0.03,
        '_instrument.calib_sample_displacement': -0.0263429,
    }
    regions = (
        'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
        '1 10 11.95\n2 30 31\n3 90.05 110\n'
    )
    experiment = powder.experiment_text('xray', overrides=overrides, sections=regions)
    source = powder.write_project(tmp_path / 'source', 'xray', experiment=experiment)
    bank, _ = bank_and_phase(records(exported(source, tmp_path / 'copy')))
    settings = bank['Instrument Parameters'][0]
    norm = (1 + math.cos(math.radians(26.6)) ** 2) / 2
    expected = {
        'Lam1': 1.54056,
        'Lam2': 1.54439,
        'I(L2)/I(L1)': 0.5,
        'Zero': 0.03,
        'SH/L': 0.02,
        'Polariz.': 0.5 / norm,
    }
    assert {key: settings[key][1] for key in expected} == pytest.approx(expected, rel=REL), (
        'The x-ray export maps the doublet, angular zero, combined apertures and polarisation'
    )
    assert bank['Sample Parameters']['Scale'][0] == pytest.approx(
        0.4 * 100 * powder.CELL**3 * norm, rel=REL
    ), 'Polarisation normalization composes with the CW volume scaling'
    assert bank['Limits'][1] == pytest.approx([11.975, 90.025]), (
        'The fitted limits sit halfway to the excluded endpoint rows'
    )
    assert bank['Limits'][2] == pytest.approx([29.975, 31.025]), (
        'The internal exclusion includes both original endpoints'
    )


def test_gsas_lorentz_size_and_strain_follow_the_beam_conversion(tmp_path):
    source = powder.write_project(
        tmp_path / 'source',
        'tof',
        experiment=powder.experiment_text(
            'tof',
            sections='loop_\n_microstructure.structure_id\n_microstructure.size_model\n'
            '_microstructure.strain_model\n_microstructure.size_lorentz\n_microstructure.strain_lorentz\n'
            'salt isotropic isotropic 0.75 0.75\n',
        ),
    )
    _, phase = bank_and_phase(records(exported(source, tmp_path / 'copy')))
    hap = next(iter(phase['Histograms'].values()))
    assert hap['Size'][1][0] == pytest.approx(1e-4 * 7476.91 / 0.75, rel=REL), (
        'The TOF size is expressed in micrometres'
    )
    assert hap['Mustrain'][1][0] == pytest.approx(1e6 * 0.75 / 7476.91, rel=REL), (
        'The TOF strain is expressed in ppm'
    )


def assert_refused(source, destination, reason):
    from edi import Project  # noqa: PLC0415

    project = Project.load(source)
    with pytest.raises((RuntimeError, ValueError), match=reason):
        project.export(GSAS, destination)
    assert not destination.exists(), 'A refused project export leaves no partial output folder'


@pytest.mark.parametrize(
    ('mode', 'overrides', 'reason'),
    [
        (
            'neutron',
            {
                '_peak_profile.function': 'cwl_pseudo_voigt',
                '_instrument_profile.broad_lorentz_x': None,
                '_instrument_profile.broad_lorentz_y': None,
                '_instrument_profile.broad_lorentz_z': None,
            },
            r'(?i)profile|pseudo.voigt',
        ),
        (
            'tof',
            {
                '_peak_profile.function': 'tof_ikeda_carpenter',
                '_instrument_profile.storage_kappa': 0.2,
                '_instrument_profile.decay_beta_0': 21.668488,
                '_instrument_profile.decay_beta_1': None,
            },
            r'(?i)profile|ikeda',
        ),
        ('tof', {'_instrument_profile.rise_alpha_0': 0.1}, r'(?i)alpha|\u03b1'),
        ('tof', {'_instrument.calib_d_to_tof_reciprocal': 2}, r'(?i)reciprocal|difB'),
        (
            'neutron',
            {'_instrument_profile.broad_gauss_law': 'two_theta'},
            r'(?i)width|gauss|polynomial',
        ),
        (
            'xray',
            {'_instrument.setup_monochromator_twotheta': '26.6()'},
            r'(?i)monochromator|polari',
        ),
        (
            'xray',
            {
                '_instrument.setup_monochromator_twotheta': 26.6,
                '_instrument.setup_polarization_coefficient': '0.5()',
            },
            r'(?i)polari',
        ),
        (
            'neutron',
            {'_absorption.type': 'cylinder-hewat', '_absorption.mu_r': 0.3},
            r'(?i)absorption',
        ),
    ],
    ids=[
        'cw-profile',
        'tof-profile',
        'alpha-zero',
        'difb',
        'angle-width',
        'free-monochromator',
        'mixed-polarisation',
        'absorption',
    ],
)
def test_gsas_refuses_an_unrepresentable_instrument(tmp_path, mode, overrides, reason):
    source = powder.write_project(
        tmp_path / 'source',
        mode,
        experiment=powder.experiment_text(mode, overrides=overrides),
    )
    assert_refused(source, tmp_path / 'output', reason)


@pytest.mark.parametrize(
    ('sl', 'dl', 'reason'),
    [
        ('0.01', '0.02', r'(?i)aperture|FCJ|S/L'),
        ('0.01()', '0.01', r'(?i)aperture|FCJ|S/L'),
        ('0.01()', '0.01()', r'(?i)aperture|FCJ|tie|S/L'),
    ],
    ids=['unequal', 'one-free', 'two-untied'],
)
def test_gsas_declines_apertures_with_an_unrepresentable_direction(tmp_path, sl, dl, reason):
    experiment = powder.experiment_text(
        'neutron',
        overrides={
            '_peak_profile.function': 'cwl_tch_pseudo_voigt_fcj',
            '_instrument_profile.asym_fcj_sl': sl,
            '_instrument_profile.asym_fcj_dl': dl,
        },
    )
    assert_refused(
        powder.write_project(tmp_path / 'source', experiment=experiment),
        tmp_path / 'output',
        reason,
    )


@pytest.mark.parametrize('method', ['le_bail', 'pawley'])
def test_gsas_names_extracted_intensity_models_in_the_refusal(tmp_path, method):
    source = powder.write_project(
        tmp_path / 'source',
        structure=powder.phase_text(extras=f'_structure.calc_method {method}'),
    )
    assert_refused(source, tmp_path / 'output', '(?i)' + method.replace('_', r'[\s_-]+'))


def test_gsas_declines_fixed_scale_with_a_moving_cell(tmp_path):
    source = powder.write_project(
        tmp_path / 'source',
        structure=powder.phase_text(cell_a='5.6402()'),
        experiment=powder.experiment_text('neutron', links='salt 0.4'),
    )
    assert_refused(source, tmp_path / 'output', r'(?i)scale.*(cell|volume)|(cell|volume).*scale')


@pytest.mark.parametrize(
    ('mode', 'sample', 'width'),
    [
        pytest.param('neutron', 'size', '0.75', id='neutron-size'),
        pytest.param('tof', 'size', '0.75', id='tof-size'),
        pytest.param('tof', 'strain', '0.75', id='tof-strain'),
        pytest.param('neutron', 'size', '0.75()', id='free-neutron-size'),
        pytest.param('tof', 'size', '0.75()', id='free-tof-size'),
        pytest.param('tof', 'strain', '0.75()', id='free-tof-strain'),
    ],
)
def test_gsas_keeps_moving_beam_factor_separate_from_sample_widths(tmp_path, mode, sample, width):
    beam = {
        'neutron': {'_instrument.setup_wavelength': '2.4()'},
        'tof': {'_instrument.calib_d_to_tof_linear': '7476.91()'},
    }
    experiment = powder.experiment_text(
        mode,
        overrides=beam[mode],
        sections=_size_sections(width, sample=sample),
    )
    source = powder.write_project(tmp_path / 'source', mode, experiment=experiment)
    assert_refused(source, tmp_path / 'output', r'(?i)wavelength|difC|beam')


def test_gsas_export_is_a_copy_and_refuses_an_existing_destination(tmp_path):
    from edi import Project  # noqa: PLC0415

    source = powder.write_project(tmp_path / 'Powder salt')
    original = powder.snapshot(source)
    output = tmp_path / 'saved copy'
    exported(source, output, fixed=True)
    artifact = powder.snapshot(output)
    with pytest.raises((RuntimeError, ValueError), match=r'(?i)exists|overwrite'):
        Project.load(source).export(GSAS, output, fixed=True)
    assert powder.snapshot(output) == artifact, (
        'An existing export and all of its bytes are retained'
    )
    assert powder.snapshot(source) == original, (
        'The source project retains every saved byte after export'
    )


@pytest.mark.parametrize('surface', ['python', 'native'])
def test_gsas_both_cli_routes_make_the_same_project(tmp_path, surface):
    source = powder.write_project(tmp_path / 'Powder salt')
    model = exported(source, tmp_path / 'api', fixed=True)
    output = tmp_path / 'command'
    command = [sys.executable, '-m', 'edi']
    if surface == 'native':
        built = Path(__file__).resolve().parents[3] / 'build/ci/cli/easydiffraction'
        candidates = [os.environ.get('EDI_CLI_EXECUTABLE'), built, shutil.which('easydiffraction')]
        binary = next((path for path in candidates if path and Path(path).is_file()), None)
        assert binary, 'Set EDI_CLI_EXECUTABLE to the built standalone easydiffraction CLI'
        command = [str(binary)]
    run = subprocess.run(
        [*command, 'export', GSAS, str(source), str(output), '--fixed'],
        capture_output=True,
        text=True,
        timeout=20,
        check=False,
    )
    assert run.returncode == 0, (
        'The command exports the project through its normal interface: ' + run.stderr
    )
    assert (output / model.name).read_bytes() == model.read_bytes(), (
        'Python and both CLI paths write the same GPX'
    )


@pytest.mark.parametrize('mode', ['neutron', 'tof'])
def test_gsas_independent_zero_cycle_profile_matches_native_model(tmp_path, mode):
    from edi import Project  # noqa: PLC0415

    receipt = json.loads((REFERENCE / f'gsas_{mode}.json').read_text())
    reference = np.asarray(receipt['ycalc'])
    values = json.dumps(receipt['ycalc'], separators=(',', ':')).encode()
    assert hashlib.sha256(values).hexdigest() == receipt['ycalc_sha256'], (
        'The checked profile is the independently recorded GSAS-II calculation'
    )
    source = powder.write_project(tmp_path / 'source', mode)
    project = Project.load(source)
    project.analysis.calculate()
    data = project.experiments['bank'].data
    actual = np.asarray(data.intensity_calc)
    assert actual.shape == reference.shape, (
        'Both zero-cycle jobs calculate on the independent measured grid'
    )
    assert np.sqrt(np.mean((actual - reference) ** 2)) <= 0.01 * max(reference), (
        'The independent GSAS-II and native profiles agree within the plan RMS bound'
    )
    assert np.sum(actual - data.intensity_bkg) == pytest.approx(
        np.sum(reference - 10), rel=0.01
    ), 'The independent GSAS-II and native jobs agree in background-subtracted area'


def _size_sections(value, *, model='isotropic', sample='size'):
    return (
        'loop_\n_microstructure.structure_id\n'
        f'_microstructure.{sample}_model\n_microstructure.{sample}_lorentz\n'
        f'salt {model} {value}\n'
    )


@pytest.mark.parametrize('mode', ['neutron', 'tof'])
def test_gsas_refuses_a_free_zero_size(tmp_path, mode):
    source = powder.write_project(
        tmp_path / 'source',
        mode,
        experiment=powder.experiment_text(mode, sections=_size_sections('0()')),
    )
    assert_refused(source, tmp_path / 'output', r'(?i)size|zero')


@pytest.mark.parametrize('sample', ['size', 'strain'])
def test_gsas_names_anisotropic_sample_widths(tmp_path, sample):
    structure, sections = powder.anisotropic_sample(sample)
    source = powder.write_project(
        tmp_path / 'source',
        structure=structure,
        experiment=powder.experiment_text('neutron', sections=sections),
    )
    assert_refused(source, tmp_path / 'output', r'(?i)uniaxial|stephens|anisotrop')
    if sample == 'strain':
        from edi import Project  # noqa: PLC0415

        experiment_file = 'experiments/bank.edi'
        legacy = source / experiment_file
        legacy.write_text(legacy.read_text().replace('salt S004 100', 'salt S004 1630(210)'))
        original = legacy.read_bytes()
        expected = 1630 * 4e-12
        expected_su = 210 * 4e-12
        project = Project.load(source)
        saved = tmp_path / 'saved'
        project.save_as(saved)
        reopened = Project.load(saved)
        for state in (project, reopened):
            term = next(
                row.value
                for row in state.experiments[0].microstructure_strain_coefficients
                if row.basis_label == 'S004'
            )
            assert term.value == pytest.approx(expected, rel=1e-10, abs=0), (
                'The legacy S004 becomes 6.52e-9 at the first open and keeps it at the next'
            )
            assert term.uncertainty == pytest.approx(expected_su, rel=1e-10, abs=0), (
                'The same single conversion applies to the saved uncertainty'
            )
            assert term.units == 'Å⁻⁴', 'Both Python projects describe the value in plain units'
        document = (saved / experiment_file).read_text()
        assert '_edi.schema_version 8' in document.splitlines(), (
            'The saved experiment marks its plain coefficient units'
        )
        assert re.search(r'^salt\s+S004\s+6\.52e-9\(84\)$', document, re.MULTILINE), (
            'The marked experiment writes the scaled value and uncertainty together'
        )
        assert legacy.read_bytes() == original, 'Saving a copy preserves the original old input'
        assert_refused(saved, tmp_path / 'saved-output', r'(?i)stephens|anisotrop')


@pytest.mark.parametrize('width', ['0.01', '0.01()'])
def test_gsas_rejects_cw_size_with_moving_wavelength(tmp_path, width):
    source = powder.write_project(
        tmp_path / 'source',
        experiment=powder.experiment_text(
            'neutron',
            overrides={'_instrument.setup_wavelength': '1.54()'},
            sections=_size_sections(width),
        ),
    )
    assert_refused(source, tmp_path / 'output', r'(?i)wavelength|beam')


@pytest.mark.parametrize(
    ('anchors', 'reason'),
    [
        ('1 20 15()\n2 50 30()\n3 90 40()', r'(?i)background|line.segment'),
        ('1 20 15\n2 50 30()\n3 90 40', r'(?i)background|line.segment'),
    ],
)
def test_gsas_refuses_free_background_segments(tmp_path, anchors, reason):
    experiment = powder.experiment_text(
        'neutron',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
        background='',
        sections='loop_\n_background.id\n_background.position\n_background.intensity\n'
        + anchors
        + '\n',
    )
    experiment = experiment.replace(
        'loop_\n_background.id\n_background.order\n_background.coef\n\n', ''
    )
    assert_refused(
        powder.write_project(tmp_path / 'source', experiment=experiment),
        tmp_path / 'output',
        reason,
    )


def test_gsas_cw_size_mix_uses_wavelength_and_not_fwhm_squared(tmp_path):
    experiment = powder.experiment_text(
        'neutron',
        overrides={'_instrument.setup_wavelength': 1.54},
        sections='loop_\n_microstructure.structure_id\n_microstructure.size_model\n'
        '_microstructure.size_lorentz\n_microstructure.size_gauss\nsalt isotropic 0.01 0.000025\n',
    )
    source = powder.write_project(tmp_path / 'source', experiment=experiment)
    _, phase = bank_and_phase(records(exported(source, tmp_path / 'copy')))
    hap = next(iter(phase['Histograms'].values()))
    assert hap['Size'][1][0] == pytest.approx(1.8 * 1.54 / (100 * math.pi * 0.015), rel=REL), (
        'The CW crystallite size uses the sum of Lorentzian and square-root Gaussian widths'
    )
    assert hap['Size'][1][2] == pytest.approx(2 / 3, rel=REL), (
        'The Lorentzian share uses that same total width'
    )


def test_gsas_cw_uses_distinct_link_scales_for_two_phases(tmp_path):
    source = powder.write_project(
        tmp_path / 'source',
        experiment=powder.experiment_text('neutron', links='salt 0.01()\nsecond 0.02'),
    )
    (source / 'structures/second.edi').write_text(powder.phase_text('second'))
    tree = records(exported(source, tmp_path / 'copy'))
    bank = next(data for key, data in tree.items() if key.startswith('PWDR '))
    assert bank['Sample Parameters']['Scale'] == [1, False], (
        'The shared histogram scale is held at one'
    )
    for name, value, free in [('salt', 0.01, True), ('second', 0.02, False)]:
        hap = next(iter(tree['Phases'][name]['Histograms'].values()))
        assert hap['Scale'][0] == pytest.approx(value * 100 * powder.CELL**3, rel=REL), (
            'Each phase keeps its own volume-corrected scale'
        )
        assert bool(hap['Scale'][1]) is free, 'Freeing one phase scale never enables the other'


def test_gsas_refuses_an_instrument_width_table(tmp_path):
    overrides = {'_instrument_profile.kind': 'table'}
    overrides.update({f'_instrument_profile.broad_gauss_{key}': 0 for key in 'uvw'})
    overrides.update({f'_instrument_profile.broad_lorentz_{key}': 0 for key in 'xyz'})
    table = (
        'loop_\n_instrument_profile_table.two_theta\n'
        '_instrument_profile_table.broad_gauss_fwhm\n_instrument_profile_table.broad_lorentz_fwhm\n'
        '10 0.08 0.05\n110 0.16 0.07\n'
    )
    source = powder.write_project(
        tmp_path / 'source',
        experiment=powder.experiment_text('neutron', overrides=overrides, sections=table),
    )
    assert_refused(source, tmp_path / 'copy', r'(?i)width|table|resolution')


@pytest.mark.parametrize('mode', ['neutron', 'tof'])
def test_gsas_keeps_a_free_beam_factor_with_no_sample_broadening(tmp_path, mode):
    beam = {
        'neutron': ('setup_wavelength', '2.4()', 'Lam'),
        'tof': ('calib_d_to_tof_linear', '7476.91()', 'difC'),
    }
    key, value, target = beam[mode]
    source = powder.write_project(
        tmp_path / 'source',
        mode,
        experiment=powder.experiment_text(mode, overrides={f'_instrument.{key}': value}),
    )
    bank, phase = bank_and_phase(records(exported(source, tmp_path / 'copy')))
    assert bank['Instrument Parameters'][0][target][2], (
        'Instrument-only broadening allows the source beam factor to remain free'
    )
    hap = next(iter(phase['Histograms'].values()))
    assert hap['Size'][1][0] == pytest.approx(1e6), (
        'A free beam factor does not remove the fixed GSAS-II zero-size representation'
    )


def test_gsas_refuses_antitranslation_magnetic_symmetry(tmp_path):
    root = Path(__file__).resolve().parents[3]
    control = root / 'tests/fixtures/magnetic_type_iv/pnma-free.edi'
    text = re.sub(r'(?m)^data_\S+', 'data_salt', control.read_text(), count=1)
    source = powder.write_project(tmp_path / 'source', structure=text)
    assert_refused(source, tmp_path / 'copy', r'(?i)anti.translation|type.?iv|magnetic group')


def cosio_magnetic_source(directory, *, free_j2):
    root = Path(__file__).resolve().parents[3]
    control = (
        root / 'tests/fixtures/projects/pd-neut-cwl_cosio-d20_2k/project/structures/cosio.edi'
    )
    structure = control.read_text().replace('data_cosio', 'data_salt', 1)
    if not free_j2:
        structure = structure.replace('Co Co2+ dipole 0()', 'Co Co2+ dipole 0', 1)
    return powder.write_project(directory, structure=structure)


def test_gsas_uses_paired_phases_for_cw_magnetic_scattering(tmp_path):
    source = cosio_magnetic_source(tmp_path / 'source', free_j2=False)
    phases = records(exported(source, tmp_path / 'copy'))['Phases']
    phase_records = [phase for name, phase in phases.items() if name != 'data']
    assert sorted(phase['General']['Type'] for phase in phase_records) == [
        'magnetic',
        'nuclear',
    ], 'One magnetic structure becomes precisely the paired nuclear and magnetic GSAS-II phases'
    first, second = phase_records
    assert first['General']['Cell'][1:7] == pytest.approx(second['General']['Cell'][1:7]), (
        'The paired phases keep an identical structural cell'
    )
    scales = [next(iter(phase['Histograms'].values()))['Scale'][0] for phase in phase_records]
    assert scales[0] == pytest.approx(scales[1], rel=1e-6), (
        'The matching nuclear and magnetic scales are tied at the same starting value'
    )


def test_gsas_ties_the_paired_cells_by_the_orthorhombic_terms(tmp_path):
    # GSAS-II varies A0, A1 and A2 for the Laue class mmm of Pnma (its cellVary rule).
    # The row layout read here is a pin of today's output.
    source = cosio_magnetic_source(tmp_path / 'source', free_j2=False)
    rows = records(exported(source, tmp_path / 'copy'))['Constraints']['data']['Phase']
    ties = sorted(
        row[0][1].name
        for row in rows
        if row[-1] == 'e'
        and row[0][1].name == row[1][1].name
        and row[0][1].name[:1] == 'A'
        and row[0][1].name[1:].isdigit()
    )
    assert ties == ['A0', 'A1', 'A2'], 'The two phases share the three orthorhombic cell terms'


def test_gsas_refuses_a_free_magnetic_j2_coefficient(tmp_path):
    source = cosio_magnetic_source(tmp_path / 'source', free_j2=True)
    assert_refused(source, tmp_path / 'copy', r'(?i)j2.*fix|fix.*j2')


def test_gsas_refuses_a_tof_crossover_calibration(tmp_path):
    overrides = {
        '_instrument.calib_d_to_tof_law': 'crossover',
        '_instrument.calib_d_to_tof_quadratic': 0,
        '_instrument_profile.rise_alpha_1': 0,
        '_instrument_profile.decay_beta_0': 0,
        '_instrument_profile.decay_beta_1': 0,
        '_instrument_profile.rise_time_epithermal_0': 3,
        '_instrument_profile.decay_time_epithermal_0': 5,
        '_instrument_profile.rise_time_thermal_0': 7,
        '_instrument_profile.decay_time_thermal_0': 9,
        '_instrument.calib_d_to_tof_thermal_offset': 0,
        '_instrument.calib_d_to_tof_thermal_linear': 7500,
        '_instrument.calib_d_to_tof_thermal_reciprocal': 0.1,
        '_instrument.calib_crossover_position': 1.2,
        '_instrument.calib_crossover_width': 0.5,
    }
    source = powder.write_project(
        tmp_path / 'source',
        'tof',
        experiment=powder.experiment_text('tof', overrides=overrides),
    )
    assert_refused(source, tmp_path / 'copy', r'(?i)crossover')


@pytest.mark.parametrize(
    ('mode', 'sample'), [('neutron', 'size'), ('tof', 'size'), ('tof', 'strain')]
)
@pytest.mark.parametrize('width', ['0.01', '0.01()'], ids=['held-width', 'free-width'])
def test_gsas_names_a_width_with_a_tied_beam_factor(tmp_path, mode, sample, width):
    key, relation = {
        'neutron': ('setup_wavelength', 'target = 6 * source'),
        'tof': ('calib_d_to_tof_linear', 'target = 18692.275 * source'),
    }[mode]
    source = powder.write_project(
        tmp_path / 'source',
        mode,
        experiment=powder.experiment_text(mode, sections=_size_sections(width, sample=sample)),
    )
    surface.constrain(
        source, f'bank.instrument.{key}', 'bank.linked_structure.salt.scale', relation
    )
    assert_refused(source, tmp_path / 'copy', r'(?i)wavelength|difC|beam')


@pytest.mark.parametrize('aperture', ['0.01()', '0.0005()'], ids=['within-floor', 'below-floor'])
def test_gsas_free_equal_aperture_tie_preserves_one_direction(tmp_path, aperture):
    experiment = powder.experiment_text(
        'neutron',
        overrides={
            '_peak_profile.function': 'cwl_tch_pseudo_voigt_fcj',
            '_instrument_profile.asym_fcj_sl': aperture,
            '_instrument_profile.asym_fcj_dl': aperture,
        },
    )
    source = powder.write_project(tmp_path / 'source', experiment=experiment)
    surface.constrain(
        source,
        'bank.instrument_profile.asym_fcj_sl',
        'bank.instrument_profile.asym_fcj_dl',
        'target = source',
    )
    if aperture == '0.0005()':
        assert_refused(source, tmp_path / 'copy', r'(?i)floor|minimum|aperture|0\.002')
        return
    bank, _ = bank_and_phase(records(exported(source, tmp_path / 'copy')))
    setting = bank['Instrument Parameters'][0]['SH/L']
    assert setting[1] == pytest.approx(0.02), (
        'The combined aperture has the sum of the two tied values'
    )
    assert setting[2], 'The tied aperture preserves its one free direction'


@pytest.mark.parametrize('program', ['GSAS-II', 'Jana2020'])
def test_a_nonzero_adp_tie_offset_is_refused(tmp_path, program):
    structure = powder.phase_text().replace(
        f'{powder.ATOMS[0][3]} Uiso',
        f'{powder.ATOMS[0][3]}() Uiso',
    )
    source = powder.write_project(tmp_path / 'source', structure=structure)
    surface.constrain(
        source,
        'salt.atom_site.Cl1.adp_iso',
        'salt.atom_site.Na1.adp_iso',
        'target = 0.005 + 2 * source',
    )
    surface.refusal(source, tmp_path / 'copy', program, r'(?i)tie|offset|constraint|relation')


def test_gsas_refuses_a_grey_magnetic_group(tmp_path):
    from tests.fixtures.magnetic_pnma import commensurate  # noqa: PLC0415

    structure = commensurate.structure(**commensurate.VALID['grey-zero'])
    structure = re.sub(r'(?m)^data_\S+', 'data_salt', structure, count=1)
    source = powder.write_project(tmp_path / 'source', structure=structure)
    assert_refused(source, tmp_path / 'copy', r'(?i)gr[ae]y|type.?ii')


def test_gsas_refuses_the_unsupported_diamond_origin(tmp_path):
    structure = powder.phase_text(group='F d -3 m', extras='_space_group.coord_system_code 1')
    structure = structure.replace('0.5 0.5 0.5 b', '0.5 0.5 0.5 a')
    source = powder.write_project(tmp_path / 'source', structure=structure)
    assert_refused(source, tmp_path / 'copy', r'(?i)origin|setting')


def test_gsas_writes_the_full_beta_tensor_as_u(tmp_path):
    source = powder.beta_source(tmp_path / 'source')
    _, phase = bank_and_phase(records(exported(source, tmp_path / 'gpx', fixed=True)))
    _, atom_type, _, adp = phase['General']['AtomPtrs']
    atom = next(row for row in phase['Atoms'] if row[atom_type - 1] == 'Na1')
    assert atom[adp] == 'A', 'The beta atom becomes an anisotropic U atom in the GPX'
    assert atom[adp + 2 : adp + 8] == pytest.approx(powder.beta_as_u(), rel=1e-6), (
        'The GPX stores the six independently converted beta components in U units'
    )


def test_gsas_retains_the_lead_ion_in_its_table_spelling(tmp_path):
    source = powder.lead_ion_project(tmp_path / 'source')
    _, phase = bank_and_phase(records(exported(source, tmp_path / 'copy')))
    _, type_column, _, _ = phase['General']['AtomPtrs']
    lead = next(atom for atom in phase['Atoms'] if atom[type_column - 1] == 'Pb1')
    assert lead[type_column] == 'Pb+2', (
        'GSAS-II uses the charged lead entry in its scattering table'
    )


@pytest.mark.parametrize('mode', ['neutron', 'tof'])
def test_gsas_keeps_zero_size_local_to_the_unbroadened_phase(tmp_path, mode):
    source = powder.write_project(
        tmp_path / 'source',
        mode,
        experiment=powder.experiment_text(
            mode,
            links='salt 0.01()\nsecond 0.02',
            sections=_size_sections('0.01').replace('salt isotropic', 'second isotropic'),
        ),
    )
    (source / 'structures/second.edi').write_text(powder.phase_text('second'))
    tree = records(exported(source, tmp_path / 'copy'))
    banks = [data for key, data in tree.items() if key.startswith('PWDR ')]
    assert len(banks) == 1, 'Two linked phases share one measured powder histogram'
    phases = tree['Phases']
    salt = next(iter(phases['salt']['Histograms'].values()))
    second = next(iter(phases['second']['Histograms'].values()))
    assert salt['Size'][1][0] == pytest.approx(1e6), (
        'The unbroadened phase retains its fixed zero-size representation'
    )
    size = 1e-4 * powder.DIFC / 0.01 if mode == 'tof' else 1.8 * 2.4 / (100 * math.pi * 0.01)
    assert second['Size'][1][0] == pytest.approx(size, rel=REL), (
        'The second phase has its own physical size conversion at the same fixed beam factor'
    )


def test_gsas_cw_strain_is_independent_of_a_free_wavelength(tmp_path):
    source = powder.write_project(
        tmp_path / 'source',
        experiment=powder.experiment_text(
            'neutron',
            overrides={'_instrument.setup_wavelength': '2.4()'},
            sections=_size_sections('0.057296()', sample='strain'),
        ),
    )
    bank, phase = bank_and_phase(records(exported(source, tmp_path / 'copy')))
    hap = next(iter(phase['Histograms'].values()))
    assert bank['Instrument Parameters'][0]['Lam'][2], 'A free CW wavelength stays free'
    assert hap['Mustrain'][1][0] == pytest.approx(100 * math.pi * 0.057296 / 0.018, rel=REL), (
        'CW microstrain uses the target coefficient without a wavelength factor'
    )
    assert hap['Mustrain'][2][0], 'The independent CW Lorentzian strain stays free as well'


def test_gsas_refuses_a_half_free_size_conversion(tmp_path):
    sections = (
        'loop_\n_microstructure.structure_id\n_microstructure.size_model\n'
        '_microstructure.size_lorentz\n_microstructure.size_gauss\n'
        'salt isotropic 0.01() 0.000025\n'
    )
    source = powder.write_project(
        tmp_path / 'source',
        experiment=powder.experiment_text('neutron', sections=sections),
    )
    assert_refused(source, tmp_path / 'copy', r'(?i)size|Gaussian|Lorentz')


def test_gsas_fixed_segments_are_a_pointwise_fixed_background(tmp_path):
    experiment = powder.experiment_text(
        'neutron',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
        background='',
        sections=(
            'loop_\n_background.id\n_background.position\n_background.intensity\n'
            '1 20 11\n2 50 23\n3 90 37\n'
        ),
    ).replace('loop_\n_background.id\n_background.order\n_background.coef\n\n', '')
    source = powder.write_project(tmp_path / 'source', experiment=experiment)
    tree = records(exported(source, tmp_path / 'copy'))
    phase = tree['Phases']['salt']
    bank_name = next(iter(phase['Histograms']))
    back_name, multiplier, free = tree[bank_name]['Background'][1]['background PWDR']
    assert back_name != bank_name and not free, (
        'GSAS-II references a separate background histogram with a fixed multiplier'
    )
    x, counts = tree[back_name]['data'][1][:2]
    grid = np.asarray(powder.observations('neutron'))[:, 0]
    np.testing.assert_array_equal(x, grid, err_msg='The background uses the measured grid')
    np.testing.assert_allclose(
        multiplier * counts,
        np.interp(grid, [20, 50, 90], [11, 23, 37]),
        rtol=REL,
        err_msg='The fixed histogram preserves every line segment and both exterior heights',
    )
