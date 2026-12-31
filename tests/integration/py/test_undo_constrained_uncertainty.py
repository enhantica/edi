# SPDX-License-Identifier: BSD-3-Clause
"""Undo gives a constrained value its uncertainty back, and a save keeps it.

The background is a + b u + c u^2 with u = (x - 40) / 40, and c follows from a and b. The model is
linear, so least squares gives every uncertainty in closed form, the correlation of a and b
included. The second fit has one parameter less. After its Undo the uncertainty of c is again the
one of the first fit, whatever is fixed by then, and the file must say so.
"""

import re
import shutil

import edi
import numpy as np
import pytest
from edi.__main__ import main

from tests.conftest import corpus_case_dir
from tests.fixtures.report_units.iucr_reference import rounded_pair
from tests.fixtures.saved_spelling.reference import decode
from tests.integration.py.test_anisotropic_adps import loop_rows

# The constraint and the derivatives of c with respect to a and b.
RELATIONS = {'two': ('c = a - b', (1.0, -1.0)), 'one': ('c = 2*b', (0.0, 2.0))}


def project_in(folder, relation, mode='single'):
    shutil.copytree(corpus_case_dir('constraint-covariance') / 'project', folder)
    analysis = folder / 'analysis/analysis.edi'
    text = analysis.read_text('utf-8')
    assert text.count('"c = a - b"') == 1, 'the case ties c to a and b'
    text = text.replace('"c = a - b"', f'"{RELATIONS[relation][0]}"')
    if mode != 'single':
        text += '\n_sequential_fit.data_dir experiments/scan\n_sequential_fit.file_pattern *.dat\n'
        scan = folder / 'experiments/scan'
        scan.mkdir()
        for index in range(2):
            rows = ''.join(f'{x:.17g} {y:.17g} {s:.17g}\n' for x, y, s in measured(folder))
            (scan / f'{index}.dat').write_text('XYDATA\n' + rows, 'utf-8')
    analysis.write_text(text, 'utf-8')
    return edi.Project.load(folder)


def measured(folder):
    text = (folder / 'experiments/bank.edi').read_text('utf-8')
    rows = text.split('_data.intensity_meas_su\n', 1)[1].splitlines()
    return np.array([[float(cell) for cell in row.split()] for row in rows if row.strip()])


def closed_form(relation, free, values):
    """Return the uncertainty of c by linear least squares with only `free` varied."""
    x, y, s = measured(corpus_case_dir('constraint-covariance') / 'project').T
    u = (x - 40) / 40
    slopes = RELATIONS[relation][1]
    columns = {'a': 1 + slopes[0] * u**2, 'b': u + slopes[1] * u**2}
    held = sum(values[name] * columns[name] for name in columns if name not in free)
    design = np.column_stack([columns[name] for name in free]) / s[:, None]
    target = (y - held) / s
    inverse = np.linalg.inv(design.T @ design)
    residual = target - design @ (inverse @ design.T @ target)
    covariance = inverse * (residual @ residual) / (len(x) - len(free))
    gradient = np.array([dict(zip('ab', slopes, strict=True))[name] for name in free])
    return float(np.sqrt(gradient @ covariance @ gradient))


def terms(project):
    a, b, c = (term.coef for term in project.experiments['bank'].background_terms)
    return {'a': a, 'b': b, 'c': c}


def written(folder):
    """Return the bracket of c in the file, or None where it has none."""
    text = (folder / 'experiments/bank.edi').read_text('utf-8')
    token = loop_rows(text, '_background')[2]['_background.coef']
    return decode(token)[1] if '(' in token else None


def two_digits(uncertainty):
    """Round up to two digits, as a saved uncertainty is."""
    assert uncertainty is not None, 'the constrained value has an uncertainty'
    return rounded_pair(1.0, uncertainty, 'iucr_99')[1]


