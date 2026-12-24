# SPDX-License-Identifier: BSD-3-Clause
"""GSAS's keyed files, .EXP and .prm, load in every form, and a damaged one says what is wrong.

GSAS writes records of 80 characters that start with a 12-character key (manual, LAUR 86-748, pages
179 and 220); GSAS for Unix wrote them without line ends until April 2001 (gsasnews.txt). The
expected phases are the listings of EXPGUI's readexp.tcl beside the fixtures.
"""

import re
import shutil
from pathlib import Path

import edi
import pytest

_GSAS = Path(__file__).resolve().parents[3] / 'tests/fixtures/legacy_powder_projects/gsas'


def _records(name):
    return [line.ljust(80) for line in (_GSAS / name).read_text(encoding='utf-8').splitlines()]


_FORMS = {
    'no line ends': ''.join,
    'no line ends but a last one': lambda records: ''.join(records) + '\n',
    'no line ends, last blanks cut': lambda records: ''.join(records).rstrip(),
    'no line ends, end of a DOS file': lambda records: ''.join(records) + '\x1a',
    'Windows': lambda records: '\r\n'.join(records) + '\r\n',
    'Unix': lambda records: '\n'.join(records) + '\n',
    'old Mac': lambda records: '\r'.join(records) + '\r',
    'trailing blanks cut': lambda records: '\n'.join(r.rstrip() for r in records),
}


def _load(folder, text):
    for name in ('observed.fxye', 'lab.prm'):
        shutil.copy(_GSAS / name, folder / name)
    path = folder / 'project.exp'
    path.write_bytes(text.encode())
    return edi.Project.load(str(path))


def _assert_refused(folder, text, *reasons):
    with pytest.raises(edi.IoError, match='.*'.join(map(re.escape, reasons))):
        _load(folder, text)


def _expgui_listing(name):
    """Return the cells and the atoms' x, y, z, occupancy and Uiso as EXPGUI lists them."""
    rows = [line.split('|') for line in (_GSAS / name).read_text(encoding='utf-8').splitlines()]
    cells = [[float(v) for v in row[3:9]] for row in rows if len(row) == 10 and row[0].isdigit()]
    atoms = [[float(v) for v in row[4:9]] for row in rows if len(row) == 12 and row[0].isdigit()]
    return cells, atoms


@pytest.mark.parametrize('form', _FORMS)
@pytest.mark.parametrize('stem', ['one', 'two'])
def test_a_project_loads_in_every_form(tmp_path, capfd, stem, form):
    project = _load(tmp_path, _FORMS[form](_records(f'{stem}.exp')))
    cells, atoms = _expgui_listing(f'{stem}.txt')
    assert len(cells) == (1 if stem == 'one' else 2), 'the listing holds every phase'
    names = ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma')
    for structure, cell in zip(project.structures, cells, strict=True):
        assert [getattr(structure.cell, n).value for n in names] == cell, (
            'the cell is that of the project'
        )
    sites = [a for s in project.structures for a in s.atom_sites]
    for a, listed in zip(sites, atoms, strict=True):
        read = [a.fract_x, a.fract_y, a.fract_z, a.occupancy, a.adp_iso]
        # Six decimals in the file; on a special position edi holds 1/3 for 0.333333.
        assert [p.value for p in read] == pytest.approx(listed, abs=5e-7), (
            'the atoms are those of the project'
        )
    assert 'characters long' not in capfd.readouterr().err, 'a whole file needs no note'


@pytest.mark.parametrize('change', [lambda r: r[:20] + r[21:], lambda r: r[:20] + '9' + r[20:]])
def test_a_lost_or_extra_character_is_never_read_past(tmp_path, change):
    records = _records('one.exp')
    for at in range(0, len(records) - 1, 9):
        text = ''.join([*records[:at], change(records[at]), *records[at + 1 :]])
        named = f'record {at + 2} does not start with a GSAS key'
        _assert_refused(tmp_path, text, named, 'missing or extra')


def test_a_file_cut_short_says_so(tmp_path):
    text = ''.join(_records('one.exp'))
    # In the middle of a number, and between two records.
    scale = text.index('HST  1HSCALE')
    for end in (scale + 20, scale + 80):
        _assert_refused(tmp_path, text[:end], 'the file is cut short')


def test_a_lost_line_end_is_named(tmp_path):
    records = _records('one.exp')
    at = next(i for i, r in enumerate(records) if r.startswith('HST  1 NEXC'))
    text = '\n'.join(records[:at]) + '\n' + records[at] + '\n'.join(records[at + 1 :]) + '\n'
    _assert_refused(tmp_path, text, f':{at + 1}: the line holds', 'a line end is missing')


def test_a_record_of_another_length_is_told(tmp_path, capfd):
    records = _records('one.exp')
    at = next(i for i, r in enumerate(records) if r.startswith('      DESCR'))
    records[at] = records[at].replace('fluoroapatite', 'fluorapatite')
    _load(tmp_path, '\n'.join(records) + '\n')
    told = f'1 record is not 80 characters long (the first on line {at + 1})'
    assert told in capfd.readouterr().err, 'the note says which record has another length'


def test_a_cif_record_is_a_record(tmp_path):
    # Published projects hold them: SF6_190K.EXP of the GSAS-II tutorials has two.
    records = _records('one.exp')
    records.insert(len(records) - 1, 'CIF AUTHOR    The author'.ljust(80))
    project = _load(tmp_path, ''.join(records))
    assert len(project.structures) == len(_expgui_listing('one.txt')[0]), (
        'a CIF record is passed over'
    )


def test_a_dos_end_mark_after_the_last_record_is_not_text(tmp_path):
    project = _load(tmp_path, '\r\n'.join(_records('one.exp')) + '\x1a')
    assert len(project.structures) == len(_expgui_listing('one.txt')[0]), (
        'the end mark of a DOS file is no text'
    )


def test_another_file_is_not_a_project(tmp_path):
    _assert_refused(tmp_path, 'x' * 800, 'it has no VERSION record')


def _bank(folder, text):
    project = edi.Project.load(str(_GSAS / 'one.exp'))
    path = folder / 'instrument.prm'
    path.write_bytes(text.encode())
    experiment = project.experiments[0]
    experiment.load_instrument_file(str(path))
    instrument = experiment.instrument
    return [
        instrument.setup_wavelength.value,
        instrument.setup_wavelength_2.value,
        instrument.calib_twotheta_offset.value,
    ]


@pytest.mark.parametrize('form', _FORMS)
def test_an_instrument_file_loads_in_every_form(tmp_path, form):
    records = _records('lab.prm')
    # Other wavelengths than the project's; the file's zero, -3.7, is in centidegrees.
    records = [r.replace('1.540500  1.544300', '1.788970  1.792850') for r in records]
    expected = [1.78897, 1.79285, -0.037]
    assert _bank(tmp_path, _FORMS[form](records)) == pytest.approx(expected, abs=1e-12), (
        'the wavelengths and the zero are those of the instrument file'
    )


def test_a_damaged_instrument_file_is_refused(tmp_path):
    records = _records('lab.prm')
    records[4] = records[4][:20] + records[4][21:]
    with pytest.raises(edi.IoError, match='record 6 does not start with a GSAS key'):
        _bank(tmp_path, ''.join(records))
