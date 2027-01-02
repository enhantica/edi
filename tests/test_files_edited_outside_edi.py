# SPDX-License-Identifier: BSD-3-Clause
"""A project edited in another program opens as edi wrote it, or is refused by name."""

import re
import shutil
from pathlib import Path

import edi
import pytest

from tools.testing.project_fixtures import fixture_project

FITTED = (
    Path(__file__).resolve().parents[1]
    / 'website/surfaces/docs/assets/gui/y2o3/checkpoints/refined'
)
OTHER = fixture_project('pd-neut-cwl_lbco-hrpt') / 'structures/lbco.edi'
RECORD = 'project.edi'
ALIASED = Path(__file__).resolve().parent / 'fixtures/loaded_correlation_cache/release-26.20/joint'


@pytest.fixture
def fitted(tmp_path):
    folder = tmp_path / 'project'
    shutil.copytree(FITTED, folder)
    return folder


def _undone(folder):
    """The cell and the atom positions of Y2O3 after Undo of the saved fit."""
    project = edi.Project.load(str(folder))
    project._undo_fit()
    structure = next(one for one in project.structures if one.name == 'y2o3')
    return [float(structure.cell.length_a.value)] + [
        float(getattr(site, name).value)
        for site in structure.atom_sites
        for name in ('fract_x', 'fract_y', 'fract_z', 'adp_iso')
    ]


def test_a_structure_added_after_a_fit_keeps_its_undo(fitted):
    expected = _undone(fitted)
    shutil.copy(OTHER, fitted / 'structures')
    assert _undone(fitted) == expected
    # Saved and opened again, and after the added file is gone again.
    edi.Project.load(str(fitted)).save()
    assert 'structure.y2o3.cell.length_a' in (fitted / 'analysis/analysis.edi').read_text()
    assert _undone(fitted) == expected
    (fitted / 'structures/lbco.edi').unlink()
    assert _undone(fitted) == expected


def _replaced(folder, *names, old='y2o3'):
    """Writes the structure file `old` under each of `names`, and links the data to the first."""
    path = folder / f'structures/{old}.edi'
    text = path.read_text()
    path.unlink()
    for name in names:
        (folder / f'structures/{name}.edi').write_text(
            text.replace(f'data_{old}', f'data_{name}', 1)
        )
    for path in (folder / 'experiments').glob('*.edi'):
        path.write_text(path.read_text().replace(old, names[0]))


def _cells(project):
    return {one.name: float(one.cell.length_a.value) for one in project.structures}


OUTDATED = "The last fit's results name what the project no longer has."


@pytest.mark.parametrize(
    'names', [('other', 'lbco'), ('other',), ('other', 'third')], ids=['two', 'one', 'two-alike']
)
def test_a_start_value_never_goes_to_a_structure_the_fit_does_not_name(fitted, capfd, names):
    _replaced(fitted, *(name for name in names if name != 'lbco'))
    if 'lbco' in names:
        shutil.copy(OTHER, fitted / 'structures')
    project = edi.Project.load(str(fitted))
    assert capfd.readouterr().err.count(OUTDATED) == 1
    before = _cells(project)
    restored, _ = project._undo_fit()
    # The fit changed the cell, so a value of it put back anywhere shows here.
    assert _cells(project) == before
    assert restored
    assert not [name for name in restored if name.startswith('structure.')]


def _without_rows(path, name, begins='_atom_site'):
    """Takes the rows of `name` out of the tables whose first item begins so."""
    kept, table, first = [], False, ''
    for line in path.read_text().splitlines():
        words = line.split()
        if line.strip() == 'loop_':
            table, first = True, ''
        elif not words:
            table = False
        elif table and words[0].startswith('_'):
            first = first or words[0]
        elif table and first.startswith(begins) and name in words[:1]:
            continue
        kept.append(line)
    path.write_text('\n'.join(kept) + '\n')


def _start_rows(folder):
    """The names and the values of the start values in the record."""
    text = (folder / 'analysis/analysis.edi').read_text()
    table = re.search(r'loop_\n_fit_parameter\.id\n(?:_.+\n)*((?:[^\n_].*\n)+)', text)
    return {line.split()[0]: line.split()[1] for line in table[1].splitlines()}


