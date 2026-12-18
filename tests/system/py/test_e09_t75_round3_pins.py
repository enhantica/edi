"""Every SDK reader uses the repository activation pin."""

from __future__ import annotations

import subprocess
import sys
import tomllib
from functools import partial

import pytest
import yaml

from tests.fixtures.native_process import environment_bash
from tests.integration.py.test_e09_t75_sdk_consumer import ROOT, consumer
from tests.system.py.test_e09_t75_native_execution import restore


def declaration(text, accident):
    if accident == 'wrong-table':
        return text.replace('[activation.env]', '[metadata]')
    if accident == 'extra-table':
        return text + '\n[metadata]\nCRYSTA_COMMIT = "' + 'af' * 20 + '"\n'
    if accident == 'invalid-toml':
        return text + '\n[unfinished table\n'
    return text


@pytest.mark.parametrize('reader', ['acquire', 'pairing', 'native', 'updater'])
@pytest.mark.parametrize('accident', ['canonical', 'wrong-table', 'extra-table', 'invalid-toml'])
def test_effective_pin_admission_agrees_through_each_public_consumer(
    tmp_path, reader, accident, request
):
    if reader == 'native':
        request.getfixturevalue('private_native_workflow')
    transform = partial(declaration, accident=accident)
    if reader == 'native':
        result = restore(tmp_path, 'core', 'linux-64', pin_transform=transform)[0][-1]
    else:
        env, repo, _ = consumer(tmp_path, platform='linux-64', download=True, prepare_only=True)
        path = repo / 'pixi.toml'
        path.write_text(transform(path.read_text()))
        if reader == 'updater':
            workflow = yaml.safe_load((ROOT / '.github/workflows/crysta-pin.yml').read_text())
            pin = next(
                step for step in workflow['jobs']['pin']['steps'] if step.get('id') == 'commit'
            )
            args = [environment_bash(), '-e', '-c', pin['run']]
            env.update(ASKED='', SET='linux', GITHUB_OUTPUT=str(tmp_path / 'pin-output'))
        elif reader == 'pairing':
            args = [environment_bash(), 'tools/ci/crysta-source.sh']
        else:
            args = [sys.executable, 'tools/ci/crysta_sdk.py', 'fetch', '--platform', 'linux-64']
        result = subprocess.run(
            args, cwd=repo, env=env, capture_output=True, text=True, check=False, timeout=3
        )
    if accident in {'canonical', 'extra-table'}:
        assert result.returncode == 0, (
            f' F04 canonical effective platform pin must admit at {reader}: {result.stderr}'
        )
        if reader == 'pairing':
            expected = tomllib.loads(path.read_text())['activation']['env']['CRYSTA_COMMIT']
            assert result.stdout.splitlines() == [expected], (
                'F04 pairing must emit the exact commit from the shared pin'
            )
        if reader == 'updater':
            expected = tomllib.loads(path.read_text())['activation']['env']['CRYSTA_COMMIT']
            assert (tmp_path / 'pin-output').read_text().splitlines() == [
                'sha=' + expected,
                'set=linux',
            ], 'The qualification workflow publishes the exact repository pin'
    else:
        assert result.returncode != 0, (
            f' F04 {reader} cannot credit a pin outside the effective platform declaration'
        )
