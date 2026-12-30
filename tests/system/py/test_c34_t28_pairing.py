"""The pin reader follows the committed pin across the legacy pairing scenarios.

ADR-0083 retired paired-branch resolution and pin-currency checks.
"""

import subprocess
import time

import pytest

from tests.system.py.test_e09_t75_pin_currency import currency_world, pin_text


@pytest.mark.parametrize('shape', ['main', 'behind', 'squashed', 'ahead-current', 'ahead-stale'])
def test_pairing_reports_unlanded_work_and_a_stale_pin_on_intermediate_rows(tmp_path, shape):
    deadline = time.monotonic() + 5
    original = 'unpaired-squashed' if shape == 'squashed' else 'unpaired-ancestor'
    build, _ = currency_world(tmp_path, original)
    candidate = build._git('rev-parse', 'candidate').strip()
    branch = build.first if shape == 'behind' else build.second
    if shape in {'squashed', 'ahead-current', 'ahead-stale'}:
        branch = candidate
    build._git('branch', 'paired-topic', branch)
    pin = build.second if shape == 'behind' else build.first
    if shape == 'ahead-current':
        pin = candidate
    (build.edi / 'pixi.toml').write_text(pin_text(pin))
    subprocess.run([build.git, '-C', str(build.edi), 'add', 'pixi.toml'], check=True)
    subprocess.run(
        [
            build.git,
            '-C',
            str(build.edi),
            '-c',
            'user.name=Fixture',
            '-c',
            'user.email=fixture@example.invalid',
            'commit',
            '--allow-empty',
            '-qm',
            'Commit independently prescribed consumer pin',
        ],
        check=True,
    )
    if shape == 'main':
        build.env['GITHUB_EVENT_NAME'] = 'push'
        build.env.pop('GITHUB_HEAD_REF', None)
    # Charge real Git setup to this node's unchanged five-second system budget,
    # rather than giving the production subprocess a separate two-second ceiling.
    result = build.run('crysta-source.sh', timeout=max(0, deadline - time.monotonic()))
    assert result.returncode == 0 and result.stdout == pin + '\n' and not result.stderr, (
        f'{shape}: the pin reader emits only the committed pin regardless of branch history. '
        f'Exit {result.returncode}, stdout {result.stdout!r}, stderr {result.stderr!r}'
    )
    assert (tmp_path / 'outputs').read_text() == 'sha=' + pin + '\n', (
        'The workflow must hand off exactly the same committed pin to the build'
    )
