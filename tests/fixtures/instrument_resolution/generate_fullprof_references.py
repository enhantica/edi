"""Generate direct fixed-parameter FullProf profiles from the checked-in PCR and IRF pairs."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import re
import shutil
import subprocess
from pathlib import Path

import numpy as np

ROOT = Path(__file__).with_name('fullprof')
GRIDS = {
    'cw-1': (24, 0.02, 120),
    'cw-2': (24, 0.02, 120),
    'cw-3': (24, 0.02, 120),
    'cw-4': (24, 0.02, 120),
    'cw-res1-pv-header': (24, 0.02, 120),
    'cw-phase-pv': (24, 0.02, 120),
    'cw-sg-225': (24, 0.02, 120),
    'cw-sg-62': (24, 0.02, 120),
    'res5': (2500, 5, 17600),
    'res5-table': (2500, 5, 17600),
    'res6-file': (5500, 5, 20500),
}

# The CeO2 (220) centre is 17897.652 us in fp2k's reflection listing.
# Give the oracle room to generate it while retaining the original scored rows.
PEARL_REFERENCE_STOP = 18475
PADDED_CASES = {'res5', 'res5-table'}
# The labelled isotropic contributions exercise the sample share of the TOF profile.
# The Edi import must keep them distinct from the instrument widths.
SAMPLE_PARAMETERS = {
    'res5': {'broad_gauss_size': 1.5},
    'res5-table': {'broad_gauss_size': 1.5},
    'res6-file': {'broad_gauss_strain': 12.0},
}


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_observations(path, grid):
    start, step, stop = grid
    axis = np.linspace(start, stop, round((stop - start) / step) + 1)
    path.write_text(
        'XYDATA\nINTER 1 1 0 0\n' + ''.join(f'{x:.3f} 100 10\n' for x in axis),
        encoding='ascii',
        newline='\n',
    )


def calculated_profile(path, step):
    lines = path.read_text(encoding='ascii').splitlines()
    if lines[0] != 'IGOR' or 'Icalc' not in lines[1] or lines[2] != 'BEGIN':
        raise ValueError(f'{path}: expected a FullProf pattern with an Icalc column')
    rows = []
    for line in lines[3:]:
        if not line.strip() or line.lstrip().startswith('END'):
            break
        # The profile is fixed-width. An overflow field must fail rather than
        # truncate the reference or consume the neighbouring column.
        rows.append((float(line[:12]), float(line[24:36])))
    profile = np.array(rows)
    if (
        len(profile) < 100
        or not np.isfinite(profile).all()
        or not np.allclose(np.diff(profile[:, 0]), step, rtol=0, atol=1e-6)
        or profile[:, 1].max() <= 0
    ):
        raise ValueError(
            f'{path}: expected a finite, nonempty calculated pattern on the input grid'
        )
    return profile.T


def pad_pearl_reference(work, name, grid):
    start, step, stop = grid
    path = work / 'case.pcr'
    line = f'{start} {step} {stop}'
    text = path.read_text(encoding='ascii')
    if text.count(line) != 1:
        raise ValueError(f'{path}: cannot locate the original calculation range')
    path.write_text(
        text.replace(line, f'{start} {step} {PEARL_REFERENCE_STOP}'),
        encoding='ascii',
        newline='\n',
    )
    if name == 'res5-table':
        path = work / 'pearl-table.irf'
        text = path.read_text(encoding='ascii')
        if text.count(f'TOFRG {line}') != 1:
            raise ValueError(f'{path}: cannot locate the original table range')
        path.write_text(
            text.replace(f'TOFRG {line}', f'TOFRG {start} {step} {PEARL_REFERENCE_STOP}'),
            encoding='ascii',
            newline='\n',
        )
    extended = (start, step, PEARL_REFERENCE_STOP)
    write_observations(work / 'case.dat', extended)
    return extended


def check_silicon_crossover(path):
    # Packet S21 and the FullProf TOF manual, Panels 9-10. Use the actual HKL,
    # rather than comparing profile maxima shifted by asymmetric broadening.
    rows = np.loadtxt(path, skiprows=3, usecols=(1, 2, 3, 5, 6), ndmin=2)
    if len(rows) < 10:
        raise ValueError(f'{path}: expected the silicon reflection inventory')
    for h, k, ell, spacing, centre in rows:
        d = 5.431342 / math.sqrt(h * h + k * k + ell * ell)
        epithermal = math.erfc(2.363 * (1.264 - 1 / d)) / 2
        expected = epithermal * 7478.332 * d + (1 - epithermal) * (7459.7754 * d - 19.9522 / d)
        # Allow the FullProf table's printed precision and single-precision calculation.
        if abs(d - spacing) > 1e-6 or abs(centre - expected) > 0.02:
            raise ValueError(f'{path}: ({h:g}, {k:g}, {ell:g}) must follow the S21 calibration')


def run_case(executable, version, run, name, grid):
    source = ROOT / name
    work = run / name
    work.mkdir(parents=True, exist_ok=True)
    inputs = [source / 'case.pcr', *source.glob('*.irf')]
    for path in inputs:
        shutil.copyfile(path, work / path.name)
    observed = work / 'case.dat'
    write_observations(observed, grid)
    input_hashes = {path.name: digest(path) for path in [*inputs, observed]}
    reference = {}
    if name in PADDED_CASES:
        extended = pad_pearl_reference(work, name, grid)
        reference = {
            'reference_grid': extended,
            'reference_inputs_sha256': {
                filename: digest(work / filename) for filename in input_hashes
            },
        }
    prf = work / 'case.prf'
    prf.unlink(missing_ok=True)
    hkl = work / 'case.hkl'
    hkl.unlink(missing_ok=True)
    result = subprocess.run(
        [str(executable), 'case', 'case.dat'],
        cwd=work,
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        timeout=25,
        check=True,
        text=True,
        encoding='latin-1',
    )
    (work / 'fp2k.log').write_text(result.stdout, encoding='latin-1')
    if not re.search(rf'\bVersion {re.escape(version)}\b', result.stdout):
        raise ValueError(f'{name}: fp2k did not report requested version {version}')
    if 'Normal end, final calculations' not in result.stdout:
        raise ValueError(f'{name}: fp2k did not finish its calculation')
    profile = calculated_profile(prf, grid[1])
    if name in PADDED_CASES:
        start, step, stop = grid
        profile = profile[:, profile[0] <= stop]
        # fp2k starts four channels into both its original and its expanded grid.
        if not np.array_equal(profile[0], np.arange(start + 4 * step, stop + step, step)):
            raise ValueError(f'{prf}: padded reference must retain every original scored point')
    if name == 'res6-file':
        check_silicon_crossover(hkl)
        reference['hkl_sha256'] = digest(hkl)
    if name in SAMPLE_PARAMETERS:
        reference['sample_parameters'] = SAMPLE_PARAMETERS[name]
    return profile, {
        'grid': grid,
        'inputs_sha256': input_hashes,
        **reference,
        'prf_sha256': digest(prf),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('fp2k', type=Path)
    parser.add_argument('run_directory', type=Path)
    parser.add_argument('--version', default='8.50')
    args = parser.parse_args()
    profiles, cases = {}, {}
    for name, grid in GRIDS.items():
        profiles[name], cases[name] = run_case(
            args.fp2k.resolve(), args.version, args.run_directory.resolve(), name, grid
        )
    output = ROOT / 'profiles.npz'
    np.savez_compressed(output, **profiles)
    manifest = {
        'engine': f'FullProf.2k {args.version}',
        'executable_sha256': digest(args.fp2k),
        'profiles_sha256': digest(output),
        'cases': cases,
    }
    (ROOT / 'oracle.json').write_text(
        json.dumps(manifest, indent=2) + '\n', encoding='utf-8', newline='\n'
    )


if __name__ == '__main__':
    main()
