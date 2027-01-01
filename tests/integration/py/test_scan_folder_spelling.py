# SPDX-License-Identifier: BSD-3-Clause
"""A scan goes on after its project is saved and opened again, however its data folder was written.

The expected rows are the patterns' own names, each once, in the folder's order; the rows fitted
before the project was opened again must stay as they were, byte for byte.
"""

import csv
import shutil
from pathlib import Path

import edi
import pytest

EXAMPLE = 'tests/fixtures/projects/pd-neut-cwl_cosio-d20_scan-3f/project'
ROOT = next(p for p in (*Path(__file__).resolve().parents, Path.cwd()) if (p / EXAMPLE).is_dir())
PATTERNS = ['all594687.dat', 'all594791.dat', 'all594842.dat']


def make_project(place, folder):
    """The three-pattern example in `place`, its patterns in `folder`."""
    shutil.copytree(ROOT / EXAMPLE, place, ignore=shutil.ignore_patterns('d20_scan'))
    shutil.copytree(ROOT / EXAMPLE / 'experiments/d20_scan', folder)
    analysis = place / 'analysis/analysis.edi'  # a rough fit is enough here, and quick
    analysis.write_text(analysis.read_text().replace('tolerance 1e-4', 'tolerance 1e-1'))
    return edi.Project.load(place)


def fit_one_pattern(project):
    """Fits the first pattern and stops, as a user who stops a scan."""
    fitted = []
    project.fit_sequential(
        on_file_complete=lambda *row: fitted.append(row), should_cancel=lambda: bool(fitted)
    )
    assert rows(project.location) == PATTERNS[:1], (
        'The stopped scan has fitted the first pattern only'
    )


def rows(place):
    with (place / 'analysis/results.csv').open(newline='', encoding='utf-8') as file:
        return [Path(row['file_path']).name for row in csv.DictReader(file)]


def folder_of(place):
    with (place / 'analysis/results.csv').open(newline='', encoding='utf-8') as file:
        (folder,) = {row['file_path'].rpartition('/')[0] for row in csv.DictReader(file)}
    return folder


def spell_folder(place, folder):
    """Names the rows' files under `folder`, as an earlier version wrote them."""
    results = place / 'analysis/results.csv'
    results.write_text(
        results.read_text(encoding='utf-8').replace(folder_of(place) + '/', f'{folder}/'),
        encoding='utf-8',
    )


@pytest.mark.parametrize(
    ('folder', 'declared', 'saved'),
    [
        ('data/scan', '{tmp}/data/scan', '../data/scan'),
        ('project/experiments/scan', '{tmp}/project/experiments/scan', 'experiments/scan'),
        ('data/scan', '{tmp}/data/scan/', '../data/scan'),
        ('data/scan', '../data/../data/scan', '../data/../data/scan'),
        ('data/scan', '{tmp}/link/scan', '../data/scan'),
        ('data/scan', '../data/scan', '../data/scan'),
    ],
    ids=['absolute', 'absolute-inside', 'slash-at-end', 'dots', 'link', 'relative'],
)
def test_scan_goes_on_after_reopening(tmp_path, folder, declared, saved):
    place = tmp_path / 'project'
    if folder.startswith('data'):
        (tmp_path / 'link').symlink_to(tmp_path / 'data', target_is_directory=True)
    project = make_project(place, tmp_path / folder)
    project.analysis.sequential_fit.data_dir = declared.format(tmp=tmp_path)
    fit_one_pattern(project)
    project.save()
    first = (place / 'analysis/results.csv').read_bytes()

    project = edi.Project.load(place)
    assert project.analysis.sequential_fit.data_dir == saved, (
        'The saved project names the folder relative to itself'
    )
    assert (place / project.analysis.sequential_fit.data_dir).samefile(tmp_path / folder), (
        'The spelling still resolves to the same measured folder'
    )
    project.fit_sequential()
    assert rows(place) == PATTERNS, 'The scan has fitted every pattern once'
    assert (place / 'analysis/results.csv').read_bytes().startswith(first), (
        'The rows fitted before stay as they were'
    )
    # As the saved project declares it, so an earlier version reads the rows too.
    assert folder_of(place) == saved, 'The rows name the folder as the saved project does'


def test_results_with_an_absolute_folder_stay_readable(tmp_path):
    place = tmp_path / 'project'
    project = make_project(place, tmp_path / 'data/scan')
    project.analysis.sequential_fit.data_dir = '../data/scan'
    fit_one_pattern(project)
    project.save()
    spell_folder(place, tmp_path / 'data/scan')
    first = (place / 'analysis/results.csv').read_bytes()

    edi.Project.load(place).fit_sequential()
    assert rows(place) == PATTERNS, 'The scan has fitted every pattern once'
    assert folder_of(place) == str(tmp_path / 'data/scan'), (
        'One results file spells its folder one way'
    )  # one spelling in one file
    assert (place / 'analysis/results.csv').read_bytes().startswith(first), (
        'The rows fitted before stay as they were'
    )


def test_project_moved_with_its_data_goes_on(tmp_path):
    place = tmp_path / 'here/project'
    project = make_project(place, tmp_path / 'here/data/scan')
    project.analysis.sequential_fit.data_dir = str(tmp_path / 'here/data/scan')
    fit_one_pattern(project)
    project.save()
    (tmp_path / 'here').rename(tmp_path / 'there')

    edi.Project.load(tmp_path / 'there/project').fit_sequential()
    assert rows(tmp_path / 'there/project') == PATTERNS, 'A project moved with its data goes on'


@pytest.mark.parametrize('gone', [False, True], ids=['still-there', 'gone'])
def test_same_names_in_another_folder_are_not_taken(tmp_path, gone):
    """Both folders are called `scan` and hold the same names: only the whole path differs."""
    place = tmp_path / 'project'
    project = make_project(place, tmp_path / 'first/scan')
    project.analysis.sequential_fit.data_dir = '../first/scan'
    fit_one_pattern(project)
    project.save()
    spell_folder(place, tmp_path / 'first/scan')
    shutil.copytree(tmp_path / 'first/scan', tmp_path / 'second/scan')
    if gone:
        shutil.rmtree(tmp_path / 'first')
    before = (place / 'analysis/results.csv').read_bytes()

    project = edi.Project.load(place)
    project.analysis.sequential_fit.data_dir = str(tmp_path / 'second/scan')
    with pytest.raises(ValueError, match="not the scan's files") as refusal:
        project.fit_sequential()
    assert str(tmp_path / 'first/scan') in str(refusal.value), (
        'The refusal names the folder of the results'
    )
    assert str(tmp_path / 'second/scan') in str(refusal.value), (
        'The refusal names the folder of the scan'
    )
    assert (place / 'analysis/results.csv').read_bytes() == before, (
        'A refused scan leaves the results as they were'
    )
