"""Scan results belong to the run that wrote the fitted rows."""

import csv
import json
import math
import os
import shutil
import signal
import stat
import subprocess
import sys
import time
from pathlib import Path

import pytest

from tests.system.app.test_release_application_behavior import (
    ROOT,
    release_case_invocation,
    run_release_case,
)

FIXTURE = Path(__file__).resolve().parents[2] / 'fixtures/correlations/scan-sequential'
POINTS = ('p1', 'p2')
BANKS = ('bank', 'other')
SEEDS = {'p1': {'bank': 4.25, 'other': 5.25}, 'p2': {'bank': 4.5, 'other': 5.5}}
COEFFICIENT = 'background.base.coef'
INTENSITIES = ('results_intensities.csv', 'results_intensity_counts.csv')
RESULT_FILES = (
    'results.csv',
    'results_experiments.csv',
    *INTENSITIES,
    'results-provenance.csv',
    'scan-notes.csv',
    'scan-run.json',
)


def file_rows(path):
    with path.open(newline='') as source:
        return list(csv.DictReader(source))


def run_scan_case(tmp_path, case):
    run_release_case(tmp_path, 'scan_run_record', 'ScanRunRecord', case)


def kill_scan_app(tmp_path, case, receipt):
    command, env = release_case_invocation(tmp_path, 'scan_run_record', 'ScanRunRecord', case)
    ready = tmp_path / receipt
    output = tmp_path / 'interrupted.log'
    with (
        output.open('w') as log,
        subprocess.Popen(command, env=env, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT) as app,
    ):
        deadline = time.monotonic() + 40
        witness = None
        try:
            while app.poll() is None and time.monotonic() < deadline:
                try:
                    text = ready.read_text()
                    witness = json.loads(text) if ready.suffix == '.json' else text
                except (FileNotFoundError, json.JSONDecodeError):
                    pass
                if witness:
                    break
                time.sleep(0.005)
            assert witness and app.poll() is None, (
                'The live app reached the requested scan interruption boundary:\n'
                f'{output.read_text()}'
            )
            if isinstance(witness, dict):
                assert int(witness['pid']) == app.pid, (
                    'The process to kill owns the scan and its window'
                )
        finally:
            if app.poll() is None:
                app.kill()
            app.wait(timeout=10)
        if os.name == 'posix':
            assert app.returncode == -signal.SIGKILL, (
                'The app died by SIGKILL without closing the project'
            )
        else:
            assert app.returncode != 0, 'The live app was terminated without closing the project'
    return witness


def assert_continued_record(record, previous, observed):
    current = json.loads(record.read_bytes())
    assert current['template'] == previous['template'], (
        'Continue fits the second file on the same recorded template'
    )
    assert (current['last'], current['outcome']) == ('scan', ''), (
        'A complete scan Continue clears the earlier Stopped outcome'
    )
    extra = current['seconds'] - previous['seconds']
    assert math.isfinite(extra) and 0 < extra <= observed['elapsed'] + 0.1, (
        'Continue adds its own positive fitting time to the independently authored prior duration'
    )


