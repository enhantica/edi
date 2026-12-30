# SPDX-License-Identifier: BSD-3-Clause
"""Open and fit every project shipped in the app catalogue."""

import json
import math
import shutil
import warnings
from decimal import Decimal
from types import SimpleNamespace

import edi
import numpy as np
import pytest

from tests.fixtures.auto_fit_rule.release_table import banks_of
from tests.fixtures.instrument_resolution.ceria_size import volume_weighted_size
from tests.fixtures.projects.record_live_quality import finite_uncertainty, half_place
from tests.fixtures.projects.scan_repeat import point_name as _point
from tests.fixtures.projects.scan_repeat import repeat_points
from tests.fixtures.projects.scan_repeat import scan_rows as _scan_rows
from tools.checks.cli_projects import _deviations, _reported  # noqa: PLC2701
from tools.testing.project_fixtures import ROOT, live_case, live_examples

# The immediate-repeat census puts the ordinary settled fits within 0.1 s.u.
# Crysta fits use a relative chi-square stopping threshold of 1e-4 by default.
SHIFT_LIMIT = 0.1
DEFAULT_OBJECTIVE_RTOL = 1e-4
CHI_SQUARE = 'fit_result.reduced_chi_square'


def _data(bank):
    single = bank.experiment_type.sample_form == edi.SampleFormEnum.SINGLE_CRYSTAL
    return bank.refln if single else bank.data


def _cw_widths(profile, data):
    grid = np.asarray(getattr(data, 'two_theta', ()), dtype=float)
    grid = grid[(grid >= 0) & (grid < 180)]
    theta = np.deg2rad(grid / 2)
    t, sec = np.tan(theta), 1 / np.cos(theta)
    u, v, w = (getattr(profile, f'broad_gauss_{term}').value for term in 'uvw')
    x, y = (getattr(getattr(profile, f'broad_lorentz_{term}', None), 'value', 0) for term in 'xy')
    return (u * t + v) * t + w, x * t + y * sec, (sec**2, t**2, sec, t)


def _tof_widths(profile, data):
    grid = np.asarray(data.d_spacing, dtype=float)
    grid = grid[np.isfinite(grid) & (grid > 0)]
    square = grid**2
    s0, s1, s2 = (getattr(profile, f'broad_gauss_sigma_{i}').value for i in range(3))
    g0, g1, g2 = (
        getattr(getattr(profile, f'broad_lorentz_gamma_{i}', None), 'value', 0) for i in range(3)
    )
    return (
        (s2 * square + s1) * square + s0,
        (g2 * grid + g1) * grid + g0,
        (square**2, square, square, grid),
    )


def _width_issues(bank):
    profile = getattr(bank, 'instrument_profile', None)
    if bank.experiment_type.sample_form == edi.SampleFormEnum.SINGLE_CRYSTAL:
        return []
    if getattr(profile, 'broad_gauss_u', None) is not None:
        gaussian, lorentzian, bases = _cw_widths(profile, _data(bank))
    elif hasattr(profile, 'broad_gauss_sigma_0'):
        gaussian, lorentzian, bases = _tof_widths(profile, _data(bank))
    else:
        return []
    if not gaussian.size:
        return [f'{bank.name}: no finite points for the width check']

    # ADR-0129 adds Gaussian squares and Lorentzian widths per enabled phase.
    # The calculation's physical status also covers directional widths, tables and corrections.
    findings = []
    fields = ('size_gauss', 'strain_gauss', 'size_lorentz', 'strain_lorentz')
    for phase in bank.linked_structures:
        if not phase.enabled:
            continue
        name = phase.structure_id
        width = bank.microstructure[name] if name in bank.microstructure else None  # noqa: SIM401
        if width is None:
            total_gauss, total_lorentz = gaussian, lorentzian
        else:
            gs, gt, ls, lt = (
                getattr(width, field).value * base
                for field, base in zip(fields, bases, strict=True)
            )
            total_gauss, total_lorentz = gaussian + gs + gt, lorentzian + ls + lt
        valid = (
            np.isfinite(total_gauss + total_lorentz)
            & (total_gauss >= 0)
            & (total_lorentz >= 0)
            & ((total_gauss > 0) | (total_lorentz > 0))
        )
        if not np.all(valid):
            findings.append(
                f'{bank.name}/{name}: nonphysical width, Gaussian² min {np.min(total_gauss):.8g}, '
                f'Lorentzian min {np.min(total_lorentz):.8g}'
            )
    return findings


