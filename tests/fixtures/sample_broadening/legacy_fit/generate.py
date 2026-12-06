"""Generate a two-phase SEPD project with the pre-migration parameter spelling."""

from __future__ import annotations

import gzip
import hashlib
import json
import re
from pathlib import Path

HERE = Path(__file__).parent
SOURCE = json.loads((HERE / 'source.json').read_text())
ANALYSIS = """\
_edi.schema_version 3
_fitting_mode.type single
_minimizer.type crysta
loop_
_alias.id
_alias.parameter_unique_name
size sepd.peak.broad_lorentz_size
size_g sepd.peak.broad_gauss_size
strain_g sepd.peak.broad_gauss_strain
loop_
_constraint.id
_constraint.expression
strain_g 'strain_g = 2*size_g'
loop_
_fit_parameter.id
_fit_parameter.start_value
_fit_parameter.start_uncertainty
sepd.broad_lorentz_size 0.4 0.05
"""


def _fixed(filename):
    data = gzip.decompress((HERE / (filename + '.gz')).read_bytes())
    if hashlib.sha256(data).hexdigest() != SOURCE['input_sha256'][filename]:
        raise ValueError(f'The legacy fixture needs the complete historical {filename}')
    return re.sub(r'(?<=\d)\([^\n()]*\)', '', data.decode())


def project_files(name):
    if name not in {'both', 'phase-b', 'neither'}:
        return {}
    a = 'true' if name == 'both' else 'false'
    b = 'false' if name == 'neither' else 'true'
    experiment = _fixed('sepd.edi')
    experiment = experiment.replace(
        '_linked_structure.scale\nsi 600',
        f'_linked_structure.scale\n_linked_structure.enabled\nsi 600 {a}\nsecond 180 {b}',
    )
    for key, value in {
        'lorentz_size': '0.4()',
        'gauss_size': '0.25',
        'gauss_strain': '0.5',
    }.items():
        experiment = re.sub(
            rf'(?m)^_peak\.broad_{key} +\S+$', f'_peak.broad_{key} {value}', experiment
        )

    silicon = _fixed('si.edi')
    second = re.sub(r'(?m)^_cell\.length_[abc] 5\.431$', lambda m: m[0][:-5] + '5.45', silicon)
    second = second.replace('data_si\n', 'data_second\n', 1)
    return {
        'project.edi': b'_edi.schema_version 3\n_metadata.name legacy-two-phase-sepd\n',
        'analysis/analysis.edi': ANALYSIS.encode(),
        'experiments/sepd.edi': experiment.encode(),
        'structures/si.edi': silicon.encode(),
        'structures/second.edi': second.encode(),
    }


def materialize(directory, condition):
    for relative, data in project_files(condition).items():
        path = directory / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
