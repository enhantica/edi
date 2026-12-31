# SPDX-License-Identifier: BSD-3-Clause
"""Prepare and record the independent FullProf Le Bail comparison for sucrose on 11-BM.

Write lebail.dat with six comment lines, copy the committed FullProf input to
lebail.pcr, and run fp2k on that basename. The headers keep FullProf from
consuming observations as comments.
"""

import hashlib
import json
import re
from decimal import Decimal
from pathlib import Path

import gemmi

COLUMNS = ('_data.two_theta', '_data.intensity_meas', '_data.intensity_meas_su')
CELLS = {
    'a': 'param.cell_length_a.value',
    'b': 'param.cell_length_b.value',
    'c': 'param.cell_length_c.value',
    'e': 'param.cell_angle_beta.value',
}
REFERENCE = Path(__file__).with_name('sucrose-fullprof.json')


def fullprof_data(experiment):
    block = gemmi.cif.read_file(str(experiment)).sole_block()
    rows = ''.join(' '.join(point) + '\n' for point in block.find(COLUMNS))
    return ('! sucrose 11-BM\n' + '!\n' * 5 + rows).encode('ascii')


def fullprof_quantities(path):
    output = path.read_text(encoding='ascii')
    points = re.search(r'No\. of points:\s+(\d+)', output)
    profile = re.search(
        r'RELIABILITY FACTORS WITH ALL NON-EXCLUDED POINTS[^\n]*\n\s*'
        r'=> R-Factors:\s+[\d.]+\s+([\d.]+)',
        output,
    )
    final = dict(
        re.findall(
            r'Parameter number\s+\d+\s+:\s+Cell_([ABCE])_ph1_pat1\s+([\d.]+)',
            output,
        )
    )
    if not (points and profile and len(final) == len(CELLS)):
        raise ValueError(f'The FullProf output needs final cell and observation results: {path}')
    return {
        'n_points_fitted': int(points[1]),
        'rwp': float(Decimal(profile[1]) / 100),
        **{name: float(final[letter.upper()]) for letter, name in CELLS.items()},
    }


def freeze(run):
    console = (run.parent / 'fullprof.log').read_text(encoding='ascii')
    cycle = re.search(r'Convergence reached.*?CYCLE No\.\s+(\d+)', console)
    if not cycle:
        raise ValueError('The reference needs a converged FullProf run and its final report')
    record = {
        'engine': 'FullProf.2k 8.40, Le Bail',
        'cycle': int(cycle[1]),
        'sha256': {
            file: hashlib.sha256((run / file).read_bytes()).hexdigest()
            for file in ('lebail.pcr', 'lebail.dat', 'lebail.out')
        },
        'quantities': fullprof_quantities(run / 'lebail.out'),
    }
    REFERENCE.write_text(json.dumps(record, indent=2) + '\n', encoding='utf-8')
