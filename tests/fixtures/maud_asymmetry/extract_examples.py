"""Extract the isolated CW profile inputs from the pinned MAUD examples."""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import subprocess
from pathlib import Path

REVISION = '3e996f4c97cc7344fe47be1ae90235918352ce4b'
EXAMPLES = {
    'shared': 'sio250.par',
    'cpd1h': 'cpd1h.par',
    'y2o3': 'y2o3.par',
    'film1': 'film1.par',
    'default': 'default.par',
    'gtial1': 'gtial1.par',
    'lcls': 'LCLS_CeO2_calibration.par',
}
PROFILE_LOOPS = (
    '_riet_par_asymmetry_value',
    '_riet_par_caglioti_value',
    '_riet_par_gaussian_value',
    '_riet_par_asymmetry_exp',
)
PROFILE_FIELDS = (
    '_riet_caglioti_d_dep',
    '_riet_asymmetry_tan_dep',
    '_riet_par_asymmetry_reciprocal',
    '_riet_par_asymmetry_truncation',
)


def head_value(text, tag):
    return re.search(rf'^{tag}[ \t]+(\S+)', text, re.MULTILINE)[1].split('(')[0]


def loop_values(text, tag):
    match = re.search(rf'^loop_\n{tag}\n((?:[ \t]+\S[^\n]*\n)+)', text, re.MULTILINE)
    return [line.split()[0].split('(')[0] for line in match[1].splitlines()] if match else []


def extract(path, name):
    payload = path.read_bytes()
    text = payload.decode('latin1').replace('\r\n', '\n').replace('\r', '\n')
    profile = text.split('#subordinateObject_Caglioti PV', 1)[1].split(
        '#end_subordinateObject_Caglioti PV', 1
    )[0]
    low, high = (float(head_value(text, f'_pd_proc_2theta_range_{end}')) for end in ('min', 'max'))
    wavelength = head_value(text, '_diffrn_radiation_wavelength')
    # One emission line and zero displacement isolate the profile from the source geometry.
    data = (
        f'data_{name}\n_diffrn_measurement_device {name}\n'
        "_diffrn_radiation_type 'X-ray tube'\n"
        f'_diffrn_radiation_wavelength {wavelength}\n'
        '_diffrn_radiation_wavelength_wt 1\n'
        "_diffrn_inst_broadening 'Caglioti PV'\n"
        f'_pd_proc_2theta_range_min {low:g}\n_pd_proc_2theta_range_max {high:g}\n'
    )
    data += ''.join(f'{tag} {head_value(profile, tag)}\n' for tag in PROFILE_FIELDS)
    for tag in PROFILE_LOOPS:
        values = loop_values(profile, tag)
        if values:
            data += f'\nloop_\n{tag}\n' + '\n'.join(values) + '\n'
    return data, hashlib.sha256(payload).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('maud', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    revision = subprocess.check_output(
        ['git', 'rev-parse', 'HEAD'], cwd=args.maud, text=True
    ).strip()
    if revision != REVISION:
        raise ValueError(f'Expected MAUD {REVISION}, received {revision}')
    args.output.mkdir(parents=True, exist_ok=True)
    records = {}
    for name, file in EXAMPLES.items():
        relative = f'src/examples/{file}'
        extract_text, digest = extract(args.maud / relative, name)
        (args.output / f'{name}.par').write_text(extract_text, encoding='ascii')
        records[name] = {'source': relative, 'sha256': digest}
    (args.output / 'sources.json').write_text(
        json.dumps({'maud_commit': REVISION, 'examples': records}, indent=2) + '\n'
    )


if __name__ == '__main__':
    main()
