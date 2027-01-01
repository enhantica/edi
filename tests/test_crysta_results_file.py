"""Crysta's fit results file inside a project: written under the project's lock, as a new entry."""

from __future__ import annotations

import json
import os
import shutil
import subprocess
from pathlib import Path

from tests.conftest import crysta_reference_prefix

# One pattern fitted once: a fit of several patterns, each on its own, has no single results file.
CERIA = (
    Path(__file__).parents[1]
    / 'tests/fixtures/projects/pd-xray-cwl_ceo2-round-robin_sample/project'
)


def test_a_results_file_named_through_a_link_leaves_the_linked_report(tmp_path: Path) -> None:
    # A linked entry in the project names a report kept elsewhere: the fit replaces the entry it
    # was given, and the report the link pointed at keeps its bytes.
    source = shutil.copytree(CERIA, tmp_path / 'source')
    kept = tmp_path / 'kept/fitted.json'
    kept.parent.mkdir()
    kept.write_text('the original report\n')
    named = source / 'reports/fitted.json'
    named.parent.mkdir()
    named.symlink_to(kept)
    crysta = crysta_reference_prefix() / 'bin/crysta'
    result = subprocess.run(
        [str(crysta), 'fit', str(source), '--dry', '--out', str(named), '--verbosity', 'off'],
        env={**os.environ, 'OMP_NUM_THREADS': '2'},
        capture_output=True,
        text=True,
        check=False,
        timeout=120,
    )
    assert result.returncode == 0, result.stderr[-500:]
    assert kept.read_text() == 'the original report\n'
    assert not named.is_symlink()
    assert 'parameters' in json.loads(named.read_text())
