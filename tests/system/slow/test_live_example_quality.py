# SPDX-License-Identifier: BSD-3-Clause
"""Open and fit every project shipped in the app catalogue."""

import csv
import json
import math
import re
import shutil
import warnings
from collections import Counter
from decimal import ROUND_HALF_UP, Decimal
from pathlib import Path
from types import SimpleNamespace

import edi
import gemmi
import numpy as np
import pytest

from tests.fixtures.auto_fit_rule.release_table import banks_of
from tests.fixtures.instrument_resolution.ceria_size import volume_weighted_size
from tests.fixtures.projects.record_live_quality import finite_uncertainty
from tools.checks.cli_projects import _deviations  # noqa: PLC2701
from tools.testing.project_fixtures import CLI_DIR, FIXTURES, live_examples, published_example_ids

ROOT = Path(__file__).resolve().parents[3]

# The immediate-repeat census puts the ordinary settled fits within 0.1 s.u.
# Crysta fits use a relative chi-square stopping threshold of 1e-4 by default.
SHIFT_LIMIT = 0.1
REPEAT_EXCEPTIONS = {
    'pd-neut-cwl_cosio-d20_2k': {
        'experiment.instrument_profile.asym_fcj_sl': '0.136',
    },
    'pd-neut-cwl_yalo3-al2o3-spodi': {
        'experiment.instrument.calib_twotheta_offset': '0.147',
        'structures[YAlO3].cell.length_a': '0.136',
        'structures[YAlO3].cell.length_b': '0.136',
        'structures[YAlO3].cell.length_c': '0.135',
    },
}
DEFAULT_OBJECTIVE_RTOL = 1e-4
PROFILE_WIDTHS = (
    'broad_gauss_u',
    'broad_gauss_v',
    'broad_gauss_w',
    'broad_lorentz_x',
    'broad_lorentz_y',
)
PAGE_LIMITS = {
    'pd-neut-cwl_ceb6-d20': r'The amplitude fit reaches .*?reduced χ² ([0-9.]+)\.',
    'pd-neut-cwl_nio-d20_synthetic': r'The fit ends with reduced χ² ([0-9.]+),',
    'pd-neut-cwl_ho2banio5-d1b': r'EasyDiffraction gives .*?reduced χ² ([0-9.]+)\.',
    'pd-xray-cwl_ceo2-round-robin': r'The reduced χ² of the whole run, ([0-9.]+),',
}
REPLACED_D20_PATTERN = (
    'The project now holds the pattern measured at 300 K, not the one at 100 K that the '
    'FullProf fit used.'
)
SCAN_REPEAT_GAP = 'Immediate repeat of each scan point awaits its fitted model from the program'
PENDING_QUALITY = {'pd-neut-tof_ho2bacuo5-wish', 'pd-xray-cwl_latp-bm01_scan'}
MACHINE_PARAMETER_RECORDS = {'pd-xray-cwl_ceo2-round-robin', 'sc-neut-cwl_cosio-heidi'}
FIXED_START_REASON = 'fixed in this start'
FIXED_START_ONLY = {
    'pd-neut-cwl_ho2banio5-d1b': {
        f'param.iso_magneticmode.{number}.value.value' for number in (1, 2, 4)
    },
    'pd-neut-tof_cecoal-polaris': {'param.Al3.occupancy.value'},
    'pd-neut-cwl_yalo3-al2o3-spodi': {'param.Al2O3.Al1.adp_iso.value'},
}


def _data(bank):
    single = bank.experiment_type.sample_form == edi.SampleFormEnum.SINGLE_CRYSTAL
    return bank.refln if single else bank.data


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
            findings.append(f'{bank.name}: the calculated surface roughness is nonphysical')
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


def _document(path):
    return (
        json.loads(path.read_text(encoding='utf-8'), parse_float=Decimal) if path.is_file() else {}
    )


def _at_written_precision(value, written):
    if not math.isfinite(value):
        return Decimal('Infinity')
    limit = Decimal(str(written))
    return Decimal(str(value)).quantize(
        Decimal(1).scaleb(limit.as_tuple().exponent), rounding=ROUND_HALF_UP
    )


