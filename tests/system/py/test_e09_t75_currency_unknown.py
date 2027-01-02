"""The SDK consumer cannot substitute an archive when its release is unreadable or mutable."""

import subprocess

import pytest

from tests.fixtures.e09_t75_archive_take import archive_take, calls, take_command


@pytest.mark.parametrize('mode', ['wrong-index', 'unreadable'])
def test_archive_take_refuses_an_unproven_index(tmp_path, mode):
    _, env = archive_take(tmp_path)
    destination = tmp_path / 'archives'
    command = take_command(destination)
    control = subprocess.run(command, env=env, capture_output=True, check=False, timeout=8)
    assert control.returncode == 0, 'An immutable release must be admissible'
    (tmp_path / 'calls').unlink()
    (tmp_path / 'mode').write_text(mode)
    result = subprocess.run(command, env=env, capture_output=True, check=False, timeout=8)
    queries = [call for call in calls(tmp_path) if call.startswith('releases/tags/build-')]
    assert len(queries) == (4 if mode == 'unreadable' else 1), (
        'The consumer must reach the pinned tag and bound unreadable-release retries'
    )
    assert result.returncode != 0 and b'built by run' not in result.stdout, (
        'An unreadable or mutable release cannot credit an archive already on disk'
    )
    assert calls(tmp_path) == queries, (
        'An unproven release cannot issue a download or a fallback request'
    )
