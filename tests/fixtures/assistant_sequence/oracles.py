"""Read the independent FullProf results used by the assistant sequence checks."""

import math
import struct
from bisect import bisect_left
from decimal import Decimal
from pathlib import Path
from typing import NamedTuple

ROOT = Path(__file__).resolve().parents[3]
CASES = ROOT / 'docs/user/cli'
FULLPROF = ROOT / 'knowledge/fitting/fullprof'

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


def beer_objective_matches(value, reference):
    """Keep the FullProf upper limit for a fit on the same BEER observations."""
    return 0 < value <= reference.upper * 1.01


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
    lines = (
        (CASES / case / 'project/experiments' / experiment_file)
        .read_text(encoding='utf-8')
        .splitlines()
    )
    start = lines.index('_excluded_region.end') + 1
    end = next(i for i in range(start, len(lines)) if not lines[i].strip())
    return [(Decimal(lo), Decimal(hi)) for _, lo, hi in (row.split() for row in lines[start:end])]


def beer_banks():
    # The FullProf profile prints the time coordinate after single-precision input.
    case = 'pd-neut-tof_ferrite-austenite-beer_joint'
    raw = ROOT / 'tests/fixtures/multiphase/beer/data'
    fp = FULLPROF / 'pd-neut-tof_duplex-beer_pseudo-voigt'
    return [
        (
            0.5,
            0.0005,
            beer_rows(
                raw / f'Duplex_in_HR_for_IRF_{bank.upper()}.dat',
                fp / f'duplex_mode6-IRF_{pattern}.prf',
                excluded_regions(case, f'expt_{bank}.edi'),
            ),
        )
        for pattern, bank in ((1, 's2'), (2, 'n2'))
    ]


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


def beer_rows(data_path, profile_path, mask):
    selected = selected_beer_observations(data_path, mask)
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
