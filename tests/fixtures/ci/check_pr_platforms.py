# SPDX-License-Identifier: BSD-3-Clause
"""Offline controls for platform routing and the SDK matrix."""

import os
import subprocess
import sys
from pathlib import Path

import yaml

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tools' / 'ci'))
from pr_platforms import macos

ROOT = Path(__file__).resolve().parents[3]


def test_platform_paths():
    assert not macos(['docs/user/guide.md', 'core/src/model.cpp', 'app/src/plot.cpp'])
    assert macos(['app/mac_motion.mm'])
    assert macos(['app/assets/Info.plist.in'])
    assert macos(['pixi.lock'])
    assert macos(['tools/installer/package/Entitlements.plist'])
    assert macos(['tools/ci/crysta-inputs.txt'])


def test_sdk_plan_does_not_build_windows_for_a_macos_pr(tmp_path):
    workflow = yaml.safe_load(
        (ROOT / '.github/workflows/crysta-sdk.yml').read_text(encoding='utf-8')
    )
    plan = next(
        step['run'] for step in workflow['jobs']['resolve']['steps'] if step.get('id') == 'build'
    )
    output = tmp_path / 'output'
    base_env = {
        **os.environ,
        'ONLY': '',
        'HIT_linux_64': 'false',
        'HIT_osx_arm64': 'false',
        'HIT_win_64': 'false',
        'GITHUB_OUTPUT': str(output),
    }
    for linux, windows, want in (
        ('true', 'false', {'linux-64'}),
        ('false', 'false', {'linux-64', 'osx-arm64'}),
        ('false', 'true', {'linux-64', 'osx-arm64', 'win-64'}),
    ):
        output.write_text('', encoding='utf-8')
        subprocess.run(
            ['bash', '-euc', plan],
            check=True,
            env={**base_env, 'LINUX_ONLY': linux, 'INCLUDE_WINDOWS': windows},
        )
        result = output.read_text(encoding='utf-8')
        assert {sdk for sdk in ('linux-64', 'osx-arm64', 'win-64') if sdk in result} == want