def _add_start_rows(folder, *rows):
    path = folder / 'analysis/analysis.edi'
    text = path.read_text()
    head = re.search(r'loop_\n_fit_parameter\.id\n(?:_.+\n)*', text)[0]
    columns = head.count('_fit_parameter.')
    lines = ''.join(f'{name} {value}{" ." * (columns - 2)}\n' for name, value in rows)
    path.write_text(text.replace(head, head + lines, 1))


def _two_fitted(folder):
    """The saved fit as one of two structures, each with a cell length that follows by symmetry."""
    shutil.copy(OTHER, folder / 'structures')
    edi.Project.load(str(folder)).save()
    path = folder / 'analysis/analysis.edi'
    text = path.read_text()
    row = re.search(r'^y2o3\.cell\.length_a (\S+) (\S+)$', text, re.MULTILINE)
    path.write_text(text.replace(row[0], f'{row[0]}\nlbco.cell.length_a 3.89 0.001', 1))
    _add_start_rows(
        folder,
        *((f'structure.lbco.cell.length_{axis}', 3.88) for axis in 'abc'),
        ('structure.lbco.La.adp_iso', 0.4),
    )


def test_one_of_two_fitted_structures_can_be_removed(fitted, capfd):
    expected = _undone(fitted)
    _two_fitted(fitted)
    assert _undone(fitted) == expected
    (fitted / 'structures/lbco.edi').unlink()
    capfd.readouterr()
    assert _undone(fitted) == expected
    assert capfd.readouterr().err.count(OUTDATED) == 1


@pytest.mark.parametrize('atom', ['Y1', 'Y2'])
def test_a_removed_atom_takes_its_start_values_along(fitted, capfd, atom):
    # The B of each was tied, so the list does not name it, and nothing else of Y2.
    record = (fitted / 'analysis/analysis.edi').read_text()
    assert 'y2o3.atom_site.Y1.fract_x ' in record
    assert 'atom_site.Y2.' not in record
    assert f'structure.{atom}.adp_iso' in _start_rows(fitted)
    _without_rows(fitted / 'structures/y2o3.edi', atom)
    project = edi.Project.load(str(fitted))
    assert capfd.readouterr().err.count(OUTDATED) == 1
    restored, _ = project._undo_fit()
    assert 'structure.cell.length_a' in restored
    assert not [name for name in restored if f'.{atom}.' in name]


def test_a_removed_experiment_takes_its_start_values_along(fitted, capfd):
    # Its background rows look like the names of older versions.
    path = fitted / 'experiments/spodi.edi'
    path.write_text(path.read_text().replace('data_spodi', 'data_other', 1))
    path.rename(fitted / 'experiments/other.edi')
    _add_start_rows(fitted, ('spodi.background.1.coef', 2.5), ('spodi.broad_lorentz_y', 0.1))
    project = edi.Project.load(str(fitted))
    assert capfd.readouterr().err.count(OUTDATED) == 1
    restored, _ = project._undo_fit()
    assert 'structure.cell.length_a' in restored
    assert not [name for name in restored if name.startswith(('spodi.', 'other.'))]


def test_a_removed_background_point_takes_its_start_value_along(fitted, capfd):
    # A point that was fixed again: no fitted parameter's, so the fit's list does not name it.
    # A misspelt name looks the same, so the message names the row.
    _add_start_rows(fitted, ('spodi.background.22', 6500))
    project = edi.Project.load(str(fitted))
    said = capfd.readouterr().err
    assert said.count(OUTDATED) == 1
    assert "no such parameter: 'spodi.background.22'. If a name is misspelt" in said
    restored, _ = project._undo_fit()
    assert 'spodi.background.21' in restored
    assert 'spodi.background.22' not in restored


@pytest.mark.parametrize(
    'name',
    [
        'spodi.background.1.5',
        'structure.Mn1.j2_coefficient',
        'structure.Mn1.spherical_polar',
        'structure.iso_displacivemode.1.value',
        'structure.iso_magneticmode.2.value',
        'spodi.mosaic_spread',
        'spodi.coefficient_12',
        'spodi.y2o3.extinction',
        'spodi.y2o3.march_r',
        'spodi.y2o3.size_lorentz',
        'spodi.y2o3.size_tau',
        'spodi.y2o3.microstructure_strain_coefficient.S400',
        'spodi.abscor1',
        'spodi.asym_fcj_sl',
        'spodi.suortti_a',
    ],
)
def test_a_start_value_of_any_kind_goes_with_what_it_belonged_to(fitted, capfd, name):
    _add_start_rows(fitted, (name, 0.1))
    project = edi.Project.load(str(fitted))
    said = capfd.readouterr().err
    assert said.count(OUTDATED) == 1
    assert f"no such parameter: '{name}'." in said
    restored, _ = project._undo_fit()
    assert 'structure.cell.length_a' in restored
    assert name not in restored


