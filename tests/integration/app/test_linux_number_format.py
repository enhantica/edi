# SPDX-License-Identifier: BSD-3-Clause
"""Exercise the Linux application with English and German C-library locales."""

import os
import shutil
import subprocess
import sys

import pytest

from tests.integration.app.test_e04_t1_projects import APP_TESTS, ROOT, runner

pytestmark = pytest.mark.skipif(sys.platform != 'linux', reason='Linux process locale regression')
ACTIONS = (
    'december_save_reopens',
    'nio_magnetic_bragg_peak',
    'report_and_table_use_decimal_point',
)


def german_locale(locales):
    env = {**os.environ, 'LC_ALL': 'de_DE.UTF-8'}

    def decimal_point():
        return subprocess.run(
            ['locale', 'decimal_point'], env=env, capture_output=True, text=True, check=False
        ).stdout.strip()

    if decimal_point() != ',':
        compiler = shutil.which('localedef')
        assert compiler, 'The Linux runner must provide localedef to exercise a German session'
        result = subprocess.run(
            [compiler, '--no-archive', '-i', 'de_DE', '-f', 'UTF-8', str(locales / env['LC_ALL'])],
            capture_output=True,
            text=True,
            check=False,
        )
        assert result.returncode == 0, 'Install the private German locale: ' + result.stderr
        env['LOCPATH'] = str(locales)
    assert decimal_point() == ',', 'The German process must start with a real comma-decimal locale'
    return env


@pytest.fixture(scope='module')
def locale_runs(request, tmp_path_factory):
    selected = {'english': [], 'german': []}
    for node in request.session.items:
        if node.module is request.module:
            params = node.callspec.params
            selected[params['language']].append('LinuxNumberFormat::test_' + params['action'])
    results = {}
    for language, actions in selected.items():
        if not actions:
            continue
        root = tmp_path_factory.mktemp(language)
        env = german_locale(root) if language == 'german' else {**os.environ, 'LC_ALL': 'C.UTF-8'}
        result = subprocess.run(
            [
                str(runner()),
                '-input',
                str(APP_TESTS / 'tst_linux_number_format.qml'),
                '-o',
                '-,txt',
                *actions,
            ],
            cwd=ROOT,
            env={
                **env,
                'QT_QPA_PLATFORM': 'offscreen',
                'QT_QUICK_BACKEND': 'software',
                'XDG_CONFIG_HOME': str(root / 'config'),
                'XDG_DATA_HOME': str(root / 'data'),
                'XDG_CACHE_HOME': str(root / 'cache'),
            },
            text=True,
            capture_output=True,
            timeout=90,
            check=False,
        )
        results[language] = result.stdout + result.stderr
        print(results[language], flush=True)
    return results


@pytest.mark.parametrize('language', ['english', 'german'])
@pytest.mark.parametrize('action', ACTIONS)
def test_native_number_and_date_formats(language, action, locale_runs):
    output = locale_runs[language]
    command = 'edi_app::LinuxNumberFormat::test_' + action
    context = '\n'.join(line for line in output.splitlines() if command + '()' in line)
    assert f'PASS   : {command}()' in output, (
        'The application must preserve authored dates and numbers in either process locale:\n'
        + (context or output)
    )
    assert 'PASS   : edi_app::LinuxNumberFormat::cleanupTestCase()' in output, (
        'The same native application process must complete teardown for all its observations'
    )
