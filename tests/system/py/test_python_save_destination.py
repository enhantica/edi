# SPDX-License-Identifier: BSD-3-Clause
"""Python save routes preserve separately owned project folders."""

import shutil
from pathlib import Path

import edi
from edi import __main__ as cli

PROJECTS = Path(__file__).resolve().parents[3] / 'tests/fixtures/projects'
SOURCE = PROJECTS / 'pd-neut-cwl_y2o3-spodi/project'
EARLIER = PROJECTS / 'pd-neut-cwl_ceb6-d20/project'


def _tree(folder: Path) -> dict[Path, bytes | None]:
    return {
        item.relative_to(folder): item.read_bytes() if item.is_file() else None
        for item in folder.rglob('*')
    }


def test_save_as_refuses_a_different_project_and_keeps_its_bytes(tmp_path):
    source = tmp_path / 'source'
    target = tmp_path / 'destination'
    shutil.copytree(SOURCE, source)
    shutil.copytree(EARLIER, target)
    project = edi.Project.load(str(source))
    before = _tree(target)

    try:
        project.save_as(target)
    except edi.IoError as error:
        refusal = str(error)
    else:
        refusal = ''

    after = _tree(target)
    assert after.keys() == before.keys(), 'Save As preserves the other project file inventory'
    rewritten = [str(path) for path in before if before[path] != after[path]]
    assert not rewritten, 'Save As preserves every byte of the other project'
    assert refusal, 'Save As explains why the other project cannot be used'
    assert Path(project.location) == source, 'Refusal keeps the project at its original folder'


def test_cli_output_refuses_a_late_stopped_save_and_open_recovers_it(
    tmp_path, monkeypatch, capsys
):
    source = tmp_path / 'source'
    target = tmp_path / 'destination'
    holder = tmp_path / f'.{target.name}.crysta-save-1'
    previous = holder / 'previous'
    shutil.copytree(SOURCE, source)
    before = _tree(EARLIER)
    publish = cli._publish
    planted = False

    def stop_before_publication(staged, output, project):
        nonlocal planted
        assert (staged / 'project.edi').is_file(), 'The calculation reaches publication'
        assert not target.exists(), 'The destination is still free after initial validation'
        shutil.copytree(EARLIER, previous)
        (holder / 'journal').write_text(f'crysta-folder-swap\nswapping\n{target.name}\n')
        planted = True
        return publish(staged, output, project)

    monkeypatch.setattr(cli, '_publish', stop_before_publication)
    status = cli.main(['calc', str(source), '--output', str(target), '--threads', '1'])

    assert planted, 'The first output check sees a free destination before the stopped save'
    assert status != 0, 'Folder publication refuses the stopped save that appeared after the check'
    assert 'a save was stopped there' in capsys.readouterr().err, (
        'The CLI explains that the earlier project can be recovered by opening it'
    )
    assert not target.exists(), 'Refusal leaves the destination vacant for recovery'
    assert _tree(previous) == before, 'Publication preserves the stopped save byte for byte'

    recovered = edi.Project.load(str(target))

    assert Path(recovered.location) == target, 'Open restores the project at its original name'
    assert _tree(target) == before, 'Open restores the earlier project byte for byte'
    assert not holder.exists(), 'Open settles the recovered save journal'
