"""A transport or receipt refusal cannot gain credit from an earlier download."""

import subprocess

from tests.fixtures.e09_t75_archive_take import NAME, archive_take, calls, take_command


def test_archive_take_refuses_an_exhausted_transport_with_existing_bytes(tmp_path):
    _, env = archive_take(tmp_path)
    destination = tmp_path / 'archives'
    command = take_command(destination)
    control = subprocess.run(command, env=env, capture_output=True, check=False, timeout=8)
    assert control.returncode == 0, 'The same destination must begin with a verified archive'
    archive = destination / 'linux-64' / NAME
    prior = archive.read_bytes()
    (tmp_path / 'calls').unlink()
    (tmp_path / 'mode').write_text('interrupted')
    result = subprocess.run(command, env=env, capture_output=True, check=False, timeout=8)
    downloads = [call for call in calls(tmp_path) if call.startswith('releases/assets/')]
    assert len(downloads) == 6 and len(set(downloads[-4:])) == 1, (
        'The consumer must reach and exhaust the bounded download attempts'
    )
    assert result.returncode != 0 and b'download interrupted' in result.stderr, (
        'A failed transport must be reported even when the destination already existed'
    )
    assert b'built by run' not in result.stdout, (
        'A refused transport cannot publish an SDK receipt'
    )
    assert archive.read_bytes() == prior and not list(destination.glob('.taking-*')), (
        'An exhausted download leaves the prior verified archive and removes its staging files'
    )


def test_archive_take_checks_downloaded_bytes_before_reporting_success(tmp_path):
    producer, env = archive_take(tmp_path)
    command = take_command(tmp_path / 'archives')
    control = subprocess.run(command, env=env, capture_output=True, check=False, timeout=8)
    assert control.returncode == 0, 'The independently authored producer record must validate'
    (producer / f'{NAME}.sha256').write_text(f'{"0" * 64}  {NAME}\n')
    (tmp_path / 'mode').write_text('changed-checksum')
    result = subprocess.run(command, env=env, capture_output=True, check=False, timeout=8)
    assert result.returncode != 0 and b'checksum file' in result.stderr, (
        'A successful transport cannot override a mismatch in the downloaded bytes'
    )
    assert b'built by run' not in result.stdout, 'Only a verified download earns a run receipt'
