# SPDX-License-Identifier: BSD-3-Clause
"""A script that saves to a fixed name says what to do when it runs again (ADR-0137)."""

import ast
import zipfile
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
PROJECT = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco_simulation/project'
TUTORIALS = ROOT / 'docs/user/tutorials'


def files(folder: Path) -> dict[Path, bytes]:
    return {p.relative_to(folder): p.read_bytes() for p in folder.rglob('*') if p.is_file()}


@pytest.mark.parametrize('method', ['save_as', 'export_zip'])
def test_a_taken_name_is_refused_with_the_ways_on(tmp_path, method):
    earlier = tmp_path / 'fitted'
    edi.Project.load(PROJECT).save_as(earlier)
    first = files(tmp_path)
    again = edi.Project.load(PROJECT)
    with pytest.raises(edi.IoError, match='already exists') as refused:
        getattr(again, method)(earlier)
    words = str(refused.value)
    assert str(earlier) in words, 'the refusal names the folder that is there'
    assert 'save()' in words, 'the refusal names the way to save the open project'
    assert 'choose a new name' in words, 'the refusal says a new name works'
    assert 'rename what is there' in words, 'the refusal says how to use the name again'
    assert 'delete it if you need nothing in it' in words, (
        'the refusal warns before the earlier project is deleted'
    )
    assert files(tmp_path) == first, 'the earlier project is left as it was'


@pytest.mark.parametrize(
    'name', ['pd-neut-cwl_cosio-d20_scan-213f', 'pd-xray-cwl_latp-bm01_scan'], ids=['d20', 'bm01']
)
def test_a_scan_tutorial_follows_a_changed_name(tmp_path, monkeypatch, name):
    """The tutorials tell the user to change the name in the save_as line for a second run."""
    monkeypatch.chdir(tmp_path)
    archive = tmp_path / 'scan.zip'
    with zipfile.ZipFile(archive, 'w') as scan:
        scan.writestr('one.dat', '1 2 3\n')
    text = (TUTORIALS / f'{name}.py').read_text(encoding='utf-8')
    lines = [ast.unparse(node) for node in ast.parse(text).body]
    wanted = ('.save_as(', 'extractall', '.data_dir =', 'results = ')
    steps = [line for line in lines if any(word in line for word in wanted)]
    assert len(steps) == len(wanted), 'the tutorial saves, unpacks its scan, names it and reads on'
    assert f"save_as('{name}')" in steps[0], 'the tutorial saves to a fixed name'
    steps[0] = steps[0].replace(name, 'second')

    project = edi.Project(name='scan')
    names = {'project': project, 'zipfile': zipfile, 'scan_path': archive, 'Path': Path}
    for step in steps:
        exec(step, names)  # noqa: S102 - the published tutorial's own lines
    second = tmp_path / 'second'
    assert (second / project.analysis.sequential_fit.data_dir / 'one.dat').is_file(), (
        'the patterns are unpacked where the renamed project looks for them'
    )
    assert Path(names['results']).resolve() == (second / 'analysis/results.csv').resolve(), (
        'the results are read from the renamed project'
    )
    assert not (tmp_path / name).exists(), 'nothing is written under the earlier name'
