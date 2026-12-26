"""Phase identities through each fit path, persistence and a changed-free-set refit."""

import math
import re
import shutil

import numpy as np
import pytest

from tests.fixtures.parametric_series.cases import replace_line
from tests.fixtures.phase_factors.reference import axial_profiles
from tests.fixtures.project_save.reference import declared_rule, six_digits
from tests.fixtures.saved_spelling.profile_bounds import (
    assert_factor_rounding,
    factor_errors,
    phase_errors,
    polynomial_error,
    polynomial_values,
)
from tests.fixtures.xray_doublet import phase_membership as doublet_phase
from tests.integration.py.test_anisotropic_adps import loop_rows
from tests.system.py.test_latest_fit_uncertainty import ENGINE, vehicle
from tests.system.py.test_powder_r_factors import (
    factors,
    profile_checks,
    record,
    saved_profile,
    scan_dataset_row,
    scan_template_background,
)


def isolated_patterns(root, *, zero_background=False):
    parts = []
    for selected in range(2):
        project = ENGINE.Project.load(root)
        experiment = project.experiments[0]
        if zero_background:
            for term in experiment.background_terms:
                term.coef.value = 0
        for index, link in enumerate(experiment.linked_structures):
            link.scale.value = (0.8, 1.2)[index] if index == selected else 0.0
        project.analysis.calculate()
        parts.append(
            np.asarray(experiment.data.intensity_calc).copy()
            - np.asarray(experiment.data.intensity_bkg).copy()
        )
    return parts


def data_text(grid, observed, sigma):
    return ''.join(
        f'{x:.17g} {y:.17g} {s:.17g}\n' for x, y, s in zip(grid, observed, sigma, strict=True)
    )


def phase_vehicle(root, mode):
    vehicle(root, 'multiphase')
    for key, lengths in (('phase', (4.1, 3.95, 2.0)), ('other', (3.6, 3.3, 2.0))):
        path = root / f'structures/{key}.edi'
        text = path.read_text()
        for axis, length in zip('abc', lengths, strict=True):
            text = re.sub(rf'(?m)^_cell.length_{axis} .+$', f'_cell.length_{axis} {length}', text)
        path.write_text(text.replace('0.7 0.3', '0.7 0').replace('0.3 0.8', '0.3 0'))
    experiment = root / 'experiments/bank.edi'
    header = experiment.read_text().split('loop_\n_data.')[0]
    header = header.replace('phase 0\nother 0', 'phase 0.8\nother 1.2')
    width = (
        '_instrument_profile.broad_gauss_w'
        if '_edi.schema_version 6\n' in header
        else '_peak.broad_gauss_w'
    )
    header = replace_line(header, f'{width} 0.15', f'{width} 0.0025')
    header = header.replace('1 0 4()\n2 1 1()\n3 2 3', '1 0 10()\n2 1 0()\n3 2 0')
    header += 'loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n'
    grid = np.linspace(20, 29, 901)
    sigma = 0.7 + (np.arange(len(grid)) % 7) / 5
    experiment.write_text(header + data_text(grid, np.full_like(grid, 10), sigma))
    (root / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type single\n'
    )
    parts = isolated_patterns(root)
    # Two separated axial reflections have equal multiplicity and equal neutron |F|.
    masks = [
        [
            np.abs(grid - 2 * math.degrees(math.asin(1.54 / (2 * length)))) < 0.27
            for length in lengths
        ]
        for lengths in ((4.1, 3.95), (3.6, 3.3))
    ]
    assert all(
        np.any(part[mask] > 0) for part, rings in zip(parts, masks, strict=True) for mask in rings
    ), 'Each authored phase must contain two nonempty rings'
    assert not np.any((parts[0] > 0) & (parts[1] > 0)), (
        'The authored phase profiles must not overlap'
    )
    observations = {}
    for name, ratios in {
        'bank': ((1.17, 0.81), (0.93, 1.29)),
        'second': ((0.77, 1.12), (1.23, 0.87)),
    }.items():
        observed = 10 + parts[0] + parts[1]
        for part, rings, phase_ratios in zip(parts, masks, ratios, strict=True):
            for mask, ratio in zip(rings, phase_ratios, strict=True):
                observed[mask] += (ratio - 1) * part[mask]
        observations[name] = observed
    experiment.write_text(header + data_text(grid, observations['bank'], sigma))
    analysis = f'_edi.schema_version 3\n_fitting_mode.type {mode}\n'
    if mode == 'joint':
        (root / 'experiments/second.edi').write_text(
            header.replace('data_bank', 'data_second')
            + data_text(grid, observations['second'], sigma * 1.7)
        )
        analysis += 'loop_\n_joint_fit.experiment_id\n_joint_fit.weight\nbank 1\nsecond 1\n'
    elif mode in {'sequential', 'independent'}:
        folder = root / 'experiments/scan'
        folder.mkdir()
        # The saved template is neither the first nor the terminal scan file.
        for index, observed in enumerate((
            observations['second'],
            observations['bank'],
            observations['second'],
        )):
            (folder / f'{index}.dat').write_text('XYDATA\n' + data_text(grid, observed, sigma))
        analysis += (
            '_sequential_fit.data_dir experiments/scan\n_sequential_fit.file_pattern *.dat\n'
            '_sequential_fit.template_file 1.dat\n'
        )
    (root / 'analysis/analysis.edi').write_text(analysis)
    if mode != 'joint':
        observations.pop('second')
    return ENGINE.Project.load(root), parts, masks, grid, sigma, observations