def test_side_files_without_a_fit_row_keep_the_last_scan_record(tmp_path):
    # ADR-0017 §19: a scan that neither fitted nor skipped a dataset leaves the previous record.
    project = tmp_path / 'project'
    shutil.copytree(FIXTURE, project)
    structure = project / 'structures/phase.edi'
    structure.write_text(
        structure.read_text().replace(
            '_edi.schema_version 3\n', '_edi.schema_version 3\n_structure.calc_method le_bail\n'
        )
    )
    pending = project / 'experiments/scan/02.xy'
    second_pattern = pending.read_bytes()
    pending.unlink()

    def run(case):
        run_release_case(tmp_path, 'scan_run_record', 'ScanRunRecord', case)

    run('test_record_first_result')
    output = project / 'analysis'
    results = output / 'results.csv'
    record = output / 'scan-run.json'
    old_results = results.read_bytes()
    old_state = json.loads(record.read_bytes())
    assert old_state['last'] == 'scan' and old_state['template'] and 'outcome' in old_state, (
        'The existing row has a recorded scan template and outcome'
    )
    assert isinstance(old_state['seconds'], (float, int)) and old_state['seconds'] >= 0, (
        'The existing run owns its recorded time'
    )
    assert len(file_rows(results)) == 1, 'Only the first measurement has a completed results row'
    old_side_files = {
        file: file.read_bytes()
        for file in (
            output / 'results_intensities.csv',
            output / 'results_intensity_counts.csv',
        )
    }

    # A previous Stop after the first row owned a distinguishable duration on this same template.
    old_state.update(outcome='stopped', seconds=123.25)
    old_record = (json.dumps(old_state, indent=4) + '\n').encode()
    record.write_bytes(old_record)
    pending.write_bytes(second_pattern)
    mode = stat.S_IMODE(results.stat().st_mode)
    results.chmod(mode & ~(stat.S_IWUSR | stat.S_IWGRP | stat.S_IWOTH))
    try:
        with pytest.raises(PermissionError), results.open('ab'):
            pass
        run('test_refused_append_takes_no_result')
    finally:
        results.chmod(mode)

    assert results.read_bytes() == old_results, (
        'The unwritable results file keeps just the old row'
    )
    for side_file, prior in old_side_files.items():
        after = side_file.read_bytes()
        assert prior and after.startswith(prior) and b'02.xy' in after[len(prior) :], (
            f'{side_file.name} received the new intensity output before the row was refused'
        )
    held_record = record.read_bytes()
    # Give the writable control the earlier record even after a bad write.
    record.write_bytes(old_record)
    run('test_writable_append_takes_the_new_result')
    assert [row['file_path'] for row in file_rows(results)] == [
        'experiments/scan/01.xy',
        'experiments/scan/02.xy',
    ], 'Restoring write access completes both authored datasets without a duplicate row'
    assert_continued_record(
        record, old_state, json.loads((tmp_path / 'continue.json').read_bytes())
    )
    assert held_record == old_record, (
        'Side files alone cannot change the previous run identity, outcome or time'
    )


def test_fresh_scan_crash_after_a_skip_restores_the_previous_run(tmp_path):
    # ADR-0017 §19: a new scan that ends before its first fit gives the earlier results back.
    project = tmp_path / 'project'
    shutil.copytree(FIXTURE, project)
    run_release_case(tmp_path, 'scan_run_record', 'ScanRunRecord', 'test_record_both_results')
    analysis = project / 'analysis'
    prior = {
        file.name: file.read_bytes()
        for file in analysis.iterdir()
        if file.suffix == '.csv' or file.name == 'scan-run.json'
    }
    assert len(file_rows(analysis / 'results.csv')) == 2, (
        'The previous run fitted both real datasets'
    )
    assert json.loads(prior['scan-run.json'])['template'], 'The previous run owns a saved template'

    inputs = project / 'experiments/scan'
    (inputs / '01.xy').write_text(''.join(f'{x} 0\n' for x in range(40, 73, 4)))
    kill_scan_app(tmp_path, 'test_start_fresh_after_the_fit', 'interrupt-ready')

    notes = file_rows(analysis / 'scan-notes.csv')
    assert [(row['file_path'], row['skipped_dataset']) for row in notes] == [
        ('experiments/scan/01.xy', 'True')
    ], 'The interrupted run published only the skip for its first dataset'
    results = analysis / 'results.csv'
    assert not results.exists() or not file_rows(results), (
        'The program was killed before the second dataset published any fitted row'
    )
    run_release_case(tmp_path, 'scan_run_record', 'ScanRunRecord', 'test_reopen_interrupted_scan')
    fitted = json.loads((tmp_path / 'reopened.json').read_bytes())['fitted']
    absent_or_changed = [
        name
        for name, old in prior.items()
        if not (analysis / name).is_file() or (analysis / name).read_bytes() != old
    ]
    assert fitted == 2 and not absent_or_changed, (
        f'Reopening shows both earlier fits and restores their prior results and record '
        f'byte for byte. Visible fits: {fitted}. Missing or changed files: {absent_or_changed}'
    )


