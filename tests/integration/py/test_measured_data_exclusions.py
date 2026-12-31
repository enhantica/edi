"""Automatic exclusion against observed D20 data and analytic patterns."""

from math import exp
from pathlib import Path

import edi
import pytest
from edi.verification import restrict_to_included

from tests.fixtures.unmeasured_powder import BEAM_MODES, observations, plain_bragg_rows

ROOT = Path(__file__).resolve().parents[3]
D20_DATA = ROOT / 'tests/fixtures/projects/pd-neut-cwl_cosio-d20_2k/project/experiments/d20.edi'


def load_powder(tmp_path, rows, beam_mode='constant wavelength'):
    path = tmp_path / 'measured.xye'
    path.write_text(''.join(f'{x} {y} {sigma}\n' for x, y, sigma in rows), encoding='utf-8')
    project = edi.Project(name='measured')
    project.experiments.add_from_data_path(
        name='pattern',
        data_path=path,
        sample_form='powder',
        beam_mode=beam_mode,
        radiation_probe='neutron',
        scattering_type='bragg',
    )
    return project


def detect(experiment):
    detect_regions = getattr(experiment.excluded_regions, 'auto_detect', None)
    assert callable(detect_regions), 'Powder experiments expose automatic exclusion to Python'
    detected = tuple(detect_regions())
    derived = getattr(experiment, 'unmeasured_regions', ())
    assert sorted([*experiment.excluded_regions, *derived]) == sorted(detected), (
        'The detector returns both stored measured regions and data-derived unmeasured runs'
    )
    return detected


def test_d20_excludes_the_beam_and_its_low_angle_shoulder(tmp_path):
    data = D20_DATA.read_text(encoding='utf-8').split('_data.intensity_meas_su\n', 1)[1]
    measured = [tuple(map(float, line.split())) for line in data.splitlines() if line.strip()]
    project = load_powder(tmp_path, measured)
    regions = detect(project.experiments['pattern'])
    assert len(regions) == 1, 'The D20 detector proposes only the low-angle region'
    ((start, end),) = regions
    # The raw shoulder tops out near 5.3°. FullProf masks through 5.996° on a 0.1° grid.
    assert start <= measured[0][0] and 5.2953 <= end <= 6.096, (
        'The D20 exclusion covers the direct beam and its rising shoulder through the plateau'
    )


@pytest.mark.parametrize('signal', ['near-start-peak', 'scan-start-beam', 'unfinished-tail'])
def test_synthetic_scan_requires_a_completed_beam_at_its_start(tmp_path, signal):
    grid = [0.125 + i * 0.05 for i in range(1200)]
    measured = []
    for x in grid:
        bragg = 800 * max(0, 1 - abs(x - 25) / 0.3)
        if signal == 'scan-start-beam':
            beam = 1200 * max(0, 1 - x / 3.2)
            beam += 130 * min(1, max(0, (x - 3.2) / 1.4))
        elif signal == 'near-start-peak':
            beam = 1200 * max(0, 1 - abs(x - 0.475) / 0.35)
        else:
            beam = 1200 * exp(-0.7 * (x - grid[0]))
        measured.append((x, 90 + beam + bragg, 2))
    project = load_powder(tmp_path, measured)
    regions = detect(project.experiments['pattern'])
    if signal == 'scan-start-beam':
        assert len(regions) == 1, 'A strong low-angle step yields one exclusion'
        ((start, end),) = regions
        assert start <= grid[0] and 4.55 <= end <= 4.85, (
            'The exclusion spans the levelled shoulder and preserves the later Bragg peak'
        )
    else:
        assert regions == (), 'A near-start peak or an unfinished tail yields no region'


@pytest.mark.parametrize('noisy', [False, True], ids=['clean', 'noisy'])
def test_time_of_flight_excludes_only_unreliable_ends(tmp_path, noisy):
    measured = []
    for i in range(600):
        flight_time = 2000 + i * 40
        sample_peak = 250 * exp(-(((i - 280) / 14) ** 2))
        amplitude = 95 if noisy and (i < 90 or i >= 510) else 3
        intensity = 120 + sample_peak + (-1) ** i * amplitude
        measured.append((flight_time, intensity, 3))
    project = load_powder(tmp_path, measured, beam_mode='time-of-flight')
    regions = detect(project.experiments['pattern'])
    if noisy:
        assert len(regions) == 2, 'The independently constructed unstable TOF ends are separate'
        (start, settled), (noisy_tail, end) = regions
        # The constructed noise switches at 5600 and 22400 microseconds on a 40-microsecond grid.
        assert start <= 2000 and 5480 <= settled <= 5720, (
            'The first exclusion stops when the short-TOF pattern settles'
        )
        assert 22280 <= noisy_tail <= 22520 and end >= measured[-1][0], (
            'The last exclusion begins at the noisy long-TOF tail and reaches the last sample'
        )
    else:
        assert regions == (), 'Stable counts at both ends leave the full pattern included'


def test_single_crystal_load_does_not_exclude_reflections(tmp_path):
    path = tmp_path / 'measured.hkl'
    path.write_text('1 1 0 41 2\n2 1 0 73 4\n3 2 0 290 9\n', encoding='utf-8')
    experiment = edi.ExperimentFactory.from_data_path(
        name='crystal',
        data_path=path,
        sample_form='single crystal',
        beam_mode='constant wavelength',
        radiation_probe='neutron',
        scattering_type='bragg',
    )
    assert detect(experiment) == (), 'Single-crystal reflections remain unexcluded'


@pytest.mark.parametrize('beam_mode', BEAM_MODES, ids=['cwl', 'tof'])
@pytest.mark.parametrize('padded', [True, False], ids=['padded', 'measured'])
def test_python_detects_runs_and_keeps_measured_points(tmp_path, beam_mode, padded):
    rows, expected = observations(beam_mode, padded)
    project = load_powder(tmp_path, rows, beam_mode=beam_mode)
    experiment = project.experiments['pattern']
    admitted = plain_bragg_rows(rows)
    assert (
        list(
            zip(
                experiment.data.axis(),
                experiment.data.intensity_meas,
                experiment.data.intensity_meas_su,
                strict=True,
            )
        )
        == admitted
    ), 'The plain Bragg reader drops only the nonpositive row with positive uncertainty'
    assert len(rows) - len(admitted) == int(padded), (
        'The padded fixture exercises exactly one nonpositive row with positive uncertainty'
    )
    assert sorted(detect(experiment)) == expected, (
        'Python proposes both padded ends and the isolated unmeasured point only'
    )
    assert list(experiment.unmeasured_regions) == expected and not experiment.excluded_regions, (
        'The padded and isolated runs are listed separately from stored user regions'
    )
    assert restrict_to_included(experiment, experiment.data.axis()).tolist() == [
        x for x, _, su in admitted if su > 0
    ], 'The included population omits only the unmeasured observations'
