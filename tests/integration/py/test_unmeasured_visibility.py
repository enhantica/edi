"""A removed display row cannot bring an unmeasured channel back into the powder fit."""

import json
import math

import edi
import pytest

from tests.fixtures import unmeasured_visibility as fixture


def report_table(project):
    project.report.excluded = []
    document = json.loads(project.report.model().to_json())
    return next(
        category['table']
        for category in document['experiments'][0]['categories']
        if category['id'] == 'data'
    )


def assert_published_mask(project, rows):
    data = project.experiments[0].data
    axis = [x for x, _, _ in rows]
    assert list(data.axis()) == axis, 'The published data keep the entire authored grid'
    table = report_table(project)
    calculated = [
        (x, status, math.isfinite(total), math.isfinite(background))
        for x, status, total, background in zip(
            axis, data.calc_status, data.intensity_calc, data.intensity_bkg, strict=True
        )
    ]
    reported = [
        (float(x.replace(',', '')), status, bool(total), bool(background))
        for x, _, _, total, background, status in table['rows']
    ]
    assert (calculated, reported) == (
        [(x, 'incl' if su else 'excl', bool(su), bool(su)) for x, _, su in rows],
        [(x, '' if su else 'excluded', bool(su), bool(su)) for x, _, su in rows],
    ), 'Published data and the report both mark the dead channel excluded with no computed values'


@pytest.mark.parametrize('mode', ['neutron', 'tof'])
def test_removed_region_stays_excluded_in_fit_and_published_output(tmp_path, mode):
    source = fixture.materialize(tmp_path / mode, mode)
    project = edi.Project.load(source)
    experiment = project.experiments[0]
    rows = fixture.samples(mode)
    dead = rows[5][0]
    assert (dead, dead) in experiment.excluded_regions, (
        'The independently authored singleton is displayed before the user removes it'
    )
    experiment.excluded_regions = []
    fit = project.analysis.fit()
    weight = sum(1 / su**2 for _, _, su in rows if su)
    mean = sum(y / su**2 for _, y, su in rows if su) / weight
    chi = sum(((y - mean) / su) ** 2 for _, y, su in rows if su)
    assert fit.reduced_chi_square == pytest.approx(chi / (sum(su > 0 for _, _, su in rows) - 1)), (
        'Fit quality uses exactly the positive-weight observations and one free background term'
    )
    assert experiment.background_terms[0].coef.value == pytest.approx(mean, abs=1e-6), (
        'The fit obtains the weighted mean of the measured counts'
    )
    assert_published_mask(project, rows)


def test_scan_keeps_the_user_singleton_when_a_later_file_measures_it(tmp_path):
    path = fixture.materialize_scan(tmp_path / 'authored-singleton')
    project = edi.Project.load(path)
    dead = fixture.samples('neutron')[5][0]
    for template in ('replacement.xye', 'replacement.xye'):
        project.analysis.template_file = template
        assert (dead, dead) in project.experiments[0].excluded_regions, (
            'Replacing and rereading the scan template preserve the authored singleton'
        )
    saved = tmp_path / 'saved'
    project.save_as(saved)
    reopened = edi.Project.load(saved)
    assert (dead, dead) in reopened.experiments[0].excluded_regions, (
        'The authored singleton survives saving and reopening the edited template'
    )
    completed = []
    project.analysis.fit(on_file_complete=completed.append)
    actual = [record for record in completed if record.file_name.endswith('later.xye')]
    assert len(actual) == 1, 'The scan reaches the later file with the measured outlier'
    included = [(y, su) for x, y, su in fixture.later_samples() if x != dead and su > 0]
    weight = sum(1 / su**2 for _, su in included)
    mean = sum(y / su**2 for y, su in included) / weight
    chi = sum(((y - mean) / su) ** 2 for y, su in included)
    assert actual[0].reduced_chi_square == pytest.approx(chi / (len(included) - 1), abs=0.005), (
        'The later file fits neither its own dead channel nor the earlier user-excluded outlier'
    )


def test_later_scan_file_publishes_its_own_mask_after_region_removal(tmp_path):
    folder = fixture.materialize_scan(tmp_path / 'scan')
    project = edi.Project.load(folder)
    project.analysis.template_file = 'later.xye'
    project.experiments[0].excluded_regions = []
    project.calculate()
    assert_published_mask(project, fixture.later_samples())