def _chi_square_finding(value, written, label):
    if written is None:
        return [f'{label}: reduced chi-square {value:.8g} has no described limit']
    if not 0 <= _at_written_precision(value, written) <= Decimal(str(written)):
        return [
            f'{label}: reduced chi-square {value:.8g} exceeds {written} at its written precision'
        ]
    return []


def _quantity_specs(route, expected):
    if route == 'simulation':
        block = expected.get('calc', {})
    elif expected.get('template'):
        block = {}
    else:
        block = expected.get('edi', expected)
    return block.get('quantities', {})


def _fixed_start_references(case, source, project):
    if case == 'pd-neut-cwl_ho2banio5-d1b':
        path = source / 'project/structures/Ho2BaNiO5_14_80.edi'
        block = gemmi.cif.read_file(str(path)).sole_block()
        return {
            f'param.iso_magneticmode.{number}.value.value'
            for number, value in block.find(['_iso_magneticmode_ID', '_iso_magneticmode_value'])
            if number in {'1', '2', '4'}
            and '(' not in value
            and math.isfinite(gemmi.cif.as_number(value))
        }
    if (
        case == 'pd-neut-tof_cecoal-polaris'
        and not project.structures[0].atom_sites['Al3'].occupancy.free
    ):
        return {'param.Al3.occupancy.value'}
    if (
        case == 'pd-neut-cwl_yalo3-al2o3-spodi'
        and not project.structures['Al2O3'].atom_sites['Al1'].adp_iso.free
    ):
        return {'param.Al2O3.Al1.adp_iso.value'}
    return set()


def _start_pin_findings(route, pin, actual):
    if not pin:
        return []
    if 'n_free' not in actual:
        return [f'{route}/n_free: the result omits the declared start pin']
    if Decimal(actual['n_free']) != Decimal(str(pin['value'])):
        return [f'{route}/n_free: {actual["n_free"]} differs from the start pin {pin["value"]}']
    return []


def _reference_findings(case, route, expected, fixed, actual, *, fixed_start=()):
    current = _quantity_specs(route, expected)
    references = {
        name: spec
        for name, spec in current.items()
        if name != 'n_free' and spec.get('kind') == 'reference'
    }
    findings = _start_pin_findings(route, current.get('n_free'), actual)
    source = expected.get('source', {})
    change_reason = source.get('new_start', {}).get('reason', '')
    exemptions = source.get('reference_exceptions', {})
    for name, original in _quantity_specs(route, fixed).items():
        if name == 'n_free' or original.get('kind') != 'reference':
            continue
        declared = current.get(name, {})
        if declared.get('kind') != 'reference':
            reason = exemptions.get(name, declared.get('reference_change_reason', '')).strip()
            if name in FIXED_START_ONLY.get(case, ()) or reason == FIXED_START_REASON:
                reason = reason if name in fixed_start and reason == FIXED_START_REASON else ''
            if (
                not reason
                and case == 'pd-neut-cwl_cosio-d20'
                and REPLACED_D20_PATTERN in change_reason
            ):
                reason = REPLACED_D20_PATTERN
            if reason:
                print(f'{route}/{name}: reference superseded because {reason}')
                continue
            findings.append(
                f'{route}/{name}: outside reference was removed or relabelled without a reason'
            )
        elif any(
            declared.get(key) != original.get(key) for key in ('value', 'tol_abs', 'tol_rel')
        ):
            findings.append(f'{route}/{name}: outside reference value or tolerance was changed')
        references[name] = original
    for name, spec in references.items():
        if name not in actual:
            findings.append(f'{route}/{name}: the result omits the declared quantity')
            continue
        if name.startswith('param.') and name.endswith('.value'):
            uncertainty = actual.get(name.removesuffix('.value') + '.uncertainty')
            if finite_uncertainty(uncertainty) is None:
                findings.append(f'{route}/{name}: missing fitted uncertainty for the reference')
        numeric = {
            key: float(spec[key]) if spec.get(key) is not None else None
            for key in ('value', 'tol_abs', 'tol_rel')
        }
        value = _at_written_precision(float(actual[name]), spec['value'])
        findings.extend(_deviations(name, numeric, float(value)))
    if not references:
        print(f'{route}: no reference')
    return findings, len(references)


