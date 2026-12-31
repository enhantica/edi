"""Check what Auto fit and a plain fit do with a B that fits below zero (ADR-0124).

A negative B has no physical meaning. Auto fit judges it once, from its last fit: within two
standard uncertainties of zero it is not determined and held at 0. Clearly below zero it is held at
0 as well, whatever that costs, and the report says what it would have been. A plain fit shows the
negative value and says below its results what it means. The patterns, their best fits and F come
from textbook formulas (tests/fixtures/auto_fit_negative).
"""

import json
import math
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import edi
import numpy as np
import pytest

from tests.fixtures.assistant_sequence.sequence_rule_projects import write_files
from tests.fixtures.auto_fit_negative.projects import CASES, project_files

ROOT = Path(__file__).resolve().parents[3]
ADP = 'structure.atom_sites[Fe].adp_iso'
UNFINISHED = [name for name in CASES if name.endswith('-unfinished')]
ZERO = [name for name in CASES if name.endswith('-zero')]
CLEAR = [name for name in CASES if name.endswith(('-absorbed', '-rough', '-negative'))]
CORRECTED = [name for name in CASES if name.endswith('-corrected')]
AS_GOOD = 4
LOOK_AT = [
    'absorption or surface roughness',
    'background',
    'occupancy or atom type',
    'preferred orientation',
]
SENTENCE = re.compile(
    r'(?P<atoms>[^:\n]+) in fe: (?P<letter>[BU]) = (?P<value>-[0-9.]+)\((?P<su>[0-9]+)\)\. '
    r'A negative (?P=letter) has no physical meaning and usually shows '
    r'that something else is missing\. '
    r'Look at absorption or surface roughness, the background, the occupancy or atom type, '
    r'and preferred orientation\.'
)
# The words agreed for the lines below the results.
MISSING = 'Something may be missing: absorption, surface roughness, atom type.'
WITHIN = 'Zero within its uncertainty.'
NOTE = re.compile(
    r'Not physical: B of Fe is \N{MINUS SIGN}(?P<value>[0-9.]+)\((?P<su>[0-9]+)\)\. '
    r'(?P<meaning>.+)'
)


def load(folder, name):
    """Open the case; its files mark the free terms."""
    write_files(folder / name, project_files(name))
    project = edi.Project.load(str(folder / name))
    assert len(project.free_parameters) == len(CASES[name].free), 'The case has its free terms'
    return project


def parameter_of(project, term):
    if term == 'scale':
        return project.experiments[0].linked_structures['fe'].scale
    iron = project.structure.atom_sites['Fe']
    return iron.fract_z if term == 'z' else iron.adp_iso


def end_of(project, name):
    """Return the sum of squares at the project's values, from the formulas alone."""
    case = CASES[name]
    return case.sum_at(**{term: parameter_of(project, term).value for term in case.free})


def told(text):
    """Return the one sentence about a negative B in a text."""
    found = list(SENTENCE.finditer(' '.join(text.split())))
    assert len(found) == 1, 'The text has the sentence about the negative B once'
    return found[0]


def check_number(sentence, value, su):
    """The sentence rounds the value to the digits it shows, and its uncertainty up."""
    places = len(sentence['value'].partition('.')[2])
    unit = 10.0**-places
    assert abs(float(sentence['value']) - value) <= 0.5000001 * unit, (
        'The sentence gives the fitted value'
    )
    assert int(sentence['su']) == math.ceil(su / unit * (1 - 1e-12)), (
        'The sentence gives the uncertainty in brackets, rounded up as everywhere in edi'
    )


def check_warning(rows, name, atoms=('Fe',)):
    """One row names the atoms, the value the formulas give and what to look at."""
    values, uncertainties, _ = CASES[name].best()
    assert len(rows) == 1, 'One negative B gives one warning'
    row = rows[0]
    assert row['kind'] == 'negative_adp_iso', 'The warning says what it is about'
    assert row['structure'] == 'fe', 'The warning names the structure'
    assert list(row['atoms']) == list(atoms), 'The warning names every atom with this B'
    assert list(row['look_at']) == LOOK_AT, 'The warning lists what to look at'
    su = uncertainties['adp_iso']
    assert row['value'] == pytest.approx(values['adp_iso'], abs=su / 10), (
        'The warning gives the B of the best fit'
    )
    assert row['su'] == pytest.approx(su, rel=0.05), 'The warning gives its uncertainty'
    check_number(told(row['message']), row['value'], row['su'])
    return row


