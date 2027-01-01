"""Ordinary user accidents from review 6; observe real scientific and rendered outcomes."""

from __future__ import annotations

import hashlib
import importlib.util
import json
import math
import shutil
from itertools import pairwise
from pathlib import Path

import pytest

from tests.conftest import _build_native_observer, crysta_reference_source  # noqa: PLC2701
from tests.fixtures.scan_app.accident_inputs import project
from tests.fixtures.scan_app.harness import (
    GivenHost,
    csv_text,
    files,
    measured_hash,
    parameter_columns,
    projection_csv,
    read_csv,
    scale_project,
)


@pytest.fixture(scope='module')
def accidents(tmp_path_factory, scan_app_receipt):
    root = tmp_path_factory.mktemp('scan-accidents')
    library, preload = _build_native_observer(root)
    return root, GivenHost(root, scan_app_receipt, library, preload)


@pytest.mark.parametrize(
    'action', ['fit', 'value', 'free', 'setting', 'reset', 'undo', 'saveas', 'start-scan']
)
def test_pending_dataset_actions_keep_the_fitted_file_and_newer_scientific_state(
    accidents, action
):
    root, harness = accidents
    target = project(root / ('pending-' + action), fitted=action != 'start-scan')
    observed = harness.invoke(
        'pending', target, 'start-fitting' if action == 'fit' else action, observe=True
    )
    assert observed['blocked'] and observed['pending'], (
        'Pending selection: the accident action must reach a real unresolved dataset read'
    )
    assert observed['projected'], 'Pending selection: the newest scientific state must settle'
    if action == 'fit':
        assert not observed['admitted'] and observed['refusal'], (
            'Pending single Fit: refuse visibly until the chosen measured dataset is applied'
        )
        assert observed['nativeInputs'] and all(
            value == measured_hash(files(target)[1]) for value in observed['nativeInputs']
        ), 'Pending Fit: every actual optimizer snapshot must contain the selected dataset bytes'
        assert not observed['after']['template'], (
            'Pending Fit: fitting a dataset on its own leaves the scan start where it was'
        )
    elif action in {'value', 'free', 'setting'}:
        assert not observed['admitted'] and observed['refusal'], (
            'Pending edit: value, free flag and minimizer settings refuse visibly until '
            'the chosen measured dataset is applied'
        )
    elif action == 'start-scan':
        assert observed['admitted'], (
            'Pending scan: Start remains admitted while a view read is pending'
        )
        rows = read_csv(observed['files']['results.csv'])
        assert {Path(row['file_path']).name for row in rows} == {
            path.name for path in files(target)
        }, 'Pending scan: fit each actual scan file and retain its own dataset identity'
        assert observed['work'] == [
            ['pending-scan', path.name, measured_hash(path)] for path in files(target)
        ], 'Pending scan: each actual optimizer receives its own independently hashed payload'
        assert not observed['after']['following'], (
            'Pending scan: Follow ends with the worker; its last dataset remains shown'
        )
        assert observed['after']['selected'] == len(files(target)) - 1, (
            'Pending scan: an older chosen read cannot overwrite the newest followed dataset'
        )
        assert observed['measuredHash'] == measured_hash(files(target)[-1]), (
            'Pending scan: the shown measurement matches the newest followed dataset bytes'
        )
    elif action == 'reset':
        assert observed['admitted'], 'Pending Reset: clears results while a view read is pending'
        assert all(value is None for value in observed['files'].values()) and all(
            not row['fitOutcome'] for row in observed['after']['rows']
        ), 'Pending Reset: older captured rows cannot reinstate cleared dataset fit facts'
    elif action == 'undo':
        assert observed['admitted'], (
            'Pending Undo: takes back the last edit while a view read is pending'
        )
        assert all(value is None for value in observed['files'].values()) and all(
            not row['fitOutcome'] for row in observed['after']['rows']
        ), 'Pending Undo: the results that Reset fits cleared do not come back (ADR-0149)'
    else:
        assert observed['admitted'] and (target.parent / (target.name + '-saved')).is_dir(), (
            'Pending Save As: admitted destination receives the project during a view read'
        )


