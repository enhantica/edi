"""Small authored uncertainty witnesses in the original powder file formats."""

import codecs
import gzip
import math
import pickle  # noqa: S403 - the committed fixture uses the restricted NumPy reader below
import shutil
import struct
from pathlib import Path
from typing import override

import numpy as np

from tests.fixtures.lab_measured.files import ill_ins5

ROOT = Path(__file__).resolve().parents[2]
TOF = [(12000, 4, 2), (12001, 18, 0), (12002, 9, 3)]
FORMATS = (
    'ins-5',
    'ins-8',
    'ins-10',
    'ins-12',
    'ins-14',
    'gsas',
    'nexus',
    'plain',
    'gsas-ii',
    'exp',
)


# FullProf reads the points of an XYDATA file after its six heading lines.
XYDATA = 'XYDATA\n' + 'heading\n' * 5


def xy(rows):
    return ''.join(f'{x} {y} {sigma}\n' for x, y, sigma in rows)


def fullprof(directory, ins):
    control = ROOT / 'knowledge/verification/fullprof/pd-neut-tof_ncaf-wish/fixed.pcr'
    lines = control.read_text(encoding='ascii').splitlines()
    at = next(i for i, line in enumerate(lines) if line.startswith('!Ipr Ppl Ioc')) + 1
    fields = lines[at].split()[:11]
    fields[7] = str(ins)
    lines[at] = ' '.join(fields) + ' !-> Patt#: 1'
    source = directory / 'fixed.pcr'
    source.write_text('\n'.join(lines) + '\n', encoding='ascii')

    _, counts, sigma = zip(*TOF, strict=True)
    if ins == 5:
        records = ill_ins5(12000, 1, list(counts), sigmas=list(sigma)).splitlines()
        records[4] = ''.join(f'{value:10.1f}' for value in (12000, 1, 12002))
        companion = '\n'.join(records) + '\n'
    elif ins == 8:
        companion = (
            'DMC detector\nTOF counts and sigma\n12000 1 12002\n'
            + '\n'.join(''.join(f'{value:8.1f}' for value in column) for column in (counts, sigma))
            + '\n'
        )
    elif ins == 10:
        companion = XYDATA + xy(TOF)
    elif ins == 12:
        companion = 'GSAS constant-grid ALT\nBANK 1 3 3 CONST 384000 32 0 0 ALT\n' + xy([
            (x * 32, y, su) for x, y, su in TOF
        ])
    else:
        # FullProf's ISIS reader uses the lower edge and converts counts to counts per ms.
        companion = 'GSAS ISIS FXYE\nBANK 1 4 4 RALF 384000 32 384000 0.0000833 FXYE\n' + xy(
            [(x, y / 1000, su / 1000) for x, y, su in TOF] + [(12003, 0, 0)]
        )
    (directory / 'fixed_1.dat').write_text(companion, encoding='ascii')
    for bank in range(2, 6):
        (directory / f'fixed_{bank}.dat').write_text(
            XYDATA + xy([(x, y, max(1, su)) for x, y, su in TOF]), encoding='ascii'
        )
    return source


class ReferenceGpx(pickle.Unpickler):  # noqa: S301 - fixed NumPy data types only
    """Only load NumPy arrays and primitive containers from the committed GPX reference."""

    @override
    def find_class(self, module, name):
        if module == 'numpy' and name in {'dtype', 'ndarray'}:
            return getattr(np, name)
        if module in {'numpy.core.multiarray', 'numpy._core.multiarray'} and name in {
            '_reconstruct',
            'scalar',
        }:
            return getattr(np._core.multiarray, name)
        if module == '_codecs' and name == 'encode':
            return codecs.encode
        raise pickle.UnpicklingError(
            f'Unexpected object in committed GSAS-II fixture: {module}.{name}'
        )


def gpx(path):
    # Keep a real GSAS-II phase, instrument and record structure. Replace the whole
    # histogram with three authored observations and a zero inverse variance.
    reference = ROOT / 'tests/fixtures/sample_broadening/gsas/cw-isotropic-isotropic-0.5.gpx.gz'
    expected = [(20, 4, 2), (21, 18, 1), (22, 9, 3)]
    with gzip.open(reference, 'rb') as original, path.open('wb') as output:
        while original.peek(1):
            item = ReferenceGpx(original, encoding='latin1').load()
            first = item[0]
            if first[0].startswith('PWDR '):
                first[1][1] = np.asarray(
                    [[20, 21, 22], [4, 18, 9], [0.25, 0, 1 / 9], [0, 0, 0], [0, 0, 0], [0, 0, 0]],
                    dtype=float,
                )
                for child in item[1:]:
                    if child[0] == 'Limits':
                        child[1] = [(20.0, 22.0), [20.0, 22.0]]
            pickle.dump(item, output, protocol=1)
    return expected


def exp(directory):
    fixture = ROOT / 'tests/fixtures/legacy_powder_projects/gsas'
    source = directory / 'one.exp'
    shutil.copyfile(fixture / source.name, source)
    shutil.copyfile(fixture / 'lab.prm', directory / 'lab.prm')
    rows = [
        (18.25, 121, 3.5),
        (18.50, 90, 6),
        (18.75, 104, 8),
        (19, 110, 0),
        (19.25, 144, 9),
        (19.50, 100, 4),
        (19.75, 101, 2),
        (20, 85, 7),
    ]
    (directory / 'observed.fxye').write_text(
        'Fluoroapatite test\nBANK 1 8 8 CONST 1825 25 0 0 FXYE\n'
        + xy([(x * 100, y, su) for x, y, su in rows]),
        encoding='ascii',
    )
    return source, rows


def source_for(directory, reader):
    if reader.startswith('ins-'):
        return fullprof(directory, int(reader.removeprefix('ins-'))), TOF, 12001, True
    if reader == 'gsas-ii':
        source = directory / 'small.gpx'
        return source, gpx(source), 21, True
    if reader == 'exp':
        source, rows = exp(directory)
        return source, rows, 19, True
    if reader == 'nexus':
        # The file holds 12010 twice, first unmeasured: the measured row is the one held. Here the
        # only row at 12014 is unmeasured too, and stays out of the fit.
        held = (ROOT / 'tests/fixtures/gsas_measured/held-duplicate.nxs').read_bytes()
        stated = [1.0] * 10 + [0.0] + [1.0] * 11
        uncertainties = struct.pack('<22d', *stated)
        assert held.count(uncertainties) == 1, 'The fixture stores its uncertainties once'
        stated[15] = 0.0
        source = directory / 'small.nxs'
        source.write_bytes(held.replace(uncertainties, struct.pack('<22d', *stated)))
        # Its measured rows all state 1, so each takes the square root of its count (ADR-0126).
        rows = [(x, 1, 1) for x in range(12000, 12021)]
        rows[10] = (12010, 19981, math.sqrt(19981))
        rows[14] = (12014, 1, 0)
        return source, rows, 12014, False
    if reader == 'gsas':
        source = directory / 'small.gss'
        source.write_text(
            'GSAS TOF\nBANK 1 4 4 RALF 383984 32 383984 0.0000833 FXYE\n'
            + xy([(x - 0.5, y, su) for x, y, su in TOF] + [(12002.5, 0, 0)]),
            encoding='ascii',
        )
    else:
        source = directory / 'small.xye'
        source.write_text(xy(TOF), encoding='ascii')
    return source, TOF, 12001, False
