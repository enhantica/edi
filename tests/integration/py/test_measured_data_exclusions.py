"""Automatic exclusion against observed D20 data and analytic patterns."""

from math import exp
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
D20_DATA = ROOT / 'docs/user/cli/pd-neut-cwl_cosio-d20_2k/project/experiments/d20.edi'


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
    detect_regions()
    return tuple(experiment.excluded_regions)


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


def test_time_of_flight_does_not_exclude_a_beam_shaped_signal(tmp_path):
    measured = []
    for i in range(500):
        flight_time = 1500 + i * 10
        intensity = 60 + 1100 * max(0, 1 - i / 20) + 150 * min(1, max(0, (i - 40) / 20))
        measured.append((flight_time, intensity, 3))
    project = load_powder(tmp_path, measured, beam_mode='time-of-flight')
    assert detect(project.experiments['pattern']) == (), (
        'TOF observations with the same intensity shape remain unexcluded'
    )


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
