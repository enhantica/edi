# SPDX-License-Identifier: BSD-3-Clause
"""An estimated polynomial or Chebyshev background is about the points it is estimated from.

The measured pattern is written below: a wavy background with counting-like scatter and no peaks,
over a range much shorter than the one the project declares. The curve of the saved terms is
evaluated here with numpy and compared with that background. A declared range the points do not
fill once gave terms as large as 1e8 that cancelled at the points (ADR-0040). A range that gives
terms of the background's size stays as it is declared, and so does one a relation depends on.
"""

from __future__ import annotations

import re
import shutil
import warnings
from pathlib import Path

import edi
import numpy as np
import pytest

CLI = Path(__file__).parents[1] / 'docs/user/cli'
JOINT = CLI / 'pd-neut-xray-cwl_pbso4-d1a-lab/project'
BANKS = CLI / 'pd-neut-tof_ncaf-wish-2bank_start-3/project'
SCAN = CLI / 'pd-neut-cwl_cosio-d20_scan-3f/project'
SIGMA = 14.0


def background(x):
    t = (np.asarray(x) - 60.0) / 40.0
    return 200.0 + 50.0 * t + 40.0 * t**2 + 40.0 * np.sin(6.0 * t)


def rows(x, below=0.0):
    scatter = SIGMA * np.sin(np.arange(len(x)) * 7919.0)  # no generator, so every platform agrees
    return ''.join(
        f'{a:.4f} {b:.4f} {SIGMA:.4f}\n'
        for a, b in zip(x, background(x) + scatter - below, strict=True)
    )


def joint(folder, kind, x, below=0.0, origin=30):
    root = folder / 'project'
    shutil.copytree(JOINT, root)
    path = root / 'experiments/lab.edi'
    text = path.read_text(encoding='utf-8')
    text = text[: text.index('\n', text.index('_data.intensity_meas_su')) + 1] + rows(x, below)
    if kind == 'polynomial':
        text = re.sub(
            r'_background.type chebyshev\n.*\n.*\n',
            f'_background.type polynomial\n_background.origin {origin}\n',
            text,
        )
        assert f'_background.origin {origin}' in text
    path.write_text(text, encoding='utf-8', newline='\n')
    return root


def curve(experiment, x):
    """The value of the saved terms at `x`, and the largest single term over their range."""
    terms = {t.order: t.coef.value for t in experiment.background_terms}
    coefficients = [terms[m] for m in range(len(terms))]
    x = np.asarray(x)
    if experiment.background_type == 'polynomial':
        basis = (x / experiment.background_origin - 1.0)[:, None] ** np.arange(len(terms))
    else:
        low, high = experiment.background_x_min, experiment.background_x_max
        t = (2.0 * x - low - high) / (high - low)
        basis = np.polynomial.chebyshev.chebvander(t, len(terms) - 1)
    parts = basis * coefficients
    return parts.sum(axis=1), np.abs(parts).max()


def about_the_points(experiment, first, last):
    if experiment.background_type == 'polynomial':
        assert experiment.background_origin == pytest.approx(0.5 * (first + last))
    else:
        assert experiment.background_x_min == pytest.approx(first)
        assert experiment.background_x_max == pytest.approx(last)


def follows(experiment, x, within=3 * SIGMA):
    values, largest = curve(experiment, x)
    assert np.abs(values - background(x)).max() < within
    assert largest < 3.0 * background(x).max()


def far_basis(kind, x, folder, below=0.0):
    """A project whose declared range or origin is far from its points, its terms fixed."""
    project = edi.Project.load(str(joint(folder, kind, x, below, origin=0.5)))
    lab = project.experiments['lab']
    for term in lab.background_terms:
        term.coef.free = False
    return project, lab


@pytest.mark.parametrize('kind', ['chebyshev', 'polynomial'])
@pytest.mark.parametrize('route', ['estimate', 'auto'])
def test_a_shorter_range_is_the_range_of_the_terms(tmp_path, capfd, kind, route):
    x = np.linspace(20.0, 100.0, 1601)
    project, lab = far_basis(kind, x, tmp_path)
    said = (
        'range 15 to 160 was replaced by 20 to 100'
        if kind == 'chebyshev'
        else 'origin 0.5 was replaced by 60'
    )
    if route == 'auto':
        lab.background_estimate.mode = 'auto'
        project.calculate()
        assert said in capfd.readouterr().err
    else:
        with pytest.warns(UserWarning, match=said):
            lab.background.auto_estimate()
    about_the_points(lab, 20.0, 100.0)
    follows(lab, x)
    project.save_as(str(tmp_path / 'saved'))
    again = edi.Project.load(str(tmp_path / 'saved')).experiments['lab']
    about_the_points(again, 20.0, 100.0)
    np.testing.assert_allclose(curve(again, x)[0], curve(lab, x)[0], rtol=1e-6)


@pytest.mark.parametrize('below', [198.0, 230.0])
def test_a_background_near_or_below_zero_has_a_size(tmp_path, below):
    x = np.linspace(20.0, 100.0, 1601)
    _, lab = far_basis('polynomial', x, tmp_path, below)
    with pytest.warns(UserWarning, match='origin 0.5 was replaced by 60'):
        lab.background.auto_estimate()
    about_the_points(lab, 20.0, 100.0)
    values, largest = curve(lab, x)
    assert np.abs(values - (background(x) - below)).max() < 5 * SIGMA
    assert largest < 3.0 * np.abs(background(x) - below).max()