def reset_observation(accidents):
    root, harness = accidents
    key = root / 'reset-state.json'
    if not key.exists():
        target = project(root / 'reset-state')
        key.write_text(json.dumps(harness.invoke('reset-state', target)))
    return json.loads(key.read_text())


def test_reset_after_a_single_fit_clears_every_visible_and_held_result(accidents):
    observed = reset_observation(accidents)
    assert observed['scan']['completed'] == 3 and observed['priorSingle']['held'], (
        'Reset witness: an actual scan and retained single fit must precede the user reset'
    )
    reset = observed['reset']
    assert not reset['held'] and all(not row['fitOutcome'] for row in reset['rows']), (
        'Reset fits: the template and every dataset lose all prior fit facts, '
        'including single fits'
    )
    assert all(value is None for value in observed['resetFiles'].values()), (
        'Reset fits: CSV, per-file provenance and run summary are all absent'
    )
    assert not any(row['metric'] == 'Overall status' for row in reset['summary']), (
        'Reset fits: the status/results view no longer displays the removed run or single outcome'
    )


def test_undo_after_reset_leaves_the_cleared_results_cleared(accidents):
    observed = reset_observation(accidents)
    assert observed['beforeReset']['held'], 'Reset witness: fitted results precede the reset'
    assert observed['undoFiles'] == observed['resetFiles'], (
        'Reset fits has no Undo: the step before it writes no cleared result file (ADR-0149)'
    )
    reset, after = observed['reset'], observed['undoReset']
    assert len(after['rows']) == 3 and not any(
        row['fitted'] or row['fitOutcome'] for row in after['rows']
    ), 'Reset fits has no Undo: every dataset stays without a fit'
    for field in ('summary', 'held', 'template', 'stale', 'evolutionStale'):
        assert after[field] == reset[field], (
            'Reset fits has no Undo: summary, start and stale marks stay as the reset left them; '
            f'changed observable: {field}'
        )


@pytest.mark.parametrize('state', ['undoSingle', 'reopenedUndoSingle'])
def test_single_fit_undo_restores_the_scan_summary_live_and_after_reopening(accidents, state):
    observed = reset_observation(accidents)
    assert not observed['undoSaveError'], 'Single Undo: Save As of the restored scan must succeed'
    assert observed[state]['summary'] == observed['priorScan']['summary'], (
        'Single Undo: the prior scan outcome, file counts and run time replace the single summary '
        'both live and after saving and reopening'
    )


def shown_ranges(seen):
    """The Rp and Rwp ranges of the summary, each as its least and greatest percentage."""
    found = {}
    for row in seen['summary']:
        name = row['metric'].removesuffix(' range')
        if name in {'Rp', 'Rwp'} and name != row['metric']:
            ends = [float(end) for end in row['value'].removesuffix('%').split('\u2013')]
            found[name] = (ends[0], ends[-1])
    return found


def recorded_ranges(text):
    """The same ranges from the rows of a results file, whose factors are fractions."""
    rows = read_csv(text)
    ranges = {}
    for name, column in (('Rp', 'fit_result.r_p'), ('Rwp', 'fit_result.r_wp')):
        values = [100 * float(row[column]) for row in rows]
        ranges[name] = (min(values), max(values))
    return ranges


def check_ranges(seen, table, moment):
    shown, recorded = shown_ranges(seen), recorded_ranges(seen[table])
    assert set(shown) == {'Rp', 'Rwp'}, (
        f'Scan summary, {moment}: a scan with recorded factors shows both ranges'
    )
    for name, ends in recorded.items():
        # The summary shows two decimals.
        assert shown[name] == pytest.approx(ends, rel=0, abs=0.00501), (
            f'Scan summary, {moment}: the {name} range is that of the results on disk'
        )


def test_another_project_with_the_same_files_does_not_show_the_ranges_of_the_last_scan(accidents):
    root, harness = accidents
    fitted, other = project(root / 'ranges-fitted'), project(root / 'ranges-other', fitted=True)
    assert [path.name for path in files(fitted)] == [path.name for path in files(other)], (
        'Range witness: both projects list measured files of the same names'
    )
    observed = harness.invoke('scan-ranges', fitted, other)
    assert observed['firstRun']['completed'] == 3, 'Range witness: the first project is fitted'
    check_ranges(observed['first'], 'points', 'after the scan')
    assert 'fit_result.r_p' not in observed['other']['points'], (
        'Range witness: the results of the other project record no Rp'
    )
    assert any(row['metric'] == 'Files fitted' for row in observed['other']['summary']), (
        'Range witness: the other project shows the summary of its own scan'
    )
    assert not shown_ranges(observed['other']), (
        'Scan summary of the other project: without recorded factors it shows no Rp or Rwp range'
    )