def _quantity_issue(name, value):
    term = name.rsplit('.', 1)[-1]
    if not math.isfinite(value):
        return f'{name}={value} is non-finite'
    if term == 'occupancy' and not 0 <= value <= 1:
        return f'{name}={value} is outside [0, 1]'
    if (
        term in {'adp_iso', 'adp_11', 'adp_22', 'adp_33', 'spherical_modulus'}
        or term.startswith(('extinction', 'crystallite_size', 'size_'))
        or ('.extinction.' in name and term in {'coefficient', 'domain_radius', 'mosaicity'})
    ) and value < 0:
        return f'{name}={value} is negative'
    return None


def _physics(project, fit=None):
    findings = [
        issue
        for parameter in project.parameters
        if (issue := _quantity_issue(parameter.name, parameter.value))
    ]
    for structure in project.structures:
        for tensor in getattr(structure, 'atom_site_aniso', ()):
            a, b, c, d, e, f = (
                getattr(tensor, f'adp_{name}').value
                for name in ('11', '22', '33', '12', '13', '23')
            )
            # Congruence by the reciprocal metric factors preserves the sign of a tensor.
            minimum = np.linalg.eigvalsh([[a, d, e], [d, b, f], [e, f, c]])[0]
            if minimum < -1e-10:
                findings.append(
                    f'{structure.name}: anisotropic displacement eigenvalue {minimum:.8g}'
                )
        findings.extend(_moment_findings(structure))
    for bank in banks_of(project):
        for term in ('coefficient', 'domain_radius', 'mosaicity'):
            parameter = getattr(bank.extinction, term, None)
            if parameter is not None and parameter.value < 0:
                findings.append(f'{bank.name}.extinction.{term}={parameter.value} is negative')
        diagonal = [getattr(bank.extinction, f'coefficient_{i}{i}', None) for i in range(1, 4)]
        cross = [
            getattr(bank.extinction, f'coefficient_{i}{j}', None)
            for i, j in ((1, 2), (1, 3), (2, 3))
        ]
        if any(parameter is not None for parameter in diagonal):
            a, b, c, d, e, f = [
                parameter.value if parameter is not None else 0
                for parameter in [*diagonal, *cross]
            ]
            minimum = np.linalg.eigvalsh([[a, d, e], [d, b, f], [e, f, c]])[0]
            if minimum < -1e-10:
                findings.append(f'{bank.name}: extinction tensor eigenvalue {minimum:.8g}')
        data = _data(bank)
        if getattr(data, 'calculated_not_physical', False):
            findings.append(f'{bank.name}: the calculated total profile is nonphysical')
        findings.extend(_width_issues(bank))
    if fit is not None:
        findings.extend(str(w) for w in fit.warnings if 'moment_limit' in str(w))
    return findings


def _moment_findings(structure):
    findings = []
    a, b, c = np.cos(
        np.deg2rad([
            structure.cell.angle_alpha.value,
            structure.cell.angle_beta.value,
            structure.cell.angle_gamma.value,
        ])
    )
    metric = np.array([[1, c, b], [c, 1, a], [b, a, 1]])
    axes = ('crystalaxis_x', 'crystalaxis_y', 'crystalaxis_z')
    vectors = [
        (row.id, [getattr(row, axis).value for axis in axes]) for row in structure.atom_site_moment
    ]
    expanded = structure.expanded_atom_site_moment
    expanded_vectors = zip(*(getattr(expanded, axis) for axis in axes), strict=True)
    vectors.extend(zip(expanded.atom_site_id, expanded_vectors, strict=True))
    for site, components in vectors:
        vector = np.array(components)
        magnitude_squared = vector @ metric @ vector
        if not (magnitude_squared >= 0 and np.all(np.abs(vector) <= 12)):
            findings.append(f'{structure.name}/{site}: nonphysical moment components {components}')
    return findings