def live_curves(project):
    return {
        bank.name: (
            np.asarray(bank.data.intensity_calc).copy(),
            np.asarray(bank.data.intensity_bkg).copy(),
        )
        for bank in project.experiments
    }


def saved_curves(saved, declared, fitted, net_pattern, nfree):  # noqa: PLR0914
    # ADR-0092 §8 adopts input parameters and recalculates at full precision.
    # The chart columns written afterward each get their own six-digit rounding.
    reopened = ENGINE.Project.load(saved)
    reopened.analysis.calculate()
    adopted = live_curves(reopened)
    radii = {}
    for bank, inputs in declared.items():
        grid, observed, sigma = inputs.T
        yc, background = adopted[bank]
        written_observed, written_yc, written_sigma, written_bg = saved_profile(saved, bank)
        for actual, expected, message in (
            (written_observed, observed, 'Save preserves every measured intensity'),
            (written_sigma, sigma, 'Save preserves every measured uncertainty'),
            (written_yc, [six_digits(value) for value in yc], 'Save rounds each calculated count'),
            (
                written_bg,
                [six_digits(value) for value in background],
                'Save rounds each background count',
            ),
        ):
            np.testing.assert_array_equal(actual, expected, err_msg=message)
        np.testing.assert_array_equal(
            reopened.experiments[bank].data.axis(),
            grid,
            err_msg='Save preserves the exact measured coordinates',
        )
        text = (saved / f'experiments/{bank}.edi').read_text()
        tokens = [row['_background.coef'] for row in loop_rows(text, '_background')]
        np.testing.assert_allclose(
            background,
            polynomial_values(tokens, grid, constrained=False),
            rtol=1e-12,
            atol=1e-14,
            err_msg='Reloaded background matches the independent written-token polynomial',
        )
        np.testing.assert_allclose(
            yc - background,
            net_pattern,
            rtol=1e-12,
            atol=1e-12,
            err_msg='The saved model retains the fixed independent phase contributions',
        )
        radius = polynomial_error(tokens, grid, constrained=False, rule=declared_rule(saved))
        radii[bank] = radius
        old_yc, old_bkg = fitted[bank]
        assert np.all(abs(background - old_bkg) <= radius + 1e-12), (
            'Adoption may move the fitted background only within its written coefficient digits'
        )
        assert np.all(abs(yc - old_yc) <= radius + 1e-12), (
            'Adoption may move the calculated curve only within the background rounding envelope'
        )
        expected = factors(observed, old_yc, sigma, old_bkg, nfree)
        actual = factors(observed, yc, sigma, background, nfree)
        errors = factor_errors(observed, old_yc, sigma, old_bkg, radius, expected)
        assert_factor_rounding(actual, expected, errors)
    return adopted, radii


