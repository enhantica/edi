"""Generate the zero-cycle GSAS-II patterns with the pinned tools/deps/gsas-ii environment."""

from __future__ import annotations

import argparse
import gzip
import hashlib
import json
from importlib.metadata import distribution
from pathlib import Path

import numpy as np
from GSASII.GSASIIscriptable import G2Project

ROOT = Path(__file__).resolve().parent
PIN = '46b3d7b541d344f9506848c37b35737b1a87ddac'


def digest(data):
    return hashlib.sha256(data).hexdigest()


def plain_unmasked_values(value):
    if isinstance(value, np.ma.MaskedArray):
        if np.ma.getmaskarray(value).any():
            raise ValueError('The fixture has a true mask; preserve it in the serialized project')
        return np.asarray(value)
    if isinstance(value, list):
        return [plain_unmasked_values(item) for item in value]
    if isinstance(value, tuple):
        return tuple(plain_unmasked_values(item) for item in value)
    if isinstance(value, dict):
        return {key: plain_unmasked_values(item) for key, item in value.items()}
    return value


def save_with_observations(project, histogram, ycalc, portable_path):
    project.data = plain_unmasked_values(project.data)
    metadata, columns = project.data[histogram.name]['data'][:2]
    # The importer reads observations, so put the independent zero-cycle signal
    # in the observed channel with explicit unit weights. Keep the ycalc oracle.
    metadata['Dummy'] = False
    metadata['wtFactor'] = 1.0
    columns[1] = ycalc.copy()
    columns[2] = np.ones_like(ycalc)
    columns[5] = np.zeros_like(ycalc)
    project.save(str(portable_path))


def simulate(work, mode, size, strain, mixing):
    case = f'{mode}-{size}-{strain}-{mixing:g}'
    project_path = work / f'{case}.gpx'
    project = G2Project(newgpx=str(project_path))
    phase = project.add_phase(str(ROOT / 'monoclinic.cif'), phasename='phase', fmthint='CIF')
    start, stop, points = (18.0, 115.0, 1941) if mode == 'cw' else (20.0, 85.0, 3251)
    histogram = project.add_simulated_powder_histogram(
        'pattern',
        str(ROOT / f'{mode}.instprm'),
        start,
        stop,
        Npoints=points,
        phases=[phase],
        scale=1000.0,
    )
    hap = phase.data['Histograms'][histogram.name]
    hap['Size'][0] = size
    hap['Size'][1] = [0.043, 0.017, mixing]
    hap['Size'][3] = [0, 1, 0]
    # The unique b-axis leaves the a-c Cartesian cross-term invariant.
    hap['Size'][4] = [480.0, 760.0, 1300.0, 0.0, -180.0, 0.0]
    hap['Mustrain'][0] = strain
    hap['Mustrain'][1] = [480.0, 520.0, mixing]
    # The GSAS-II monoclinic basis is S400 S040 S004 S220 S202 S022 S301 S103 S121.
    hap['Mustrain'][4] = [
        14400.0,
        19600.0,
        32400.0,
        4900.0,
        8100.0,
        6400.0,
        1400.0,
        -1200.0,
        900.0,
    ]
    histogram.data['Background'][0][1] = False
    histogram.data['Background'][0][3:] = [0.0, 0.0, 0.0]
    histogram.data['Sample Parameters']['Scale'][1] = False
    project.data['Controls']['data']['max cyc'] = 0
    project.do_refinements([{}])
    x = np.asarray(histogram.getdata('x'))
    ycalc = np.asarray(histogram.getdata('ycalc'))
    if (
        len(x) not in {points - 1, points}
        or len(ycalc) != len(x)
        or not np.isfinite(ycalc).all()
        or not (ycalc > 0).any()
    ):
        raise ValueError(f'{case} produced no finite, positive calculation')
    profile = ''.join(f'{axis:.16g}\t{value:.16g}\n' for axis, value in zip(x, ycalc, strict=True))
    original = project_path.read_bytes()
    portable_path = work / f'{case}-portable.gpx'
    save_with_observations(project, histogram, ycalc, portable_path)
    normalized = portable_path.read_bytes()
    (work / f'{case}.gpx.gz').write_bytes(gzip.compress(normalized, mtime=0))
    (work / f'{case}.tsv.gz').write_bytes(gzip.compress(profile.encode(), mtime=0))
    return {
        'case': case,
        'instrument': f'{mode}.instprm',
        'x_sha256': digest(x.astype('<f8').tobytes()),
        'ycalc_sha256': digest(ycalc.astype('<f8').tobytes()),
        'profile_sha256': digest(profile.encode()),
        'gpx_sha256': digest(normalized),
        'original_gpx_sha256': digest(original),
        'points': len(x),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    output = parser.parse_args().output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    origin = distribution('gsas-ii').read_text('direct_url.json')
    if not origin or json.loads(origin)['vcs_info']['commit_id'] != PIN:
        raise ValueError('The installed GSAS-II must match the pinned commit')
    lock = ROOT.parents[2] / 'tools/deps/gsas-ii/pixi.lock'
    manifest = {
        'gsas_ii_commit': PIN,
        'pixi_lock_sha256': digest(lock.read_bytes()),
        'inputs': {
            name: digest((ROOT / name).read_bytes())
            for name in ('monoclinic.cif', 'cw.instprm', 'tof.instprm')
        },
        'profiles': [
            simulate(output, mode, size, strain, mixing)
            for mode in ('cw', 'tof')
            for size, strain in (
                ('isotropic', 'isotropic'),
                ('uniaxial', 'isotropic'),
                ('ellipsoidal', 'isotropic'),
                ('isotropic', 'generalized'),
                ('ellipsoidal', 'generalized'),
            )
            for mixing in (1.0, 0.5)
        ],
    }
    (output / 'gsas-reference.json').write_text(json.dumps(manifest, indent=2) + '\n')


if __name__ == '__main__':
    main()