def fit_fix_fit(project, fixed):
    """Fit, fix one parameter and fit again; answer the uncertainty c has after the first fit."""
    project.analysis.fit()
    first = terms(project)['c'].uncertainty
    terms(project)[fixed].free = False
    project.analysis.fit()
    assert terms(project)['c'].uncertainty != pytest.approx(first, rel=0.1), (
        'the second fit gives c an uncertainty far from the first'
    )
    return first


@pytest.mark.parametrize('fixed', ['a', 'b'])
@pytest.mark.parametrize('relation', ['two', 'one'])
def test_a_save_after_undo_keeps_the_uncertainty_undo_gave_back(tmp_path, relation, fixed):
    project = project_in(tmp_path / 'input', relation)
    expected = closed_form(relation, 'ab', {})
    first = fit_fix_fit(project, fixed)
    assert first == pytest.approx(expected, rel=1e-5), 'the first fit gives the closed form'
    project._undo_fit()
    assert terms(project)['c'].uncertainty == pytest.approx(expected, rel=1e-5), (
        'Undo gives c the uncertainty of the first fit back'
    )
    for name in ('saved', 'saved-again'):
        project.save_as(tmp_path / name)
        assert written(tmp_path / name) == two_digits(expected), (
            'a save after Undo writes the uncertainty Undo gave back'
        )
        assert two_digits(terms(project)['c'].uncertainty) == two_digits(expected), (
            'a save after Undo leaves that uncertainty in the project'
        )
        project = edi.Project.load(tmp_path / name)
        assert two_digits(terms(project)['c'].uncertainty) == two_digits(expected), (
            'the opened project shows it as well'
        )


def test_a_parameter_fixed_before_the_first_fit_has_no_share(tmp_path):
    project = project_in(tmp_path / 'input', 'two')
    held = terms(project)['b']
    held.free = False
    expected = closed_form('two', 'a', {'b': held.value})
    project.analysis.fit()
    project.analysis.fit()
    project._undo_fit()
    project.save_as(tmp_path / 'saved')
    opened = terms(edi.Project.load(tmp_path / 'saved'))['c']
    assert two_digits(opened.uncertainty) == two_digits(expected), (
        'with b known from the start only the uncertainty of a reaches c'
    )
    assert written(tmp_path / 'saved') == two_digits(expected), (
        'the file has the uncertainty that comes from a alone'
    )


@pytest.mark.parametrize('fixed', ['a', 'b'])
def test_undo_on_the_command_line_writes_the_uncertainty_of_the_first_fit(tmp_path, fixed):
    project = project_in(tmp_path / 'project', 'two')
    project.analysis.fit()
    terms(project)[fixed].free = False
    project._save_silent()
    assert main(['fit', str(tmp_path / 'project')]) == 0, 'the second fit runs'
    assert written(tmp_path / 'project') != two_digits(closed_form('two', 'ab', {})), (
        'the second fit writes another uncertainty'
    )
    assert main(['undo', str(tmp_path / 'project')]) == 0, 'the fit is undone'
    assert written(tmp_path / 'project') == two_digits(closed_form('two', 'ab', {})), (
        'edi undo writes the uncertainty c had before the undone fit'
    )


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
def test_a_scan_after_undo_never_gives_the_uncertainty_of_one_source(tmp_path, mode):
    project = project_in(tmp_path / 'input', 'two', mode)
    fit_fix_fit(project, 'b')
    project._undo_fit()
    project.analysis.fitting_mode = mode
    project.analysis.fit()
    expected = closed_form('two', 'ab', {})
    assert terms(project)['c'].uncertainty == pytest.approx(expected, rel=1e-5), (
        'a scan leaves the uncertainties of its template alone'
    )
    results = (tmp_path / 'input/analysis/results.csv').read_text('utf-8')
    assert not re.search(r'background\.3\.coef', results.splitlines()[0]), (
        'a constrained value has no column in the results of a scan'
    )
    project.save_as(tmp_path / 'saved')
    saved = written(tmp_path / 'saved')
    assert saved is None or saved == two_digits(expected), (
        'a save after a scan writes the known uncertainty or none, never that of a alone'
    )
