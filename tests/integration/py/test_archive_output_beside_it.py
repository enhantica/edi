# SPDX-License-Identifier: BSD-3-Clause
"""The native fit of a project archive saves into a new folder beside the archive.

The bank holds only a constant background, because its grid lies beyond the crystal's largest
d-spacing. With equal uncertainties the fitted constant is the mean of the observations, 10.
"""

import os
import runpy
import shutil
import subprocess
from importlib.util import find_spec
from pathlib import Path

import edi
import pytest

ROOT = next(
    folder for folder in Path(__file__).resolve().parents if (folder / 'docs/user').is_dir()
)
FIXTURE = ROOT / 'tests/fixtures/fit_quality/joint_fit_record_repro.py'


def _fit(folder, *arguments):
    extension = find_spec('edi._edi')
    assert extension is not None and extension.origin is not None, (
        'The built extension names the build folder'
    )
    program = Path(extension.origin).resolve().parents[2] / 'cli' / 'easydiffraction'
    return subprocess.run(
        [str(program if program.is_file() else program.with_suffix('.exe')), 'fit', *arguments],
        env={**os.environ, 'OMP_NUM_THREADS': '1'},
        cwd=folder,
        capture_output=True,
        text=True,
        encoding='utf-8',
        timeout=60,
        check=False,
    )


@pytest.fixture
def project(tmp_path):
    root = tmp_path / 'one'
    root.mkdir()
    runpy.run_path(str(FIXTURE))['_write_project'](root, {'east': (8, 8, 12, 12)})
    (root / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type single\n'
    )
    return root


def test_an_archive_is_fitted_into_its_own_folder(tmp_path, project):
    archive = Path(shutil.make_archive(str(tmp_path / 'one'), 'zip', project))
    before = archive.read_bytes()
    result = _fit(tmp_path, 'one.zip', '--output', 'result')
    assert result.returncode == 0, 'The archive is fitted: ' + result.stderr
    fitted = edi.Project.load(tmp_path / 'result').experiments['east']
    assert fitted.background_terms[0].coef.value == pytest.approx(10.0, abs=0.01), (
        'The fitted constant is the mean of the observations'
    )
    assert archive.read_bytes() == before, 'The fit leaves the archive as it was'


@pytest.mark.parametrize('source', ['one', 'one/project.edi'])
def test_an_output_inside_the_input_project_is_still_refused(tmp_path, project, source):
    result = _fit(tmp_path, source, '--output', 'one/result')
    assert result.returncode == 1, 'An output inside the input project is refused'
    assert 'is the input project or overlaps it' in result.stderr, (
        'The refusal says that the folder overlaps the input'
    )
    assert not (project / 'result').exists(), 'A refused fit creates no output folder'
