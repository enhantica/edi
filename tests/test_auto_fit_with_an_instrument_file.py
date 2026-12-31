# SPDX-License-Identifier: BSD-3-Clause
"""With nothing free, the standard fit follows the models the project has chosen."""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[1]
# A rough CeO2 sample with small crystallites, its diffractometer's file, and both models chosen.
EXAMPLE = ROOT / 'tests/fixtures/projects/pd-xray-cwl_ceo2-round-robin_sample/project'
SIZE = {'size_gauss', 'size_lorentz'}
ROUGHNESS = {'pitschke_a', 'pitschke_b'}


def _fit(
    tmp_path: Path, *, with_file: bool = True, with_size: bool = True, fixed: tuple[str, ...] = ()
) -> dict:
    target = tmp_path / 'project'
    shutil.copytree(EXAMPLE, target)
    path = target / 'experiments/sample.edi'
    if not with_size:
        head, rest = path.read_text(encoding='utf-8').split('loop_\n_microstructure.', 1)
        path.write_text(head + rest.split('\n\n', 1)[1], encoding='utf-8')
    if not with_file:
        head, rest = path.read_text(encoding='utf-8').split('_instrument_file.name', 1)
        path.write_text(head + rest.split('\n\n', 2)[2], encoding='utf-8')
    project = edi.Project.load(str(target))
    for parameter in project.free_parameters:
        parameter.free = False
    return project.fit_sequence(givens={'fixed': list(fixed)} if fixed else None)


def _tried(report: dict) -> list[str]:
    """What the groups freed, in order."""
    return [path for stage in report['stages'] for path in stage['tried']]


def _names(paths: list[str]) -> set[str]:
    return {path.rsplit('.', 1)[-1] for path in paths}


def test_the_values_of_the_file_are_held_and_the_size_is_fitted(tmp_path):
    report = _fit(tmp_path)

    tried = _tried(report)
    assert report['status'] == 'completed'
    assert not [path for path in tried if '.instrument_profile.' in path]
    assert SIZE | ROUGHNESS | {'calib_twotheta_offset', 'length_a'} <= _names(tried)
    kept = _names([row['path'] for row in report['parameters']])
    assert kept >= SIZE | ROUGHNESS
    # The example's own fit, with the same terms free, ends at 2.538.
    assert report['reduced_chi_square'] == pytest.approx(2.538, abs=0.01)


def test_without_the_file_the_profile_is_fitted_and_the_size_is_not(tmp_path):
    tried = _tried(_fit(tmp_path, with_file=False))

    assert [path for path in tried if '.instrument_profile.' in path]
    assert not SIZE & _names(tried)
    assert _names(tried) >= ROUGHNESS


def test_a_size_the_user_holds_leaves_the_file_as_it_is(tmp_path):
    held = tuple(f'experiment.microstructure[broadened].{name}' for name in sorted(SIZE))
    report = _fit(tmp_path, fixed=held)
    tried = _tried(report)

    assert not [path for path in tried if '.instrument_profile.' in path]
    assert not SIZE & _names(tried)
    assert not [hint for hint in report.get('hints', ()) if 'lemans.irf' in hint], (
        'The size is there, so the report does not ask for one'
    )


def test_without_a_size_model_the_file_is_held_and_a_hint_names_the_way(tmp_path):
    report = _fit(tmp_path, with_size=False)
    tried = _tried(report)

    assert not [path for path in tried if '.instrument_profile.' in path]
    # Without the size no B ends below zero, so the roughness is not tried.
    assert 'calib_twotheta_offset' in _names(tried) and not ROUGHNESS & _names(tried), (
        'What the file does not give is fitted'
    )
    (hint,) = [text for text in report['hints'] if 'lemans.irf' in text]
    assert 'size or strain model' in hint, 'The hint names the way'
    assert hint in report['table']
