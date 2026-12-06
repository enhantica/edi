"""Calibrate D1A against Balzar's annealed standard, then recover ceria sizes."""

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
        parameter = getattr(gaussian.experiment.peak, name)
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
        getattr(standard.experiment.peak, name).value = getattr(
            gaussian.experiment.peak, name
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
        instrument = getattr(sample.experiment.peak, name)
        instrument.value = getattr(standard.experiment.peak, name).value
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