@pytest.mark.parametrize('name', [name for name in CASES if CASES[name].kind != 'crystal'])
def test_the_formulas_give_the_pattern_the_program_calculates(tmp_path, name):
    project = load(tmp_path, name)
    project.calculate()
    calculated = np.array(project.experiments[0].data.intensity_calc)
    assert calculated == pytest.approx(CASES[name].calculate(**CASES[name].begin), rel=3e-4), (
        'The formulas and the program agree, so their best fits can be compared'
    )


@pytest.mark.parametrize('name', UNFINISHED)
def test_a_b_that_is_negative_only_on_the_way_ends_at_its_true_value(tmp_path, name):
    case = CASES[name]
    values, uncertainties, _ = case.best(z=case.begin['z'])
    assert values['adp_iso'] < -2 * uncertainties['adp_iso'], (
        'With the coordinate still wrong, B fits clearly below zero'
    )
    values, uncertainties, best = case.best()
    project = load(tmp_path, name)
    report = project.fit_sequence()
    for term in ('adp_iso', 'z'):
        assert parameter_of(project, term).value == pytest.approx(
            values[term], abs=uncertainties[term] / 10
        ), 'Every term ends at the best fit'
    assert end_of(project, name) <= best * 1.0001, 'The run ends as good as the best fit'
    undone = [
        row['reason']
        for row in report['stages']
        if 'physical_check:adp_iso' in (row['reason'] or '')
    ]
    assert undone == [], 'No stage is undone for a B below zero'
    assert report['warnings'] == [], 'A B that ends positive is not warned about'
    assert report['status'] == 'completed', 'The run is a good one'


@pytest.mark.parametrize('name', ZERO)
def test_a_b_within_two_uncertainties_below_zero_is_held_at_zero(tmp_path, name):
    values, uncertainties, best = CASES[name].best()
    assert -2 < values['adp_iso'] / uncertainties['adp_iso'] < -0.5, (
        'The best fit has a B below zero, within two uncertainties'
    )
    project = load(tmp_path, name)
    report = project.fit_sequence()
    assert parameter_of(project, 'adp_iso').value == 0, 'The undetermined B is 0'
    held = [row for row in report['held'] if row['path'] == ADP]
    assert [(row['rule'], row['value']) for row in held] == [('undetermined', 0)], (
        'The report lists the B as not determined'
    )
    row, su = held[0], uncertainties['adp_iso']
    assert row['fitted'] == pytest.approx(values['adp_iso'], abs=su / 10), (
        'The row gives the B of the best fit'
    )
    assert row['fitted_su'] == pytest.approx(su, rel=0.05), 'It gives its uncertainty'
    end = report['reduced_chi_square']
    assert row['chi_square_held'] == pytest.approx(end, rel=1e-6), 'It gives the end of the run'
    freedom = report['n_points'] - report['n_free'] - 1
    assert row['chi_square_fitted'] == pytest.approx(best / freedom, rel=1e-4), (
        'It gives the end with the B fitted'
    )
    assert row['look_at'] == [], 'A B that is not determined asks for nothing to look at'
    assert CASES[name].f_at(end_of(project, name), 1) <= AS_GOOD, 'The fit stays as good'
    assert report['warnings'] == [], 'A B that is not determined is not warned about'
    assert report['status'] == 'completed', 'The run is a good one'


def told_at_zero(report, name, *, in_u=1.0, atoms=('Fe',)):
    """Check the row and the text about a B held at 0; return the row."""
    values, uncertainties, _ = CASES[name].best()
    value, su = values['adp_iso'] / in_u, uncertainties['adp_iso'] / in_u
    rows = [row for row in report['held'] if row['path'] == ADP]
    assert len(rows) == 1 and rows[0]['value'] == 0, 'The report names the B that is held at 0'
    row = rows[0]
    assert row['fitted'] == pytest.approx(value, abs=su / 10), 'It gives the B of the best fit'
    assert row['fitted_su'] == pytest.approx(su, rel=0.05), 'It gives its uncertainty'
    assert list(row['look_at']) == LOOK_AT, 'It lists what to look at'
    # The steps and the relations of the text name atoms anyway: these stand beside the value.
    near = [
        (line, pair)
        for line in report['table'].splitlines()
        for pair in re.findall(r'(-[0-9]+\.[0-9]+)\(([0-9]+)\)', line)
        if abs(float(pair[0]) - row['fitted']) < row['fitted_su'] / 2
    ]
    assert near, 'The text gives the value with its uncertainty in brackets'
    line, (value_told, su_told) = near[0]
    check_number({'value': value_told, 'su': su_told}, row['fitted'], row['fitted_su'])
    for atom in atoms:
        assert re.search(rf'\b{atom}\b', line), f'The text names {atom} beside the value'
    return row


