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


@pytest.mark.parametrize('storage', ['embedded', 'linked'])
@pytest.mark.parametrize('sigma', [0, 2], ids=['padding', 'measured'])
def test_tof_offset_refuses_only_a_measured_channel(tmp_path, storage, sigma):
    offset = 37
    # The plain Bragg reader skips a supplied positive-sigma row with zero counts.
    # Give its refusal control positive counts so it reaches the calibrated reader.
    boundary = (offset, 1 if storage == 'linked' and sigma else 0, sigma)
    rows = [boundary, *fixture.samples('tof')]
    project_path = fixture.materialize(
        tmp_path / 'project',
        'tof',
        region=False,
        rows=rows,
        overrides={
            '_instrument.calib_d_to_tof_offset': offset,
            '_instrument.calib_d_to_tof_quadratic': 0,
        },
    )
    if storage == 'linked':
        record = project_path / 'experiments/bank.edi'
        header = record.read_text().split('loop_\n_data.time_of_flight', 1)[0]
        record.write_text(header + '_data_source.path observations.xye\n', encoding='ascii')
        (project_path / 'observations.xye').write_text(
            ''.join(f'{x} {y} {su}\n' for x, y, su in rows), encoding='ascii'
        )
    if sigma:
        with pytest.raises((ValueError, RuntimeError), match=r'(?i)tof|time.of.flight|d.spacing'):
            edi.Project.load(project_path)
    else:
        project = edi.Project.load(project_path)
        project.calculate()
        assert_published_mask(project, rows)


def test_coincident_channels_keep_the_measured_observation_in_fit_and_report(tmp_path):
    rows = fixture.coincident_samples()
    directory = fixture.materialize(
        tmp_path / 'coincident-channels', 'neutron', rows=rows, region=False
    )
    project = edi.Project.load(directory)
    data = project.experiments[0].data
    actual = list(zip(data.axis(), data.intensity_meas, data.intensity_meas_su, strict=True))
    assert actual == rows, 'Coincident observations keep distinct counts and uncertainties'
    result = project.analysis.fit()
    included = [(y, su) for _, y, su in rows if su > 0]
    weight = sum(1 / su**2 for _, su in included)
    mean = sum(y / su**2 for y, su in included) / weight
    chi = sum(((y - mean) / su) ** 2 for y, su in included)
    assert result.reduced_chi_square == pytest.approx(chi / (len(included) - 1)), (
        'Fit quality includes the measured observation at the repeated coordinate'
    )
    assert project.experiments[0].background_terms[0].coef.value == pytest.approx(mean), (
        'The fitted background keeps the measured observation and excludes both dead rows'
    )
    assert_published_mask(project, rows)


@pytest.mark.parametrize('authored', [False, True], ids=['derived-only', 'authored-match'])
def test_native_save_preserves_the_authored_region_at_a_dead_run(tmp_path, authored):
    rows = fixture.samples('neutron')
    dead = next(x for x, _, su in rows if su == 0)
    root = fixture.materialize(tmp_path / 'source', 'neutron', region=authored, rows=rows)
    saved = tmp_path / 'saved'
    edi.Project.load(root).save_as(saved)
    reopened = edi.Project.load(saved)
    experiment = reopened.experiments[0]
    assert list(experiment.excluded_regions) == ([(dead, dead)] if authored else []), (
        'The native save preserves the authored singleton exactly when the user made one'
    )
    reopened.calculate()
    assert_published_mask(reopened, rows)
    experiment.data = edi.PdCwlData(
        two_theta=[x for x, _, _ in rows],
        intensity_meas=[y for _, y, _ in rows],
        intensity_meas_su=[su or 2 for _, _, su in rows],
    )
    reopened.calculate()
    data = experiment.data
    assert [
        x for x, y in zip(data.axis(), data.intensity_calc, strict=True) if not math.isfinite(y)
    ] == ([dead] if authored else []), (
        'A now-measured channel is excluded after reopening only where the user authored a region'
    )


def rows_with_unmeasured_places(places):
    """Fifty rows from 18 degrees in steps of 0.25, with up to six places without a count."""
    dead = [(8,), (12, 13), (17,), (22, 23, 24), (30,), (41,)][:places]
    empty = {index for run in dead for index in run}
    return [
        (18 + i / 4, 0 if i in empty else 40 + i % 4, 0 if i in empty else 3) for i in range(50)
    ]


@pytest.mark.parametrize(
    ('places', 'runs'),
    [
        (5, [(20, 20), (21, 21.25), (22.25, 22.25), (23.5, 24), (25.5, 25.5)]),
        (6, [(20, 20), (21, 21.25), (22.25, 22.25), (23.5, 24), (25.5, 25.5), (28.25, 28.25)]),
    ],
)
def test_report_names_five_unmeasured_places_and_counts_six(tmp_path, places, runs):
    rows = rows_with_unmeasured_places(places)
    # The user's own region is the measured point at 19.25 degrees, the sixth row.
    project = edi.Project.load(fixture.materialize(tmp_path / 'project', 'neutron', rows=rows))
    assert list(project.experiments[0].unmeasured_regions) == runs, (
        'Python lists every unmeasured place, however many there are'
    )
    project.report.excluded = []
    document = json.loads(project.report.model().to_json())
    table = next(
        category['table']
        for category in document['experiments'][0]['categories']
        if category['id'] == 'excluded_region'
    )
    shown = [(float(row[0]), float(row[1]), *row[2:]) for row in table['rows']]
    if places == 5:
        assert shown == [(19.25, 19.25), *runs], (
            'The report names the user region and then five places one by one'
        )
    else:
        assert shown == [(19.25, 19.25, ''), (20, 28.25, '9 points in 6 places')], (
            'The report counts six places in one row, from the first to the last position'
        )
        assert len(table['columns']) == 3, 'The count has a column of its own'