def scan_result_bytes(directory):
    return {
        name: (directory / name).read_bytes()
        for name in RESULT_FILES
        if (directory / name).exists()
    }


def assert_result_bytes(directory, expected):
    actual = scan_result_bytes(directory)
    differences = [name for name in RESULT_FILES if actual.get(name) != expected.get(name)]
    assert not differences, (
        f'Every live result file, including its presence, agrees byte for byte: {differences}'
    )


def matching_copies(project, content):
    # Locate a recoverable payload by its bytes. Tests neither parse a recovery manifest
    # nor assume the storage path or the names inside it.
    live = project / 'analysis'
    return [
        path
        for path in project.rglob('*')
        if path.is_file()
        and path.parent != live
        and path.stat().st_size == len(content)
        and path.read_bytes() == content
    ]


def reopen_scan(tmp_path, *, legacy=None):
    receipt = tmp_path / 'reopened.json'
    receipt.unlink(missing_ok=True)
    case = 'test_reopen_interrupted_scan'
    if legacy is None:
        run_scan_case(tmp_path, case)
    else:
        command, env = release_case_invocation(tmp_path, 'scan_run_record', 'ScanRunRecord', case)
        command[0] = legacy
        result = subprocess.run(
            command, env=env, cwd=ROOT, capture_output=True, text=True, check=False, timeout=60
        )
        output = result.stdout + result.stderr
        assert result.returncode == 0 and f'ScanRunRecord::{case}(' in output, (
            f'The 26.21 program really opened the working project:\n{output}'
        )
        assert any(
            f'built at {revision}\n' in output
            for revision in (
                '65e5ca1c264ffa0f6ccdcefbaaf0ebd8ed1b9952',
                'b75a9cf30cc057526469c53ff1d39e499eaf1438',
            )
        ), 'The older runner is from the 26.21 release tree'
    return json.loads(receipt.read_bytes())['fitted']


def assert_joint_rows(analysis, points):
    point_rows = file_rows(analysis / 'results.csv')
    assert [row['point'] for row in point_rows] == list(points), (
        'The point results contain exactly the expected complete points in scan order'
    )
    expected_banks = {(point, bank) for point in points for bank in BANKS}
    banks = file_rows(analysis / 'results_experiments.csv')
    assert (
        len(banks) == len(expected_banks)
        and {(row['point'], row['experiment']) for row in banks} == expected_banks
    ), 'Each complete point has exactly one result per bank'
    counts = file_rows(analysis / INTENSITIES[1])
    assert (
        len(counts) == len(expected_banks)
        and {(row['point'], row['experiment']) for row in counts} == expected_banks
    ), 'Each complete point has exactly one extraction count per bank'
    intensities = file_rows(analysis / INTENSITIES[0])
    for row in counts:
        key = (row['point'], row['experiment'], row['structure'])
        actual = sum(
            (item['point'], item['experiment'], item['structure']) == key for item in intensities
        )
        assert actual == int(row['rows']) and actual > 0, (
            f'{key} keeps all its real extracted intensities'
        )
    assert len(intensities) == sum(int(row['rows']) for row in counts), (
        'No extraction rows belong to an incomplete or older point'
    )


