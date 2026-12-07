"""Calibrate against Balzar's annealed standards, then recover ceria sizes."""

from pathlib import Path

import edi
import numpy as np
import pytest

from tools.testing.fit_policy import generated_project

FIXTURE = Path(__file__).resolve().parents[2] / 'fixtures/sample_broadening/balzar/generate.py'
GENERATOR = generated_project(FIXTURE)


def _load(root, name):
    root /= name
    for relative, data in GENERATOR['project_files'](name).items():
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    return edi.Project.load(root)


@pytest.mark.parametrize('model', ['isotropic', 'ellipsoid'])
def test_d1a_broadened_ceria_recovers_balzar_sizes(tmp_path, model):
    gaussian = _load(tmp_path, 'd1a-gaussian')
    # First locate the Gaussian instrument solution with positive physical ADPs.
    # This avoids a broad starting profile being fitted by negative Lorentz widths.
    for site in gaussian.structure.atom_sites:
        site.adp_iso.free = False
    gaussian_start = ('broad_lorentz_x', 'broad_lorentz_y')
    for name in gaussian_start:
        parameter = getattr(gaussian.experiment.instrument_profile, name)
        parameter.value = 0
        parameter.free = False
    gaussian_fit = gaussian.fit()
    assert gaussian_fit.converged and gaussian_fit.rwp < 0.1, (
        'The annealed Gaussian prefit must determine a resolved instrument starting profile'
    )

    standard = _load(tmp_path, 'd1a-annealed')
    for site in standard.structure.atom_sites:
        site.adp_iso.free = False
    for name in GENERATOR['INSTRUMENT_WIDTHS']:
        getattr(standard.experiment.instrument_profile, name).value = getattr(
            gaussian.experiment.instrument_profile, name
        ).value
    for target, source in (
        (standard.structure.cell.length_a, gaussian.structure.cell.length_a),
        (
            standard.experiment.instrument.calib_twotheta_offset,
            gaussian.experiment.instrument.calib_twotheta_offset,
        ),
        (standard.experiment.linked_structure.scale, gaussian.experiment.linked_structure.scale),
    ):
        target.value = source.value
    for target, source in zip(
        standard.experiment.background, gaussian.experiment.background, strict=True
    ):
        target.coef.value = source.coef.value
    standard_result = standard.fit()
    assert standard_result.converged and standard_result.rwp < gaussian_fit.rwp, (
        'The independently measured annealed standard must determine the instrument widths'
    )
    sample = _load(tmp_path, f'd1a-{model}')
    for name in GENERATOR['INSTRUMENT_WIDTHS']:
        instrument = getattr(sample.experiment.instrument_profile, name)
        instrument.value = getattr(standard.experiment.instrument_profile, name).value
        assert not instrument.free, 'The calibrated widths stay fixed in the sample fit'
    result = sample.fit()
    assert result.converged and result.iterations > 0, (
        'The broadened data determine size with the instrument fixed and strain zero'
    )
    apparent = sample.experiment.apparent_sizes('ceria')
    # Table 3 gives approximately 5% standard uncertainties. Use 10% relative
    # (about 2 standard uncertainties) for the two D1A zero-strain estimators.
    expected = GENERATOR['REFERENCE']['d1a_zero_strain_table_3_nm']
    for quantity, published in expected.items():
        sizes = apparent['size_lvol' if quantity == 'volume' else 'size_larea']
        assert len(sizes) > 5 and np.isfinite(sizes).all(), (
            'Several D1A reflections report an apparent size'
        )
        np.testing.assert_allclose(
            sizes,
            published,
            rtol=0.10,
            atol=0,
            err_msg=f'The D1A {quantity}-weighted size matches zero-strain Balzar Table 3',
        )


def _calibrate_round_robin(tmp_path_factory, beam):
    standard = _load(tmp_path_factory.mktemp(beam), f'{beam}-annealed')
    for site in standard.structure.atom_sites:
        site.adp_iso.free = False
    result = standard.fit()
    assert result.converged and result.iterations > 0 and result.rwp < 0.2, (
        f'{beam}: the independently measured annealed standard must calibrate the instrument'
    )
    return standard


@pytest.fixture(scope='module')
def calibrated_round_robin(tmp_path_factory):
    return {
        beam: _calibrate_round_robin(tmp_path_factory, beam) for beam in ('birmingham', 'hrpd')
    }


@pytest.mark.parametrize('beam', ['birmingham', 'hrpd'])
@pytest.mark.parametrize('model', ['isotropic', 'ellipsoid'])
def test_measured_ceria_recovers_published_zero_strain_sizes(
    tmp_path, calibrated_round_robin, beam, model
):
    standard = calibrated_round_robin[beam]
    sample = _load(tmp_path, f'{beam}-{model}')
    width_names = GENERATOR['BIRMINGHAM_WIDTHS' if beam == 'birmingham' else 'HRPD_WIDTHS']
    for name in width_names:
        parameter = getattr(sample.experiment.instrument_profile, name)
        parameter.value = getattr(standard.experiment.instrument_profile, name).value
        assert not parameter.free, f'{beam}: instrument widths stay fixed in the broadened fit'
    if beam == 'hrpd':
        sample.structure.cell.length_a.value = standard.structure.cell.length_a.value
        sample.experiment.linked_structure.scale.value = (
            standard.experiment.linked_structure.scale.value
        )
        for site in sample.structure.atom_sites:
            site.adp_iso.free = False
        for name in ('linear', 'quadratic', 'offset'):
            tag = f'calib_d_to_tof_{name}'
            getattr(sample.experiment.instrument, tag).value = getattr(
                standard.experiment.instrument, tag
            ).value
    result = sample.fit()
    assert result.converged and result.iterations > 0 and result.rwp < 0.2, (
        f'{beam}: the broadened data determine size with calibrated widths and zero strain'
    )
    sizes = sample.experiment.apparent_sizes('ceria')
    # Table 3 gives standard uncertainties of about 5% for both estimators.
    reference = GENERATOR['REFERENCE'][f'{beam}_zero_strain_table_3_nm']
    for quantity, published in reference.items():
        values = sizes['size_lvol' if quantity == 'volume' else 'size_larea']
        assert len(values) > 5 and np.isfinite(values).all(), (
            f'{beam}: multiple powder reflections must report finite apparent sizes'
        )
        np.testing.assert_allclose(
            values,
            published,
            rtol=0.10,
            atol=0,
            err_msg=f'{beam}: {quantity}-weighted size matches zero-strain Balzar Table 3',
        )
