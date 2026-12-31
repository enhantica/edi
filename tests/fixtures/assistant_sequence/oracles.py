"""Read the independent FullProf results used by the assistant sequence checks."""

import hashlib
import json
import math
import struct
from bisect import bisect_left
from decimal import Decimal
from pathlib import Path
from typing import NamedTuple

from tests.fixtures import experiment_blocks

ROOT = Path(__file__).resolve().parents[3]
CASES = ROOT / 'tests/fixtures/projects'
FULLPROF = ROOT / 'knowledge/fitting/fullprof'
BEER_CASE = 'pd-neut-tof_ferrite-austenite-beer_joint'
BEER_ARCHIVE = FULLPROF / 'pd-neut-tof_duplex-beer_pseudo-voigt'
BEER_BANK_NAMES = ('expt_s2', 'expt_n2')

FAMILIES = {
    'pd-neut-cwl_lbco-hrpt': ('scale', 'background', 'profile', 'asymmetry', 'adp', 'coordinates'),
    'pd-neut-tof_si-sepd': (
        'scale',
        'background',
        'calibration',
        'profile',
        'asymmetry',
        'adp',
        'coordinates',
    ),
    'pd-xray-cwl_pbso4-lab': (
        'scale',
        'background',
        'profile',
        'asymmetry',
        'wavelength_ratio',
        'absorption',
        'adp',
        'coordinates',
    ),
    'pd-neut-xray-cwl_pbso4-d1a-lab': ('scale', 'background', 'profile', 'adp', 'coordinates'),
    'pd-neut-tof_ferrite-austenite-beer_joint': (
        'scale',
        'background',
        'calibration',
        'profile',
        'adp',
        'coordinates',
    ),
    'sc-neut-cwl_pr2nio4-5c2': ('scale', 'extinction', 'coordinates', 'adp'),
    'sc-neut-tof_taurine-senju': ('scale', 'extinction', 'coordinates', 'adp'),
}

POWDER_PROFILES = {
    'pd-neut-cwl_lbco-hrpt': 2,
    'pd-neut-tof_si-sepd': 2,
    'pd-xray-cwl_pbso4-lab': 2,
}


class ReducedReference(NamedTuple):
    points: int
    value: float
    lower: float
    upper: float


def reduced_reference(banks, free_count):
    """Pool each bank as written and propagate the FullProf calculated-intensity rounding."""
    weighted_squares = []
    weighted_uncertainty = []
    points = 0
    for weight, print_half_step, rows in banks:
        points += len(rows)
        weighted_squares.extend(weight * ((obs - calc) / sigma) ** 2 for obs, calc, sigma in rows)
        weighted_uncertainty.extend(
            weight * (2 * abs(obs - calc) * print_half_step + print_half_step**2) / sigma**2
            for obs, calc, sigma in rows
        )
    dof = points - free_count
    if dof <= 0:
        msg = 'The independent FullProf reference must have positive degrees of freedom'
        raise ValueError(msg)
    midpoint = math.fsum(weighted_squares) / dof
    error = math.fsum(weighted_uncertainty) / dof
    return ReducedReference(points, midpoint, max(0.0, midpoint - error), midpoint + error)


def reduced_interval(banks, free_count):
    reference = reduced_reference(banks, free_count)
    return reference.points, reference.lower, reference.upper


def powder_rows(case, digits):
    folder = FULLPROF / case
    return [(1.0, 0.5 * 10**-digits, igor_rows(folder / 'fit.prf', folder / 'fit.dat'))]


def igor_rows(profile, data):
    lines = profile.read_text(encoding='utf-8').splitlines()
    begin = lines.index('BEGIN')
    observed = {}
    for line in data.read_text(encoding='utf-8').splitlines():
        if line.strip() and not line.startswith(('!', '#')):
            x, value, sigma = line.split()[:3]
            observed[Decimal(x)] = float(value), float(sigma)
    rows = []
    for line in lines[begin + 1 : lines.index('END', begin)]:
        if line.strip():
            x, _, calculated, _ = (line[start : start + 12] for start in range(0, 48, 12))
            value, sigma = observed.pop(Decimal(x))
            if sigma <= 0:
                msg = f'{data.name} has a non-positive uncertainty at {x.strip()}'
                raise ValueError(msg)
            rows.append((value, float(calculated), sigma))
    if observed:
        msg = f'{profile.name} did not cover all selected observations'
        raise ValueError(msg)
    return rows


