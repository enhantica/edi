"""A current SDK download can recover after a partial transport failure."""

import subprocess

from tests.fixtures.e09_t75_archive_take import NAME, PLATFORM, archive_take, calls, take_command


def test_archive_take_retries_an_interrupted_download(tmp_path):
    producer, env = archive_take(tmp_path)
    (tmp_path / 'mode').write_text('interrupted-once')
    destination = tmp_path / 'archives'
    result = subprocess.run(
        take_command(destination), env=env, capture_output=True, check=False, timeout=8
    )
    downloads = [call for call in calls(tmp_path) if call[:2] == ['run', 'download']]
    assert len(downloads) == 2 and downloads[0] == downloads[1], (
        'An interrupted download must retry the exact selected artifact'
    )
    assert result.returncode == 0 and b'linux-64 from run 17' in result.stdout, (
        'A retry must present a qualified producer archive before reporting success'
    )
    assert (destination / PLATFORM / NAME).read_bytes() == (producer / NAME).read_bytes(), (
        'The completed download replaces the interrupted bytes'
    )