def _print_record(project, fit):
    text = edi.machine_report(project, fit, edi.VerbosityEnum.FULL)
    return dict(line.split('=', 1) for line in text.splitlines() if '=' in line)


def _declared_quantities(expected):
    for key in ('quantities', 'edi'):
        if key in expected:
            return expected[key] if key == 'quantities' else expected[key]['quantities']
    variants = expected.get('variants', {})
    for descent in ('fast-descent', 'staged-descent', 'combined-descent'):
        if descent in variants:
            return variants[descent]['quantities']
    return next(iter(variants.values()), {}).get('quantities', {})


def _fit_record(source, chi_square, record, rows, expected, *, scan=False):
    path = source / 'live-quality.json'
    quality = json.loads(path.read_text(encoding='utf-8')) if path.is_file() else {}
    quantities = _declared_quantities(expected)
    limit = quality.get('chi_square', quality.get('chi_square_max'))
    # These are the endpoints stated in the current descriptions.
    described = {
        'pd-neut-cwl_ceb6-d20': 2.39,
        'pd-neut-cwl_ho2banio5-d1b': 45.62,
        'pd-neut-cwl_nio-d20_synthetic': 1.05,
        'pd-xray-cwl_ceo2-round-robin': 3.62,
    }
    limit = described.get(source.name, limit)
    if (
        limit is None
        and (bound := quantities.get('reduced_chi_square'))
        and bound.get('kind') == 'reference'
    ):
        limit = bound['value']
    findings = []
    if scan:
        findings.extend(_compare_point_chi_square(rows, quality.get('point_chi_square', {})))
        findings.extend(_compare_scan_banks(rows, quality.get('point_bank_chi_square', {})))
    elif limit is None:
        findings.append(f'Reduced chi-square {chi_square:.8g} has no declared limit')
    elif not (math.isfinite(chi_square) and 0 <= chi_square <= limit):
        findings.append(f'Reduced chi-square {chi_square:.8g} exceeds the declared limit {limit}')

    if points := quality.get('points'):
        findings.extend(_compare_authored_rows(points, rows))
    elif parameters := quality.get('parameters'):
        fitted = {
            field: [record.get(field), record.get(field.removesuffix('.value') + '.uncertainty')]
            for field in parameters
        }
        findings.extend(_compare_parameters(parameters, fitted, 'fit'))
    findings.extend(_compare_declared_quantities(quantities, record))
    return quality, findings


def _compare_point_chi_square(rows, limits):
    if not limits:
        return ['The scan has no pointwise reduced chi-square limits']
    findings = []
    for row in rows:
        point = _point(row)
        limit = limits.get(point)
        if limit is None:
            findings.append(f'{point}: no declared reduced chi-square')
        elif not 0 <= float(row[CHI_SQUARE]) <= limit:
            findings.append(f'{point}: reduced chi-square {row[CHI_SQUARE]} exceeds {limit}')
    return findings


def _compare_scan_banks(rows, limits):
    measured = {
        (_point(row), bank): value
        for row in rows
        for bank, value in row.get('bank_chi_square', {}).items()
    }
    if not measured:
        return []
    if not limits:
        return ['The joint scan description gives no per-point bank chi-square limits']
    expected = {
        (point, bank): value for point, banks in limits.items() for bank, value in banks.items()
    }
    findings = [
        f'{point}/{bank}: missing observed or described reduced chi-square'
        for point, bank in sorted(measured.keys() ^ expected.keys())
    ]
    findings.extend(
        f'{point}/{bank}: reduced chi-square {measured[point, bank]:.8g} exceeds {limit}'
        for (point, bank), limit in expected.items()
        if (point, bank) in measured and not 0 <= measured[point, bank] <= limit
    )
    return findings


def _compare_declared_quantities(quantities, record):
    findings = []
    for name, spec in quantities.items():
        reference = spec.get('kind') == 'reference'
        if not reference:
            continue
        observed = record.get(name)
        if observed is None:
            findings.append(f'Missing fitted value in the example record: {name}')
            continue
        if reference and name.startswith('param.') and name.endswith('.value'):
            uncertainty = record.get(name.removesuffix('.value') + '.uncertainty')
            if finite_uncertainty(uncertainty) is None:
                findings.append(f'Missing fitted uncertainty for the reference comparison: {name}')
        findings.extend(_deviations(name, spec, float(observed)))
    return findings