def reflection_rows(case):
    lines = (FULLPROF / case / 'fit.prf').read_text(encoding='utf-8').splitlines()
    header = next(i for i, line in enumerate(lines) if 'Gobs' in line and 'Sigma' in line)
    rows = []
    for line in lines[header + 1 :]:
        fields = line.split()
        if len(fields) < 9:
            continue
        try:
            obs, calc, sigma = map(float, fields[1:4])
            tuple(map(int, fields[5:9]))
        except ValueError:
            continue
        if sigma > 0 and (case != 'sc-neut-tof_taurine-senju' or obs > 3 * sigma):
            rows.append((obs, calc, sigma))
    return [(1.0, 0.0, rows)]


def excluded_regions(case, experiment_file):
    path = CASES / case / 'project/experiments' / experiment_file
    return experiment_exclusions(experiment_blocks.read_source(path).decode().splitlines())


def experiment_exclusions(lines):
    start = lines.index('_excluded_region.end') + 1
    end = next(i for i in range(start, len(lines)) if not lines[i].strip())
    return [(Decimal(lo), Decimal(hi)) for _, lo, hi in (row.split() for row in lines[start:end])]


class BeerBank(NamedTuple):
    weight: float
    observations: dict[float, tuple[float, float]]
    residual_rows: list[tuple[float, float, float]]


def beer_reference_banks():
    """Derive the fitted observations and weights from the archived FullProf inputs."""
    lines = (BEER_ARCHIVE / 'duplex_mode6-IRF.pcr').read_text(encoding='utf-8').splitlines()
    weights = next(line.split()[1:] for line in lines if line.startswith('W_PAT '))
    raw = ROOT / 'tests/fixtures/multiphase/beer/data'
    banks = {}
    for pattern, (name, weight) in enumerate(zip(BEER_BANK_NAMES, weights, strict=True), start=1):
        bounds = next(
            i
            for i, line in enumerate(lines)
            if 'TOF-min' in line and line.endswith(f'Patt#: {pattern}')
        )
        lo, _, hi = map(Decimal, lines[bounds + 1].split())
        exclusions = lines.index(f'! Excluded regions (LowT  HighT) for Pattern#  {pattern}') + 1
        end = next(i for i in range(exclusions, len(lines)) if lines[i].startswith('!'))
        mask = [tuple(map(Decimal, row.split())) for row in lines[exclusions:end]]
        selected = selected_beer_observations(
            raw / f'Duplex_in_HR_for_IRF_{name.removeprefix("expt_").upper()}.dat', mask
        )
        selected = {axis: row for axis, row in selected.items() if lo <= row[0] <= hi}
        observations = {float(x): (y, sigma) for x, y, sigma in selected.values()}
        residuals = beer_rows(BEER_ARCHIVE / f'duplex_mode6-IRF_{pattern}.prf', selected)
        banks[name] = BeerBank(float(weight), observations, residuals)
    return banks


def beer_banks():
    return [(bank.weight, 0.0005, bank.residual_rows) for bank in beer_reference_banks().values()]


def observation_mask_sha256(observations):
    """Hash the sorted included coordinates as big-endian binary64 values."""
    return hashlib.sha256(b''.join(struct.pack('!d', x) for x in sorted(observations))).hexdigest()


def beer_project_problems(project, reference_banks, *, evidence=None):
    """Compare the matrix's actual project inputs to the archived fitted observations."""
    problems = []
    expected_weights = {name: bank.weight for name, bank in reference_banks.items()}
    weights = joint_weights(project / 'analysis/analysis.edi')
    if weights != expected_weights:
        problems.append('BEER project weights differ from the FullProf W_PAT weights')
    packed = project / 'experiments/beer.edi'
    blocks = experiment_blocks.unpack(packed.read_bytes()) if packed.is_file() else {}
    for name, bank in reference_banks.items():
        data = blocks[name] if blocks else (project / f'experiments/{name}.edi').read_bytes()
        lines = data.decode().splitlines()
        start = lines.index('_data.intensity_meas_su') + 1
        end = next((i for i in range(start, len(lines)) if not lines[i].strip()), len(lines))
        observed = measured_beer_observations(
            (tuple(map(float, line.split())) for line in lines[start:end]),
            experiment_exclusions(lines),
        )
        observations_match = observed == bank.observations
        if not observations_match:
            problems.append(
                f'BEER {name} fitted observations differ from the FullProf mask or data'
            )
        if evidence is not None:
            evidence[name] = {
                'edi': {
                    'count': len(observed),
                    'mask_sha256': observation_mask_sha256(observed),
                    'weight': weights.get(name),
                },
                'fullprof': {
                    'count': len(bank.observations),
                    'mask_sha256': observation_mask_sha256(bank.observations),
                    'weight': bank.weight,
                },
                'observations_and_uncertainties_match': observations_match,
            }
    return problems


