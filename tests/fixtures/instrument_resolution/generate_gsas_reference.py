"""Generate ceria forward profiles with the pinned GSAS-II environment."""

from __future__ import annotations

import argparse
import hashlib
import json
from importlib.metadata import distribution
from pathlib import Path

import numpy as np
from GSASII.GSASIIscriptable import G2Project

FIXTURES = Path(__file__).resolve().parent
LOCKFILE = FIXTURES.parents[2] / 'tools' / 'deps' / 'gsas-ii' / 'pixi.lock'
VERSION = '46b3d7b541d344f9506848c37b35737b1a87ddac'


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def restore_hrpd_profile(path: Path, bank: int, instrument: dict) -> None:
    records = {
        line[:12].strip(): line[12:].split()
        for line in path.read_text(encoding='ascii').splitlines()
        if line.startswith(f'INS {bank:2d}PRCF')
    }
    prefix = f'INS {bank:2d}PRCF'
    if records[prefix][0] != '3':
        raise ValueError(f'{path.name} bank {bank} must use GSAS TOF profile 3')

    # GSASIIfiles.SetPowderInstParms zeros these legacy profile 3 fields.
    sig0 = float(records[f'{prefix} 1'][3])
    gam0, gam1 = map(float, records[f'{prefix} 2'][2:])
    gam2 = float(records[f'{prefix} 3'][0])
    for key, value in (('sig-0', sig0), ('Z', gam0), ('X', gam1), ('Y', gam2)):
        instrument[key][:2] = [value, value]


def pad_tof_axis(histogram, lower_padding: int) -> None:
    # GSAS-II builds its reflection list from the histogram limits.
    arrays = histogram.data['data'][1]
    axis = arrays[0]
    step = np.log(axis[1] / axis[0])
    prefix = axis[0] * np.exp(step * np.arange(-lower_padding, 0))
    extended = np.concatenate((prefix, axis))
    histogram.data['data'][1] = [
        extended,
        *(np.r_[np.full(lower_padding, values[0]), values] for values in arrays[1:]),
    ]
    limits = (extended[0], extended[-1])
    histogram.data['Limits'] = [limits, list(limits)]


def simulate(
    output: Path,
    filename: str,
    bank: int,
    limits: tuple[float, float],
    points: int,
    *,
    lower_padding: int = 0,
    specimen: tuple[float, float] = (0.12, 350.0),
) -> dict:
    run = output / f'{Path(filename).stem}-bank{bank}'
    run.mkdir(exist_ok=True)
    project = G2Project(newgpx=str(run / 'simulation.gpx'))
    phase = project.add_phase(str(FIXTURES / 'ceria.cif'), phasename='CeO2', fmthint='CIF')
    histogram = project.add_simulated_powder_histogram(
        'ceria',
        str(FIXTURES / filename),
        *limits,
        Npoints=points,
        phases=[phase],
        ibank=bank,
        scale=1000.0,
    )
    instrument = histogram.data['Instrument Parameters'][0]
    if filename == 'isishrpd.prm':
        restore_hrpd_profile(FIXTURES / filename, bank, instrument)
    hap = phase.data['Histograms'][histogram.name]
    size_um, microstrain_ppm = specimen
    hap['Size'][0] = 'isotropic'
    hap['Size'][1] = [size_um, size_um, 1.0]
    hap['Mustrain'][0] = 'isotropic'
    hap['Mustrain'][1] = [microstrain_ppm, microstrain_ppm, 1.0]
    histogram.data['Background'][0][1] = False
    histogram.data['Background'][0][3:] = [0.0, 0.0, 0.0]
    histogram.data['Sample Parameters']['Scale'][1] = False
    project.data['Controls']['data']['max cyc'] = 0
    if lower_padding:
        pad_tof_axis(histogram, lower_padding)
    project.do_refinements([{}])
    x = np.asarray(histogram.getdata('x'))[lower_padding:]
    y = np.asarray(histogram.getdata('ycalc'))[lower_padding:]
    if len(x) != len(y) or not np.isfinite(y).all() or not (y > 0).any():
        raise ValueError(f'{filename} bank {bank} produced no finite, positive calculation')
    x_path, y_path = run / 'x.npy', run / 'ycalc.npy'
    np.save(x_path, x, allow_pickle=False)
    np.save(y_path, y, allow_pickle=False)
    return {
        'input': filename,
        'input_sha256': digest(FIXTURES / filename),
        'bank': bank,
        'x_sha256': digest(x_path),
        'ycalc_sha256': digest(y_path),
        'points': int(y.size),
        'instrument': {key: values[1] for key, values in instrument.items()},
    }


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    output = parser.parse_args().output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    origin = distribution('gsas-ii').read_text('direct_url.json')
    if origin is None or json.loads(origin)['vcs_info']['commit_id'] != VERSION:
        raise ValueError('The installed GSAS-II must match the pinned commit')
    manifest = {
        'gsas_ii_commit': VERSION,
        'pixi_lock_sha256': digest(LOCKFILE),
        'cif_sha256': digest(FIXTURES / 'ceria.cif'),
        'size_um': 0.12,
        'microstrain_ppm': 350,
        'profiles': [
            simulate(output, 'gsas2_hb2a.instprm', 1, (25.0, 115.0), 4501),
            simulate(output, 'isishrpd.prm', 1, (25.0, 110.0), 5000),
            simulate(output, 'isishrpd.prm', 2, (20.0, 80.0), 4500),
        ],
    }
    (output / 'gsas-reference.json').write_text(json.dumps(manifest, indent=2) + '\n')


if __name__ == '__main__':
    main()
