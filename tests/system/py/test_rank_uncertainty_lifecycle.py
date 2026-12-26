"""Fitted uncertainty belongs to a result, including after selection and reload."""

import csv
import json
import math

import edi
import pytest

from tests.fixtures.loop_parameter_ids.historical_bytes import historical_fit_membership
from tests.fixtures.rank_deficiency import fit_participation
from tests.fixtures.rank_deficiency.lifecycles import background_state, materialize, staged_project
from tests.system.py.test_rank_selected_report import check_held_slope_keeps_earlier_fit
from tests.system.py.test_tutorial_display_tables import document, named_table

COEF = 'experiment.background[1].coef'
ROW = 'experiment.background.1.coef'
COEFS = {'experiment.background.1.coef', 'experiment.background.2.coef'}


def report_rows(project, names, *, fitted=True):
    model = json.loads(project.report.model(excluded=['data', 'reflections']).to_json())
    assert model['fitted'] is fitted, 'The parameter table reads the requested fitted state'
    rows = {r['unique_name']: r for r in model['parameters'] if r['unique_name'] in names}
    assert set(rows) == names and all(r['free'] for r in rows.values()), (
        'The table contains the independently named free coefficients'
    )
    return rows


@pytest.mark.parametrize('surface', ['text', 'model'])
def test_exact_full_rank_fit_labels_zero_uncertainty(tmp_path, surface):
    project = edi.Project.load(materialize(tmp_path / 'perfect', 'perfect'))
    result = project.analysis.fit()
    assert result._rank_deficiency == 0 and math.isnan(result.uncertainty[COEF]), (
        'Without residual variance the full-rank fit determines no uncertainty'
    )
    assert result.values[COEF] == 4.0, 'The fit preserves the exact observed constant'
    if surface == 'text':
        row = next(
            line for line in edi.parameter_table(result, project).splitlines() if COEF in line
        )
        shown = row.casefold()
    else:
        row = report_rows(project, {'experiment.background.1.coef'})[
            'experiment.background.1.coef'
        ]
        shown = row.get('su_cell', '').casefold()
    assert 'undetermined' in shown, 'A fitted value without an s.u. reads undetermined'


@pytest.mark.parametrize('surface', ['text', 'model'])
def test_live_near_fit_labels_absent_named_uncertainties(tmp_path, surface):
    project = edi.Project.load(materialize(tmp_path / 'near', 'near'))
    fit = project.analysis.fit()
    paths = {f'experiment.background[{index}].coef' for index in (1, 2)}
    assert set(fit._undetermined_columns) == set(fit.uncertainty) == paths, (
        'The actual near-null fit names both analytic participants'
    )
    assert all(math.isnan(su) for su in fit.uncertainty.values()), (
        'Both returned uncertainty cells carry the non-finite result'
    )
    assert all(
        term.coef.uncertainty is None
        for term in project.experiments['experiment'].background_terms
    ), 'The live model has absent uncertainties for the very same fitted coefficients'
    if surface == 'text':
        table = edi.parameter_table(fit, project).splitlines()
        shown = [next(line for line in table if path in line) for path in sorted(paths)]
    else:
        shown = [row.get('su_cell', '') for row in report_rows(project, COEFS).values()]
    assert all('undetermined' in cell.casefold() for cell in shown), (
        'The actual fitted coefficients read undetermined on both live table forms'
    )


def test_unfitted_free_coefficient_has_no_uncertainty_warning(tmp_path):
    project = edi.Project.load(materialize(tmp_path / 'perfect', 'perfect'))
    row = report_rows(project, {'experiment.background.1.coef'}, fitted=False)
    assert (
        'undetermined' not in row['experiment.background.1.coef'].get('su_cell', '').casefold()
    ), 'A free flag before any fit does not claim that covariance was undetermined'


def test_free_coefficient_outside_the_latest_fit_has_no_warning(tmp_path):
    project = edi.Project.load(materialize(tmp_path / 'near', 'near'))
    second = project.experiments['experiment'].background_terms[1].coef
    second.free = False
    result = project.analysis.fit()
    assert set(result.uncertainty) == {COEF}, 'The latest fit used only its first coefficient'
    second.free = True
    key = 'experiment.background.2.coef'
    row = report_rows(project, {key})[key]
    assert 'undetermined' not in row.get('su_cell', '').casefold(), (
        'Adding a free parameter after the fit does not invent a covariance outcome for it'
    )