def measured_beer_observations(data_rows, exclusions):
    bounds = [(float(lo), float(hi)) for lo, hi in exclusions]
    return {
        x: (y, sigma)
        for x, y, sigma in data_rows
        if sigma > 0 and not any(lo <= x <= hi for lo, hi in bounds)
    }


def finite_number(value):
    return type(value) in {int, float} and math.isfinite(value)


def compare_beer_report(
    report, reference_banks, *, comparable_inputs, evidence=None, archived_holds=()
):
    """Admit a lower objective only after checking population, weights and fitted directions."""
    catalogue_path = 'tests/fixtures/cwl_family/beer-fullprof.json'
    catalogue = json.loads((ROOT / catalogue_path).read_text(encoding='utf-8'))
    archived_free = catalogue['n_free']
    expected = current_beer_names(catalogue['parameters'])
    archived_holds = frozenset(archived_holds)
    for name in archived_holds:
        value, su = expected[name]
        if su <= 0 or abs(value) >= 2 * su:
            return [f'The archived FullProf value determines {name}; it cannot be held'], []
    expected = {name: pair for name, pair in expected.items() if name not in archived_holds}
    free = archived_free - len(archived_holds)
    # Compare both residual sums with the same final free count for the staged model.
    # The W_PAT weights share the fit between the banks; they do not scale its chi-square.
    # FullProf's own fit reports Chi2 14.1 for S2 and 13.5 for N2
    # (BEER_ARCHIVE / 'full-fit.out'), so both banks pool unweighted.
    reference = reduced_reference(
        [(1.0, 0.0005, bank.residual_rows) for bank in reference_banks.values()], free
    )
    failed = beer_report_metric_problems(
        report,
        reference_banks,
        reference,
        {**catalogue, 'n_free': free},
        comparable_inputs=comparable_inputs,
    )
    if failed:
        return failed, []
    objective = report['reduced_chi_square']
    lower, upper = reference.lower * 0.99, reference.upper * 1.01
    parameters = {} if evidence is not None and objective < lower else None
    failed, questions = compare_beer_parameters(
        report.get('parameters', []),
        expected,
        (objective, reference.value),
        comparable_inputs=comparable_inputs,
        evidence=parameters,
    )
    if parameters is not None and not failed:
        evidence.update({
            'fullprof_input': str(BEER_ARCHIVE.relative_to(ROOT) / 'duplex_mode6-IRF.pcr'),
            'fullprof_parameters': catalogue_path,
            'reduced_chi_square': {
                'edi': objective,
                'fullprof': reference.value,
                'accepted_interval': [lower, upper],
            },
            'observation_count': {'edi': report['n_points'], 'fullprof': reference.points},
            'free_parameter_count': {'edi': report['n_free'], 'fullprof': archived_free},
            'parameters': parameters,
        })
    return failed, questions


def beer_report_metric_problems(
    report, reference_banks, reference, catalogue, *, comparable_inputs
):
    free = catalogue['n_free']
    banks = report.get('banks', [])
    counts = {row['name']: row['n_points'] for row in banks}
    expected_counts = {name: len(bank.observations) for name, bank in reference_banks.items()}
    if (
        len(banks) != len(expected_counts)
        or counts != expected_counts
        or report.get('n_points') != reference.points
        or report.get('n_free') != free
        or sorted(report.get('scope', [])) != sorted(expected_counts)
    ):
        return [
            (
                f'BEER independent reduced chi-square requires matching populations '
                f'(archived N={reference.points}, expected P={free}, banks={expected_counts})'
            )
        ]
    objective = report.get('reduced_chi_square')
    total = report.get('weighted_sum_of_squares')
    if (
        not finite_number(objective)
        or objective <= 0
        or not finite_number(total)
        or any(not finite_number(row.get('chi_square')) or row['chi_square'] < 0 for row in banks)
    ):
        return ['BEER independent reduced chi-square requires finite valid residual sums']
    # Unweighted, as FullProf reports it (compare_beer_report).
    wss = math.fsum(row['chi_square'] for row in banks)
    failed = []
    if not (
        math.isclose(total, wss, rel_tol=1e-10, abs_tol=1e-12)
        and math.isclose(objective, wss / (reference.points - free), rel_tol=1e-10, abs_tol=1e-12)
    ):
        failed.append('BEER sum of squares or reduced chi-square disagrees with the bank sums')

    lower, upper = reference.lower * 0.99, reference.upper * 1.01
    if objective > upper:
        failed.append(f'BEER independent reduced chi-square {objective} is above {upper:.6g}')
    elif objective < lower and not comparable_inputs:
        failed.append(
            'BEER reduced chi-square below FullProf requires matching observations and weights'
        )

    for row in banks:
        rwp = row.get('rwp')
        expected = catalogue['rwp'][row['name']]
        if not finite_number(rwp) or not math.isclose(rwp, expected, abs_tol=0.05 * expected):
            failed.append(f'BEER {row["name"]} Rwp {rwp} vs FullProf {expected}')
    return failed


