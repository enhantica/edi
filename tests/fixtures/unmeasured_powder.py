# SPDX-License-Identifier: BSD-3-Clause
"""Synthetic powder observations with independent exclusion bounds."""

BEAM_MODES = ('constant wavelength', 'time-of-flight')


def observations(beam_mode, padded):
    start, step = (14, 0.125) if beam_mode == 'constant wavelength' else (6000, 40)
    axis = [start + step * index for index in range(96)]
    runs = ((0, 2), (43, 43), (94, 95)) if padded else ()
    rows = [(x, 84 + max(0, 12 - abs(index - 54)) * 6, 4) for index, x in enumerate(axis)]
    if padded:
        rows[41] = (axis[41], 0, 4)
    for first, last in runs:
        for index in range(first, last + 1):
            rows[index] = (axis[index], 120 if first == last else 0, 0)
    intervals = [(axis[first], axis[last]) for first, last in runs]
    return rows, intervals


def write_xye(path, rows):
    path.write_text(''.join(f'{x} {y} {su}\n' for x, y, su in rows), encoding='utf-8')