@pytest.fixture(scope='module')
def repeated_scans(accidents):
    import edi  # noqa: PLC0415 - calculates the private series of two banks

    from tests.fixtures.joint_series import cases  # noqa: PLC0415

    root, harness = accidents
    inputs = {
        'points': project(root / 'ranges-one-bank'),
        'banks': cases.generated_series(root / 'ranges-two-banks', edi),
    }
    return {table: harness.invoke('scan-ranges', path) for table, path in inputs.items()}


@pytest.mark.parametrize('table', ['points', 'banks'])
@pytest.mark.parametrize('moment', ['first', 'second', 'undone', 'reopened'])
def test_scan_ranges_are_those_of_the_results_on_disk(repeated_scans, table, moment):
    observed = repeated_scans[table]
    assert observed['firstRun']['completed'] == observed['secondRun']['completed'] == 3, (
        'Range witness: both scans fit every point'
    )
    assert not observed['saveError'], 'Range witness: the scan is saved in another folder'
    if table == 'points':
        assert recorded_ranges(observed['first'][table]) != recorded_ranges(
            observed['second'][table]
        ), 'Range witness: the second scan ends with other factors than the first'
    else:
        assert len({row['experiment'] for row in read_csv(observed[moment][table])}) == 2, (
            'Range witness: the results record both banks of every point'
        )
        assert recorded_ranges(observed[moment]['banks']) != recorded_ranges(
            observed[moment]['points']
        ), 'Range witness: the banks and their pooled factors have different ranges'
    check_ranges(observed[moment], table, moment)


def test_ranges_of_two_banks_need_no_pooled_factors(accidents, repeated_scans):
    root, harness = accidents
    path = root / 'ranges-two-banks'
    results = path / 'analysis/results.csv'
    assert repeated_scans['banks']['second']['points'] == results.read_text(), (
        'Range witness: the project still holds the results of its second scan'
    )
    rows = read_csv(results.read_text())
    for row in rows:
        del row['fit_result.r_p'], row['fit_result.r_wp']
    results.write_text(csv_text(rows))
    observed = harness.invoke('scan-ranges', path, 'opened')
    check_ranges(observed['opened'], 'banks', 'without pooled factors')


# A new fit writes no provenance file, but a project fitted by an older version still has one, and
# Reset clears it with the other results (ADR-0026). Undo writes only the run record, back to what
# it was before one dataset's own fit.
@pytest.mark.parametrize(
    ('action', 'output'),
    [('reset', 0), ('reset', 1), ('reset', 2), ('undo', 2)],
    ids=['csv-reset', 'provenance-reset', 'run-summary-reset', 'run-summary-undo'],
)
def test_storage_failure_and_failed_rollback_cannot_lose_a_prior_output(accidents, action, output):
    root, harness = accidents
    older = output == 1
    target = project(root / f'io-{action}-{output}', fitted=older)
    if older:
        (target / 'analysis/results-provenance.csv').write_text(
            'file_path,template\n' + files(target)[0].name + ',an older version of the template\n'
        )
    observed = harness.invoke('io-rollback', target, action, output)
    assert observed['hit'] > 0, (
        'Output transaction: the storage failure must reach a real mutation of its selected output'
    )
    assert observed['refusal'], 'Output transaction: a storage refusal is visible to the user'
    for value in observed['before'].values():
        if value is not None:
            digest = hashlib.sha256(value.encode()).hexdigest()
            assert digest in observed['retained'], (
                'Output transaction: every prior output remains durably recoverable even when '
                'the initial operation and subsequent rollback writes both fail'
            )
    for field in (
        'parameterFacts',
        'parameters',
        'rows',
        'summary',
        'held',
        'template',
        'stale',
        'evolutionStale',
    ):
        assert observed['afterState'][field] == observed['beforeState'][field], (
            'Output transaction: a refused Reset or Undo keeps the entire previous scientific '
            'and displayed fit state together'
        )


