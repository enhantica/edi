"""Generate reduced NeXus inputs with h5py, independent of edi."""

import json
from pathlib import Path

import h5py
import numpy as np

HERE = Path(__file__).parent


def nxdata(entry, name, axis, values, units, counts):
    group = entry.create_group(name)
    group.attrs.update(NX_class='NXdata', axes=axis, signal='I')
    axis_data = group.create_dataset(axis, data=values)
    if units is not None:
        axis_data.attrs['units'] = units
    group.create_dataset('I', data=counts)
    return group


def build():
    recorded = json.loads((HERE / 'public_nexus.json').read_text())
    with h5py.File(HERE / 'public_replay.h5', 'w') as archive:
        entry = archive.create_group('Scan')
        entry.attrs['NX_class'] = 'NXentry'
        data = nxdata(entry, 'data', 'two_theta', recorded['axis'], 'degrees', recorded['counts'])
        data.move('I', 'counts')
        data.attrs['signal'] = 'counts'
        data['counts'].attrs['units'] = 'counts'

    for name, wavelength, units, q in [
        ('q_nm', 0.15406, 'nm', [2.0, 3.5]),
        ('q_unreachable', 2.41, 'Angstrom', [2.0, 5.3]),
        ('q_no_units', 1.54, None, [2.0, 3.5]),
    ]:
        with h5py.File(HERE / f'{name}.h5', 'w') as archive:
            entry = archive.create_group('entry')
            entry.attrs['NX_class'] = 'NXentry'
            data = nxdata(entry, 'data', 'Q', q, '1/Angstrom', [100.0, 400.0])
            data.create_dataset('I_errors', data=[2.5, 6.25])
            mono = entry.create_group('instrument/monochromator')
            wave = mono.create_dataset('wavelength', data=wavelength)
            if units is not None:
                wave.attrs['units'] = units

    for name, centres in [('edges', None), ('centres', [10.04, 10.21])]:
        with h5py.File(HERE / f'{name}.h5', 'w') as archive:
            entry = archive.create_group('entry')
            entry.attrs['NX_class'] = 'NXentry'
            edges = [10.0, 10.1, 10.3]
            axis = 'radial_axis_edges' if centres is None else 'radial_axis'
            data = nxdata(
                entry, 'data', axis, edges if centres is None else centres, 'deg', [100.0, 400.0]
            )
            if centres is not None:
                data.create_dataset('radial_axis_edges', data=edges).attrs['units'] = 'deg'

    with h5py.File(HERE / 'missing_signal.h5', 'w') as archive:
        entry = archive.create_group('entry')
        entry.attrs['NX_class'] = 'NXentry'
        entry.create_group('data').attrs['NX_class'] = 'NXdata'

    build_tof_banks(HERE / 'tof_bank.h5')
    build_tof_banks(HERE / 'tof_calibrated_d.h5', in_d_spacing=True)
    build_tof_banks(HERE / 'tof_calibrated_q.h5', in_q=True)
    build_calibrated_cw_d(HERE / 'cw_calibrated_d.h5')
    build_tof_banks(HERE / 'tof_missing_unit.h5', calibrated=False)
    build_tof_banks(HERE / 'tof_two_banks.h5', second_bank=True)
    build_uncalibrated_d_bank(HERE / 'tof_d_without_calibration.h5')
    build_uncalibrated_q(HERE / 'q_without_wavelength.h5')