def _page_limits(case, source, quality):
    recorded = quality.get('chi_square_max', quality.get('chi_square'))
    banks = quality.get('bank_chi_square', {})
    if case not in PAGE_LIMITS:
        return recorded, banks, []
    page = (source / 'index.md').read_text(encoding='utf-8')
    matches = re.findall(PAGE_LIMITS[case], page)
    if len(matches) != 1:
        return (
            None,
            banks,
            ['The example page must state exactly one reduced chi-square for this fit'],
        )
    (limit,) = matches
    findings = []
    if recorded is not None and _at_written_precision(float(recorded), limit) != Decimal(limit):
        findings.append(f'Fit record limit {recorded} disagrees with {limit} on the page')
    if case == 'pd-xray-cwl_ceo2-round-robin':
        page_banks = {}
        for bank in ('standard', 'sample'):
            row = re.findall(rf'^\| {bank} \| ([0-9.]+) \|', page, re.MULTILINE)
            if len(row) != 1:
                findings.append(f'The example page must state exactly one limit for {bank}')
                continue
            (page_banks[bank],) = row
            if bank in banks and _at_written_precision(float(banks[bank]), row[0]) != Decimal(
                row[0]
            ):
                findings.append(
                    f'{bank} record limit {banks[bank]} disagrees with {row[0]} on the page'
                )
        banks = page_banks
    return limit, banks, findings


def _authored_parameters(expected, actual, label):
    findings = []
    for name, (value, su) in expected.items():
        authored_su = finite_uncertainty(su)
        current = actual.get(name)
        if current in {None, ''}:
            findings.append(f'{label}/{name}: the result omits the declared quantity')
            continue
        if authored_su is None and name.endswith('.weight_fraction'):
            if _at_written_precision(float(current), value) != Decimal(value):
                findings.append(f'{label}/{name}: {current} differs from the authored {value}')
            continue
        uncertainty_key = name.removesuffix('.value') + '.uncertainty'
        fitted_su = finite_uncertainty(actual.get(uncertainty_key))
        if fitted_su is None or authored_su is None:
            findings.append(f'{label}/{name}: a compared value has no usable uncertainty')
            continue
        delta = abs(_at_written_precision(float(current), value) - Decimal(value))
        if not delta <= Decimal(str(3 * math.hypot(fitted_su, authored_su))):
            findings.append(f'{label}/{name}: {current} differs from the authored {value}')
    return findings


def _authored_column(name):
    if not name.startswith('param.') or not name.endswith('.value'):
        return name
    root, *parts, item = name.removeprefix('param.').removesuffix('.value').split('.')
    if root == 'sample':
        if parts == ['microstructure']:
            return f'sample.microstructure.broadened.{item}'
        if not parts:
            return f'sample.surface_roughness.{item}'
        (atom,) = parts
        return f'broadened.atom_site.{atom}.{item}'
    if not parts:
        category = 'extinction' if item.startswith('coefficient_') else 'experiment'
        return f'{root}.{category}.{item}'
    (atom,) = parts
    category = 'atom_site'
    if item.startswith('adp_'):
        category = 'atom_site_aniso'
    elif item.startswith('crystalaxis_'):
        category = 'atom_site_moment'
    return f'cosio_{root.removeprefix("heidi_")}.{category}.{atom}.{item}'