@pytest.mark.parametrize('edit', ['value', 'free', 'setting'])
def test_an_edited_scan_is_fitted_again_through_save_reopen_and_reset(accidents, edit):
    root, harness = accidents
    observed = harness.invoke('mixed', project(root / ('mixed-' + edit)), edit, observe=True)
    assert observed['first']['completed'] == 1 and not observed['editError'], (
        'Mixed-generation witness: a stopped prefix precedes a real admitted template edit'
    )
    assert observed['edited']['available'], 'Refit: Fit stays available after an edit'
    assert observed['edited']['stale'] == (edit != 'value'), (
        'Refit: a free flag or setting edit makes the results out of date; a typed value is only '
        'the next start of the shown dataset (ADR-0116, point 13)'
    )
    assert observed['continued']['completed'] == 3 and observed['refitted']['completed'] == 3, (
        'Refit: a changed template, or a start typed at the fitted dataset, fits that dataset '
        'and all after it again (ADR-0145, point 6), and a complete scan is fitted again '
        'as a whole'
    )
    assert observed['refitUndoKept'], (
        'Refit has no Undo: the older step leaves the bytes of the new results (ADR-0149)'
    )
    assert observed['undoRefit']['stale'] == (edit != 'value'), (
        'Refit: taking the edit back makes the results of the edited template out of date'
    )
    assert not observed['saveError'], 'Refit: Save As of the new results must succeed'
    for name in ('mixed', 'reopened', 'undoReset'):
        assert not observed[name]['stale'] and not observed[name]['evolutionStale'], (
            'Refit: the new generation stays current through Save As, reopen and Reset fits'
        )
    assert observed['fresh']['completed'] == 3 and not observed['freshState']['stale'], (
        'Reset: clearing results still permits a full fresh fit'
    )


def box_bounds(observed):
    x0, x1, y0, y1 = observed['before']
    sx, sy = observed['start']
    ex, ey = observed['end']
    xs = [x0 + value / observed['width'] * (x1 - x0) for value in (sx, ex)]
    ys = [y1 - value / observed['height'] * (y1 - y0) for value in (sy, ey)]
    return [min(xs), max(xs), min(ys), max(ys)]


@pytest.mark.parametrize(
    'gesture',
    [
        'left',
        'right',
        'horizontal',
        'vertical',
        'diagonal',
        'wheel',
        'wheel-out',
        'wheel-zero',
        'axis',
        'parameter',
    ],
)
def test_real_evolution_pointer_gestures_keep_selection_and_valid_viewports(accidents, gesture):
    root, harness = accidents
    target = project(root / ('gesture-' + gesture), fitted=True)
    rows = read_csv((target / 'analysis/results.csv').read_text())
    for row in rows:
        row['cosio.cell.length_a.uncertainty'] = '0'
        row['cosio.cell.length_c'] = repr(13.75 + rows.index(row) * 0.002)
        row['cosio.cell.length_c.uncertainty'] = '0'
    (target / 'analysis/results.csv').write_text(csv_text(rows))
    observed = harness.invoke('gestures', target, gesture)
    assert all(math.isfinite(value) for value in observed['after']) and all(
        observed['after'][index] < observed['after'][index + 1] for index in (0, 2)
    ), 'Evolution gestures: every rendered axis retains a finite positive span'
    if gesture == 'left':
        assert observed['selection'] == 1, (
            'Evolution point click: the positive control selects the actual rendered middle point'
        )
    else:
        assert observed['selection'] == observed['beforeSelection'], (
            'Evolution gestures: right reset and drag zoom cannot select a dataset '
            'as a side effect'
        )
    if gesture in {'axis', 'parameter'}:
        assert not observed['zoom'], (
            'Evolution choice: changing the actual parameter or x mode releases its old viewport'
        )
    elif gesture in {'wheel', 'wheel-out', 'wheel-zero'}:
        x0, x1, y0, y1 = observed['before']
        factor = {'wheel': 0.8, 'wheel-out': 1.25, 'wheel-zero': 1}[gesture]
        anchor = x0 + 0.4 * (x1 - x0)
        assert observed['after'] == pytest.approx([
            anchor - (anchor - x0) * factor,
            anchor + (x1 - anchor) * factor,
            y0,
            y1,
        ]), (
            'Evolution wheel: the rendered range follows pointer-centred scale, '
            'including zero delta'
        )
    elif gesture in {'right', 'horizontal', 'vertical'}:
        assert observed['after'] == pytest.approx(observed['before']), (
            'Evolution gestures: right reset restores the data viewport and a zero-width or '
            'zero-height box leaves it unchanged'
        )
    elif gesture == 'diagonal':
        assert observed['after'] == pytest.approx(box_bounds(observed)), (
            'Evolution drag: the actual plotted bounds equal the pointer box in data coordinates'
        )