def _compare_authored_rows(expected, rows):
    actual = {_point(row): row for row in rows}
    if expected.keys() != actual.keys():
        return ['The fit did not report the same points as the authored result']
    findings = []
    for point, parameters in expected.items():
        row = actual[point]
        fitted = {name: [row.get(name), row.get(f'{name}.uncertainty')] for name in parameters}
        findings.extend(_compare_parameters(parameters, fitted, point))
    return findings


def _compare_parameters(expected, actual, point):
    findings = []
    for name, (value, su) in expected.items():
        current, current_su = actual[name]
        if not current:
            findings.append(f'{point}: missing authored result {name}')
            continue
        reference_su = finite_uncertainty(su)
        fitted_su = finite_uncertainty(current_su)
        if reference_su is None or fitted_su is None:
            findings.append(
                f'{point}: {name} has no usable uncertainty for the authored comparison'
            )
            continue
        combined = math.hypot(reference_su, fitted_su)
        rounding = half_place(value) + half_place(current)
        if not abs(float(current) - float(value)) <= 3 * combined + rounding:
            findings.append(f'{point}: {name}={current} differs from the authored {value}')
    return findings


def _volume_size(project, fit):
    sample = project.experiments['sample']
    width = sample.microstructure['broadened']
    terms = [width.size_lorentz, width.size_gauss]
    values = [term.value for term in terms]
    if min(values) < 0 or max(values) <= 0:
        return math.nan, None
    wavelength = sample.instrument.setup_wavelength.value
    size = volume_weighted_size(wavelength, *values)
    effects = []
    for index, term in enumerate(terms):
        if term.uncertainty is None:
            if term.free:
                return size, None
            effects.append(0.0)
            continue
        step = max(abs(term.value) * 1e-5, 1e-9)
        shifted = values.copy()
        shifted[index] += step
        derivative = (volume_weighted_size(wavelength, *shifted) - size) / step
        effects.append(derivative * term.uncertainty)
    names = {f'sample.microstructure.broadened.size_{term}' for term in ('lorentz', 'gauss')}
    correlation = next(
        (
            pair.correlation
            for pair in fit.correlations
            if {pair.parameter_unique_name_i, pair.parameter_unique_name_j} == names
        ),
        0.0,
    )
    left, right = effects
    variance = left**2 + right**2 + 2 * correlation * left * right
    return size, math.sqrt(max(variance, 0.0))


def _publication_findings(project, fit, record, publications):
    findings = []
    for key, reference in publications.items():
        if not reference.get('source') or finite_uncertainty(reference.get('uncertainty')) is None:
            findings.append(f'Publication comparison for {key} has no stated s.u.')
            continue
        if key == 'volume_weighted_size':
            value, su = _volume_size(project, fit)
        else:
            raw = record.get(key)
            uncertainty = record.get(key.removesuffix('.value') + '.uncertainty')
            value = float(raw) if raw is not None else math.nan
            su = finite_uncertainty(uncertainty)
        if not math.isfinite(value):
            findings.append(f'Fit reports no finite value for the published {key}')
            continue
        if su is None:
            findings.append(f'Fit reports no uncertainty for the published {key}')
            continue
        limit = 3 * math.hypot(su, reference['uncertainty'])
        if not abs(value - reference['value']) <= limit:
            findings.append(
                f'{key}={value:.8g} differs from {reference["source"]} '
                f'({reference["value"]}) by more than three combined s.u. ({limit:.4g})'
            )
    return findings


