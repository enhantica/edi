# SPDX-License-Identifier: BSD-3-Clause
"""Write the two input files of a recorded FullProf run on the present model of an example.

    python tests/fixtures/example_catalogue/present_model_inputs.py RECORD FOLDER
    cd FOLDER && printf 'fit\\n\\n' | fp2k

RECORD is a `present-model*` folder of `knowledge/fitting/fullprof/<example>`. Both files are
compared with the digests in its PROVENANCE.md. No test runs FullProf.
"""

import argparse
import hashlib
import re
import shutil
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))

from tests.fixtures.example_catalogue.fullprof_inputs import load_case  # noqa: E402
from tests.fixtures.example_catalogue.sucrose_reference import fullprof_data  # noqa: E402


def write_data(case, path):
    """Write six comment lines and the included points: position, intensity and s.u."""
    if case == 'pd-xray-cwl_sucrose-11bm':
        experiments = ROOT / 'docs/user/cli' / case / 'project/experiments'
        path.write_bytes(fullprof_data(next(experiments.glob('*.edi'))))
        return
    header = '\n'.join(['2theta-or-TOF intensity sigma'] * 6)
    np.savetxt(path, load_case(case)[2][0]['data'], header=header, fmt='%.12g')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('record', type=Path)
    parser.add_argument('folder', type=Path)
    options = parser.parse_args()
    record = options.record.resolve()
    options.folder.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(record / 'fit.pcr', options.folder / 'fit.pcr')
    write_data(record.parent.name, options.folder / 'fit.dat')
    recorded = dict(
        re.findall(r'- `(\S+)` `([0-9a-f]{64})`', (record / 'PROVENANCE.md').read_text())
    )
    for name in ('fit.pcr', 'fit.dat'):
        digest = hashlib.sha256((options.folder / name).read_bytes()).hexdigest()
        if digest != recorded[name]:
            raise SystemExit(f'{name} is not the file of the recorded run: {digest}')
        print(name, 'is the file of the recorded run')


if __name__ == '__main__':
    main()
