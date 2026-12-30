# SPDX-License-Identifier: BSD-3-Clause
"""``project.display`` in the installed package finds the chart libraries (ADR-0036, ADR-0079).

A project with the offline report setting embeds the chart libraries in every view. A source
checkout has them in ``data/`` beside ``lib/``, the published wheel inside the package, so the test
lays the wheel's own file list out in a folder and runs the package from there.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
from importlib.util import find_spec
from pathlib import Path

import edi  # noqa: F401 - makes the compiled module of this build findable
import pytest

ROOT = Path(__file__).resolve().parents[3]
PROJECT = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lab6-11b-echidna_basic/project'
sys.path.insert(0, str(ROOT / 'tools/installer'))

from wheel_layout import package_files  # noqa: E402

VIEWS = """
import sys
from pathlib import Path

import easydiffraction as edi

package = Path(edi.__file__).resolve().parent
assert package == Path(sys.argv[1]).resolve() / 'edi', 'the installed package is the one tried'
plotly = next((package / 'data/report/vendor').glob('plotly-*.js')).read_text('utf-8')
project = edi.Project.load(sys.argv[2])
display = project.display
for offline in (False, True):
    project.report.html_offline = offline
    for view in (display.structure, display.parameters.free):
        html = view().html
        assert (plotly.strip() in html) is offline, 'only an offline view holds the chart library'
print('all views shown')
"""


@pytest.mark.skipif(
    sys.platform == 'win32', reason='Windows links a file only for an administrator'
)
def test_display_embeds_the_libraries_of_the_installed_package(tmp_path: Path) -> None:
    site = tmp_path / 'site-packages'
    for name, source in package_files().items():
        target = site / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
    extension = Path(find_spec('edi._edi').origin)
    (site / 'edi' / extension.name).symlink_to(extension)
    dropped = {'EDI_EXTENSION_DIR', 'EDI_USE_CONSUMER_BUILD', 'CRYSTA_CONSUMER_SRC'}
    env = {name: value for name, value in os.environ.items() if name not in dropped}
    run = subprocess.run(
        [sys.executable, '-c', VIEWS, str(site), str(PROJECT)],
        env=env | {'PYTHONPATH': str(site)},
        cwd=tmp_path,
        capture_output=True,
        text=True,
        check=False,
    )
    print(run.stderr)
    assert run.returncode == 0, 'the installed package shows its views, offline too'
    assert run.stdout.strip() == 'all views shown', 'every view was tried'
