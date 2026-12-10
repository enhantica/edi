"""Replay the frozen TOF GPXs with stock GSAS-II and its one-sign correction."""

import argparse
import gzip
import json
import os
import shutil
import subprocess
import sys
import tempfile
from importlib.metadata import distribution
from pathlib import Path

import numpy as np
from generate_gsas import PIN, ROOT, G2Project, digest, reference_signal, write_profile
from GSASII import pypowder

FORTRAN_SOURCE = 'sources/powsubs/epsvoigt.for'
FORTRAN_INCLUDE = 'sources/INCLDS/COPYRIGT.FOR'
STOCK_LINE = b'      RXA = -ALP*DT'
CORRECTED_LINE = b'      RXA = ALP*DT'
FIXTURE = ROOT / 'gsas'


def replay(scratch, output, records):
    profiles = {}
    for record in records:
        case = record['case']
        source = gzip.decompress((FIXTURE / f'{case}.gpx.gz').read_bytes())
        if digest(source) != record['gpx_sha256']:
            raise ValueError(f'The frozen cause-isolation GPX changed for {case}')
        gpx = scratch / f'{case}.gpx'
        gpx.write_bytes(source)
        project = G2Project(gpxfile=str(gpx))
        if project.data['Controls']['data']['max cyc'] != 0:
            raise ValueError(f'{case} must calculate at zero cycles')
        x, y = reference_signal(project, project.histograms()[0], 'tof', stock_tof=True)
        if digest(x.astype('<f8').tobytes()) != record['x_sha256'] or not np.isfinite(y).all():
            raise ValueError(f'{case} no longer calculates on the frozen grid')
        profiles[case] = {
            'profile_sha256': write_profile(output / f'{case}.tsv.gz', x, y),
            'ycalc_sha256': digest(y.astype('<f8').tobytes()),
        }
    return profiles


def source_at_pin(source, filename):
    return subprocess.check_output([
        shutil.which('git'),
        '-C',
        source,
        'show',
        f'{PIN}:{filename}',
    ])


def corrected_replay(scratch, output, records, patched, gsas_source):
    # Compile and interpose only EPSVOIGT in a fresh process. HFUNC, EXPINT,
    # the Python wrapper, and the rest of the fit still come from stock GSAS-II.
    (scratch / 'INCLDS').mkdir()
    (scratch / 'INCLDS/COPYRIGT.FOR').write_bytes(source_at_pin(gsas_source, FORTRAN_INCLUDE))
    (scratch / 'powsubs').mkdir()
    source = scratch / 'powsubs/epsvoigt.for'
    source.write_bytes(patched)
    extension = Path(pypowder.__file__).resolve()
    library = scratch / 'epsvoigt-sign.so'
    subprocess.run(
        [shutil.which('gfortran'), '-O3', '-shared', '-fPIC', source, extension, '-o', library],
        check=True,
    )
    request = scratch / 'request.json'
    request.write_text(json.dumps(records))
    response = scratch / 'response.json'
    subprocess.run(
        [sys.executable, __file__, '--replay', scratch, output, request, response],
        env={**os.environ, 'LD_PRELOAD': str(library)},
        check=True,
    )
    return json.loads(response.read_text())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--gsas-source', type=Path, required=True)
    args = parser.parse_args()
    stock_manifest = json.loads((FIXTURE / 'gsas-reference.json').read_text())
    lock = ROOT.parents[2] / 'tools/deps/gsas-ii/pixi.lock'
    origin = distribution('gsas-ii').read_text('direct_url.json')
    if (
        not origin
        or json.loads(origin)['vcs_info']['commit_id'] != PIN
        or digest(lock.read_bytes()) != stock_manifest['pixi_lock_sha256']
        or os.environ.get('LD_PRELOAD')
    ):
        raise ValueError('Run in the unmodified pinned GSAS-II environment without LD_PRELOAD')
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    records = [row for row in stock_manifest['profiles'] if row['case'].startswith('tof-')]
    original = source_at_pin(args.gsas_source, FORTRAN_SOURCE)
    if original.count(STOCK_LINE) != 1:
        raise ValueError('The pinned rising Lorentzian assignment must occur exactly once')
    patched = original.replace(STOCK_LINE, CORRECTED_LINE)
    with tempfile.TemporaryDirectory(dir=output) as directory:
        scratch = Path(directory)
        stock = replay(scratch, scratch, records)
        for record in records:
            case = record['case']
            if stock[case]['profile_sha256'] != record['stock_profile_sha256']:
                raise ValueError(f'Unmodified GSAS-II stock profile changed for {case}')

        profiles = corrected_replay(scratch, output, records, patched, args.gsas_source)
        if any(
            profiles[case]['profile_sha256'] == stock[case]['profile_sha256'] for case in stock
        ):
            raise ValueError('The corrected kernel must change every TOF control profile')
    manifest = {
        'gsas_ii_commit': PIN,
        'pixi_lock_sha256': stock_manifest['pixi_lock_sha256'],
        'source': FORTRAN_SOURCE,
        'stock_source_sha256': digest(original),
        'corrected_source_sha256': digest(patched),
        'compiler': subprocess.check_output(
            [shutil.which('gfortran'), '--version'], text=True
        ).splitlines()[0],
        'change': f'{STOCK_LINE.strip().decode()} -> {CORRECTED_LINE.strip().decode()}',
        'profiles': profiles,
    }
    (output / 'reference.json').write_text(json.dumps(manifest, indent=2) + '\n')


if __name__ == '__main__':
    if len(sys.argv) > 1 and sys.argv[1] == '--replay':
        scratch, output, request, response = map(Path, sys.argv[2:])
        response.write_text(json.dumps(replay(scratch, output, json.loads(request.read_text()))))
    else:
        main()