@pytest.mark.parametrize('name', CLEAR)
def test_a_clearly_negative_b_ends_at_zero_and_the_report_says_so(tmp_path, name):
    values, uncertainties, best = CASES[name].best()
    assert values['adp_iso'] < -3 * uncertainties['adp_iso'], 'The best B is clearly negative'
    project = load(tmp_path, name)
    report = project.fit_sequence()
    assert parameter_of(project, 'adp_iso').value == 0, 'No specimen has the fitted value'
    held, _, total = CASES[name].best(adp_iso=0.0)
    assert end_of(project, name) <= total * 1.0001, 'The rest is the best fit with B at 0'
    assert parameter_of(project, 'scale').value == pytest.approx(held['scale'], rel=1e-3), (
        'The scale is fitted once more'
    )
    in_u = 8 * np.pi**2 if CASES[name].form == 'Uiso' else 1.0
    row = told_at_zero(report, name, in_u=in_u)
    points = len(CASES[name].observations()[0])
    for key, sum_of_squares, fitted in (
        ('chi_square_fitted', best, 2),
        ('chi_square_held', total, 1),
    ):
        assert row[key] == pytest.approx(sum_of_squares / (points - fitted), rel=1e-3), (
            'The report gives the chi-square with B fitted and with B at 0'
        )
    assert (report['status'], report['warnings']) == ('completed', []), (
        'Nothing in the result is impossible'
    )
    assert report['project_restored'] is False, 'The result is kept, although it is a worse fit'
    json.dumps(report['held'])


@pytest.mark.parametrize('name', CLEAR)
def test_the_text_of_auto_fit_calls_the_run_with_b_at_zero_good(tmp_path, name):
    text = load(tmp_path, name).fit_sequence()['table']
    assert 'completed' in text.splitlines()[0], 'The first line calls the run good'
    said = ' '.join(text.split())
    looked = ('absorption', 'surface roughness', 'background', 'occupancy', 'atom type')
    assert all(word in said for word in (*looked, 'preferred orientation')), (
        'The text says everything there is to look at'
    )
    assert not SENTENCE.search(' '.join(text.split())), 'It does not say that B is negative'


@pytest.mark.parametrize('name', CORRECTED)
def test_with_the_missing_term_the_b_is_positive_and_nothing_is_warned_of(tmp_path, name):
    values, uncertainties, best = CASES[name].best()
    project = load(tmp_path, name)
    report = project.fit_sequence()
    value = parameter_of(project, 'adp_iso').value
    assert value > 0, 'With the missing term in the model, B is positive'
    assert value == pytest.approx(values['adp_iso'], abs=uncertainties['adp_iso'] / 10), (
        'B ends at the best fit'
    )
    assert end_of(project, name) <= best * 1.0001, 'The run ends as good as the best fit'
    assert report['warnings'] == [], 'A positive B is not warned about'
    assert not SENTENCE.search(' '.join(report['table'].split())), 'The text warns of nothing'
    assert report['status'] == 'completed', 'The run is a good one'


def test_atoms_that_share_a_site_are_held_at_zero_together(tmp_path):
    project = load(tmp_path, 'angle-shared')
    report = project.fit_sequence()
    atoms = project.structure.atom_sites
    assert [atoms[name].adp_iso.value for name in ('Fe', 'Cr')] == [0, 0], 'Both are at 0'
    told_at_zero(report, 'angle-shared', atoms=('Fe', 'Cr'))


def test_a_displacement_given_as_u_is_told_as_u(tmp_path):
    project = load(tmp_path, 'crystal-negative-u')
    report = project.fit_sequence()
    assert parameter_of(project, 'adp_iso').value == 0, 'U is held at 0'
    row = told_at_zero(report, 'crystal-negative-u', in_u=8 * np.pi**2)
    assert re.search(r'\bU\b', report['table']), 'The text calls it what the project calls it'
    assert row['fitted'] > -0.01, 'The value is U, B divided by 8 pi squared'


@pytest.mark.parametrize('name', ['angle-fixed', 'crystal-fixed'])
def test_a_negative_b_the_user_holds_is_not_judged(tmp_path, name):
    project = load(tmp_path, name)
    value = parameter_of(project, 'adp_iso').value
    assert value < 0, 'The project holds a negative B'
    report = project.fit_sequence()
    assert parameter_of(project, 'adp_iso').value == value, 'A fixed value stays'
    assert report['warnings'] == [], 'A value no fit varied is not warned about'
    assert report['status'] == 'completed', 'The run is a good one'