def _declared_physics(case, project):
    if case == 'pd-neut-cwl_yalo3-al2o3-spodi':
        return [
            f'Al2O3 {site.id}: Biso must be fixed at 0.1'
            for site in project.structures['Al2O3'].atom_sites
            if site.adp_iso.free or site.adp_iso.value != 0.1
        ]
    if case == 'pd-neut-cwl_cosio-d20':
        return [
            f'{site.id}: room-temperature oxygen occupancy must be fixed at 1'
            for site in project.structures['cosio'].atom_sites
            if site.id.startswith('O') and (site.occupancy.free or site.occupancy.value != 1)
        ]
    if case in {'pd-neut-xray-cwl_pbso4-d1a-lab', 'pd-xray-cwl_ceo2-round-robin'}:
        banks = banks_of(project) if case.endswith('round-robin') else [project.experiments['lab']]
        findings = []
        for bank in banks:
            profile = bank.instrument_profile
            for term in ('broad_gauss_u', 'broad_gauss_v'):
                parameter = getattr(profile, term, None)
                if parameter is None or parameter.free or parameter.value != 0:
                    findings.append(f'{bank.name}: {term} must stay fixed at zero')
            if bank.name == 'sample':
                continue
            for term in ('broad_gauss_w', 'broad_lorentz_x', 'broad_lorentz_y'):
                parameter = getattr(profile, term, None)
                if parameter is None or not parameter.free:
                    findings.append(f'{bank.name}: {term} must be present and free')
        return findings
    return []


def _settled(first, second, objective_rtol):
    findings = []
    if not first.success or not second.success:
        findings.append(f'Fit status from start and on repeat: {first.status}, {second.status}')
    if not _same_objective(first.reduced_chi_square, second.reduced_chi_square, objective_rtol):
        findings.append(
            f'Second fit changes reduced chi-square: '
            f'{first.reduced_chi_square:.8g} to {second.reduced_chi_square:.8g}'
        )
    if first.values.keys() != second.values.keys():
        findings.append('Second fit changes the set of fitted parameters')
    for name, first_value in first.values.items():
        if name not in second.values:
            continue
        uncertainty = finite_uncertainty(first.uncertainty.get(name))
        shift = abs(first_value - second.values[name])
        if uncertainty is None or uncertainty <= 0:
            findings.append(f'Second fit cannot compare {name} without a positive s.u.')
            continue
        if not shift <= SHIFT_LIMIT * (uncertainty or 0) + 8 * math.ulp(first_value):
            detail = (
                f'{shift / uncertainty:.3g} s.u.' if uncertainty else f'{shift:.5g} without s.u.'
            )
            findings.append(f'Second fit moves {name} by {detail}, beyond {SHIFT_LIMIT:g} s.u.')
    return findings


def _same_objective(before, after, objective_rtol):
    return abs(before - after) <= objective_rtol * abs(before)


def _scan_findings(project, folder, source):
    results = folder / 'analysis/results.csv'
    starts, completes = [], []
    fit = project.analysis.fit(on_scan_start=starts.append, on_file_complete=completes.append)
    rows = _scan_rows(results)
    findings = []
    if (
        not fit.success
        or not starts
        or not (0 < len(completes) == len(rows) == starts[0].total_files)
        or any(not row.converged for row in completes)
    ):
        findings.append('Every declared scan file must converge from its supplied input')
    for name, row, banks, endpoint, first, second in repeat_points(
        source, folder, rows, _inspect_point
    ):
        objective_rtol, physical = endpoint
        reported = row[CHI_SQUARE]
        raw_objective = {CHI_SQUARE: first.reduced_chi_square}
        if not math.isfinite(first.reduced_chi_square) or (
            _reported(CHI_SQUARE, raw_objective) != Decimal(reported)
        ):
            findings.append(
                f'{name}: point replay {first.reduced_chi_square:.8g} differs from {reported}'
            )
        row[CHI_SQUARE] = str(first.reduced_chi_square)
        if banks:
            row['bank_chi_square'] = {
                bank['experiment']: (
                    float(bank['fit_result.chi_square']) / int(bank['fit_result.n_data_points'])
                )
                for bank in banks
            }
        findings.extend(f'{name}: {issue}' for issue in physical)
        findings.extend(f'{name}: {issue}' for issue in _settled(first, second, objective_rtol))
    return fit, findings, rows


def _inspect_point(point, first):
    findings = []
    try:
        point.analysis.calculate()
    except (ValueError, RuntimeError) as error:
        findings.append(f'The fitted point could not calculate: {error}')
    return (
        point._minimizer_chi_square_tolerance or DEFAULT_OBJECTIVE_RTOL,
        findings + _physics(point, first),
    )