def phase_metrics(observed, calculated):
    bragg = np.sum(abs(observed - calculated)) / np.sum(abs(observed))
    amplitudes = np.sqrt(observed / calculated)
    return bragg, np.sum(abs(amplitudes - 1)) / np.sum(amplitudes)


def phase_observations(profiles, observed, curves):
    yc, background = curves
    net = yc - background
    share = np.divide(observed - background, net, out=np.zeros_like(net), where=net > 0)
    return np.asarray([np.sum(profile * share) for profile in profiles])


def phase_checks(text, declared, curves, fitted=None, radii=None):  # noqa: PLR0914
    rows = loop_rows(text, '_fit_result_phase')
    keys = [
        (row['_fit_result_phase.experiment_id'], row['_fit_result_phase.structure_id'])
        for row in rows
    ]
    expected_keys = {(bank, phase) for bank in declared for phase in ('phase', 'other')}
    assert len(keys) == len(expected_keys), (
        '_fit_result_phase must have one row per (experiment_id, structure_id) composite key'
    )
    assert set(keys) == expected_keys, (
        '_fit_result_phase.experiment_id and _fit_result_phase.structure_id preserve their keys'
    )
    for bank, inputs in declared.items():
        grid, observed, _ = inputs.T
        for name, profiles in zip(('phase', 'other'), axial_profiles(grid), strict=True):
            io = phase_observations(profiles, observed, curves[bank])
            ic = np.asarray([np.sum(profile) for profile in profiles])
            assert np.all(io > 0), 'Every ring must retain positive observed intensity'
            assert np.all(ic > 0), 'Every ring must retain positive calculated intensity'
            bragg, amplitude = phase_metrics(io, ic)
            row = rows[keys.index((bank, name))]
            assert float(row['_fit_result_phase.bragg_r_factor']) == pytest.approx(
                six_digits(bragg), rel=1e-12
            ), 'The saved Bragg R factor uses its phase observations and six significant digits'
            assert float(row['_fit_result_phase.f_r_factor']) == pytest.approx(
                six_digits(amplitude), rel=1e-12
            ), 'The saved amplitude R factor uses its phase amplitudes and six significant digits'
            if fitted is not None:
                old_io = phase_observations(profiles, observed, fitted[bank])
                old_yc, old_bkg = fitted[bank]
                net = old_yc - old_bkg
                observed_radius = np.asarray([
                    np.sum(
                        np.divide(profile, net, out=np.zeros_like(net), where=net > 0)
                        * radii[bank]
                    )
                    for profile in profiles
                ])
                bounds = phase_errors(old_io, ic, observed_radius)
                assert all(
                    abs(new - old) <= limit + 1e-12
                    for new, old, limit in zip(
                        (bragg, amplitude), phase_metrics(old_io, ic), bounds, strict=True
                    )
                ), 'Phase recalculation must stay within the independent written-digit bounds'


def scan_phase_checks(row, declared, curves):
    ((bank, (grid, observed, _)),) = ((bank, inputs.T) for bank, inputs in declared.items())
    for name, profiles in zip(('phase', 'other'), axial_profiles(grid), strict=True):
        io = phase_observations(profiles, observed, curves[bank])
        bragg, _amplitude = phase_metrics(io, np.asarray([np.sum(item) for item in profiles]))
        assert float(row['fit_result.r_bragg.' + name]) == pytest.approx(
            six_digits(bragg), rel=1e-12
        ), "A dataset row holds each phase's independent Bragg R factor to six digits"


def fit_phase_record(project, saved, declared, net_pattern, nfree, *, scan):
    project.analysis.fit()
    fitted = None if scan else live_curves(project)
    text, _ = record(project, saved)
    if scan:
        backgrounds = {
            bank: scan_template_background(
                project, inputs, constrained=False, net_pattern=net_pattern
            )
            for bank, inputs in declared.items()
        }
        curves = {
            bank: (background + net_pattern, background)
            for bank, background in backgrounds.items()
        }
        radii = None
    else:
        curves, radii = saved_curves(saved, declared, fitted, net_pattern, nfree * len(declared))
    if scan:
        scan_phase_checks(scan_dataset_row(saved), declared, curves)
    else:
        phase_checks(text, declared, curves, fitted, radii)
    profile_checks(
        project,
        text,
        declared,
        dict.fromkeys(declared, nfree),
        {bank: background for bank, (_, background) in curves.items()},
        net_pattern,
        saved=saved if scan else None,
        scan=scan,
    )
    return text


