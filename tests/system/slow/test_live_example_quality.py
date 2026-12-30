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
from tests.fixtures.instrument_resolution.ceria_size import (
    LE_MANS_RELATIVE_TOLERANCE,
    LE_MANS_SIZE_ANGSTROM,
    volume_weighted_size,
)
from tools.checks.cli_projects import (
    _deviations,  # noqa: PLC2701 - matching the CLI comparison adapter
)
from tools.testing.project_fixtures import ROOT, live_case, live_examples

# Published reduced chi-square limits, at the precision given in the example description.
# The other examples carry their numerical regression limits in their own expected.json.
PUBLISHED_CHI_SQUARE = {
    'pd-xray-cwl_ceo2-round-robin': 3.625,  # The example page states 3.62 for both patterns.
}
# A second fit may still make sub-resolution changes after the declared stop rule.
SHIFT_LIMIT = 0.1  # Shift/s.u. stop rule used by the examples.
OBJECTIVE_RTOL = 1e-5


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


def _compare_to_description(case, expected, record, chi_square):
    quantities = _declared_quantities(expected)
    limit = PUBLISHED_CHI_SQUARE.get(case)
    if limit is None and (bound := quantities.get('reduced_chi_square')):
        limit = bound['value'] + (bound.get('tol_abs') or 0)
        if bound.get('tol_rel') is not None:
            limit = min(limit, bound['value'] * (1 + bound['tol_rel']))
    findings = []
    if limit is None or not (math.isfinite(chi_square) and 0 <= chi_square <= limit):
        findings.append(f'Reduced chi-square {chi_square:.8g} exceeds the declared limit {limit}')
    for name, spec in quantities.items():
        # Regression pins document a historical run. Only independent parameter references
        # can judge agreement with a publication here.
        if spec.get('kind') == 'reference' and name.startswith('param.'):
            if name not in record:
                findings.append(f'Missing published parameter comparison: {name}')
            else:
                findings.extend(_deviations(name, spec, float(record[name])))
    return findings


def _ceria_findings(project):
    findings = []
    for bank in banks_of(project):
        for term in ('broad_gauss_u', 'broad_gauss_v'):
            parameter = getattr(bank.instrument_profile, term)
            if parameter.free or parameter.value != 0:
                findings.append(f'{bank.name}: {term} must stay fixed at zero')
    sample = project.experiments['sample']
    width = sample.microstructure['broadened']
    lorentz, gaussian = width.size_lorentz.value, width.size_gauss.value
    if min(lorentz, gaussian) < 0 or max(lorentz, gaussian) <= 0:
        return [*findings, 'The Le Mans sample needs a physical crystallite size']
    size = volume_weighted_size(sample.instrument.setup_wavelength.value, lorentz, gaussian)
    if not math.isclose(size, LE_MANS_SIZE_ANGSTROM, rel_tol=LE_MANS_RELATIVE_TOLERANCE):
        findings.append(f'Le Mans volume-weighted size {size:.3g} Å differs from the publication')
    return findings


def _settled(first, second):
    findings = []
    if not first.success or not second.success:
        findings.append(f'Fit status from start and on repeat: {first.status}, {second.status}')
    if not math.isclose(
        first.reduced_chi_square, second.reduced_chi_square, rel_tol=OBJECTIVE_RTOL, abs_tol=1e-8
    ):
        findings.append(
            f'Second fit changes reduced chi-square: '
            f'{first.reduced_chi_square:.8g} to {second.reduced_chi_square:.8g}'
        )
    if first.values.keys() != second.values.keys():
        findings.append('Second fit changes the set of fitted parameters')
    elif second.last_shift_su is not None and second.last_shift_su > SHIFT_LIMIT:
        findings.append(f'Second fit still shifts parameters by {second.last_shift_su:.4g} s.u.')
    for name, first_value in first.values.items():
        if name not in second.values:
            continue
        allowance = SHIFT_LIMIT * (first.uncertainty.get(name) or 0)
        if not math.isclose(first_value, second.values[name], rel_tol=1e-7, abs_tol=allowance):
            findings.append(f'Second fit moves {name} beyond 0.1 s.u.')
    return findings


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
        or _scan_rows(results) != rows
    ):
        findings.append('A fresh scan repeat must converge and reproduce the parameter table')
    template_chi_square = completes[0].reduced_chi_square if completes else math.nan
    return fit, findings, template_chi_square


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

    if project.fitting_mode in {'independent', 'sequential'} and project._scan_declared:
        fit, stability, template_chi_square = _scan_findings(project, folder, source / 'project')
        chi_square = template_chi_square if expected.get('template') else fit.reduced_chi_square
    else:
        fit = project.analysis.fit()
        chi_square = fit.reduced_chi_square
        # The first fit saves into the loaded folder. Restore its original bytes for
        # admission while keeping the fitted model in memory for the second fit.
        folder.rename(folder.with_name('first-fit'))
        shutil.copytree(source / 'project', folder)
        stability = _settled(fit, project.analysis.fit())
    findings.extend(stability)
    findings.extend(_physics(project, fit))
    if case == 'pd-xray-cwl_ceo2-round-robin':
        findings.extend(_ceria_findings(project))
    findings.extend(
        _compare_to_description(case, expected, _print_record(project, fit), chi_square)
    )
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
