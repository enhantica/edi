# SPDX-License-Identifier: BSD-3-Clause
"""Open and fit every project shipped in the app catalogue."""

import csv
import json
import math
import shutil
import warnings

import edi
import numpy as np
import pytest

from tests.fixtures.auto_fit_rule.release_table import banks_of
from tests.fixtures.instrument_resolution.ceria_size import volume_weighted_size
from tests.fixtures.projects.record_live_quality import finite_uncertainty, half_place
from tools.testing.project_fixtures import ROOT, live_case, live_examples

# The 2 K CoSiO₄ fit stops successfully with a repeat asymmetry shift of 0.136 s.u.
SHIFT_LIMIT = 0.2
OBJECTIVE_RTOL = 1e-3
CHI_SQUARE = 'fit_result.reduced_chi_square'


def _data(bank):
    single = bank.experiment_type.sample_form == edi.SampleFormEnum.SINGLE_CRYSTAL
    return bank.refln if single else bank.data


def _tof_widths(profile, data):
    d = np.asarray(data.d_spacing, dtype=float)
    d = d[np.isfinite(d) & (d > 0)]
    square = d**2
    s0, s1, s2 = (getattr(profile, f'broad_gauss_sigma_{i}').value for i in range(3))
    g0, g1, g2 = (getattr(profile, f'broad_lorentz_gamma_{i}').value for i in range(3))
    return (s2 * square + s1) * square + s0, (g2 * d + g1) * d + g0


def _width_issues(bank):
    data = _data(bank)
    angles = np.asarray(getattr(data, 'two_theta', ()), dtype=float)
    profile = getattr(bank, 'instrument_profile', None)
    if angles.size and hasattr(profile, 'broad_gauss_u'):
        # Caglioti and the Thompson-Cox-Hastings Lorentzian on the measured interval.
        angles = angles[(angles >= 0) & (angles < 180)]
        half = np.deg2rad(angles / 2)
        t = np.tan(half)
        u, v, w = (getattr(profile, f'broad_gauss_{term}').value for term in 'uvw')
        gaussian = (u * t + v) * t + w
        x, y = (
            getattr(getattr(profile, f'broad_lorentz_{term}', None), 'value', 0) for term in 'xy'
        )
        lorentzian = x * t + y / np.cos(half)
    elif hasattr(profile, 'broad_gauss_sigma_0'):
        gaussian, lorentzian = _tof_widths(profile, data)
    else:
        return []
    if not gaussian.size:
        return [f'{bank.name}: no finite points for the width check']
    if not np.all(
        np.isfinite(gaussian + lorentzian)
        & (gaussian >= -1e-12)
        & (lorentzian >= -1e-12)
        & ((gaussian > 0) | (lorentzian > 0))
    ):
        return [f'{bank.name}: nonphysical width on the measured interval']
    return []


def _quantity_issue(name, value):
    term = name.rsplit('.', 1)[-1]
    if not math.isfinite(value):
        return f'{name}={value} is non-finite'
    if term == 'occupancy' and not 0 <= value <= 1:
        return f'{name}={value} is outside [0, 1]'
    if (
        term in {'adp_iso', 'adp_11', 'adp_22', 'adp_33', 'spherical_modulus'}
        or term.startswith(('extinction', 'crystallite_size', 'size_', 'broad_lorentz_'))
    ) and value < 0:
        return f'{name}={value} is negative'
    return None


def _physics(project, fit):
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
            if np.linalg.eigvalsh([[a, d, e], [d, b, f], [e, f, c]])[0] < -1e-10:
                findings.append(f'{structure.name}: an anisotropic displacement is indefinite')
    for bank in banks_of(project):
        findings.extend(_width_issues(bank))
    findings.extend(str(w) for w in fit.warnings if 'moment_limit' in str(w))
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


def _fit_record(source, chi_square, record, rows, expected):
    path = source / 'live-quality.json'
    quality = json.loads(path.read_text(encoding='utf-8')) if path.is_file() else {}
    quantities = _declared_quantities(expected)
    limit = quality.get('chi_square_max')
    if rows and 'file_path' in rows[0] and quality.get('points'):
        chi_square = sum(float(row[CHI_SQUARE]) for row in rows)
    if limit is None and (bound := quantities.get('reduced_chi_square')):
        limits = [bound['value'] + bound['tol_abs']] if bound.get('tol_abs') is not None else []
        if bound.get('tol_rel') is not None:
            limits.append(bound['value'] * (1 + bound['tol_rel']))
        limit = min(limits, default=bound['value'])
    findings = []
    if limit is None:
        findings.append('The example has no declared reduced chi-square limit')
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
    elif not quality:
        findings.extend(_compare_own_pins(quantities, record))
    return quality, findings


def _compare_own_pins(quantities, record):
    findings = []
    for name, spec in quantities.items():
        if not (spec.get('kind') == 'regression-pin' and name.startswith('param.')):
            continue
        observed = record.get(name)
        if observed is None:
            findings.append(f'Missing fitted value in the example record: {name}')
            continue
        limits = [spec['tol_abs']] if spec.get('tol_abs') is not None else []
        if spec.get('tol_rel') is not None:
            limits.append(abs(spec['value']) * spec['tol_rel'])
        if limits and not abs(float(observed) - spec['value']) <= min(limits):
            findings.append(f'{name}={observed} differs from the example record {spec["value"]}')
    return findings