def test_new_worker_rows_preserve_the_users_effective_evolution_zoom(accidents):
    root, harness = accidents
    observed = harness.invoke('live-zoom', project(root / 'live-zoom'))
    during = observed['during']
    assert observed['run']['completed'] == 3 and len(during) == 3 and during[0]['zoom'], (
        'Live Evolution witness: a real wheel zoom precedes further actual worker completions'
    )
    for frame in during[1:]:
        assert frame['axes'] == pytest.approx(during[0]['axes']), (
            'Live Evolution: incoming results retain the user viewport until an explicit reset '
            'or changed parameter/axis choice'
        )
    assert observed['axes'] == pytest.approx(during[0]['axes']), (
        'Live Evolution: terminal result reload also preserves the user viewport'
    )


@pytest.mark.parametrize('route', ['core', 'gui'])
@pytest.mark.parametrize('axis', ['cw', 'tof'])
@pytest.mark.parametrize('shape', ['ordinary', 'collapsed'])
def test_range_edit_and_save_refuse_collapsed_steps_or_preserve_every_point(
    accidents, axis, shape, route
):
    root, harness = accidents
    engine = crysta_reference_source()
    spec = importlib.util.spec_from_file_location(
        'range_input', engine / 'tests/fixtures/scan_range/range_input.py'
    )
    inputs = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(inputs)
    target, _ = inputs.input_project(
        engine, root / f'range-{axis}-{shape}-{route}', axis, 'ordinary'
    )
    observed = harness.invoke('range-accident', target, axis, shape, route)
    assert 'error' not in observed, 'Range witness: both ordinary saved experiment types must load'
    if not observed['admitted']:
        assert shape == 'collapsed' and observed['refusal'], (
            'Range admission: collapse is refused visibly while ordinary finite grids '
            'remain usable'
        )
        assert observed['grid'] == observed['before'], (
            'Range refusal: invalid range admission preserves all previous grid points'
        )
        return
    values = observed['grid']
    assert all(math.isfinite(value) for value in values) and all(
        left < right for left, right in pairwise(values)
    ), 'Range admission: every accepted positive step advances to a distinct double point'
    assert not observed['saveError'], (
        'Range save: a finite admitted grid cannot reach a zero-step saver candidate'
    )
    assert values == observed['reopened'], (
        'Range save: every grid point survives reopening exactly'
    )


@pytest.mark.parametrize('damage', ['csv', 'sidecar-json', 'sidecar-types'])
def test_damaged_retained_results_are_visible_and_cannot_be_replaced_by_start(accidents, damage):
    root, harness = accidents
    target = project(root / ('damaged-' + damage), fitted=True)
    csv = target / 'analysis/results.csv'
    if damage == 'csv':
        csv.write_text(csv.read_text().replace('10.126', 'XX.XXX'))
    elif damage == 'sidecar-json':
        (target / 'analysis/scan-run.json').write_text('{"template":')
    else:
        (target / 'analysis/scan-run.json').write_text(
            '{"template":17,"seconds":"unknown","outcome":[],"last":null}'
        )
    observed = harness.invoke('result-boundary', target)
    before = observed['before']
    assert before['lastError'] or before['unavailableReason'], (
        'Damaged results: opening a corrupt index/provenance or foreign dataset identity names '
        'its refusal instead of assuming a current legacy run'
    )
    assert not observed['run']['entered'] and observed['unchanged'], (
        'Damaged results: Start cannot silently take or replace invalid retained result files; '
        'Reset is the explicit recovery action'
    )


