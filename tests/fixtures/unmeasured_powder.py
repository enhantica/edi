# SPDX-License-Identifier: BSD-3-Clause
"""Synthetic powder observations with independent exclusion bounds."""

from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
YAP = 'pd-neut-cwl_yap-spodi_3k'
YAP_EXPERIMENT = f'docs/user/cli/{YAP}/project/experiments/spodi.edi'
BEAM_MODES = ('constant wavelength', 'time-of-flight')


def observations(beam_mode, padded):
    start, step = (14, 0.125) if beam_mode == 'constant wavelength' else (6000, 40)
    axis = [start + step * index for index in range(96)]
    runs = ((0, 2), (43, 43), (94, 95)) if padded else ()
    # The uncertainties differ: one value in every row says that nobody measured them (ADR-0126).
    rows = [
        (x, 84 + max(0, 12 - abs(index - 54)) * 6, 4 + index % 3) for index, x in enumerate(axis)
    ]
    if padded:
        rows[41] = (axis[41], 0, 4)
    for first, last in runs:
        for index in range(first, last + 1):
            rows[index] = (axis[index], 120 if first == last else 0, 0)
    intervals = [(axis[first], axis[last]) for first, last in runs]
    return rows, intervals


def plain_bragg_rows(rows):
    return [(x, y, su) for x, y, su in rows if y > 0 or su == 0]


def write_xye(path, rows):
    path.write_text(''.join(f'{x} {y} {su}\n' for x, y, su in rows), encoding='utf-8')


def yap_unmeasured_points():
    archive = ROOT / 'knowledge/fitting/fullprof' / YAP / 'yap_3k.dat'
    rows = (row.split() for row in archive.read_text(encoding='ascii').splitlines())
    return [float(x) for x, counts, su in rows if float(counts) == float(su) == 0]


def retained_yap_experiment(name, data):
    if name != YAP_EXPERIMENT:
        return data
    columns = b'_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n'
    setup, separator, observations = data.partition(columns)
    observed = []
    remaining = []
    for row in observations.splitlines(keepends=True):
        fields = row.split()
        if len(fields) == 3 and fields[1:] == [b'0', b'0']:
            observed.append(float(fields[0]))
        else:
            remaining.append(row)
    if observed != yap_unmeasured_points():
        return data
    header = b'_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
    for region_id in (b'1', b'2'):
        current = header + region_id + b' 153.95 180\n\n'
        if setup.count(current) == 1:
            original = header + b'1 0 4\n2 153.95 180\n\n'
            return setup.replace(current, original, 1) + separator + b''.join(remaining)
    return data