def retained_metrics(text, prefix, fields):
    rows = loop_rows(text, prefix)
    keyed = {}
    for row in rows:
        key = (row[prefix + '.experiment_id'], row.get(prefix + '.structure_id', ''))
        assert key not in keyed, 'Reload must not collapse or duplicate metric composite keys'
        assert all(prefix + '.' + field in row for field in fields), (
            'Every required metric field must remain present across the file boundary'
        )
        keyed[key] = [float(row[prefix + '.' + field]) for field in fields]
    return keyed


def assert_retained_metrics(text, copied):
    for prefix, fields in (
        ('_fit_result_phase', ('bragg_r_factor', 'f_r_factor')),
        (
            '_fit_result_bank',
            (
                'n_data_points',
                'prof_r_factor',
                'prof_wr_factor',
                'prof_wr_expected',
                'prof_cr_factor',
                'prof_cwr_factor',
                'chi_square',
            ),
        ),
    ):
        before = retained_metrics(text, prefix, fields)
        after = retained_metrics(copied, prefix, fields)
        assert set(after) == set(before), 'Reload must retain every metric composite identity'
        for key, values in before.items():
            assert after[key] == pytest.approx(values, rel=1e-12), (
                'Every metric value must survive reload independent of row ordering'
            )


def write_refit_observations(refit_input, grid, changed, declared):
    for path in (refit_input / 'experiments').glob('*.edi'):
        # The saved model can carry CIF2 list cells. Keep the rest of the text verbatim.
        text = path.read_text()
        loops = re.finditer(r'(?ms)^loop_\n((?:_data\.[^\n]+\n)+).*?(?=^loop_|^_\S+ +\S|\Z)', text)
        matching = [loop for loop in loops if '_data.intensity_meas' in loop[1].splitlines()]
        assert len(matching) == 1, 'The fresh refit input replaces exactly one authored data loop'
        (loop,) = matching
        header = 'loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n'
        rows = data_text(grid, changed[path.stem], declared[path.stem][:, 2])
        path.write_text(text[: loop.start()] + header + rows + '\n' + text[loop.end() :])


def write_refit_scan(root, grid, counts, sigma, ring, phase):
    for ledger in (root / 'analysis').glob('*.csv'):
        ledger.unlink()
    folder = root / 'experiments/scan'
    assert folder.is_dir(), 'Saving a scan must retain the declared independent data files'
    for index in range(3):
        observed = counts.copy()
        if index != 1:
            observed[ring] += 0.19 * phase[ring]
        (folder / f'{index}.dat').write_text('XYDATA\n' + data_text(grid, observed, sigma))


def assert_new_scan_factors(first, latest):
    for phase in ('phase', 'other'):
        column = 'fit_result.r_bragg.' + phase
        assert latest[column] != first[column], (
            'The new observations must replace the saved phase results as the latest fit'
        )