def current_beer_names(parameters):
    """The catalogue keeps its frozen names; edi reports bank widths under instrument_profile."""
    return {
        name.replace('.peak.broad_', '.instrument_profile.broad_'): value
        for name, value in parameters.items()
    }


def compare_beer_parameters(rows, expected, objectives, *, comparable_inputs, evidence=None):
    values = {row['name']: row.get('value') for row in rows}
    tied = {'ferrite.atom_site.Fe.adp_iso', 'austenite.atom_site.Fe.adp_iso'}
    if (
        len(values) != len(rows)
        or values.keys() - tied != expected.keys() - tied
        or len(tied & values.keys()) != 1
    ):
        return [
            'BEER must report every independent FullProf parameter once, with one tied Biso'
        ], []

    objective, reference_value = objectives
    failed, questions = [], []
    for name, value in values.items():
        target, uncertainty = expected[name]
        comparison = {'edi': value, 'fullprof': target, 'absolute_limit': uncertainty}
        if not finite_number(value):
            failed.append(f'BEER {name} is missing a finite reference quantity')
        elif abs(value - target) > uncertainty:
            detail = (
                f'{BEER_CASE} {name}: edi {value}, FullProf {target}; '
                f'reduced chi-square edi {objective:.6g}, FullProf {reference_value:.6g}'
            )
            if comparable_inputs and objective <= reference_value:
                questions.append(detail)
                comparison['reference_question'] = detail
            else:
                failed.append(detail)
        if evidence is not None:
            evidence[name] = comparison
    return failed, questions


def selected_beer_observations(data_path, mask):
    selected = {}
    for line in data_path.read_text(encoding='utf-8').splitlines():
        if not line.strip() or line.startswith('#'):
            continue
        coordinate, intensity, sigma = map(Decimal, line.split())
        axis32 = struct.unpack('f', struct.pack('f', float(coordinate)))[0]
        if sigma > 0 and not any(lo <= coordinate <= hi for lo, hi in mask):
            key = Decimal(axis32)
            if key in selected:
                msg = f'{data_path.name} has ambiguous coordinates at FullProf precision'
                raise ValueError(msg)
            selected[key] = (coordinate, float(intensity), float(sigma))

    return selected


def beer_rows(profile_path, selected):
    axes = sorted(selected)
    half_step = Decimal('0.00005')
    rows = []
    matched = set()
    for line in beer_profile_data(profile_path):
        tof, _, calculated, _, _ = line.split()
        axis = Decimal(tof)
        match = bisect_left(axes, axis - half_step)
        if match == len(axes) or abs(axes[match] - axis) > half_step:
            continue
        if axes[match] in matched:
            msg = f'{profile_path.name} repeats the calculated profile at {tof}'
            raise ValueError(msg)
        matched.add(axes[match])
        _, intensity, sigma = selected[axes[match]]
        rows.append((intensity, float(calculated), sigma))
    if matched != selected.keys():
        missing = [selected[key][0] for key in selected.keys() - matched]
        msg = f'{profile_path.name} is missing selected observations: {sorted(missing)[:5]}'
        raise ValueError(msg)
    return rows


def beer_profile_data(profile_path):
    lines = profile_path.read_text(encoding='utf-8').splitlines()
    points = int(lines[1].split()[1])
    header = next(i for i, line in enumerate(lines) if 'Yobs' in line and 'Ycal' in line)
    profile = lines[header + 1 : header + 1 + points]
    if len(profile) != points or any(len(row.split()) != 5 for row in profile):
        msg = f'{profile_path.name} has an incomplete pattern before its reflection table'
        raise ValueError(msg)
    return profile


def joint_weights(analysis):
    lines = analysis.read_text(encoding='utf-8').splitlines()
    start = lines.index('_joint_fit.weight') + 1
    end = next((i for i in range(start, len(lines)) if not lines[i].strip()), len(lines))
    return {name: float(weight) for name, weight in (row.split() for row in lines[start:end])}


def pbso4_asymmetry_off_banks(analysis):
    archive = FULLPROF / 'pd-neut-xray-cwl_pbso4-d1a-lab/asymmetry-off'
    profiles = Path(__file__).with_name('pbso4-asymmetry-off')
    weights = joint_weights(analysis)
    return [
        (
            weights[name],
            0.005,
            igor_rows(profiles / f'fit_{index}.prf', archive / f'fit_{index}.dat'),
        )
        for index, name in enumerate(('d1a', 'lab'), start=1)
    ]