@pytest.mark.parametrize('case', ['scan', 'scan-zero'])
def test_selected_scan_row_retains_its_uncertainty_warning(tmp_path, case):
    root = materialize(tmp_path / case, case)
    project = edi.Project.load(root)
    project.analysis.fit()
    with (root / 'analysis/results.csv').open(newline='') as stream:
        first, later = csv.DictReader(stream)
    assert first['file_path'].endswith('first.xy'), (
        'The first measured point is the warning witness'
    )
    zero = case.endswith('zero')
    column = 'experiment.background.1.coef.uncertainty'
    first_su = float(first[column])
    assert first_su == 0.0 if zero else math.isnan(first_su), (
        'The fitted CSV retains the independently predicted uncertainty of the first point'
    )
    assert float(later[column]) > 0, 'The terminal point is a finite-s.u. selection control'
    project.analysis.template_file = 'first.xy'
    assert project.analysis.template_file.endswith('first.xy'), (
        'The report selects the earlier fitted file with undetermined uncertainty'
    )
    rows = report_rows(project, {ROW} if case.endswith('zero') else COEFS)
    assert all(r.get('su_cell', '').casefold() == 'undetermined' for r in rows.values()), (
        'The selected real scan fit labels each coefficient with undetermined uncertainty'
    )

    if not zero:
        check_held_slope_keeps_earlier_fit(project, joint=False)


@pytest.mark.parametrize('case', ['perfect', 'near', 'joint', 'pooled'])
def test_saved_fitted_coefficient_keeps_its_uncertainty_warning(tmp_path, case):
    project = edi.Project.load(materialize(tmp_path / case, case))
    result = project.analysis.fit()
    names = (
        {ROW}
        if case == 'perfect'
        else COEFS
        if case == 'near'
        else {f'{bank}.background.{index}.coef' for bank in ('alpha', 'omega') for index in (1, 2)}
    )
    assert len(result.uncertainty) == len(names) and all(
        math.isnan(su) for su in result.uncertainty.values()
    ), 'The real fit supplies undetermined uncertainty for every authored coefficient'
    project.report.html = False
    project.save_as(tmp_path / 'saved')
    reopened = edi.Project.load(tmp_path / 'saved')
    for bank in reopened.experiments.values():
        for term in bank.background_terms:
            assert term.coef.start_value is not None, 'A saved coefficient retains its fit start'
            assert term.coef.uncertainty_state == ('unknown', None), (
                'Project reload keeps the uncertainty unknown, without a number'
            )
    rows = report_rows(reopened, names)
    assert all(r.get('su_cell', '').casefold() == 'undetermined' for r in rows.values()), (
        'The saved fit retains the labels of its undetermined fitted uncertainties on reopen'
    )


@pytest.mark.parametrize('case', ['joint', 'pooled', 'joint-zero', 'pooled-zero'])
def test_multibank_result_displays_each_dropped_coefficient(tmp_path, case):
    project = edi.Project.load(materialize(tmp_path / case, case))
    result = project.analysis.fit()
    zero = case.endswith('zero')
    indices = [1] if zero else [1, 2]
    paths = {
        f'experiments[{bank}].background[{index}].coef'
        for bank in ('alpha', 'omega')
        for index in indices
    }
    assert set(result.uncertainty) == paths, 'Both bank fits return the authored coefficients'
    assert all(math.isnan(su) for su in result.uncertainty.values()), (
        'Neither zero residual variance nor a null space determines an uncertainty'
    )
    names = {f'{bank}.background.{index}.coef' for bank in ('alpha', 'omega') for index in indices}
    rows = report_rows(project, names)
    assert all(r.get('su_cell', '').casefold() == 'undetermined' for r in rows.values()), (
        'The installed multibank fit record labels every fitted coefficient on a dropped direction'
    )


def test_measured_only_rank_names_match_the_returned_uncertainties(tmp_path):
    project = edi.Project.load(materialize(tmp_path / 'measured-only', 'measured-only'))
    result = project.analysis.fit()
    paths = {f'experiments[omega].background[{index}].coef' for index in (1, 2)}
    assert set(result.values) == set(result.uncertainty) == paths, (
        'The measured-only fit reports the two coefficients of the non-first measured bank'
    )
    assert set(result._undetermined_columns) == paths, (
        'Rank names use the same parent-project paths as the uncertainty mapping'
    )