@pytest.mark.parametrize('mode', ['single', 'joint', 'sequential', 'independent'])
def test_phase_and_profile_results_follow_reload_and_changed_free_set_refit(tmp_path, mode):
    project, parts, masks, grid, sigma, observations = phase_vehicle(tmp_path / 'input', mode)
    declared = {
        name: np.column_stack((grid, observed, sigma * (1.7 if name == 'second' else 1)))
        for name, observed in observations.items()
    }
    scan = mode in {'sequential', 'independent'}
    net_pattern = sum(isolated_patterns(tmp_path / 'input', zero_background=True))
    text = fit_phase_record(project, tmp_path / 'saved', declared, net_pattern, 2, scan=scan)
    loaded = ENGINE.Project.load(tmp_path / 'saved')
    assert_retained_metrics(text, record(loaded, tmp_path / 'reopened')[0])
    if scan:
        first = scan_dataset_row(tmp_path / 'saved')
        assert scan_dataset_row(tmp_path / 'reopened') == first, (
            "Reload and save keep the whole row of the scan's dataset"
        )
    refit_input = shutil.copytree(tmp_path / 'saved', tmp_path / 'refit-input')
    changed = {name: observed.copy() for name, observed in observations.items()}
    for observed in changed.values():
        observed[masks[0][0]] += 0.13 * parts[0][masks[0][0]]
        observed[masks[1][1]] += 0.17 * parts[1][masks[1][1]]
    write_refit_observations(refit_input, grid, changed, declared)
    if scan:
        write_refit_scan(refit_input, grid, changed['bank'], sigma, masks[0][1], parts[0])
    loaded = ENGINE.Project.load(refit_input)
    for experiment in loaded.experiments:
        experiment.background_terms[0].coef.free = False
    declared = {
        name: np.column_stack((grid, observed, declared[name][:, 2]))
        for name, observed in changed.items()
    }
    latest = fit_phase_record(loaded, tmp_path / 'refitted', declared, net_pattern, 1, scan=scan)
    if scan:
        assert_new_scan_factors(first, scan_dataset_row(tmp_path / 'refitted'))
        return
    assert loop_rows(latest, '_fit_result_phase') != loop_rows(text, '_fit_result_phase'), (
        'The new observations must replace the saved phase results as the latest fit'
    )


