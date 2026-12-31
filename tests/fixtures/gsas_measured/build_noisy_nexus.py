"""Regenerate noisy-banks.nxs with PyTables and the authored TOF rows.

Run python -m tests.fixtures.gsas_measured.build_noisy_nexus from the repository root.
"""

from pathlib import Path

import tables

from tests.fixtures.gsas_measured.patterns import noisy_tof_rows


def build(path):
    with tables.open_file(path, mode='w') as archive:
        entry = archive.create_group('/', 'entry')
        entry._v_attrs.NX_class = 'NXentry'
        instrument = archive.create_group(entry, 'instrument')
        instrument._v_attrs.NX_class = 'NXinstrument'
        for number, (rows, difc, angle) in enumerate(
            zip(noisy_tof_rows(), (4350, 5020), (76.25, 93.5), strict=True), start=1
        ):
            data = archive.create_group(entry, f'data_bank{number}')
            data._v_attrs.NX_class = 'NXdata'
            data._v_attrs.axes = 'tof'
            data._v_attrs.signal = 'I'
            x, intensity, uncertainty = zip(*(tuple(map(float, row)) for row in rows), strict=True)
            archive.create_array(data, 'tof', x).attrs.units = 'us'
            archive.create_array(data, 'I', intensity).attrs.units = 'counts'
            archive.create_array(data, 'I_errors', uncertainty).attrs.units = 'counts'
            detector = archive.create_group(instrument, f'bank{number}')
            detector._v_attrs.NX_class = 'NXdetector'
            archive.create_array(detector, 'difc', float(difc)).attrs.units = 'us/Angstrom'
            archive.create_array(detector, 'polar_angle', angle).attrs.units = 'degrees'


def build_held_duplicate(path):
    grid = [float(x) for x in (*range(12000, 12011), *range(12010, 12021))]
    counts = [1.0] * len(grid)
    uncertainties = [1.0] * len(grid)
    uncertainties[10] = 0.0
    counts[11] = 19981.0
    with tables.open_file(path, mode='w') as archive:
        entry = archive.create_group('/', 'entry')
        entry._v_attrs.NX_class = 'NXentry'
        data = archive.create_group(entry, 'data')
        data._v_attrs.NX_class = 'NXdata'
        data._v_attrs.axes = 'tof'
        data._v_attrs.signal = 'I'
        archive.create_array(data, 'tof', grid).attrs.units = 'us'
        archive.create_array(data, 'I', counts).attrs.units = 'counts'
        archive.create_array(data, 'I_errors', uncertainties).attrs.units = 'counts'


if __name__ == '__main__':
    build(Path(__file__).with_name('noisy-banks.nxs'))
    build_held_duplicate(Path(__file__).with_name('held-duplicate.nxs'))
