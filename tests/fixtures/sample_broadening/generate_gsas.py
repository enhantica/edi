"""Generate the zero-cycle GSAS-II patterns with the pinned tools/deps/gsas-ii environment."""

from __future__ import annotations

import argparse
import gzip
import json
import sys
from contextlib import nullcontext
from importlib.metadata import distribution
from pathlib import Path
from unittest.mock import patch

import numpy as np
from GSASII import GSASIIpwd, GSASIIstrMath
from GSASII.GSASIIscriptable import G2Project
from scipy.special import exp1, log_ndtr

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))

from tests.fixtures.metadata_transition.shared_taurine import digest

ROOT = Path(__file__).resolve().parent
PIN = '46b3d7b541d344f9506848c37b35737b1a87ddac'
CW_RANGE = (18.0, 115.0)
CW_PADDING = 8.0
CW_STEP = 0.05
TOF_CALCULATION = 'GSAS-II with published TCH and back-to-back exponential convolution'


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


def _scaled_exp1(z):
    ordinary = np.abs(z.real) < 500
    value = np.empty_like(z)
    value[ordinary] = np.exp(z[ordinary]) * exp1(z[ordinary])
    # DLMF 8.20.2: scaled large-argument expansion avoids exp overflow.
    inverse = 1 / z[~ordinary]
    term = inverse.copy()
    tail = term.copy()
    for order in range(1, 8):
        term = -order * inverse * term
        tail += term
    value[~ordinary] = tail
    return value


def published_tof_peak(pos, alpha, beta, variance, lorentzian_fwhm, x):
    """Rodríguez-Carvajal (2003), TOF panels 1-5, on GSAS-II's reflection inputs."""
    # Thompson-Cox-Hastings combined FWHM and mixture, as used in GSAS-II EPSVOIGT.
    gaussian_fwhm = np.sqrt(8 * np.log(2) * variance)
    ratio = lorentzian_fwhm / gaussian_fwhm
    width = (
        gaussian_fwhm
        * np.polynomial.polynomial.polyval(ratio, [1, 2.69269, 2.42843, 4.47163, 0.07842, 1])
        ** 0.2
    )
    fraction = lorentzian_fwhm / width
    eta = np.polynomial.polynomial.polyval(fraction, [0, 1.36603, -0.47719, 0.11116])
    sigma = width / np.sqrt(8 * np.log(2))
    delta = x - pos
    rising = alpha * delta + 1j * alpha * width / 2
    falling = -beta * delta + 1j * beta * width / 2
    lorentz = -(_scaled_exp1(rising) + _scaled_exp1(falling)).imag / np.pi
    gauss = np.exp(
        rising.real + (alpha * sigma) ** 2 / 2 + log_ndtr(-delta / sigma - alpha * sigma)
    )
    gauss += np.exp(
        falling.real + (beta * sigma) ** 2 / 2 + log_ndtr(delta / sigma - beta * sigma)
    )
    profile = (alpha * beta / (alpha + beta)) * ((1 - eta) * gauss + eta * lorentz)
    bin_width = np.diff(x, append=2 * x[-1] - x[-2])
    return profile, np.dot(profile, bin_width)


def reference_signal(project, histogram, mode, *, stock_tof=False):
    # Keep GSAS-II's reflection list, intensities, windows and width laws. Replace
    # its TOF value kernel only. A single-process calculation uses this hook.
    with (
        patch.object(GSASIIstrMath.G2mp, 'InitMP', return_value=(False, 1)),
        patch.object(GSASIIpwd, 'getEpsVoigt', published_tof_peak)
        if mode == 'tof' and not stock_tof
        else nullcontext(),
    ):
        project.do_refinements([{}])
    x = np.asarray(histogram.getdata('x'))
    ycalc = np.asarray(histogram.getdata('ycalc'))
    if mode == 'cw':
        include = (x >= CW_RANGE[0] - 1e-8) & (x <= CW_RANGE[1] + 1e-8)
        x, ycalc = x[include], ycalc[include]
    return x, ycalc