def test_foreign_folder_results_survive_open_and_unanswered_start(accidents):
    root, harness = accidents
    target = project(root / 'foreign-path')
    data = files(target)
    # A negative point without an uncertainty of its own is left out, which the run notes.
    pattern = target / 'experiments/d20_scan/all594687.dat'
    text = pattern.read_text()
    point = '25.0953           548.061      10.128'
    assert point in text, 'The fixture supplies the authored scan point'
    pattern.write_text(text.replace(point, '25.0953            -1.000       0.000', 1))
    produced = harness.invoke('run', target)
    assert produced['entered'] and produced['ended'] and produced['completed'] == len(data), (
        'The app produces a complete generation before the data link changes'
    )
    analysis = target / 'analysis'
    results = read_csv((analysis / 'results.csv').read_text())
    assert {row['file_path'] for row in results} == {
        f'experiments/d20_scan/{path.name}' for path in data
    }, 'The producing run records all the files of the original data folder'
    assert json.loads((analysis / 'scan-run.json').read_bytes())['last'] == 'scan', (
        'The retained generation includes the run record the app wrote'
    )
    assert any(
        Path(row['file_path']).name == pattern.name and int(row['negative_points']) > 0
        for row in read_csv((analysis / 'scan-notes.csv').read_text())
    ), 'The retained generation includes the app note for the authored negative point'

    shutil.copytree(target / 'experiments/d20_scan', target / 'foreign/d20_scan')
    link = analysis / 'analysis.edi'
    saved = link.read_text()
    link_tag = '_sequential_fit.data_dir'
    original_link = link_tag + ' experiments/d20_scan'
    assert original_link in saved, (
        'The project initially names the folder that produced the retained files'
    )
    link.write_text(saved.replace(original_link, link_tag + ' foreign/d20_scan', 1))

    observed = harness.invoke('result-path-boundary', target, 'start')
    assert not (observed['lastError'] or observed['unavailableReason'] or observed['refused']), (
        'ADR-0069: opening results from a different folder does not report an error'
    )
    assert observed['datasets'] == len(data), 'The relocated scan has all three input datasets'
    assert observed['fitted'] == 0 and not observed['outcome'], (
        'ADR-0069: the new folder inherits neither fitted datasets nor the old run outcome'
    )
    assert observed['unchangedOnOpen'], (
        'ADR-0069: opening preserves the names and bytes of the complete retained file set'
    )
    assert observed['questions'] == ['statusBar.fit.againDialog'], (
        'ADR-0149: Start asks once before replacing the earlier results'
    )
    assert not observed['entered'] and observed['unchangedWhileAsked'], (
        'ADR-0149: while the question is unanswered the worker stays idle and every file is kept'
    )


def test_results_with_a_later_row_from_another_folder_are_refused(accidents):
    root, harness = accidents
    target = project(root / 'mixed-result-paths', fitted=True)
    csv = target / 'analysis/results.csv'
    rows = read_csv(csv.read_text())
    foreign_path = 'foreign/d20_scan/' + Path(rows[1]['file_path']).name
    rows[1]['file_path'] = foreign_path
    csv.write_text(csv_text(rows))

    observed = harness.invoke('result-path-boundary', target)
    assert observed['refused'] and foreign_path in (
        observed['lastError'] + observed['unavailableReason']
    ), 'Mixed results: the refusal names the full path of the later row from another folder'


def test_an_externally_changed_indexed_row_never_becomes_a_template_value(accidents):
    root, harness = accidents
    observed = harness.invoke('indexed-edit', project(root / 'indexed-edit', fitted=True))
    assert observed['error'] or observed['patternError'] or observed['value'] == 10.126, (
        'Changed indexed row: selection retains validated immutable bytes or reports its changed '
        'invalid number; it never silently presents a fallback template value as a fitted result'
    )


def test_changing_the_iteration_limit_cannot_reclassify_a_retained_result(accidents):
    root, harness = accidents
    observed = harness.invoke('outcome-settings', project(root / 'outcome-settings', fitted=True))
    assert observed['unchanged'], (
        'Retained outcome witness: the fit-setting edit does not refit rows'
    )
    assert [row['fitOutcome'] for row in observed['before']] == [
        row['fitOutcome'] for row in observed['after']
    ], (
        "Retained outcomes: changing today's iteration cap cannot change an earlier "
        'producing reason'
    )