def fit_two_extracting_points(tmp_path):
    project = tmp_path / 'project'
    shutil.copytree(FIXTURE, project)
    structure = project / 'structures/phase.edi'
    structure.write_text(structure.read_text() + '\n_structure.calc_method le_bail\n')
    experiment = project / 'experiments/bank.edi'
    (experiment.parent / 'other.edi').write_text(
        experiment.read_text().replace('data_bank\n', 'data_other\n', 1)
    )
    scan = experiment.parent / 'scan'
    for index, key in enumerate(POINTS, 1):
        source = scan / f'{index:02}.xy'
        source.rename(scan / f'{key}_a.xy')
        (scan / f'{key}_b.xy').write_text((scan / f'{key}_a.xy').read_text())

    analysis = project / 'analysis'
    settings = analysis / 'analysis.edi'
    settings.write_text(
        settings.read_text().replace('_sequential_fit.file_pattern *.xy\n', '')
        + '\n_sequential_fit.parallel_fits 1\n'
        + 'loop_\n_joint_fit.experiment_id\n_joint_fit.weight\nbank 1\nother 1\n'
        + 'loop_\n_sequential_fit_experiment.experiment_id\n'
        + '_sequential_fit_experiment.file_pattern\n'
        + 'bank "*_a.xy"\nother "*_b.xy"\n'
    )
    run_scan_case(tmp_path, 'test_record_both_results')
    assert_joint_rows(analysis, POINTS)
    record = json.loads((analysis / 'scan-run.json').read_bytes())
    assert record['last'] == 'scan' and record['template'] and not record['outcome'], (
        'The original completed pass owns a successful scan record'
    )

    # Distinct known starts prevent sharing a seed across points or across banks.
    bank_table = analysis / 'results_experiments.csv'
    with bank_table.open(newline='') as source:
        reader = csv.DictReader(source)
        fields, rows = reader.fieldnames, list(reader)
    assert fields and COEFFICIENT in fields, (
        'The old bank rows carry the authored background coefficient'
    )
    for row in rows:
        row[COEFFICIENT] = str(SEEDS[row['point']][row['experiment']])
    with bank_table.open('w', newline='') as target:
        writer = csv.DictWriter(target, fieldnames=fields, lineterminator='\n')
        writer.writeheader()
        writer.writerows(rows)
    return analysis


@pytest.mark.parametrize(
    'after_first', [False, True], ids=['before-first-row', 'after-row-before-delivery']
)
def test_killing_a_repeated_complete_scan_keeps_the_right_results(tmp_path, after_first):
    analysis = fit_two_extracting_points(tmp_path)
    prior = scan_result_bytes(analysis)
    stage = 'after_first' if after_first else 'before_first'
    witness = kill_scan_app(tmp_path, f'test_repeat_{stage}_row', 'interruption.json')
    assert witness['afterFirstRow'] is after_first and witness['delivered'] == 0, (
        'The worker reached the intended boundary without handing a new fitted row to the window'
    )
    started = POINTS if after_first else POINTS[:1]
    assert set(witness['starts']) == set(started), (
        'The native worker started exactly the held points'
    )
    for point in started:
        starts = {item['name']: item['value'] for item in witness['starts'][point]}
        for bank, seed in SEEDS[point].items():
            assert starts.get(f'{bank}.{COEFFICIENT}') == pytest.approx(seed, abs=1e-12), (
                f'Point {point} starts bank {bank} from its own earlier row'
            )

    live = scan_result_bytes(analysis)
    if after_first:
        assert_joint_rows(analysis, POINTS[:1])
        assert live['results.csv'] != prior['results.csv'], (
            'The worker already wrote one new complete row'
        )
    else:
        for name in ('results.csv', 'results_experiments.csv', *INTENSITIES):
            assert name not in live or not file_rows(analysis / name), (
                f'The worker wrote no new result rows before the first point fit: {name}'
            )
    assert live.get('scan-run.json') == prior['scan-run.json'], (
        'The terminated pass has not published a replacement run record'
    )

    assert reopen_scan(tmp_path) == (1 if after_first else 2), (
        'Reopening shows the first new fit if complete, otherwise both prior fits'
    )
    assert_result_bytes(analysis, live if after_first else prior)

    run_scan_case(tmp_path, 'test_reset_recovered_scan')
    assert_result_bytes(analysis, {})
    assert reopen_scan(tmp_path) == 0, 'Reset fits remains empty after reopening the project again'
    assert_result_bytes(analysis, {})