def save_with_observations(project, histogram, x, ycalc, portable_path):
    project.data = plain_unmasked_values(project.data)
    data = project.data[histogram.name]['data']
    metadata, columns = data[:2]
    # The importer reads observations, so put the independent zero-cycle signal
    # in the observed channel with explicit unit weights. Keep the ycalc oracle.
    if len(columns[0]) != len(x):
        indices = np.searchsorted(columns[0], x)
        columns = np.asarray(columns)[:, indices]
        data[1] = columns
        project.data[histogram.name]['Limits'] = [(x[0], x[-1]), [x[0], x[-1]]]
    metadata['Dummy'] = False
    metadata['wtFactor'] = 1.0
    columns[1] = ycalc.copy()
    columns[2] = np.ones_like(ycalc)
    columns[3] = ycalc.copy()
    columns[5] = np.zeros_like(ycalc)
    for phase in project.phases():
        phase.data['General']['Mydir'] = '.'
    project.data['Controls']['data']['LastSavedAs'] = portable_path.name
    project.filename = str(portable_path)
    project.save()
    return portable_path.read_bytes()


def write_profile(path, x, y):
    profile = ''.join(
        f'{axis:.16g}\t{value:.16g}\n' for axis, value in zip(x, y, strict=True)
    ).encode()
    path.write_bytes(gzip.compress(profile, mtime=0))
    return digest(profile)


def stock_tof_reference(work, case, project, histogram):
    x, y = reference_signal(project, histogram, 'tof', stock_tof=True)
    if not np.isfinite(y).all() or not (y > 0).any():
        raise ValueError(f'{case} produced no finite, positive stock calculation')
    target = work / 'stock-tof'
    target.mkdir(exist_ok=True)
    return (
        x.copy(),
        y.copy(),
        {
            'original_gpx_sha256': digest((work / f'{case}.gpx').read_bytes()),
            'stock_profile_sha256': write_profile(target / f'{case}.tsv.gz', x, y),
            'stock_ycalc_sha256': digest(y.astype('<f8').tobytes()),
        },
    )


def histogram_grid(mode, cw_padding):
    if mode == 'tof':
        return 20.0, 85.0, 3251
    start, stop = CW_RANGE[0] - cw_padding, CW_RANGE[1] + cw_padding
    return start, stop, round((stop - start) / CW_STEP) + 1


def simulate(work, mode, size, strain, mixing, *, cw_padding=CW_PADDING):
    case = f'{mode}-{size}-{strain}-{mixing:g}'
    project_path = work / f'{case}.gpx'
    project = G2Project(newgpx=str(project_path))
    phase = project.add_phase(str(ROOT / 'monoclinic.cif'), phasename='phase', fmthint='CIF')
    start, stop, points = histogram_grid(mode, cw_padding)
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
    stock = stock_tof_reference(work, case, project, histogram) if mode == 'tof' else None
    x, ycalc = reference_signal(project, histogram, mode)
    if stock is not None and not np.array_equal(stock[0], x):
        raise ValueError(f'{case} stock and published-convolution grids differ')
    if (
        len(x) not in ({1941} if mode == 'cw' else {points - 1, points})
        or len(ycalc) != len(x)
        or not np.isfinite(ycalc).all()
        or not (ycalc > 0).any()
    ):
        raise ValueError(f'{case} produced no finite, positive calculation')
    profile_sha = write_profile(work / f'{case}.tsv.gz', x, ycalc)
    normalized = save_with_observations(
        project, histogram, x, ycalc, work / f'{case}-portable.gpx'
    )
    (work / f'{case}.gpx.gz').write_bytes(gzip.compress(normalized, mtime=0))
    return {
        'case': case,
        'instrument': f'{mode}.instprm',
        'x_sha256': digest(x.astype('<f8').tobytes()),
        'ycalc_sha256': digest(ycalc.astype('<f8').tobytes()),
        'profile_sha256': profile_sha,
        'gpx_sha256': digest(normalized),
        'original_gpx_sha256': digest(project_path.read_bytes()),
        'points': len(x),
        **({} if stock is None else stock[2]),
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
        'calculation': {
            'cw_evaluation_range_deg': list(CW_RANGE),
            'cw_padding_deg': CW_PADDING,
            'tof_kernel': TOF_CALCULATION,
            'tof_definition': 'Rodríguez-Carvajal (2003), TOF_FullProf panels 1-5',
            'stock_tof_kernel': 'Unmodified compiled GSAS-II peak function',
        },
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
