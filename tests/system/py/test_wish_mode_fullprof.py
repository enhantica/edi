"""WISH magnetic intensity and amplitude-fit gates against independent FullProf."""

import edi
import numpy as np
import pytest

from tests.fixtures.symmetry_mode_fitting import wish_reference as ref


def loaded(tmp_path, *, fixed):
    project = edi.Project.load(ref.stage_control(tmp_path / 'input', fixed=fixed))
    assert len(project.experiments) == 4 and len(project.structures) == 2, (
        'The WISH comparison retains all four observed banks and both physical phases'
    )
    structures = [
        s
        for s in project.structures
        if any(p.name == 'value' and p.units == 'bohr_magnetons' for p in s.parameters)
    ]
    assert len(structures) == 1, 'The WISH mode phase retains the FullProf basis on import'
    modes = [
        p for p in structures[0].parameters if p.name == 'value' and p.units == 'bohr_magnetons'
    ]
    targets = np.asarray([v['value'] for v in ref.amplitudes().values()]) * ref.amplitude_scales()
    assert len(modes) == len(targets) == 18, 'The WISH mode basis retains all eighteen amplitudes'
    assert [p.value for p in modes] == pytest.approx(targets, abs=1e-5), (
        'WISH imports retain the FullProf amplitudes in the declared cell-normalized basis'
    )
    return project, modes


def calculate_fixed_project(tmp_path):
    project, _ = loaded(tmp_path, fixed=True)
    for parameter in project.parameters:
        parameter.free = False
    project.analysis.calculate()
    return project


def compare_fixed_intensities(project, bank):
    experiment = project.experiments[ref.BANKS.index(bank)]
    expected = ref.profile(bank)
    grid = np.asarray(experiment.data.time_of_flight)
    tof_tolerance = 0.01
    in_profile = (grid >= expected[0, 0] - tof_tolerance) & (
        grid <= expected[-1, 0] + tof_tolerance
    )
    included = in_profile & ref.included_points(bank, grid)
    expected = expected[ref.included_points(bank, expected[:, 0])]
    calculated = np.asarray(experiment.data.intensity_calc)[included]
    assert len(calculated) == len(expected), (
        'WISH has exactly one calculated channel per included FullProf profile row'
    )
    assert grid[included] == pytest.approx(expected[:, 0], rel=0, abs=tof_tolerance), (
        'WISH comparison aligns every included TOF channel within FullProf printed precision'
    )
    assert np.all(np.isfinite(calculated)), (
        'Every point included by the independent WISH model has a finite calculated intensity'
    )
    # The independent PLT background is removed from both curves; no scale is fitted.
    signal = expected[:, 2] - expected[:, 4]
    relative_l2 = np.linalg.norm(calculated - expected[:, 2]) / np.linalg.norm(signal)
    assert relative_l2 <= ref.PROFILE_RELATIVE_L2, (
        'Fixed WISH intensities meet the existing one-percent FullProf profile bound'
    )

    windows = ref.magnetic_windows(bank)
    assert len(windows) == 2, (
        'Each WISH bank checks two independently indexed magnetic peak windows'
    )
    for low, high in windows:
        window = (expected[:, 0] >= low) & (expected[:, 0] <= high)
        signal = expected[window, 2] - expected[window, 4]
        assert np.linalg.norm(signal) > 0, (
            'Every WISH magnetic window has nonzero reference signal'
        )
        error = np.linalg.norm(calculated[window] - expected[window, 2]) / np.linalg.norm(signal)
        assert error <= ref.PROFILE_RELATIVE_L2, (
            'Each indexed WISH magnetic peak meets the unchanged one-percent FullProf bound'
        )


@pytest.mark.parametrize('bank', [4])
def test_wish_calculated_intensities_match_fullprof_at_fixed_amplitudes(tmp_path, bank):
    compare_fixed_intensities(calculate_fixed_project(tmp_path), bank)


def test_wish_fit_by_amplitude_matches_fullprof_standard_uncertainties(tmp_path):
    project, modes = loaded(tmp_path, fixed=False)
    for parameter in project.parameters:
        parameter.free = False
    targets = list(ref.amplitudes().values())
    for parameter, target in zip(modes, targets, strict=True):
        if target['su'] > 0:
            parameter.value *= 0.8
            parameter.free = True
    assert sum(p.free for p in modes) == 14, (
        'The WISH fit varies the fourteen FullProf magnetic amplitudes and keeps its fixed modes'
    )
    project.analysis.fit()
    actual = np.asarray([p.value for p in modes]) / ref.amplitude_scales()
    expected = np.asarray([v['value'] for v in targets])
    sigma = np.asarray([v['su'] for v in targets])
    # Unpolarized intensities identify the magnetic domain only up to global reversal.
    sign = 1 if np.linalg.norm(actual - expected) <= np.linalg.norm(actual + expected) else -1
    errors = abs(sign * actual - expected)
    assert np.all(errors[sigma > 0] <= sigma[sigma > 0]), (
        'Every fitted WISH amplitude matches FullProf within its independent standard uncertainty'
    )
    assert actual[sigma == 0] == pytest.approx(expected[sigma == 0], abs=1e-10), (
        'The WISH amplitude fit preserves the four modes that FullProf held fixed'
    )
