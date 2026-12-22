"""A transport or receipt refusal cannot gain credit from an earlier download."""

import subprocess

from tests.fixtures.e09_t75_archive_take import NAME, archive_take, calls, take_command


def test_archive_take_refuses_an_exhausted_transport_with_existing_bytes(tmp_path):
    _, env = archive_take(tmp_path)
    command = take_command(tmp_path / 'archives')
    control = subprocess.run(command, env=env, capture_output=True, check=False, timeout=8)
    assert control.returncode == 0, 'The same destination must begin with a verified archive'
    (tmp_path / 'calls').unlink()
    (tmp_path / 'mode').write_text('interrupted')
    result = subprocess.run(command, env=env, capture_output=True, check=False, timeout=8)
    assert len([call for call in calls(tmp_path) if call[:2] == ['run', 'download']]) == 3, (
        'The consumer must reach and exhaust the bounded download attempts'
    )
    assert result.returncode != 0 and b'download interrupted' in result.stderr, (
        'A failed transport must be reported even when the destination already existed'
    )
    assert b'from run' not in result.stdout, 'A refused transport cannot publish an SDK receipt'


def test_archive_take_checks_downloaded_bytes_before_reporting_success(tmp_path):
    producer, env = archive_take(tmp_path)
    command = take_command(tmp_path / 'archives')
    control = subprocess.run(command, env=env, capture_output=True, check=False, timeout=8)
    assert control.returncode == 0, 'The independently authored producer record must validate'
    with (producer / NAME).open('ab') as archive:
        archive.write(b'bytes that are absent from the producer checksum')
    result = subprocess.run(command, env=env, capture_output=True, check=False, timeout=8)
    assert result.returncode != 0 and b'checksum file' in result.stderr, (
        'A successful transport cannot override a mismatch in the downloaded bytes'
    )
    assert b'from run' not in result.stdout, 'Only a verified download earns a run receipt'