def _authored_fit_row(case, path, quality, machine_record, reference_count):
    expected = quality.get('points', {}).get('fit', {})
    parameters = quality.get('parameters', {})
    findings = []
    if not quality and case in PENDING_QUALITY:
        print(f'Unavailable: {case} awaits an authored live-quality record from the owner')
    elif not expected and not parameters and not reference_count:
        findings.append('Fit has nothing to compare in expected.json or live-quality.json')
    if not path.is_file():
        if case in MACHINE_PARAMETER_RECORDS and parameters and not expected:
            print(f'Parameter source: {case} uses the combined machine report')
            print(f'Unavailable: {case} does not publish an independent-fit results.csv')
            return findings + _authored_parameters(
                parameters, machine_record, 'fit machine report'
            )
        return [*findings, 'Fit did not publish analysis/results.csv']
    with path.open(encoding='utf-8', newline='') as stream:
        rows = list(csv.DictReader(stream))
    if len(rows) != 1 or rows[0].get('point') != 'fit':
        return [*findings, 'Fit must publish exactly one results.csv row named fit']
    return (
        findings
        + _authored_parameters(expected, rows[0], 'fit')
        + _authored_parameters(
            {_authored_column(name): measurement for name, measurement in parameters.items()},
            rows[0],
            'fit',
        )
    )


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
        limit = 3 * math.hypot(su, float(reference['uncertainty']))
        delta = abs(
            _at_written_precision(value, reference['value']) - Decimal(str(reference['value']))
        )
        if not delta <= Decimal(str(limit)):
            findings.append(
                f'{key}={value:.8g} differs from {reference["source"]} '
                f'({reference["value"]}) by more than three combined s.u. ({limit:.4g})'
            )
    return findings


def _width_flags(bank, *, widths_free):
    findings = []
    for index, term in enumerate(PROFILE_WIDTHS):
        parameter = getattr(bank.instrument_profile, term, None)
        if index < 2:
            if parameter is None or parameter.free or parameter.value != 0:
                findings.append(f'{bank.name}: {term} must be fixed at zero')
        elif parameter is None or parameter.free != widths_free:
            state = 'free' if widths_free else 'fixed'
            findings.append(f'{bank.name}: {term} must be present and {state}')
    return findings


def _transferred_widths(source, sample_bank):
    sample = source / 'project/experiments/sample.edi'
    block = gemmi.cif.read_file(str(sample)).sole_block()
    name = block.find_value('_instrument_file.name')
    if not name or name in {'.', '?'}:
        return ['CeO₂ sample: no transferred instrument file']
    path = source / 'data' / gemmi.cif.as_string(name)
    label = f'instrument file {path.name}'
    if not path.is_file():
        return [f'{label}: described transfer file is missing']
    instrument = edi.Project.load(source / 'project').experiments['sample']
    instrument.load_instrument_file(str(path))
    findings = []
    for term in PROFILE_WIDTHS:
        imported = getattr(instrument.instrument_profile, term, None)
        stored = getattr(sample_bank.instrument_profile, term, None)
        if imported is None or stored is None or imported.value != stored.value:
            file_value = getattr(imported, 'value', None)
            sample_value = getattr(stored, 'value', None)
            findings.append(f'{label}: {term} is {file_value}, sample has {sample_value}')
    return findings


def _declared_physics(case, project, source):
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
    if case == 'pd-neut-xray-cwl_pbso4-d1a-lab':
        return _width_flags(project.experiments['lab'], widths_free=True)
    if case == 'pd-xray-cwl_ceo2-round-robin':
        sample = project.experiments['sample']
        return [
            *_width_flags(project.experiments['standard'], widths_free=True),
            *_width_flags(sample, widths_free=False),
            *_transferred_widths(source, sample),
        ]
    return []


def _settled(first, second, objective_rtol, *, case=None):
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
    exceptions = REPEAT_EXCEPTIONS.get(case, {})
    for name, first_value in first.values.items():
        if name not in second.values:
            continue
        uncertainty = finite_uncertainty(first.uncertainty.get(name))
        shift = abs(first_value - second.values[name])
        if uncertainty is None or uncertainty <= 0:
            findings.append(f'Second fit cannot compare {name} without a positive s.u.')
            continue
        shift_su = shift / uncertainty
        if name in exceptions:
            written = exceptions[name]
            settles = _at_written_precision(shift_su, written) <= Decimal(written)
        else:
            written = str(SHIFT_LIMIT)
            settles = shift <= SHIFT_LIMIT * uncertainty + 8 * math.ulp(first_value)
        if not settles:
            findings.append(
                f'Second fit moves {name} by {shift_su:.6g} s.u., beyond {written} s.u.'
            )
    return findings