@pytest.mark.parametrize(('case', 'value'), [('equal', 2.0), ('below', 1.875)])
def test_stage_determination_commits_equality_or_restores_the_start(tmp_path, case, value):
    root = materialize(tmp_path / case, case)
    control = materialize(tmp_path / 'trial' / case, case)
    trial = edi.Project.load(control).analysis.fit()
    assert trial.values[COEF] == value and trial.uncertainty[COEF] == 1.0, (
        'The real constant fit hits its analytically authored significance'
    )
    project = edi.Project.load(root)
    starts = [(4.0, None, True)]
    assert background_state(project) == starts, 'The coefficient begins at 4 with no s.u. and Free'
    report = project.fit_sequence(givens={'subset': [COEF]})
    stage = next(stage for stage in report['stages'] if stage['name'] == 'background')
    assert stage['tried'] == [COEF], 'The background trial tries exactly the authored constant'
    if case == 'equal':
        assert (
            report['status'] == 'completed'
            and not report['project_restored']
            and not report['held']
            and stage['accepted'] == [COEF]
            and background_state(project) == [(2.0, 1.0, True)]
        ), 'At exactly twice its s.u. the released constant is published and stays Free'
    else:
        assert report['held'] == [{'path': COEF, 'rule': 'undetermined', 'value': 4.0}], (
            'Below twice its s.u. the trial reports the constant held at its exact start'
        )
        assert (
            report['status'] == 'handed_back'
            and report['reason'] == 'no_remaining_subset'
            and report['project_restored']
            and report['trial']['scope'] == ['experiment']
            and not report['parameters']
            and stage['retry_removed'] == [COEF]
            and not stage['accepted']
        ), 'With the only term held the staged fit hands back without publishing the trial'
        assert background_state(project) == starts, (
            'The hand-back preserves the constant value, absent uncertainty and original Free flag'
        )


@pytest.mark.parametrize(
    ('case', 'starts', 'published'),
    [
        # The fixed 4.0 is a bare value that no fit varied: it has no uncertainty (ADR-0152).
        (
            'zero',
            [(4.0, None, False), (1.0, None, True)],
            [(4.0, None, False), (1.0, None, False)],
        ),
        # Both terms together are not determined. At the end the constant is fitted alone with the
        # other held at 1: the nine points have mean 7 and scatter 12, so it is 6 with variance
        # (12 / 8) / 9, and the sum falls by 9 * (7 - 5)^2 = 36, that is 24 times 12 / 8.
        (
            'near',
            [(4.0, None, True), (1.0, None, True)],
            [(6.0, math.sqrt(1.5) / 3, True), (1.0, None, False)],
        ),
        # 1.875 with s.u. 1 is below twice its s.u., but the sum rises by (4 - 1.875)^2 = 4.5 times
        # the reduced chi-square with the constant held at 4: the end frees it again and keeps it.
        ('below', [(4.0, None, True)], [(1.875, 1.0, True)]),
        ('equal', [(4.0, None, True)], [(2.0, 1.0, True)]),
    ],
    ids=['zero', 'near', 'below', 'equal'],
)
def test_staged_fit_publishes_the_determined_bank_with_exact_holds(
    tmp_path, case, starts, published
):
    root = staged_project(tmp_path / f'staged-{case}', case)
    project = edi.Project.load(root)
    anchor = 'experiments[anchor].background[1].coef'
    paths = [
        f'experiments[experiment].background[{i}].coef'
        for i, (_, _, free) in enumerate(starts, 1)
        if free
    ]
    held = [
        {
            'path': f'experiments[experiment].background[{i}].coef',
            'rule': 'undetermined',
            'value': value,
        }
        for i, ((value, _, was_free), (_, _, is_free)) in enumerate(
            zip(starts, published, strict=True), 1
        )
        if was_free and not is_free
    ]
    assert background_state(project) == starts and background_state(project, 'anchor') == [
        (4.0, None, True)
    ], 'Both independent banks start at their authored coefficient cells'
    report = project.fit_sequence(givens={'subset': [anchor, *paths]})
    tried = {path for stage in report['stages'] for path in stage['tried']}
    assert tried == {anchor, *paths}, (
        'The staged fit tries exactly the declared directions across both banks'
    )
    assert report['held'] == held, 'The publication report names each exact hold, reason and start'
    kept = [anchor] + [path for path in paths if path not in {row['path'] for row in held}]
    assert (
        report['status'] == 'completed'
        and not report['project_restored']
        and sorted(row['path'] for row in report['parameters']) == sorted(kept)
    ), 'The publication contains exactly the determined coefficient directions'
    assert background_state(project, 'anchor') == [(8.0, 1.0, True)], (
        'The independent control publishes its closed-form value and uncertainty'
    )
    state = background_state(project)
    assert [free for *_, free in state] == [free for *_, free in published], (
        'Publication fixes exactly the held coefficients'
    )
    for (value, su, free), (published_value, published_su, _) in zip(
        state, published, strict=True
    ):
        # The near case fits its constant beside a direction 1e-9 away from it.
        tolerance = 1e-6 if case == 'near' and free else 0
        assert value == pytest.approx(published_value, rel=tolerance, abs=0), (
            'A held coefficient stays at its start and a kept one has its closed-form value'
        )
        assert su == (published_su and pytest.approx(published_su, rel=tolerance, abs=0)), (
            'Only a fitted coefficient has an uncertainty, the closed-form one'
        )