@pytest.mark.parametrize('route', ['after-reset', 'recoverable-copy'])
def test_26_21_open_keeps_scan_recovery_safe(tmp_path, route):
    legacy = os.environ.get('EDI_SCAN_LEGACY_RUNNER')
    if not legacy:
        pytest.skip('Set EDI_SCAN_LEGACY_RUNNER to the released 26.21 Qt application runner')
    analysis = fit_two_extracting_points(tmp_path)
    project = analysis.parent
    prior = scan_result_bytes(analysis)
    after_reset = route == 'after-reset'
    case = 'test_repeat_after_first_row' if after_reset else 'test_repeat_before_first_row'
    kill_scan_app(tmp_path, case, 'interruption.json')

    if after_reset:
        assert reopen_scan(tmp_path) == 1, 'The completed point is visible before Reset fits'
        run_scan_case(tmp_path, 'test_reset_recovered_scan')
        assert_result_bytes(analysis, {})
        assert matching_copies(project, prior['results.csv']), (
            'The earlier report is still available beside the reset project'
        )

    live = scan_result_bytes(analysis)
    assert reopen_scan(tmp_path, legacy=legacy) == 0, '26.21 opens with no earlier rows restored'
    assert_result_bytes(analysis, live)
    if after_reset:
        for content in prior.values():
            assert matching_copies(project, content), '26.21 leaves each earlier report available'
        assert reopen_scan(tmp_path) == 0, 'The reset scan also stays empty in new Edi'
        assert_result_bytes(analysis, {})
    else:
        assert reopen_scan(tmp_path) == 2, (
            'Both fits can still be recovered after opening in 26.21'
        )
        assert_result_bytes(analysis, prior)


@pytest.mark.parametrize('companion', ['results_experiments.csv', 'scan-run.json'])
def test_same_point_file_does_not_replace_a_newer_companion(tmp_path, companion):
    analysis = fit_two_extracting_points(tmp_path)
    prior = scan_result_bytes(analysis)
    kill_scan_app(tmp_path, 'test_repeat_before_first_row', 'interruption.json')
    # A synced folder can get the complete live CSVs, followed by a newer companion.
    for name, old in prior.items():
        (analysis / name).write_bytes(old)
    newer = analysis / companion
    if newer.suffix == '.json':
        record = json.loads(newer.read_bytes())
        record['seconds'] = 312.25
        newer.write_text(json.dumps(record) + '\n')
    else:
        with newer.open(newline='') as source:
            reader = csv.DictReader(source)
            fields, rows = reader.fieldnames, list(reader)
        rows[0][COEFFICIENT] = '6.75'
        with newer.open('w', newline='') as target:
            writer = csv.DictWriter(target, fieldnames=fields, lineterminator='\n')
            writer.writeheader()
            writer.writerows(rows)
    live = scan_result_bytes(analysis)
    assert live['results.csv'] == prior['results.csv'] and live[companion] != prior[companion], (
        'The primary CSV is byte-identical and exactly the selected companion has changed'
    )
    assert reopen_scan(tmp_path) == 2, 'The existing two points remain fitted'
    assert_result_bytes(analysis, live)


def test_an_incomplete_scan_copy_is_not_restored(tmp_path):
    analysis = fit_two_extracting_points(tmp_path)
    prior = scan_result_bytes(analysis)
    kill_scan_app(tmp_path, 'test_repeat_before_first_row', 'interruption.json')
    bank_copies = matching_copies(analysis.parent, prior['results_experiments.csv'])
    assert len(bank_copies) == 1, 'A separate payload holds the earlier bank table'
    bank_copies[0].unlink()
    live = scan_result_bytes(analysis)
    assert reopen_scan(tmp_path) == 0, 'An incomplete copy cannot bring back any fitted point'
    assert_result_bytes(analysis, live)