def _bank_chi_square(case, fit):
    if case != 'pd-xray-cwl_ceo2-round-robin':
        return []
    actual = {
        bank.name: bank.chi_square / bank.n_points for bank in fit.banks if bank.n_points > 0
    }
    return [
        f'{bank}: reduced chi-square {actual.get(bank)} exceeds the described {limit}'
        for bank, limit in {'standard': 4.65, 'sample': 2.54}.items()
        if not 0 <= actual.get(bank, math.nan) <= limit
    ]


def _simulation_findings(project):
    project.analysis.calculate()
    data = [_data(bank) for bank in banks_of(project)]
    if not data or any(
        len(bank.intensity_meas)
        or not len(bank.intensity_calc)
        or not np.isfinite(bank.intensity_calc).all()
        or not np.any(np.asarray(bank.intensity_calc) > 0)
        for bank in data
    ):
        return ['A simulation must calculate finite intensity without measured data']
    return []


def inspect_example(case, source, tmp_path, capfd, *, simulation=False):
    """Run the same acceptance checks for a catalogue input or a candidate replacement."""
    folder = shutil.copytree(source / 'project', tmp_path / 'project')
    expected = json.loads((source / 'expected.json').read_text(encoding='utf-8'))
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        project = edi.Project.load(folder)
    opened = capfd.readouterr()
    findings = [str(w.message) for w in caught]
    findings.extend(line for line in (opened.out.strip(), opened.err.strip()) if line)
    if simulation:
        return findings + _simulation_findings(project) + _physics(project)

    findings.extend(_declared_physics(case, project))
    if project.fitting_mode in {'independent', 'sequential', 'joint'} and project._scan_declared:
        fit, stability, rows = _scan_findings(project, folder, source / 'project')
        record = _print_record(project, fit)
        _, comparison = _fit_record(
            source, fit.reduced_chi_square, record, rows, expected, scan=True
        )
    else:
        fit = project.analysis.fit()
        chi_square = fit.reduced_chi_square
        findings.extend(_physics(project, fit))
        record = _print_record(project, fit)
        findings.extend(_bank_chi_square(case, fit))
        result = folder / 'analysis/results.csv'
        rows = _scan_rows(result) if result.is_file() else []
        quality, comparison = _fit_record(source, chi_square, record, rows, expected)
        findings.extend(
            _publication_findings(project, fit, record, quality.get('publications', {}))
        )
        # The first fit saves into the loaded folder. Restore its original bytes for
        # admission while keeping the fitted model in memory for the second fit.
        folder.rename(folder.with_name('first-fit'))
        shutil.copytree(source / 'project', folder)
        objective_rtol = project._minimizer_chi_square_tolerance or DEFAULT_OBJECTIVE_RTOL
        stability = _settled(fit, project.analysis.fit(), objective_rtol)
    findings.extend(stability)
    findings.extend(comparison)

    return findings


def test_repeat_gate_refuses_a_real_early_stop():
    receipt = ROOT / 'tests/fixtures/fit_quality/pbso4-repeat.json'
    outcomes = json.loads(receipt.read_text(encoding='utf-8'))
    early = [SimpleNamespace(**fit) for fit in outcomes['0']]
    control = [SimpleNamespace(**fit) for fit in outcomes['0.05']]
    assert all(fit.success for fit in [*early, *control]), (
        'The four recorded PbSO4 fits all report convergence'
    )
    assert any('moves' in line for line in _settled(*early, DEFAULT_OBJECTIVE_RTOL)), (
        'The zero-X fit really stops early despite reporting successful convergence'
    )
    assert not _settled(*control, DEFAULT_OBJECTIVE_RTOL), (
        'The nonzero-X control settles under the same gate'
    )


@pytest.mark.parametrize('case', live_examples())
def test_live_example_quality(case, tmp_path, capfd):
    row = live_examples()[case]
    findings = inspect_example(
        case,
        live_case(case, ROOT),
        tmp_path,
        capfd,
        simulation='simulation' in row['values']['purpose'],
    )
    assert not findings, 'Each app example meets its five acceptance requirements:\n' + '\n'.join(
        findings
    )