def build_tof_banks(path, *, calibrated=True, second_bank=False, in_d_spacing=False, in_q=False):
    with h5py.File(path, 'w') as archive:
        entry = archive.create_group('entry')
        entry.attrs['NX_class'] = 'NXentry'
        instrument = entry.create_group('instrument')
        instrument.attrs.update(NX_class='NXinstrument', name='ISIS')
        axis = ('tof', [10_000.0, 15_000.0], 'us')
        if in_d_spacing:
            axis = ('d_spacing', [2.0, 2.5], 'Angstrom')
        if in_q:
            axis = ('Q', [2.0, 3.5], '1/Angstrom')
        nxdata(entry, 'data_bank1', *axis, [64.0, 144.0])
        bank = instrument.create_group('bank1')
        bank.attrs['NX_class'] = 'NXdetector'
        for key, value, unit in [
            ('difc', 74_769.1, 'us/nm'),
            ('difa', -1.54, 'us/Angstrom^2'),
            ('tzero', -9.29, 'us'),
            ('polar_angle', 144.845, 'degrees'),
        ]:
            field = bank.create_dataset(key, data=value)
            if calibrated or key != 'difc':
                field.attrs['units'] = unit
        if second_bank:
            nxdata(entry, 'data_bank2', 'tof', [11_000.0, 16_000.0], 'us', [25.0, 81.0])
            archive.copy(bank, instrument, name='bank2')
            instrument['bank2/difc'][()] = 80_000.0


def build_calibrated_cw_d(path):
    with h5py.File(path, 'w') as archive:
        entry = archive.create_group('entry')
        entry.attrs['NX_class'] = 'NXentry'
        nxdata(entry, 'data', 'd_spacing', [2.0, 2.5], 'Angstrom', [64.0, 144.0])
        mono = entry.create_group('instrument/monochromator')
        mono.create_dataset('wavelength', data=0.15406).attrs['units'] = 'nm'


def build_uncalibrated_d_bank(path):
    with h5py.File(path, 'w') as archive:
        entry = archive.create_group('entry')
        entry.attrs['NX_class'] = 'NXentry'
        nxdata(entry, 'data', 'd_spacing', [2.0, 2.5, 3.0], 'Angstrom', [9.0, 16.0, 25.0])


def build_uncalibrated_q(path):
    with h5py.File(path, 'w') as archive:
        entry = archive.create_group('entry')
        entry.attrs['NX_class'] = 'NXentry'
        nxdata(entry, 'data', 'Q', [2.0, 3.5], '1/Angstrom', [100.0, 400.0])


def series(path):
    with h5py.File(path, 'w') as archive:
        entry = archive.create_group('entry')
        entry.attrs.update(NX_class='NXentry', default='data')
        data = entry.create_group('data')
        data.attrs.update(NX_class='NXdata', signal='I', axes=['.', 'two_theta'])
        grid = np.linspace(10, 140, 2000, dtype='f4')
        axis = data.create_dataset('two_theta', data=grid)
        axis.attrs['units'] = 'deg'
        signal = data.create_dataset('I', shape=(43_802, 2000), chunks=(1, 2000), dtype='f4')
        patterns = HERE.parent / 'scan_template/project/experiments/d20_scan'
        for index, pattern in zip((0, 7, 43_801), sorted(patterns.glob('*.dat')), strict=True):
            rows = np.loadtxt(pattern, skiprows=6)
            signal[index, :] = np.interp(grid, rows[:, 0], rows[:, 1])


def build_calibration_series():
    variants = [
        ('series_uncalibrated_q', 'Q', '1/Angstrom', [2.0, 3.0, 4.0, 5.0], None),
        ('series_uncalibrated_d', 'd_spacing', 'Angstrom', [1.25, 1.5, 2.0, 2.5], None),
        ('series_calibrated_q', 'Q', '1/Angstrom', [2.0, 3.0, 4.0, 5.0], 0.15406),
        ('series_two_theta', 'two_theta', 'deg', [20.0, 30.0, 40.0, 50.0], None),
    ]
    for name, axis, units, x, wavelength in variants:
        with h5py.File(HERE / f'{name}.h5', 'w') as archive:
            entry = archive.create_group('entry')
            entry.attrs.update(NX_class='NXentry', default='data')
            data = nxdata(
                entry,
                'data',
                axis,
                x,
                units,
                [
                    [9, 16, 25, 36],
                    [49, 64, 81, 100],
                    [121, 144, 169, 196],
                ],
            )
            data.attrs['axes'] = ['.', axis]
            if wavelength is not None:
                mono = entry.create_group('instrument/monochromator')
                mono.create_dataset('wavelength', data=wavelength).attrs['units'] = 'nm'


if __name__ == '__main__':
    build()
    series(HERE / 'series.h5')
    build_calibration_series()