@pytest.mark.skipif(sys.platform != 'linux', reason='A size-limited private tmpfs needs Linux')
def test_a_full_results_copy_volume_refuses_the_repeat_without_changes(tmp_path):
    bwrap = shutil.which('bwrap')
    if not bwrap:
        pytest.skip('Bubblewrap is needed to mount a private size-limited tmpfs')

    analysis = fit_two_extracting_points(tmp_path)
    seed = tmp_path / 'analysis-input'
    shutil.copytree(analysis, seed, ignore=shutil.ignore_patterns('.*'))
    command, env = release_case_invocation(
        tmp_path, 'scan_run_record', 'ScanRunRecord', 'test_full_volume_refuses_repeat'
    )
    namespace = [
        bwrap,
        '--unshare-user',
        '--unshare-net',
        '--die-with-parent',
        '--ro-bind',
        '/',
        '/',
        '--bind',
        str(tmp_path),
        str(tmp_path),
        '--size',
        str(1024 * 1024),
        '--tmpfs',
        str(analysis),
    ]
    # Leave room for bookkeeping, but not the complete copy. The whole analysis
    # directory is on the limited volume, wherever the recovery code puts its copy.
    # Physically fill tmpfs rather than using a sparse file or substituting a write failure.
    fill_and_start = """
import os
import shutil
import subprocess
import sys
from pathlib import Path

root = Path(sys.argv[1])
shutil.copytree(sys.argv[2], root, dirs_exist_ok=True)
def files():
    return {path.name: path.read_bytes() for path in root.iterdir()
            if path.is_file() and not path.name.startswith(".")}
prior = files()
space = os.statvfs(root)
block = space.f_frsize
assert 2 < space.f_bavail <= space.f_blocks <= 1024 * 1024 // block, "Expected a 1 MiB tmpfs"
with (root / ".fill").open("wb") as fill:
    for _ in range(space.f_bavail - 4):
        fill.write(bytes(block))
assert os.statvfs(root).f_bavail == 4, "The private volume has room for only four blocks"
print("Limited copy volume ready", flush=True)
run = subprocess.run(sys.argv[3:], check=False)
assert files() == prior, "Every live analysis file on the limited volume is byte-identical"
sys.exit(run.returncode)
"""
    prior = {
        file.relative_to(analysis.parent): file.read_bytes()
        for file in analysis.parent.rglob('*')
        if file.is_file()
        and all(not part.startswith('.') for part in file.relative_to(analysis.parent).parts)
    }
    result = subprocess.run(
        [*namespace, sys.executable, '-c', fill_and_start, str(analysis), str(seed), *command],
        env={**env, 'LC_ALL': 'C'},
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=False,
        timeout=120,
    )
    output = result.stdout + result.stderr
    if 'Limited copy volume ready' not in output and any(
        text in output
        for text in (
            'No permissions to create a new namespace',
            'unshare failed: Operation not permitted',
            'Unknown option --size',
        )
    ):
        pytest.skip(f'The test host cannot create the required limited tmpfs: {output.strip()}')
    assert result.returncode == 0 and 'Limited copy volume ready' in output, (
        f'The real fit refuses on the proven small volume:\n{output}'
    )
    assert 'PASS' in output and 'ScanRunRecord::test_full_volume_refuses_repeat(' in output, (
        'The application exercised the real repeat refusal'
    )
    after = {
        file.relative_to(analysis.parent): file.read_bytes()
        for file in analysis.parent.rglob('*')
        if file.is_file()
        and all(not part.startswith('.') for part in file.relative_to(analysis.parent).parts)
    }
    assert after == prior, 'The full-volume refusal changes no live project or result file'
