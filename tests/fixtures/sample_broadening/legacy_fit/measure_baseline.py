"""Record fit regression pins with both static libraries built from source.json."""

import argparse
import hashlib
import json
import subprocess
import tempfile
from io import StringIO
from pathlib import Path

import numpy as np
from generate import SOURCE, materialize, project_files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('driver', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    runs = {}
    profiles = {}
    with tempfile.TemporaryDirectory() as work:
        for case in ('both', 'phase-b'):
            project_path = Path(work) / case
            materialize(project_path, case)
            output = subprocess.check_output(
                [str(args.driver.resolve()), str(project_path)], encoding='utf-8', timeout=20
            )
            pins, fit, curve = output.split('\n', 2)
            if pins.split() != [SOURCE['edi'], SOURCE['crysta']]:
                raise ValueError(f'The fit driver must link both historical commits, got {pins}')
            identity, value, chi_square = fit.split()
            axis, values = np.loadtxt(StringIO(curve), unpack=True)
            if not np.isfinite(values).all() or np.linalg.norm(values) == 0:
                raise ValueError(f'{case} requires a finite nonzero historical fit curve')
            profiles[f'{case}_axis'] = axis
            profiles[f'{case}_calc'] = values
            runs[case] = {
                'inputs': {
                    name: hashlib.sha256(value).hexdigest()
                    for name, value in project_files(case).items()
                },
                'values': {identity: float(value)},
                'reduced_chi_square': float(chi_square),
            }
    profile = args.output.with_name('baseline-profiles.npz')
    np.savez_compressed(profile, **profiles)
    output = {
        'source': SOURCE,
        'profile_sha256': hashlib.sha256(profile.read_bytes()).hexdigest(),
        'runs': runs,
    }
    args.output.write_text(json.dumps(output, indent=2) + '\n')


if __name__ == '__main__':
    main()