def test_an_alias_of_a_removed_experiment_says_what_to_delete(tmp_path):
    folder = tmp_path / 'project'
    shutil.copytree(ALIASED, folder)
    edi.Project.load(str(folder))
    (folder / 'experiments/bank.edi').unlink()
    with pytest.raises(ValueError, match=r'bank\.background\.1\.coef') as refused:
        edi.Project.load(str(folder))
    assert 'delete' in str(refused.value)
    assert 'older' not in str(refused.value)


def test_an_item_the_atom_no_longer_has_is_left_out(fitted, capfd):
    _add_start_rows(fitted, ('structure.Y1.crystalaxis_x', 0.1))
    project = edi.Project.load(str(fitted))
    assert capfd.readouterr().err.count(OUTDATED) == 1
    assert 'structure.cell.length_a' in project._undo_fit()[0]


@pytest.mark.parametrize(
    'name', ['structure.Y1.adp_izo', 'structure.Y9.fract_w', 'spodi.broad_gaus_u', 'spodj.scale_x']
)
def test_a_misspelt_start_value_is_refused_with_advice(fitted, name):
    _add_start_rows(fitted, (name, 0.1))
    with pytest.raises(edi.IoError, match=r'names no parameter.*correct its id or delete it'):
        edi.Project.load(str(fitted))


def _without_fit_list(folder, correlations):
    """Takes the fit's list away, as in an older file, and keeps the correlations named."""
    path = folder / 'analysis/analysis.edi'
    text = re.sub(r'loop_\n_fit_result_parameter\.id\n(?:.+\n)*', '', path.read_text())
    lines = text.splitlines()
    start = lines.index('_fit_parameter_correlation.id')
    while lines[start].startswith('_'):
        start += 1
    end = start
    while end < len(lines) and lines[end].strip():
        end += 1
    kept = [line for line in lines[start:end] if correlations(line)]
    assert kept
    path.write_text('\n'.join([*lines[:start], *kept, *lines[end:]]) + '\n')


def test_by_shape_only_where_the_fit_names_no_structure(fitted):
    expected = _undone(fitted)
    _without_fit_list(fitted, lambda line: 'y2o3.' not in line)
    shutil.copy(OTHER, fitted / 'structures')
    assert _undone(fitted) == expected


def test_by_shape_not_where_two_structures_fit(fitted):
    _without_fit_list(fitted, lambda line: 'y2o3.' not in line)
    _replaced(fitted, 'y2o3', 'twin')
    project = edi.Project.load(str(fitted))
    before = _cells(project)
    project._undo_fit()
    assert _cells(project) == before


def test_the_correlations_name_the_structure_where_there_is_no_list(fitted):
    _without_fit_list(fitted, lambda line: 'y2o3.' in line)
    _replaced(fitted, 'other', 'third')
    project = edi.Project.load(str(fitted))
    before = _cells(project)
    project._undo_fit()
    assert _cells(project) == before


def test_an_experiment_of_the_added_structures_name_changes_nothing(fitted):
    (fitted / 'experiments/spodi.edi').rename(fitted / 'experiments/lbco.edi')
    for file in ('experiments/lbco.edi', 'analysis/analysis.edi'):
        path = fitted / file
        path.write_text(re.sub(r'\bspodi\b', 'lbco', path.read_text()))
    expected = _undone(fitted)
    shutil.copy(OTHER, fitted / 'structures')
    assert _undone(fitted) == expected
    # Also in an older file, whose correlations name that experiment alone.
    _without_fit_list(fitted, lambda line: 'y2o3.' not in line)
    assert _undone(fitted) == expected