def _point(row):
    return row['file_path'].rsplit('/', 1)[-1] if 'file_path' in row else row['point']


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
        combined = math.hypot(finite_uncertainty(su) or 0, finite_uncertainty(current_su) or 0)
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
        if not reference.get('source') or reference.get('uncertainty') is None:
            warnings.warn(f'Publication comparison for {key} has no stated s.u.', stacklevel=2)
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
            warnings.warn(f'Fit reports no uncertainty for the published {key}', stacklevel=2)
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
            if case.endswith('d1a-lab'):
                lorentzian_y = getattr(profile, 'broad_lorentz_y', None)
                if lorentzian_y is None:
                    findings.append('lab: the current profile does not expose Lorentzian Y')
                elif not lorentzian_y.free:
                    findings.append('lab: Lorentzian Y must be free')
        return findings
    return []


def _settled(first, second):
    findings = []
    if not first.success or not second.success:
        findings.append(f'Fit status from start and on repeat: {first.status}, {second.status}')
    if not _same_objective(first.reduced_chi_square, second.reduced_chi_square):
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
        if not shift <= SHIFT_LIMIT * (uncertainty or 0) + 8 * math.ulp(first_value):
            detail = (
                f'{shift / uncertainty:.3g} s.u.' if uncertainty else f'{shift:.5g} without s.u.'
            )
            findings.append(f'Second fit moves {name} by {detail}, beyond {SHIFT_LIMIT:g} s.u.')
    return findings


def _same_objective(before, after):
    return abs(before - after) <= OBJECTIVE_RTOL * abs(before)


def _scan_rows(path):
    with path.open(newline='', encoding='utf-8') as stream:
        return list(csv.DictReader(stream))


def _scan_findings(project, folder, source):
    # A resumed scan only reads its previous rows. Use two complete scans to exercise the fit.
    results = folder / 'analysis/results.csv'
    starts, completes = [], []
    fit = project.analysis.fit(on_scan_start=starts.append, on_file_complete=completes.append)
    rows = _scan_rows(results) if results.is_file() else []
    findings = []
    if (
        not fit.success
        or not starts
        or not (0 < len(completes) == len(rows) == starts[0].total_files)
        or any(not row.converged for row in completes)
    ):
        findings.append('Every declared scan file must converge from its supplied input')
    for index, row in enumerate(rows, start=1):
        for name, value in row.items():
            term = name.rsplit('.', 1)[-1]
            if (
                value
                and (
                    term
                    in {'occupancy', 'adp_iso', 'adp_11', 'adp_22', 'adp_33', 'spherical_modulus'}
                    or term.startswith((
                        'extinction',
                        'crystallite_size',
                        'size_',
                        'broad_lorentz_',
                    ))
                )
                and (issue := _quantity_issue(name, float(value)))
            ):
                findings.append(f'Scan row {index}: {issue}')
    folder.rename(folder.with_name('first-scan'))
    shutil.copytree(source, folder)
    restarted = edi.Project.load(folder)
    repeat_rows = []
    again = restarted.analysis.fit(on_file_complete=repeat_rows.append)
    if (
        not again.success
        or len(repeat_rows) != len(completes)
        or any(not row.converged for row in repeat_rows)
        or not results.is_file()
        or not _same_scan(rows, _scan_rows(results))
    ):
        findings.append('A fresh scan repeat must converge and reproduce the parameter table')
    first_chi_square = completes[0].reduced_chi_square if completes else math.nan
    return fit, findings, rows, first_chi_square


def _same_scan(before, after):
    previous = {_point(row): row for row in before}
    current = {_point(row): row for row in after}
    if not previous or previous.keys() != current.keys():
        return False
    for point, row in previous.items():
        other = current[point]
        if not _same_objective(float(row[CHI_SQUARE]), float(other[CHI_SQUARE])):
            return False
        for key, value in row.items():
            uncertainty = row.get(f'{key}.uncertainty')
            revised = other.get(key)
            if not value or uncertainty is None or value == revised:
                continue
            if not revised or not abs(float(value) - float(revised)) <= (
                SHIFT_LIMIT * (finite_uncertainty(uncertainty) or 0)
                + half_place(value)
                + half_place(revised)
            ):
                return False
    return True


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
        return findings + _simulation_findings(project)

    findings.extend(_declared_physics(case, project))
    if project.fitting_mode in {'independent', 'sequential'} and project._scan_declared:
        fit, stability, rows, first_chi_square = _scan_findings(
            project, folder, source / 'project'
        )
        chi_square = first_chi_square if expected.get('template') else fit.reduced_chi_square
    else:
        fit = project.analysis.fit()
        chi_square = fit.reduced_chi_square
        result = folder / 'analysis/results.csv'
        rows = _scan_rows(result) if result.is_file() else []
        # The first fit saves into the loaded folder. Restore its original bytes for
        # admission while keeping the fitted model in memory for the second fit.
        folder.rename(folder.with_name('first-fit'))
        shutil.copytree(source / 'project', folder)
        stability = _settled(fit, project.analysis.fit())
    findings.extend(stability)
    findings.extend(_physics(project, fit))
    record = _print_record(project, fit)
    quality, comparison = _fit_record(source, chi_square, record, rows, expected)
    findings.extend(comparison)
    findings.extend(_publication_findings(project, fit, record, quality.get('publications', {})))
    return findings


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
