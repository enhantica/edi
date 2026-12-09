"""Generate synthetic DanMAX inputs for the plaid-xrd and NeXus layout checks.

Layout references:
https://pypi.org/project/plaid-xrd/1.1.0/ (plaid/io.py and plaid/nexus.py)
https://manual.nexusformat.org/classes/applications/NXazint1d.html
"""

import gzip
import io
from pathlib import Path

import h5py
import numpy as np

HERE = Path(__file__).parent
BLOCK_BYTES = 4 * 1024 * 1024


def nxentry(archive, *, default='integrated'):
    entry = archive.create_group('entry')
    entry.attrs.update(NX_class='NXentry', default=default)
    entry.create_dataset('definition', data='NXazint1d')
    return entry


def nxdata(entry, name, axis, units, *, signal='I'):
    group = entry.create_group(name)
    group.attrs.update(
        NX_class='NXdata', interpretation='spectrum', signal=signal, axes=['.', 'radial_axis']
    )
    radial = group.create_dataset('radial_axis', data=axis)
    radial.attrs.update(units=units, long_name='q' if units == '1/Angstrom' else '2theta')
    return group


def monochromator(entry, field, value, units):
    instrument = entry.create_group('instrument')
    instrument.attrs['NX_class'] = 'NXinstrument'
    mono = instrument.create_group('monochromator')
    mono.attrs['NX_class'] = 'NXmonochromator'
    mono.create_dataset(field, data=value).attrs['units'] = units


def angle(*, with_errors):
    suffix = 'stored' if with_errors else 'norm'
    with h5py.File(HERE / f'danmax-{suffix}.h5', 'w') as archive:
        archive.attrs['default'] = 'entry'
        entry = nxentry(archive)
        monochromator(entry, 'wavelength', 0.0354231, 'nm')
        # A second valid signal ensures that the selected dataset comes from the signal attribute.
        name = 'signal' if with_errors else 'I'
        group = nxdata(entry, 'integrated', [11.0, 12.5, 14.0, 16.0], 'deg', signal=name)
        values = [[100.0, 999.0, 225.0, 576.0], [144.0, 777.0, 324.0, 784.0]]
        group.create_dataset(name, data=np.asarray(values, dtype='f4'), chunks=(1, 4))
        group.create_dataset('norm', data=[4.0, 0.0, 9.0, 16.0])
        if with_errors:
            group.create_dataset('I', data=np.full((2, 4), 12, dtype='f4'))
            group.create_dataset('signal_errors', data=[[1.25, 99.0, 2.5, 4.25], [2, 99, 3, 5]])


def reciprocal():
    with h5py.File(HERE / 'danmax-q.h5', 'w') as archive:
        # The file default points to a different experiment. The NXazint1d entry has two plots.
        archive.attrs['default'] = 'overview'
        overview = archive.create_group('overview')
        overview.attrs.update(NX_class='NXentry', default='data')
        nxdata(overview, 'data', [2.0, 3.0, 4.0, 5.0], 'deg').create_dataset(
            'I', data=[[500.0, 600.0, 700.0, 800.0]]
        )
        entry = nxentry(archive)
        monochromator(entry, 'energy', 17.5, 'keV')
        entry['preview'] = overview['data']
        data = nxdata(entry, 'integrated', [1.25, 2.5, 4.0, 5.0], '1/Angstrom')
        data.create_dataset('I', data=[[20.0, 41.0, 73.0, 125.0]], chunks=(1, 4))


def legacy():
    for group_name, axis, signal, errors in (
        ('data1d', '2th', 'I', 'I_error'),
        ('dataxrd1d', 'tth', 'xrd', 'xrd_error'),
    ):
        with h5py.File(HERE / f'danmax-{group_name}.h5', 'w') as archive:
            data = archive.create_group(f'entry/{group_name}')
            data.create_dataset(axis, data=[8.25, 13.0, 19.5])
            data.create_dataset(signal, data=[[44.0, 91.0, 128.0], [30.0, 60.0, 120.0]])
            data.create_dataset(errors, data=[[1.5, 3.25, 7.0], [3.0, 6.0, 12.0]])


def series():
    buffer = io.BytesIO()
    with h5py.File(buffer, 'w') as archive:
        archive.attrs['default'] = 'entry'
        entry = nxentry(archive)
        grid = np.linspace(10, 140, 256, dtype='f4')
        data = nxdata(entry, 'integrated', grid, 'deg')
        signal = data.create_dataset(
            'I', shape=(10_003, grid.size), chunks=(1, grid.size), dtype='f4'
        )
        patterns = HERE.parent / 'scan_template/project/experiments/d20_scan'
        for index, pattern in zip(range(3), sorted(patterns.glob('*.dat')), strict=True):
            rows = np.loadtxt(pattern, skiprows=6)
            counts = np.interp(grid, rows[:, 0], rows[:, 1])
            signal[10_002 - index] = counts
            if index == 0:
                signal[0] = counts
        archive.flush()
        gap = np.zeros(BLOCK_BYTES, dtype='u1')
        data.create_dataset('first_gap', data=gap)
        signal[5_000] = 123.0
        archive.flush()
        data.create_dataset('second_gap', data=gap)
        signal[1] = signal[10_001]
        signal[2] = signal[10_000]
        archive.flush()
        # A first-three fit needs the first and third transport blocks. Row 5000 is in between.
        for indices, block in (([0, 10_000, 10_001, 10_002], 0), ([5_000], 1), ([1, 2], 2)):
            for index in indices:
                info = signal.id.get_chunk_info_by_coord((index, 0))
                if not (
                    block * BLOCK_BYTES
                    <= info.byte_offset
                    < info.byte_offset + info.size
                    <= (block + 1) * BLOCK_BYTES
                ):
                    raise ValueError(f'Pattern {index} must be stored entirely in block {block}')
    (HERE / 'danmax-series.h5.gz').write_bytes(gzip.compress(buffer.getvalue(), mtime=0))


if __name__ == '__main__':
    angle(with_errors=False)
    angle(with_errors=True)
    reciprocal()
    legacy()
    series()