def test_a_start_value_of_no_parameter_is_still_refused(fitted):
    shutil.copy(OTHER, fitted / 'structures')
    path = fitted / 'analysis/analysis.edi'
    text = path.read_text()
    assert 'structure.cell.length_b ' in text
    path.write_text(text.replace('structure.cell.length_b ', 'structure.cell.lenght_b ', 1))
    with pytest.raises(edi.IoError, match=r"_fit_parameter row 'structure.cell.lenght_b' names"):
        edi.Project.load(str(fitted))


def _record(folder, old, new):
    path = folder / RECORD
    text = path.read_text(encoding='utf-8')
    assert text.count(old) == 1
    path.write_text(text.replace(old, new), encoding='utf-8')


def _title(folder, value):
    path = folder / RECORD
    lines = path.read_text(encoding='utf-8').splitlines()
    at = next(index for index, line in enumerate(lines) if line.startswith('_metadata.title'))
    lines[at] = f'_metadata.title {value}'
    path.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    return at + 1


@pytest.mark.parametrize(
    ('value', 'title', 'comment'),
    [
        ("'Yttria at 300 K'", 'Yttria at 300 K', False),
        ("'it's warm'", "it's warm", False),
        ('\'the "good" run\'', 'the "good" run', False),
        ("'run #2'", 'run #2', False),
        ("'?'", '?', False),
        ("''", '', False),
        ('"Yttria at 300 K"  # mine', 'Yttria at 300 K', True),
        ("'Yttria at 300 K' # it's mine", 'Yttria at 300 K', True),
        ('Yttria # mine', 'Yttria', True),
        ('Yttria#2', 'Yttria#2', False),
        ('? # not known', '', True),
        ('. # none', '', True),
    ],
)
def test_a_value_of_the_project_file_reads_as_in_the_others(fitted, capfd, value, title, comment):
    line = _title(fitted, value)
    project = edi.Project.load(str(fitted))
    assert project.metadata.title == title
    said = f'project.edi holds a comment behind _metadata.title in line {line}, which a save'
    assert (said in capfd.readouterr().err) == comment
    project.save()
    again = edi.Project.load(str(fitted))
    assert again.metadata.title == title
    assert '# mine' not in (fitted / RECORD).read_text(encoding='utf-8')


def test_a_comment_behind_the_version_and_the_rule(fitted):
    path = fitted / RECORD
    lines = path.read_text(encoding='utf-8').splitlines()
    path.write_text(
        '\n'.join(f'{line} # seen' if line.startswith('_') else line for line in lines) + '\n'
    )
    assert (
        edi.Project.load(str(fitted)).metadata.name == edi.Project.load(str(FITTED)).metadata.name
    )


@pytest.mark.parametrize(
    ('value', 'why'),
    [
        ('# mine', 'has no value'),
        ("'Yttria at 300 K", 'quote'),
        ('"Yttria" at 300 K', "unexpected token 'at'"),
        ('Yttria at 300 K', "unexpected token 'at'"),
    ],
)
def test_a_value_it_cannot_read_is_refused_with_its_line(fitted, value, why):
    line = _title(fitted, value)
    with pytest.raises(edi.IoError) as refused:
        edi.Project.load(str(fitted))
    said = str(refused.value)
    assert why in said
    assert RECORD in said
    assert str(line) in said.replace(str(fitted), '')


def test_a_byte_order_mark_that_hides_the_first_item_is_refused(fitted):
    path = fitted / RECORD
    path.write_bytes(b'\xef\xbb\xbf' + path.read_bytes())
    with pytest.raises(edi.IoError, match=r'byte-order mark before _\S+ in line 1'):
        edi.Project.load(str(fitted))


def test_a_byte_order_mark_before_a_comment_hides_nothing(fitted):
    expected = edi.Project.load(str(fitted)).metadata.name
    path = fitted / RECORD
    path.write_bytes(b'\xef\xbb\xbf# mine\n' + path.read_bytes())
    project = edi.Project.load(str(fitted))
    assert project.metadata.name == expected
    project.save()
    text = path.read_text(encoding='utf-8')
    assert text.count('_metadata.name') == 1
    assert edi.Project.load(str(fitted)).metadata.name == expected


@pytest.mark.parametrize('file', ['experiments', 'structures', 'analysis'])
def test_a_byte_order_mark_in_another_file_changes_nothing(fitted, file):
    expected = _undone(fitted)
    path = next((fitted / file).glob('*.edi'))
    path.write_bytes(b'\xef\xbb\xbf' + path.read_bytes())
    assert _undone(fitted) == expected
