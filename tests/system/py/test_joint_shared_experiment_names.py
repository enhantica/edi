"""A shared width follows its experiment through a joint fit and project save."""

from pathlib import Path

import edi as engine
import numpy as np
import pytest

from tests.fixtures.parametric_series import cases

WIDTH = 'peak.broad_gauss_w'
LEADER_START = 0.18
PEER_START = 0.24
CUBIC = Path(cases.__file__).with_name('cubic')


def write_project(root, names, *, dotted_first, locked):
    leader, peer = names
    order = names if dotted_first else names[::-1]
    for folder in ('structures', 'experiments', 'analysis'):
        (root / folder).mkdir(parents=True)
    (root / 'project.edi').write_text('_edi.schema_version 3\n_metadata.name "Two banks"\n')
    structure = (CUBIC / 'structures/phase.edi').read_text().replace('()', '')
    (root / 'structures/phase.edi').write_text(structure)

    observed = np.loadtxt(CUBIC / 'scan/p0.xy')
    template = (CUBIC / 'experiments/0_zeta.edi').read_text().split('loop_\n_data.two_theta')[0]
    template = template.replace('_peak.broad_gauss_u 0.1()', '_peak.broad_gauss_u 0.12')
    template = template.replace('_peak.broad_gauss_v -0.02()', '_peak.broad_gauss_v -0.03')
    for index, name in enumerate(order):
        is_peer = name == peer
        width = PEER_START if is_peer else LEADER_START
        free = '' if is_peer and locked else '()'
        text = template.replace('data_zeta', f'data_{name}', 1)
        text = text.replace('_peak.broad_gauss_w 0.17()', f'_peak.broad_gauss_w {width}{free}')
        if is_peer and locked:
            text += (
                '_instrument_file.locked yes\nloop_\n'
                '_instrument_file_item.tag\n_instrument_file_item.value\n'
                f"'_peak.broad_gauss_w' {width}\n"
            )
        text += '\nloop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n'
        intensities = observed[:, 1]
        if is_peer:
            # Broaden the observations so separate widths would fit differently.
            padded = np.pad(intensities, 1, mode='edge')
            intensities = np.convolve(padded, [0.2, 0.6, 0.2], mode='valid')
        text += ''.join(
            f'{x:.17g} {y:.17g} {sigma:.17g}\n'
            for x, y, sigma in zip(observed[:, 0], intensities, observed[:, 2], strict=True)
        )
        (root / 'experiments' / f'{index}_{name}.edi').write_text(text)

    analysis = (
        '_edi.schema_version 3\n_fitting_mode.type joint\n_minimizer.max_iterations 25\n'
        '_minimizer.chi_square_tolerance 1e-10\nloop_\n'
        '_joint_fit.experiment_id\n_joint_fit.weight\n'
    )
    weights = ''.join(f'{name} 1\n' for name in order)
    (root / 'analysis/analysis.edi').write_text(analysis + weights)
    cases.append_shared(root, [f'{leader}.{WIDTH}'])
    return order


def calculate_and_fit(project, names, *, locked):
    experiments = [project.experiments[name] for name in names]
    leader, peer = (experiment.peak.broad_gauss_w for experiment in experiments)
    assert leader.free, 'The selected experiment must retain its free width'
    assert peer.free == (not locked), 'Only the instrument lock may fix the peer width'

    project.analysis.calculate()
    expected_peer_width = PEER_START if locked else LEADER_START
    assert peer.value == pytest.approx(expected_peer_width), (
        'Calculation must apply the width tie only while both instruments permit it'
    )
    before = [np.asarray(experiment.data.intensity_calc).copy() for experiment in experiments]
    assert all(profile.size and np.ptp(profile) > 0 for profile in before), (
        'Calculation must produce a powder pattern with peaks for each experiment'
    )

    project.analysis.fit()
    assert leader.value != pytest.approx(LEADER_START, abs=1e-4), (
        'The joint fit must update the free width from its starting value'
    )
    expected_peer_width = PEER_START if locked else leader.value
    assert peer.value == pytest.approx(expected_peer_width, abs=1e-8), (
        'The joint fit must keep the locked peer width or tie it to the free leader'
    )
    widths_and_scales = [leader.value, peer.value]
    widths_and_scales.extend(
        experiment.linked_structures['phase'].scale.value for experiment in experiments
    )
    project.analysis.calculate()
    after = [np.asarray(experiment.data.intensity_calc).copy() for experiment in experiments]
    return before, widths_and_scales, after


def exercise_project(root, names, *, dotted_first, locked):
    order = write_project(root, names, dotted_first=dotted_first, locked=locked)
    project = engine.Project.load(root)
    assert tuple(experiment.name for experiment in project.experiments) == order, (
        'The loaded project must exercise the requested order of the two experiments'
    )
    initial = calculate_and_fit(project, names, locked=locked)
    saved = root.with_name(root.name + '-saved')
    project.save_as(saved)
    lines = (saved / 'analysis/analysis.edi').read_text().splitlines()
    assert f'{names[0]}.{WIDTH}' in [line.strip().strip('\'"') for line in lines], (
        'Saving must keep the Shared declaration under the same experiment, even while locked'
    )
    reopened = engine.Project.load(saved)
    reopened.experiments[names[0]].peak.broad_gauss_w.value = LEADER_START
    return initial, calculate_and_fit(reopened, names, locked=locked)


@pytest.mark.parametrize('dotted_first', [True, False], ids=['dotted-first', 'plain-first'])
@pytest.mark.parametrize('locked', [False, True], ids=['unlocked', 'locked'])
def test_joint_shared_width_is_independent_of_experiment_names(tmp_path, dotted_first, locked):
    reference = exercise_project(
        tmp_path / 'reference', ('alpha', 'zeta'), dotted_first=dotted_first, locked=locked
    )
    renamed = exercise_project(
        tmp_path / 'renamed', ('bank.2', 'bank'), dotted_first=dotted_first, locked=locked
    )
    stages = ('first fit', 'reopened fit')
    for stage, actual, expected in zip(stages, renamed, reference, strict=True):
        before, fitted, after = actual
        reference_before, reference_fitted, reference_after = expected
        np.testing.assert_allclose(
            before,
            reference_before,
            rtol=1e-8,
            atol=1e-8,
            equal_nan=False,
            err_msg=f'{stage}: renaming the experiments must preserve the initial powder patterns',
        )
        np.testing.assert_allclose(
            fitted,
            reference_fitted,
            rtol=1e-6,
            atol=1e-8,
            equal_nan=False,
            err_msg=f'{stage}: experiment names must preserve the fitted widths and scales',
        )
        np.testing.assert_allclose(
            after,
            reference_after,
            rtol=1e-6,
            atol=1e-8,
            equal_nan=False,
            err_msg=f'{stage}: renaming the experiments must preserve the fitted powder patterns',
        )