def _same_objective(before, after, objective_rtol):
    return abs(before - after) <= objective_rtol * abs(before)


def _named_scan_points(label, names, expected):
    counts = Counter(iter(names))
    findings = [
        f'{label} repeats {name} ({count} times)'
        for name, count in sorted(counts.items())
        if count > 1
    ]
    for kind, difference in (
        ('omits', expected - counts.keys()),
        ('adds', counts.keys() - expected),
    ):
        if difference:
            findings.append(
                f'{label} {kind} {len(difference)} point(s): {", ".join(sorted(difference))}'
            )
    return findings


def _scan_findings(case, project, folder, quality, expected, fixed):
    starts, points = [], []
    fit = project.analysis.fit(on_scan_start=starts.append, on_file_complete=points.append)
    findings = _physics(project, fit)
    if not fit.success or len(starts) != 1 or not (0 < len(points) == starts[0].total_files):
        findings.append('The shipped scan must fit every point in one run')
    limits = quality.get('point_chi_square', {})
    authored = quality.get('points', {})
    point_names = set(limits) | set(authored)
    if not point_names:
        if not quality and case in PENDING_QUALITY:
            print(f'Unavailable: {case} awaits the owner to supply scan points and limits')
        else:
            findings.append('Scan has no authored point set or reduced chi-square limits')
    else:
        findings.extend(_named_scan_points('Scan limit record', limits, point_names))
        findings.extend(
            _named_scan_points(
                'Completed fits', [Path(point.file_name).name for point in points], point_names
            )
        )
    for point in points:
        name = Path(point.file_name).name
        if not point.converged:
            findings.append(f'{name}: the first fit did not converge')
        if point_names:
            findings.extend(_chi_square_finding(point.reduced_chi_square, limits.get(name), name))
    if fit.success:
        reference_findings, _ = _reference_findings(
            case, 'scan', expected, fixed, _print_record(project, fit)
        )
        findings.extend(reference_findings)
    expected_names = point_names or {Path(point.file_name).name for point in points}
    findings.extend(_scan_csv_findings(folder / 'analysis/results.csv', authored, expected_names))
    print(f'Unavailable: {SCAN_REPEAT_GAP}')
    print('Unavailable: unrounded point and bank objectives, full per-point physics and widths')
    return findings


def _scan_csv_findings(results, authored, point_names):
    if not results.is_file():
        return ['The scan did not publish analysis/results.csv']
    findings = []
    reported = {}
    csv_names = []
    with results.open(encoding='utf-8', newline='') as stream:
        for row in csv.DictReader(stream):
            point = Path(row.get('file_path') or row.get('point') or '').name
            csv_names.append(point)
            reported.setdefault(point, row)
            if str(row.get('fit_result.success')).lower() != 'true':
                findings.append(f'{point}: the CSV does not record a successful fit')
            for name, value in row.items():
                if (
                    value
                    and f'{name}.uncertainty' in row
                    and (issue := _quantity_issue(name, float(value)))
                ):
                    findings.append(f'{point}: {issue}')
    if point_names:
        findings.extend(_named_scan_points('CSV rows', csv_names, point_names))
    for name, quantities in authored.items():
        if name in reported:
            findings.extend(_authored_parameters(quantities, reported[name], name))
    return findings


def _bank_chi_square(project, fit, record, limits):
    counts = {}
    for bank in banks_of(project):
        roots = (
            f'experiments[{bank.name}].',
            *(
                f'structures[{phase.structure_id}].'
                for phase in bank.linked_structures
                if phase.enabled
            ),
        )
        counts[bank.name] = sum(path.startswith(roots) for path in fit.values)
    if sum(counts.values()) != int(record.get('n_free', -1)):
        return ['Ceria: fitted columns cannot be assigned to their independent banks']
    actual = {
        bank.name: bank.chi_square / (bank.n_points - counts[bank.name])
        for bank in fit.banks
        if bank.name in counts and bank.n_points > counts[bank.name]
    }
    return [
        issue
        for bank, limit in limits.items()
        for issue in _chi_square_finding(actual.get(bank, math.nan), limit, bank)
    ]