@pytest.mark.parametrize('case', doublet_phase.CASES)
@pytest.mark.parametrize('reverse', [False, True], ids=['increasing', 'decreasing'])
@pytest.mark.parametrize(
    ('entry', 'selection'),
    [
        ('direct', 'all'),
        ('direct', 'excluded'),
        ('direct', 'zero-sigma'),
        ('direct', 'negative-sigma'),
        ('analysis', 'all'),
        ('analysis', 'excluded'),
        ('analysis', 'zero-sigma'),
        ('analysis', 'negative-sigma'),
        ('joint-direct', 'all'),
        ('joint-direct', 'excluded'),
        ('joint-direct', 'zero-sigma'),
        ('joint-direct', 'negative-sigma'),
        ('joint-analysis', 'all'),
        ('joint-analysis', 'excluded'),
        ('joint-analysis', 'zero-sigma'),
        ('joint-analysis', 'negative-sigma'),
        ('sequential', 'all'),
        ('sequential', 'excluded'),
        ('independent', 'all'),
        ('independent', 'excluded'),
    ],
)
def test_doublet_phase_membership_and_orbit_share_survive_fit_and_reload(  # noqa: PLR0912, PLR0914, PLR0915
    tmp_path, capfd, case, reverse, selection, entry
):
    root = tmp_path / 'input'
    mode = (
        'joint'
        if entry.startswith('joint')
        else entry
        if entry in {'sequential', 'independent'}
        else 'single'
    )
    grid, positions, eligible = doublet_phase.write(root, case, reverse, mode)
    project = ENGINE.Project.load(root)
    project.analysis.calculate()
    calculated = np.asarray(project.experiments[0].data.intensity_calc).copy()
    if case in doublet_phase.BOUNDARY_CASES:
        assert np.all(calculated > 0), 'The boundary witness must paint a real positive tail'
        assert eligible == (case == 'shifted-centre'), (
            'Strict Bragg reachability must reject equality and beyond-limit lines, '
            'while the authored reachable shifted centre is inside the high-angle window'
        )
    multiplier = np.full_like(grid, 1.2)
    if case == 'both-unequal':
        multiplier[grid > sum(positions) / 2] = 0.8
    used = np.ones(len(grid), dtype=bool)
    if selection != 'all':
        used[::7] = False
        used[[0, -1]] = True
    sigma = np.ones_like(grid)
    if selection.endswith('sigma'):
        sigma[~used] = 0 if selection == 'zero-sigma' else -2
    observed = calculated * multiplier
    observed[~used] = 1e9
    for bank in project.experiments:
        path = root / f'experiments/{bank.name}.edi'
        header = (
            path.read_text().split('_data.intensity_meas_su\n', 1)[0] + '_data.intensity_meas_su\n'
        )
        text = header + doublet_phase.rows(grid, observed, sigma)
        if selection == 'excluded':
            text += 'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
            text += ''.join(
                f'{i} {x - 1e-7:.17g} {x + 1e-7:.17g}\n'
                for i, x in enumerate(grid[~used], start=1)
            )
        path.write_text(text)
    if mode in {'sequential', 'independent'}:
        scan = root / 'experiments/scan'
        scan.mkdir(exist_ok=True)
        for index in range(3):
            scan_observed = observed if index == 1 else calculated * (0.9 if index == 0 else 1.4)
            (scan / f'{index}.dat').write_text(
                'XYDATA\n' + doublet_phase.rows(grid, scan_observed, sigma)
            )
    if selection == 'negative-sigma':
        # The square root of the intensity replaces a negative uncertainty (ADR-0126): its point
        # counts.
        used[:] = True
    refusal = None
    capfd.readouterr()
    try:
        project = ENGINE.Project.load(root)
        messages = capfd.readouterr().err
        call = (
            project.fit
            if entry == 'direct'
            else project.fit_joint
            if entry == 'joint-direct'
            else project.analysis.fit
        )
        result = call()
    except ValueError as error:
        refusal = str(error)
    if refusal is not None:
        assert selection == 'zero-sigma', 'Only a zero uncertainty may refuse a doublet fit'
        assert re.search(r'(?i)sigma|intensity_meas_su|uncertaint', refusal), (
            'Only an explicit invalid-sigma refusal may replace used-point quality evaluation'
        )
        return
    assert result is not None, 'Every admitted fit path must return its phase-quality record'
    if selection == 'negative-sigma':
        note = (
            f'{np.count_nonzero(sigma < 0)} of {len(grid)} uncertainties are negative: '
            'the square root of the intensity is used there'
        )
        for bank in project.experiments:
            assert f"experiment '{bank.name}': {note}" in messages, (
                'Opening the project names each experiment with replaced uncertainties'
            )
            taken = np.asarray(bank.data.intensity_meas_su)
            # The replaced points measure 1e9, so their uncertainty is 31622.8; the others keep 1.
            assert taken == pytest.approx(np.where(sigma < 0, math.sqrt(1e9), 1.0), rel=1e-12), (
                'A negative uncertainty becomes the square root of its intensity, the others stay'
            )
    saved = tmp_path / 'saved'
    project.save_as(saved)
    loaded = ENGINE.Project.load(saved)
    loaded.save_as(tmp_path / 'copied')
    expected = (0.0, 0.0)
    if eligible:
        share = 1.2
        if case == 'both-unequal':
            profiles = doublet_phase.component_weights(grid, positions)
            total = profiles[0] + profiles[1]
            share = np.sum(total[used] * multiplier[used]) / np.sum(total[used])
        if selection == 'negative-sigma':
            # The orbit makes the whole pattern, so its observed part of a point is the point.
            painted = calculated > 0
            share = np.sum(observed[painted]) / np.sum(calculated[painted])
        expected = (abs(share - 1) / share, abs(math.sqrt(share) - 1) / math.sqrt(share))
    expected = tuple(map(six_digits, expected))
    for destination in (saved, tmp_path / 'copied'):
        if mode in {'sequential', 'independent'}:
            row = scan_dataset_row(destination)
            assert float(row['fit_result.r_bragg.phase']) == pytest.approx(
                expected[0], rel=2e-11, abs=2e-13
            ), "A scan's dataset row counts a doublet as one orbit and keeps it on reload"
            continue
        phase_rows = loop_rows(
            (destination / 'analysis/analysis.edi').read_text(), '_fit_result_phase'
        )
        expected_keys = {(bank.name, 'phase') for bank in project.experiments}
        assert {
            (row['_fit_result_phase.experiment_id'], row['_fit_result_phase.structure_id'])
            for row in phase_rows
        } == expected_keys, 'Doublet quality must retain every phase/bank key on disk'
        actual = [
            (
                float(row['_fit_result_phase.bragg_r_factor']),
                float(row['_fit_result_phase.f_r_factor']),
            )
            for row in phase_rows
        ]
        assert all(pair == pytest.approx(expected, rel=2e-11, abs=2e-13) for pair in actual), (
            'Phase Bragg and F factors must count either centred active line as one orbit, '
            'use only admitted rows, '
            'exclude outside tails and inactive lines, '
            'and preserve the closed-form shares on reload: '
            f'{actual} vs {expected}'
        )
