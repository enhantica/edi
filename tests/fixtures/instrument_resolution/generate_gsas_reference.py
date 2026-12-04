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


def simulate(
    output: Path, filename: str, bank: int, start: float, stop: float, points: int
) -> dict:
    run = output / f'{Path(filename).stem}-bank{bank}'
    run.mkdir(exist_ok=True)
    project = G2Project(newgpx=str(run / 'simulation.gpx'))
    phase = project.add_phase(str(FIXTURES / 'ceria.cif'), phasename='CeO2', fmthint='CIF')
    histogram = project.add_simulated_powder_histogram(
        'ceria',
        str(FIXTURES / filename),
        start,
        stop,
        Npoints=points,
        phases=[phase],
        ibank=bank,
        scale=1000.0,
    )
    hap = phase.data['Histograms'][histogram.name]
    hap['Size'][0] = 'isotropic'
    hap['Size'][1] = [0.12, 0.12, 1.0]
    hap['Mustrain'][0] = 'isotropic'
    hap['Mustrain'][1] = [350.0, 350.0, 1.0]
    histogram.data['Background'][0][1] = False
    histogram.data['Background'][0][3:] = [0.0, 0.0, 0.0]
    histogram.data['Sample Parameters']['Scale'][1] = False
    project.data['Controls']['data']['max cyc'] = 0
    project.do_refinements([{}])
    x = np.asarray(histogram.getdata('x'))
    y = np.asarray(histogram.getdata('ycalc'))
    if len(x) != len(y) or not np.isfinite(y).all() or not (y > 0).any():
        raise ValueError(f'{filename} bank {bank} produced no finite, positive calculation')
    x_path, y_path = run / 'x.npy', run / 'ycalc.npy'
    np.save(x_path, x, allow_pickle=False)
    np.save(y_path, y, allow_pickle=False)
    instrument = histogram.data['Instrument Parameters'][0]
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
            simulate(output, 'gsas2_hb2a.instprm', 1, 25.0, 115.0, 4501),
            simulate(output, 'isishrpd.prm', 1, 25.0, 110.0, 5000),
            simulate(output, 'isishrpd.prm', 2, 20.0, 80.0, 4500),
        ],
    }
    (output / 'gsas-reference.json').write_text(json.dumps(manifest, indent=2) + '\n')


if __name__ == '__main__':
    main()