def test_scan_text_table_calls_a_zero_uncertainty_undetermined(tmp_path):
    root = fit_participation.materialize(tmp_path / 'scan-endpoint', 'scan-endpoint')
    project = edi.Project.load(root)
    project.experiments['bank'].background[0].intensity.free = False
    project.analysis.fitting_mode = 'sequential'
    result = project.analysis.fit()
    path = 'experiment.background[pB].intensity'
    assert result.uncertainty == {path: 0.0}, (
        'The exact observed constant leaves the scan point zero residual variance'
    )
    table = edi.parameter_table(result, project).splitlines()
    row = next(line for line in table if path in line)
    assert 'undetermined' in row.casefold(), (
        'The text table states no number for a fitted value whose uncertainty is zero'
    )


def fit_with_held_endpoint(tmp_path, *, scan):
    case = 'scan-endpoint' if scan else 'held-endpoint'
    root = fit_participation.materialize(tmp_path / case, case)
    project = edi.Project.load(root)
    held = project.experiments['bank'].background[0].intensity
    held.free = False
    assert (held.value, held.uncertainty, held.free) == (7.0, 0.25, False), (
        'The authored manual endpoint starts fixed with a finite earlier uncertainty'
    )
    result = project.analysis.fit()
    if scan:
        project.analysis.fitting_mode = 'sequential'
        result = project.analysis.fit()
        with (root / 'analysis/results.csv').open(newline='') as stream:
            [point] = csv.DictReader(stream)
        assert point['file_path'] == 'scan/one.xy' and point['fit_result.success'] == 'True', (
            'The selected measured point has an actual saved successful fit'
        )
        column = 'bank.background.pB.intensity'
        assert (point[column], point[column + '.uncertainty']) == ('4', '0'), (
            'The saved point includes the measured constant endpoint and its zero uncertainty'
        )
        assert 'bank.background.pA.intensity' not in point, (
            'The real saved row omits the held endpoint from its fitted columns'
        )
    path = 'experiment.background[pB].intensity'
    assert result.values == {path: 4.0} and set(result.uncertainty) == {path}, (
        'Only pB participated and takes the exact observed constant'
    )
    if not scan:
        assert math.isnan(result.uncertainty[path]), (
            'Zero residual variance leaves the uncertainty of pB undetermined'
        )
    assert (held.value, held.uncertainty, held.start_value, held.start_uncertainty) == (
        7.0,
        None,
        7.0,
        0.25,
    ), 'The live pA has a missing current s.u. and its independent Undo value and s.u.'
    held.free = True
    return project