def test_a_background_far_below_zero_keeps_a_range_that_suits(tmp_path):
    x = np.linspace(20.0, 100.0, 1601)
    _, lab = far_basis('chebyshev', x, tmp_path, 1000.0)
    lab.background.auto_estimate()
    about_the_points(lab, 15.0, 160.0)
    assert curve(lab, x)[1] < 2.0 * np.abs(background(x) - 1000.0).max()


def test_a_term_that_a_relation_names_keeps_the_declared_range(tmp_path):
    x = np.linspace(20.0, 100.0, 1601)
    project, lab = far_basis('chebyshev', x, tmp_path)
    term = next(iter(lab.background_terms))
    project.analysis.aliases.create(id='level', param=term.coef)
    with pytest.warns(UserWarning, match='was kept, because a relation names one of its terms'):
        lab.background.auto_estimate()
    about_the_points(lab, 15.0, 160.0)


@pytest.mark.parametrize('route', ['button', 'auto'])
@pytest.mark.parametrize('order', [1, 5])
@pytest.mark.parametrize('kind', ['polynomial', 'chebyshev'])
def test_a_term_that_a_relation_names_keeps_its_id(tmp_path, kind, order, route):
    # Order 1 is in every estimate here, order 5 is more than two terms need.
    x = np.linspace(20.0, 100.0, 1601)
    root = joint(tmp_path, kind, x)
    path = root / 'experiments/lab.edi'
    text = path.read_text(encoding='utf-8')
    names = {0: '1', order: 'linear'}  # the other id is a number another order would take
    text = re.sub(
        r'^(\d+) (\d+) (?=\S+$)',
        lambda m: f'{names.get(int(m[2]), "t" + m[2])} {m[2]} ',
        text,
        flags=re.MULTILINE,
    )
    path.write_text(text, encoding='utf-8', newline='\n')
    project = edi.Project.load(root)
    lab = project.experiments['lab']
    named = {t.id: t for t in lab.background_terms}
    project.analysis.aliases.create(id='slope', param=named['linear'].coef)
    project.analysis.aliases.create(id='level', param=named['1'].coef)
    with warnings.catch_warnings():
        warnings.simplefilter('ignore', UserWarning)
        if route == 'button':
            lab.background.auto_estimate(max_terms=2)
        else:
            lab.background_estimate.max_terms = 2
            lab.background_estimate.mode = 'auto'
            project.analysis.calculate()
    ids = {t.id: t.order for t in lab.background_terms}
    assert ids['linear'] == order
    assert ids['1'] == 0
    assert len(ids) == max(2, order + 1)
    project.analysis.calculate()
    project.save()
    again = edi.Project.load(root)
    assert {t.id: t.order for t in again.experiments['lab'].background_terms} == ids


def test_a_declared_range_that_gives_ordinary_terms_is_kept(tmp_path):
    x = np.linspace(20.0, 100.0, 1601)
    project = edi.Project.load(str(joint(tmp_path, 'chebyshev', x)))
    lab = project.experiments['lab']
    lab.background_x_min, lab.background_x_max = 19.0, 101.0
    lab.background_estimate.mode = 'auto'
    project.calculate()
    about_the_points(lab, 19.0, 101.0)
    follows(lab, x)


def test_a_bank_has_terms_over_its_own_points(tmp_path):
    shutil.copytree(BANKS, tmp_path / 'project')
    project = edi.Project.load(str(tmp_path / 'project'))
    first, second = project.experiments['wish'].datasets[0].banks
    kept = [point.intensity.value for point in first.background]
    x = np.asarray(second.data.time_of_flight)
    second.excluded_regions.create(id='low', start=x[0] - 1, end=x[len(x) // 2] + 0.01)
    second.background.type = 'chebyshev'
    second.background_x_min, second.background_x_max = x[0], x[-1]
    second.background_estimate.mode = 'auto'
    project.calculate()
    included = [a for a in x if not any(r[-2] <= a <= r[-1] for r in second.excluded_regions)]
    about_the_points(second, included[0], included[-1])
    _, largest = curve(second, included)
    assert largest < 2.0 * np.max(second.data.intensity_meas)
    assert [point.intensity.value for point in first.background] == kept


def test_a_scan_fits_every_file_with_terms_over_its_points(tmp_path):
    root = tmp_path / 'project'
    shutil.copytree(SCAN, root)
    path = root / 'experiments/d20.edi'
    text = path.read_text(encoding='utf-8')
    text = text.replace('1 0. 8\n2 150 180\n', '1 0. 50\n2 100 180\n')
    path.write_text(text, encoding='utf-8', newline='\n')
    project = edi.Project.load(str(root))
    d20 = project.experiments['d20']
    d20.background.type = 'chebyshev'
    d20.background_x_min, d20.background_x_max = 8.0, 150.0
    d20.background_estimate.mode = 'auto'
    project.fit_sequential()
    x = np.asarray(d20.data.two_theta)
    included = x[(x > 50) & (x < 100)]
    about_the_points(d20, included[0], included[-1])
    _, largest = curve(d20, included)
    assert largest < 2.0 * np.max(d20.data.intensity_meas)
