"""The SDK consumer cannot substitute an archive when its index is unknown."""

import subprocess

import pytest

from tests.fixtures.e09_t75_archive_take import archive_take, calls, take_command


@pytest.mark.parametrize('mode', ['wrong-index', 'unreadable'])
def test_archive_take_refuses_an_unproven_index(tmp_path, mode):
    _, env = archive_take(tmp_path)
    destination = tmp_path / 'archives'
    command = take_command(destination)
    control = subprocess.run(command, env=env, capture_output=True, check=False, timeout=8)
    assert control.returncode == 0, 'An exact producer index must be admissible'
    (tmp_path / 'calls').unlink()
    (tmp_path / 'mode').write_text(mode)
    result = subprocess.run(command, env=env, capture_output=True, check=False, timeout=8)
    queries = [call for call in calls(tmp_path) if '/actions/artifacts?' in call[1]]
    assert len(queries) == (3 if mode == 'unreadable' else 1), (
        'The consumer must reach the index and bound unreadable-index retries'
    )
    assert result.returncode != 0 and b'from run' not in result.stdout, (
        'An unreadable or mismatching index cannot credit an archive already on disk'
    )
    assert all(call[0] == 'api' for call in calls(tmp_path)), (
        'An unproven index cannot issue a download or a fallback request'
    )