@pytest.mark.parametrize('name', [*CLEAR, 'angle-shared'])
def test_a_plain_fit_gives_the_same_warning(tmp_path, name):
    atoms = ('Fe', 'Cr') if name == 'angle-shared' else ('Fe',)
    project = load(tmp_path, name)
    if name == 'angle-shared':
        for atom in atoms:
            project.analysis.aliases.create(
                id=f'biso_{atom}', param=project.structure.atom_sites[atom].adp_iso
            )
        project.analysis.constraints.create(id='1', expression='biso_Cr = biso_Fe')
    result = project.analysis.fit(verbosity='off')
    names = ('kind', 'structure', 'atoms', 'value', 'su', 'message', 'look_at')
    rows = [{key: getattr(warning, key) for key in names} for warning in result.warnings]
    check_warning(rows, name, atoms)
    assert result.status == edi.FitStatus.DONE, 'The status of a plain fit does not change'
    assert result.success, 'A plain fit still counts as successful'


@pytest.mark.parametrize('name', [*CORRECTED, *ZERO])
def test_a_plain_fit_warns_only_of_a_clearly_negative_b(tmp_path, name):
    result = load(tmp_path, name).analysis.fit(verbosity='off')
    assert list(result.warnings) == [], (
        'A B above zero, or within two uncertainties of it, is not warned about'
    )


def run_edi_fit(folder, program, name, *options):
    """Fit the case with one of the two command lines, without saving."""
    write_files(folder / name, project_files(name))
    candidates = [
        os.environ.get('EDI_CLI_EXECUTABLE'),
        ROOT / 'build/ci-consumer/cli/easydiffraction',
        ROOT / 'build/ci/cli/easydiffraction',
        shutil.which('edi'),
    ]
    built = next((str(path) for path in candidates if path and Path(path).is_file()), None)
    assert built or program == 'python', 'The command line program is built'
    command = {
        'native': [built],
        'python': [sys.executable, '-m', 'edi'],
    }[program]
    done = subprocess.run(
        [*command, 'fit', str(folder / name), '--dry', *options],
        capture_output=True,
        text=True,
        check=False,
        encoding='utf-8',
    )
    assert done.returncode == 0, 'The exit code of a fit does not change'
    return done


@pytest.mark.parametrize('program', ['native', 'python'])
@pytest.mark.parametrize('name', ['angle-absorbed', 'time-corrected', 'crystal-zero'])
def test_edi_fit_says_below_its_table_what_a_negative_b_is(tmp_path, program, name):
    done = run_edi_fit(tmp_path, program, name)
    assert 'negative B' not in done.stderr, 'The error stream does not repeat the note'
    notes = [line for line in done.stdout.splitlines() if line.startswith('Not physical: ')]
    if name == 'time-corrected':
        assert notes == [], 'A B above zero has no note'
        return
    assert len(notes) == 1, 'The B below zero has one note'
    note = NOTE.fullmatch(notes[0])
    assert note, 'The note names the atom, the value with its uncertainty and what it means'
    values, uncertainties, _ = CASES[name].best()
    value, su = values['adp_iso'], uncertainties['adp_iso']
    check_number(
        {'value': '-' + note['value'], 'su': note['su']},
        value,
        su,
    )
    clearly = value <= -2 * su
    assert clearly == (name == 'angle-absorbed'), 'Only one of the two is clearly below zero'
    assert note['meaning'] == (MISSING if clearly else WITHIN), (
        'Only a clearly negative B asks what may be missing'
    )
    assert done.stdout.index(notes[0]) > done.stdout.index(
        'reduced \N{GREEK SMALL LETTER CHI}\N{SUPERSCRIPT TWO}'
    ), 'The note stands below the table of the fit'


@pytest.mark.parametrize('program', ['native', 'python'])
@pytest.mark.parametrize('name', ['angle-absorbed', 'crystal-zero'])
def test_a_machine_report_leaves_the_warning_on_the_error_stream(tmp_path, program, name):
    done = run_edi_fit(tmp_path, program, name, '--report', 'machine')
    assert 'Not physical' not in done.stdout, 'The record for programs has no sentence in it'
    lines = [line for line in done.stderr.splitlines() if 'A negative B' in line]
    if name == 'crystal-zero':
        assert lines == [], 'Only a clearly negative B is warned about'
        return
    assert len(lines) == 1, 'The warning is one line'
    assert lines[0].startswith('edi fit: warning: Fe in fe: B = -'), 'The line names the atom'
    values, uncertainties, _ = CASES[name].best()
    check_number(told(lines[0]), values['adp_iso'], uncertainties['adp_iso'])
