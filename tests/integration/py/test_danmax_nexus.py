"""DanMAX layouts from plaid-xrd and the NeXus NXazint1d definition."""

import math

import pytest

from tests.fixtures.online_links.project import FIXTURE


def read_danmax(name):
    from edi import ExperimentFactory  # noqa: PLC0415

    return ExperimentFactory.from_data_path(
        name=name,
        data_path=FIXTURE / f'danmax-{name}.h5',
        sample_form='powder',
        beam_mode='constant wavelength',
        radiation_probe='xray',
        scattering_type='bragg',
    )


@pytest.mark.parametrize(
    ('name', 'sigma'),
    [('norm', [5.0, 5.0, 6.0]), ('stored', [1.25, 2.5, 4.25])],
    ids=['normalized', 'explicit-errors'],
)
def test_danmax_norm_masks_bins_and_stored_errors_take_precedence(name, sigma):
    experiment = read_danmax(name)
    pattern = experiment.data
    assert experiment.instrument.setup_wavelength.value == pytest.approx(0.354231), (
        'The monochromator wavelength of 0.0354231 nm is 0.354231 Å'
    )
    assert list(pattern.two_theta) == [11.0, 14.0, 16.0], (
        'The zero-norm bin is omitted from the angular axis even when stored errors exist'
    )
    assert list(pattern.intensity_meas) == [100.0, 225.0, 576.0], (
        'The declared signal supplies the corrected values for the same retained bins'
    )
    assert list(pattern.intensity_meas_su) == pytest.approx(sigma), (
        'Use each stored standard uncertainty if present, otherwise the square root of I over norm'
    )


def test_danmax_definition_selects_its_default_reciprocal_plot_and_energy():
    experiment = read_danmax('q')
    pattern = experiment.data
    # CODATA hc in keV Å, followed by Q = 4π sin(θ) / λ.
    wavelength = 12.398419843320026 / 17.5
    angles = [
        math.degrees(2 * math.asin(q * wavelength / (4 * math.pi))) for q in (1.25, 2.5, 4.0, 5.0)
    ]
    assert experiment.instrument.setup_wavelength.value == pytest.approx(wavelength, abs=3e-5), (
        'The NXazint1d monochromator energy sets the wavelength in Å'
    )
    assert list(pattern.two_theta) == pytest.approx(angles, abs=1e-3), (
        'Use the NXazint1d radial axis in reciprocal Å despite the file default pointing elsewhere'
    )
    assert list(pattern.intensity_meas) == [20.0, 41.0, 73.0, 125.0], (
        'The selected NXazint1d plot supplies its own signal values'
    )


@pytest.mark.parametrize('name', ['data1d', 'dataxrd1d'])
def test_legacy_danmax_angle_signal_and_errors(name):
    pattern = read_danmax(name).data
    assert list(pattern.two_theta) == [8.25, 13.0, 19.5], (
        'The historical DanMAX angle dataset contains two-theta in degrees'
    )
    assert list(pattern.intensity_meas) == [44.0, 91.0, 128.0], (
        'The historical DanMAX signal supplies the first pattern'
    )
    assert list(pattern.intensity_meas_su) == [1.5, 3.25, 7.0], (
        'The historical DanMAX error dataset supplies the corresponding standard uncertainties'
    )
