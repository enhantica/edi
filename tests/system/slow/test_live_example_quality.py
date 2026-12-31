# SPDX-License-Identifier: BSD-3-Clause
"""Open and fit every project shipped in the app catalogue."""

import csv
import json
import math
import shutil
import warnings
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
from tools.testing.project_fixtures import CLI_DIR, live_examples, published_example_ids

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


def _reference_findings(route, expected, actual):
    if route == 'simulation':
        block = expected.get('calc', {})
    elif expected.get('template'):
        block = {}
    else:
        block = expected.get('edi', expected)
    findings = []
    compared = False
    for name, spec in block.get('quantities', {}).items():
        if spec.get('kind') != 'reference':
            continue
        compared = True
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
    if not compared:
        print(f'{route}: no reference')
    return findings


def _authored_parameters(expected, actual, label):
    findings = []
    for name, (value, su) in expected.items():
        authored_su = finite_uncertainty(su)
        if authored_su is None and name.endswith('.weight_fraction'):
            print(f'{label}/{name}: no reference with an uncertainty for the derived fraction')
            continue
        current = actual.get(name)
        if current in {None, ''}:
            findings.append(f'{label}/{name}: the result omits the declared quantity')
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


def _authored_fit_row(path, expected):
    if not path.is_file():
        return ['Fit did not publish analysis/results.csv']
    with path.open(encoding='utf-8', newline='') as stream:
        rows = list(csv.DictReader(stream))
    if len(rows) != 1 or rows[0].get('point') != 'fit':
        return ['Fit must publish exactly one results.csv row named fit']
    return _authored_parameters(expected, rows[0], 'fit')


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


def _scan_findings(project, folder, quality, expected):
    starts, points = [], []
    fit = project.analysis.fit(on_scan_start=starts.append, on_file_complete=points.append)
    findings = _physics(project, fit)
    if not fit.success or not starts or not (0 < len(points) == starts[0].total_files):
        findings.append('The shipped scan must fit every point in one run')
    limits = quality.get('point_chi_square', {})
    completed = set()
    for point in points:
        name = Path(point.file_name).name
        completed.add(name)
        if not point.converged:
            findings.append(f'{name}: the first fit did not converge')
        if name in limits:
            findings.extend(_chi_square_finding(point.reduced_chi_square, limits[name], name))
    for name in sorted(limits.keys() - completed):
        findings.append(f'{name}: the scan omits the declared reduced chi-square result')
    if fit.success:
        findings.extend(_reference_findings('scan', expected, _print_record(project, fit)))
    results = folder / 'analysis/results.csv'
    reported = {}
    if results.is_file():
        with results.open(encoding='utf-8', newline='') as stream:
            for row in csv.DictReader(stream):
                point = Path(row['file_path']).name if 'file_path' in row else row['point']
                reported[point] = row
                for name, value in row.items():
                    if (
                        value
                        and f'{name}.uncertainty' in row
                        and (issue := _quantity_issue(name, float(value)))
                    ):
                        findings.append(f'{point}: {issue}')
    for name, quantities in quality.get('points', {}).items():
        if name not in reported:
            findings.append(f'{name}: the scan omits the declared point')
            continue
        # Earlier rows identify the background by angle. Current rows use parameter IDs.
        same = {key: pair for key, pair in quantities.items() if '.background.' not in key}
        findings.extend(_authored_parameters(same, reported[name], name))
    print(
        'Unavailable: unrounded point and bank objectives, full per-point physics and immediate '
        'repeat from the fitted models, effective widths, and unmapped background angles'
    )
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
    quality = _document(source / 'live-quality.json')
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        project = edi.Project.load(folder)
    opened = capfd.readouterr()
    findings = [str(w.message) for w in caught]
    findings.extend(line for line in (opened.out.strip(), opened.err.strip()) if line)
    if simulation:
        record, calculation = _simulation_record(project)
        return (
            findings
            + calculation
            + _physics(project)
            + _reference_findings('simulation', expected, record)
        )

    findings.extend(_declared_physics(case, project, source))
    if project._scan_declared:
        return findings + _scan_findings(project, folder, quality, expected)

    parameters = quality.get('points', {}).get('fit')
    results = folder / 'analysis/results.csv'
    if parameters and results.exists():
        findings.append('The starting project already contains analysis/results.csv')
    first = project.analysis.fit()
    findings.extend(_physics(project, first))
    record = _print_record(project, first)
    limit = quality.get('chi_square_max', quality.get('chi_square'))
    findings.extend(_chi_square_finding(first.reduced_chi_square, limit, 'fit'))
    if case == 'pd-xray-cwl_ceo2-round-robin':
        limits = {
            bank: quality.get('bank_chi_square', {}).get(bank) for bank in ('standard', 'sample')
        }
        findings.extend(_bank_chi_square(project, first, record, limits))
    findings.extend(_reference_findings('fit', expected, record))
    if parameters:
        findings.extend(_authored_fit_row(results, parameters))
    findings.extend(_authored_parameters(quality.get('parameters', {}), record, 'fit'))
    findings.extend(_publication_findings(project, first, record, quality.get('publications', {})))
    folder.rename(folder.with_name('first-fit'))
    shutil.copytree(source / 'project', folder)
    objective_rtol = project._minimizer_chi_square_tolerance or DEFAULT_OBJECTIVE_RTOL
    return findings + _settled(first, project.analysis.fit(), objective_rtol, case=case)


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
        elif line.startswith('Unavailable:'):
            record_property('scan_note', line)
    assert not findings, 'Each app example meets its five acceptance requirements:\n' + '\n'.join(
        findings
    )