def test_opening_a_fitted_scan_keeps_unselected_payload_reads_lazy(accidents):
    root, harness = accidents
    target = project(root / 'lazy-open', fitted=True, count=9)
    observed = harness.invoke('result-boundary', target, observe=True)
    allowed = {str(path.resolve()) for path in files(target)[:5]}
    reads = []
    for record in observed['trace']:
        columns = record.split('\t')
        if columns[0].startswith(('open', 'fopen', 'freopen')) and len(columns) > 1:
            path = Path(columns[1])
            if path.suffix == '.dat' and path.parent == target / 'experiments/d20_scan':
                reads.append(str(path.resolve()))
    assert reads, (
        'Lazy open witness: the observer reaches an actual selected measured payload read'
    )
    assert str(files(target)[0].resolve()) in reads, (
        'Lazy open witness: the observer reaches the actual initially shown dataset address'
    )
    assert set(reads) <= allowed, (
        'Lazy scan opening: digesting/reopening retained results cannot read unselected dataset '
        'payloads beyond the shown dataset and four upcoming resource addresses'
    )


@pytest.mark.parametrize('count', [5000, 5001, 20001])
def test_evolution_rebuild_keeps_whole_range_extrema_and_original_dataset_values(accidents, count):
    root, harness = accidents
    target = scale_project(harness, root / f'column-{count}', count)
    projection_csv(target, count)
    observed = harness.invoke('evolution', target)
    listed = parameter_columns(observed['columns'])
    columns = {column['name']: column for column in listed}
    assert len(listed) == len(columns) == 2 and set(columns) == {
        'cosio.cell.length_a',
        'd20.background.1.intensity',
    }, 'Evolution rebuild: list all free model parameters once and exclude CSV metadata'
    assert all(
        not axis['points'] and axis['count'] == 0
        for axis in columns['d20.background.1.intensity']['axes']
    ), 'Evolution rebuild: an unrecorded free parameter must have no fabricated points'
    assert [column['name'] for column in listed] == [
        'cosio.cell.length_a',
        'd20.background.1.intensity',
    ], 'Evolution rebuild: parameters follow the order of the Analysis table (ADR-0017)'
    points = next(
        axis['points'] for axis in columns['cosio.cell.length_a']['axes'] if axis['mode'] == 1
    )
    indexed = {round(point[0]) - 1: point for point in points}
    assert 0 < len(points) <= 5000, 'Evolution rebuild: retain a bounded nonempty drawn column'
    assert len(indexed) == len(points), 'Evolution rebuild: each drawn dataset occurs once'
    for index, point in indexed.items():
        value = 10.125 + ((index * 37) % 1001) / 100000
        error = 0.000125 + (index % 7) / 1000000
        assert point == pytest.approx([index + 1, value, value - error, value + error]), (
            'Evolution rebuild: dataset identity, value and error endpoints equal the '
            'independent closed-form CSV cells'
        )
    if count <= 5000:
        assert set(indexed) == set(range(count)), (
            'Evolution rebuild: retain every small-column point'
        )
    else:
        # Labelled regression pin: IEEE double uniform buckets over the WHOLE x range.
        # Scientific values remain independent closed forms; an incremental local-range
        # partition fails this witness.
        buckets = {}
        for index in range(count):
            bucket = min(2499, int(index / (count - 1) * 2500))
            buckets.setdefault(bucket, []).append(index)
        for candidates in buckets.values():
            minimum = min(candidates, key=lambda index: (index * 37) % 1001)
            maximum = max(candidates, key=lambda index: (index * 37) % 1001)
            assert {minimum, maximum} <= set(indexed), (
                'Evolution rebuild: preserve the independent minimum and maximum of every '
                'whole-range regression bucket even across the streaming threshold'
            )


