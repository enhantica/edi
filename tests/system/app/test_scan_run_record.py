"""A side-file write cannot replace the last run who actually fitted a dataset."""

import csv
import json
import math
import shutil
import stat
import subprocess
import time
from pathlib import Path

import pytest

from tests.system.app.test_release_application_behavior import (
    ROOT,
    release_case_invocation,
    run_release_case,
)

FIXTURE = Path(__file__).resolve().parents[2] / 'fixtures/correlations/scan-sequential'


def file_rows(path):
    with path.open(newline='') as source:
        return list(csv.DictReader(source))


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
    command, env = release_case_invocation(
        tmp_path, 'scan_run_record', 'ScanRunRecord', 'test_start_fresh_after_the_fit'
    )
    ready = tmp_path / 'interrupt-ready'
    output = tmp_path / 'interrupted.log'
    with (
        output.open('w') as log,
        subprocess.Popen(command, env=env, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT) as app,
    ):
        deadline = time.monotonic() + 35
        while not ready.exists() and app.poll() is None and time.monotonic() < deadline:
            time.sleep(0.005)
        try:
            assert ready.exists() and app.poll() is None, (
                f'The first file is skipped and the second fit starts in the live app:\n'
                f'{output.read_text()}'
            )
        finally:
            if app.poll() is None:
                app.kill()
            app.wait(timeout=10)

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
