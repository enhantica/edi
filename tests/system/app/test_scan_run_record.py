"""A side-file write cannot replace the last run who actually fitted a dataset."""

import csv
import json
import math
import shutil
import stat
from pathlib import Path

import pytest

from tests.system.app.test_release_application_behavior import run_release_case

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
