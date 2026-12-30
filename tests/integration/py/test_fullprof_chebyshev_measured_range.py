# SPDX-License-Identifier: BSD-3-Clause
"""A Chebyshev background keeps its curve in a FullProf copy whose data are shorter.

FullProf takes the first and the last record of the data file for the interval of a Chebyshev
background (fp2k 8.50), and the export leaves out a point that was not measured. A pattern whose
last point has an uncertainty of zero is therefore written with data that end one point early,
and its coefficients are written for that shorter interval. The curve to compare comes from
numpy's Chebyshev series, never from edi.
"""

import shutil
import warnings
from pathlib import Path

import edi
import numpy as np
import pytest

_PROJECT = (
    Path(__file__).resolve().parents[3]
    / 'docs/user/cli/pd-neut-tof_cecoal-polaris_chebyshev/project'
)
_LAST = '19004.658 3693 36387.0 4476.0\n'
_REGION = '2 19000.0 20000.0\n'
_LOW, _HIGH = 3001.5891, 19004.6582  # the interval the example gives


def _project(folder: Path, *, last_measured: bool) -> edi.Project:
    shutil.copytree(_PROJECT, folder)
    if not last_measured:
        file = folder / 'experiments/polaris.edi'
        text = file.read_text(encoding='utf-8')
        assert text.count(_LAST) == 1, 'The example ends with the point this test changes'
        # The example excludes its last points; a point in an excluded region stays in the copy.
        assert text.count(_REGION) == 1, 'The example excludes the points from 19000 on'
        text = text.replace(_REGION, '')
        file.write_text(text.replace(_LAST, _LAST.replace('4476.0', '0.0')), encoding='utf-8')
    with warnings.catch_warnings():
        warnings.simplefilter('ignore')  # the load says that a point was not measured
        return edi.Project.load(folder)


def _written(pcr: Path) -> tuple[list[float], list[bool]]:
    rows = (
        pcr
        .read_text(encoding='utf-8')
        .split('! Background coefficients/codes')[1]
        .splitlines()[1:9]
    )
    values = [float(value) for row in rows[::2] for value in row.split()]
    free = [float(code) != 0.0 for row in rows[1::2] for code in row.split()]
    return values, free


def _points(file: Path) -> np.ndarray:
    """The x of every record of three numbers; the heading lines hold none."""
    found = []
    for line in file.read_text(encoding='utf-8').splitlines():
        try:
            x, _, _ = (float(word) for word in line.split())
        except ValueError:
            continue
        found.append(x)
    return np.array(found)


def _series(x, low, high, coefficients):
    return np.polynomial.chebyshev.chebval((2 * x - low - high) / (high - low), coefficients)


def _own(project: edi.Project) -> list[float]:
    terms = sorted(project.experiments[0].background_terms, key=lambda term: term.order)
    assert [term.order for term in terms] == list(range(len(terms))), (
        'The example has every order from 0 on'
    )
    return [term.coef.value for term in terms]


def test_a_pattern_measured_to_its_ends_keeps_its_coefficients(tmp_path):
    project = _project(tmp_path / 'native', last_measured=True)
    project.export('FullProf', str(tmp_path / 'fullprof'))

    values, _ = _written(tmp_path / 'fullprof/project.pcr')
    own = _own(project)

    assert values[: len(own)] == pytest.approx(own, rel=1e-12), (
        'Data as long as the interval need no other coefficients'
    )
    assert values[len(own) :] == [0.0] * (24 - len(own)), 'The unused terms are written as zero'


@pytest.mark.parametrize('fixed', [False, True], ids=['as it is', 'all fixed'])
def test_an_unmeasured_last_point_gives_the_same_curve_over_the_shorter_data(tmp_path, fixed):
    project = _project(tmp_path / 'native', last_measured=False)
    own = _own(project)
    were_free = [term.coef.free for term in project.experiments[0].background_terms]

    project.export('FullProf', str(tmp_path / 'fullprof'), fixed=fixed)

    x = _points(next((tmp_path / 'fullprof').glob('*.dat')))
    # The file ends at the last measured point, which is FullProf's interval from here on.
    assert len(x) == 3692, 'Only the unmeasured point is left out'
    assert x[-1] == pytest.approx(18995.164), 'The data end at the last measured point'
    values, free = _written(tmp_path / 'fullprof/project.pcr')
    assert _series(x, x[0], x[-1], values) == pytest.approx(
        _series(x, _LOW, _HIGH, own), rel=1e-9
    ), 'The written series over the data is the curve of the project'
    # The same terms stay free: each order mixes only into the lower ones.
    assert values[len(own) :] == pytest.approx([0.0] * (24 - len(own)), abs=1e-6), (
        'A shorter interval needs no higher order'
    )
    assert free[: len(own)] == ([False] * len(own) if fixed else were_free), (
        'Each term stays free or fixed as in the project'
    )
    assert not any(free[len(own) :]), 'A term the project does not have is never free'


def test_a_gap_in_the_free_terms_of_a_shorter_pattern_names_the_way_out(tmp_path):
    project = _project(tmp_path / 'native', last_measured=False)
    terms = sorted(project.experiments[0].background_terms, key=lambda term: term.order)
    terms[0].coef.free = True
    terms[1].coef.free = False
    terms[2].coef.free = True

    with pytest.raises(
        edi.IoError, match=r"Set the interval to the data's ends, or free its terms"
    ):
        project.export('FullProf', str(tmp_path / 'fullprof'))
    # With every parameter fixed the same project has a copy.
    project.export('FullProf', str(tmp_path / 'fixed'), fixed=True)
    assert (tmp_path / 'fixed/project.pcr').is_file(), 'A copy with all fixed is written'


def test_a_narrower_background_exports_and_imports_the_same_chebyshev_curve(tmp_path):
    project = _project(tmp_path / 'native', last_measured=True)
    experiment = project.experiments[0]
    experiment.excluded_regions = []
    low, high = 5000.0, 15000.0
    experiment.background_x_min = low
    experiment.background_x_max = high
    coefficients = [30.0, -4.0, 2.0]
    for term in experiment.background_terms:
        term.coef.value = coefficients[term.order] if term.order < len(coefficients) else 0.0

    folder = tmp_path / 'fullprof'
    project.export('FullProf', str(folder), fixed=True)
    pcr = folder / 'project.pcr'
    x = _points(next(folder.glob('*.dat')))
    assert x[0] < low < high < x[-1], (
        'The exported measured data extend beyond both ends of the authored series'
    )
    values, _ = _written(pcr)
    np.testing.assert_allclose(
        _series(x, x[0], x[-1], values),
        _series(x, low, high, coefficients),
        rtol=1e-9,
        atol=1e-8,
        err_msg='FullProf coefficients reproduce the authored series across the data',
    )

    restored = edi.Project.load(pcr)
    restored.analysis.calculate()
    experiment = restored.experiments[0]
    restored_x = np.asarray(experiment.data.axis())
    np.testing.assert_allclose(
        restored_x,
        x,
        rtol=0,
        atol=1e-3,
        err_msg='Reopening the FullProf copy retains the complete exported measured axis',
    )
    np.testing.assert_allclose(
        experiment.data.intensity_bkg,
        _series(restored_x, low, high, coefficients),
        rtol=1e-9,
        atol=1e-8,
        err_msg='The reopened copy keeps the authored background at all measured points',
    )
