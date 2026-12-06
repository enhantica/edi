"""Generate direct fixed-parameter FullProf profiles from the checked-in PCR and IRF pairs."""

from __future__ import annotations

import argparse
import hashlib
import json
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
    'res5': (2500, 5, 17600),
    'res5-table': (2500, 5, 17600),
    'res6-file': (5500, 5, 20500),
}


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_observations(path, grid):
    start, step, stop = grid
    axis = np.linspace(start, stop, round((stop - start) / step) + 1)
    path.write_text(
        'XYDATA\nINTER 1 1 0 0\n' + ''.join(f'{x:.3f} 100 10\n' for x in axis),
        encoding='ascii',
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


def run_case(executable, version, run, name, grid):
    source = ROOT / name
    work = run / name
    work.mkdir(parents=True, exist_ok=True)
    inputs = [source / 'case.pcr', *source.glob('*.irf')]
    for path in inputs:
        shutil.copyfile(path, work / path.name)
    observed = work / 'case.dat'
    write_observations(observed, grid)
    prf = work / 'case.prf'
    prf.unlink(missing_ok=True)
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
    return profile, {
        'grid': grid,
        'inputs_sha256': {path.name: digest(path) for path in [*inputs, observed]},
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
    (ROOT / 'oracle.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