def observe(accidents, route, change, access):
    root, harness = accidents
    target = project(root / f'{route}-{change}-{access}', fitted=True)
    names = [path.name for path in files(target)]
    observed = harness.invoke('row-generation', target, route, change, access, deadline=120)
    assert observed.get('checkedContainers'), (
        'Scan row lifetime: the native observer must check logical vector bounds, '
        'including erased elements whose storage remains allocated'
    )
    assert observed['settled'], (
        'Scan row lifetime: the actual save, Undo or template replacement must settle '
        'before final rows are judged'
    )
    assert not observed.get('error') or (
        route == 'rule-undo' and change == 'empty' and names[0] in observed['error']
    ), (
        'Scan row lifetime: only Undo in a now-empty scan may report '
        'a missing authored-file diagnostic; notification reads must still be safe'
    )
    assert [row['file'] for row in observed['before']] == names, (
        'Scan row lifetime: the starting table must show all three independently authored files'
    )
    return observed, names


def check_notifications(observed, names, expected):
    for event in observed['notifications']:
        assert len(event['rows']) == event['count'], (
            'Scan row lifetime: the observer must read every valid row during each notification'
        )
        for row in event['rows']:
            index = row['row']
            allowed = {''}
            if index < len(names):
                allowed.add(names[index])
            if index < len(expected):
                allowed.add(expected[index])
            assert row['file'] in allowed, (
                'Scan row lifetime: notification reads must return an identified old/new '
                'file or a defined empty value, never unrelated or destroyed storage'
            )
            assert row['experimentName'] in {'', 'd20'}, (
                'Scan row lifetime: notification reads must use a live template QObject '
                'or a defined empty value'
            )


@pytest.mark.parametrize('route', ['save', 'save-as', 'rule-undo', 'reopen'])
@pytest.mark.parametrize('change', ['shrink', 'empty', 'grow', 'same'])
@pytest.mark.parametrize('access', ['get', 'data'])
def test_relisted_scan_rows_remain_readable_during_notifications(accidents, route, change, access):
    observed, names = observe(accidents, route, change, access)
    expected = {
        'shrink': names[:2],
        'empty': ['d20.edi'],
        'grow': [*names, 'zz-added.dat'],
        'same': [*names[:2], 'zz-replacement.dat'],
    }[change]
    check_notifications(observed, names, expected)
    assert [row['file'] for row in observed['after']] == expected, (
        'Scan row lifetime: the final table must reflect the actual new file list; '
        'an empty scan falls back to its one ordinary template experiment'
    )
    assert observed['scan'] == (change != 'empty'), (
        'Scan row lifetime: scan admission must follow whether any files remain'
    )
    events = observed['notifications']
    if change in {'shrink', 'empty'}:
        removals = [event for event in events if event['signal'] == 'removing']
        assert removals and removals[0]['last'] == 2 and removals[0]['count'] == 3, (
            'Scan row lifetime: exercise rowsAboutToBeRemoved while the old last row is valid'
        )
        assert removals[0]['rows'][2]['file'] in {'', names[2]}, (
            'Scan row lifetime: the disappearing last file must read as its old name '
            'or a defined empty value inside rowsAboutToBeRemoved'
        )
    elif change == 'grow':
        assert any(event['signal'] == 'inserted' and event['count'] == 4 for event in events), (
            'Scan row lifetime: growth must exercise reads inside real insertion notifications'
        )
    else:
        assert any(event['signal'] == 'changed' for event in events), (
            'Scan row lifetime: same-sized re-listing must publish and expose the changed file'
        )
    if route == 'reopen':
        assert [row['file'] for row in observed['reopened']] == expected, (
            'Scan row lifetime: reopening must preserve the re-listed table '
            'and its file identities'
        )


@pytest.mark.parametrize('access', ['get', 'data'])
def test_template_replacement_keeps_notification_rows_and_qobjects_readable(accidents, access):
    observed, names = observe(accidents, 'replace', 'template', access)
    check_notifications(observed, names, names)
    assert observed['replaced'], (
        'Scan row lifetime: the control must destroy the old template QObject '
        'and install its successor'
    )
    assert observed['notifications'] and [row['file'] for row in observed['after']] == names, (
        'Scan row lifetime: structural template replacement must retain every dataset identity '
        'through its notification reads'
    )
    assert all(row['experimentName'] == 'd20' for row in observed['after']), (
        'Scan row lifetime: final dataset rows must point to the live replacement template'
    )