def _simulation_record(project):
    project.analysis.calculate()
    intensities, findings = [], []
    for bank in banks_of(project):
        data = _data(bank)
        values = np.asarray(data.intensity_calc)
        if (
            len(data.intensity_meas)
            or not values.size
            or not np.isfinite(values).all()
            or not (values > 0).any()
        ):
            findings.append(
                f'{bank.name}: simulation must calculate finite intensity without measured data'
            )
        intensities.extend(values)
    if not intensities and not findings:
        findings.append('The simulation provides no calculated bank')
    return {'n_points': len(intensities), 'checksum': sum(intensities)}, findings


def inspect_example(case, source, tmp_path, capfd, *, simulation=False):
    """Run the same acceptance checks for a catalogue input or a candidate replacement."""
    folder = shutil.copytree(source / 'project', tmp_path / 'project')
    expected = _document(source / 'expected.json')
    fixed = _document(ROOT / FIXTURES / case / 'expected.json')
    quality = _document(source / 'live-quality.json')
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        project = edi.Project.load(folder)
    opened = capfd.readouterr()
    findings = [str(w.message) for w in caught]
    findings.extend(line for line in (opened.out.strip(), opened.err.strip()) if line)
    if simulation:
        record, calculation = _simulation_record(project)
        reference_findings, _ = _reference_findings(case, 'simulation', expected, fixed, record)
        return findings + calculation + _physics(project) + reference_findings

    findings.extend(_declared_physics(case, project, source))
    if project._scan_declared:
        return findings + _scan_findings(case, project, folder, quality, expected, fixed)

    results = folder / 'analysis/results.csv'
    if results.exists():
        findings.append('The starting project already contains analysis/results.csv')
    fixed_start = _fixed_start_references(case, source, project)
    first = project.analysis.fit()
    findings.extend(_physics(project, first))
    record = _print_record(project, first)
    findings.extend(_single_fit_limits(case, source, quality, project, first, record))
    reference_findings, count = _reference_findings(
        case, 'fit', expected, fixed, record, fixed_start=fixed_start
    )
    findings.extend(reference_findings)
    findings.extend(_authored_fit_row(case, results, quality, record, count))
    findings.extend(_publication_findings(project, first, record, quality.get('publications', {})))
    folder.rename(folder.with_name('first-fit'))
    shutil.copytree(source / 'project', folder)
    return findings + _settled(
        first,
        project.analysis.fit(),
        project._minimizer_chi_square_tolerance or DEFAULT_OBJECTIVE_RTOL,
        case=case,
    )


def _single_fit_limits(case, source, quality, project, fit, record):
    limit, banks, findings = _page_limits(case, source, quality)
    if quality or case not in PENDING_QUALITY:
        findings.extend(_chi_square_finding(fit.reduced_chi_square, limit, 'fit'))
    if case == 'pd-xray-cwl_ceo2-round-robin':
        fits = {bank: banks.get(bank) for bank in ('standard', 'sample')}
        findings.extend(_bank_chi_square(project, fit, record, fits))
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


@pytest.mark.parametrize('case', published_example_ids())
@pytest.mark.live_examples('Check the published project and its stated fit quality.')
def test_live_example_quality(case, tmp_path, capfd, record_property):
    row = live_examples()[case]
    findings = inspect_example(
        case,
        ROOT / CLI_DIR / case,
        tmp_path,
        capfd,
        simulation='simulation' in row['values']['purpose'],
    )
    for line in capfd.readouterr().out.splitlines():
        if 'no reference' in line:
            record_property('reference', line)
        elif 'reference superseded because' in line:
            record_property('reference_change', line)
        elif line.startswith('Parameter source:'):
            record_property('parameter_source', line)
        elif line.startswith('Unavailable:'):
            record_property('scan_note', line)
    assert not findings, 'Each app example meets its five acceptance requirements:\n' + '\n'.join(
        findings
    )