@pytest.mark.parametrize('scan', [False, True], ids=['single', 'scan'])
@pytest.mark.parametrize('state', ['live', 'reopened'])
@pytest.mark.parametrize('surface', ['detail', 'parameters', 'python'])
def test_only_fitted_endpoint_is_marked_after_release(tmp_path, scan, state, surface):
    project = fit_with_held_endpoint(tmp_path, scan=scan)
    if state == 'reopened':
        project.report.html = False
        project.save_as(tmp_path / 'saved-endpoint')
        project = edi.Project.load(tmp_path / 'saved-endpoint')
    held, fitted_parameter = [point.intensity for point in project.experiments['bank'].background]
    assert not held.fitted, 'Python keeps the released Undo-only endpoint outside the fit'
    if not scan:
        assert fitted_parameter.fitted, 'Python retains the actual single-fit membership'
    assert (held.free, held.value, held.uncertainty) == (True, 7.0, None), (
        'The released pA is still the unfitted manual value with no current uncertainty'
    )
    if surface == 'detail':
        model = json.loads(project.report.model(excluded=['data', 'reflections']).to_json())
        background = next(
            group for group in model['experiments'][0]['categories'] if group['id'] == 'background'
        )
        rows = dict(background['table']['rows'])
        held_cell, fitted_cell = rows['10.011'], rows['30']
        assert (held_cell.partition('(')[0].strip(), fitted_cell.partition('(')[0].strip()) == (
            '7',
            '4',
        ), 'The detail report binds the authored pA and pB coordinates to their values'
    elif surface == 'parameters':
        rows = report_rows(
            project, {'bank.background.pA.intensity', 'bank.background.pB.intensity'}
        )
        held_cell = rows['bank.background.pA.intensity'].get('su_cell') or ''
        fitted_cell = rows['bank.background.pB.intensity'].get('su_cell') or ''
    else:
        project.report.html_offline = False
        soup = document(project.display.parameters.all())
        table = named_table(
            soup,
            [
                '#',
                'datablock',
                'category',
                'entry',
                'parameter',
                'value',
                's.u.',
                'min',
                'max',
                'units',
                'free',
            ],
        )
        rows = {}
        for row in table.select('tbody tr'):
            cells = [cell.get_text('', strip=True) for cell in row.find_all('td', recursive=False)]
            if cells[1:3] == ['bank', 'background'] and cells[4] == 'intensity':
                rows[cells[3]] = cells[6]
        held_cell, fitted_cell = rows['pA'], rows['pB']
    assert 'undetermined' in fitted_cell.casefold(), (
        'The actual fitted endpoint retains its zero-s.u. warning on the chosen surface'
    )
    assert 'undetermined' not in held_cell.casefold(), (
        'An Undo-only Start does not mark the released endpoint as undetermined'
    )


def check_older_files(saved, old):
    """An older result without the list, alone and with the flag of an earlier build."""
    analysis = saved / 'analysis/analysis.edi'
    header, rows = old.split(b'_fit_parameter.start_tied\n')
    ends = rows.find(b'\n\n')
    starts, rest = (rows, b'') if ends < 0 else (rows[: ends + 1], rows[ends + 1 :])
    assert {row.split()[0] for row in starts.splitlines()} == {
        b'bank.background.pA',
        b'bank.background.pB',
    }, 'Undo keeps the Start of the held endpoint beside the fitted one'
    flagged = b''.join(row + b' true\n' for row in starts.splitlines())
    flagged = header + b'_fit_parameter.start_tied\n_fit_parameter.fitted\n' + flagged + rest
    for older in (old, flagged):
        analysis.write_bytes(older)
        legacy = edi.Project.load(saved)
        points = [point.intensity for point in legacy.experiments['bank'].background]
        assert [point.value for point in points] == [7.0, 4.0], (
            'An older file without the list keeps both saved values'
        )
        assert not any(point.fitted for point in points), (
            'Neither Start rows nor an earlier flag name what the fit varied'
        )
        rows = report_rows(
            legacy, {'bank.background.pA.intensity', 'bank.background.pB.intensity'}
        )
        assert all(
            'undetermined' not in (row.get('su_cell') or '').casefold() for row in rows.values()
        ), 'An older file cannot attribute an uncertainty warning to either endpoint'


def test_reopened_undo_restores_the_held_endpoints_earlier_uncertainty(tmp_path):
    project = fit_with_held_endpoint(tmp_path, scan=False)
    project.report.html = False
    saved = tmp_path / 'saved-endpoint'
    project.save_as(saved)
    analysis = saved / 'analysis/analysis.edi'
    new = analysis.read_bytes()
    # Checks that the saved result lists pB alone, and takes the list out as in an older file.
    old = historical_fit_membership(new, fitted_ids={'bank.background.pB.intensity'})
    check_older_files(saved, old)
    analysis.write_bytes(new)
    reopened = edi.Project.load(saved)
    held = reopened.experiments['bank'].background[0].intensity
    assert (held.start_value, held.start_uncertainty) == (7.0, 0.25), (
        'Reopening preserves the original fixed value and uncertainty for Undo'
    )
    held.value = 8.0
    _, was_no_op = reopened._undo_fit()
    assert not was_no_op and (held.value, held.uncertainty) == (7.0, 0.25), (
        'Undo restores the independently authored fixed value and its earlier finite uncertainty'
    )
    assert not any(point.intensity.fitted for point in reopened.experiments['bank'].background), (
        'Undo clears membership alongside the consumed Start snapshots'
    )
