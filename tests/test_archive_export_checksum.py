"""A ZIP exported after Save As keeps the checksum of the file the project linked (ADR-0069)."""

import hashlib
import shutil
import zipfile
from pathlib import Path

import easydiffraction as edi

CASE = (
    Path(__file__).resolve().parents[1] / 'tests/fixtures/projects/pd-neut-cwl_y2o3-spodi/project'
)


def _linked_project(tree: Path) -> Path:
    """The example project with its measured data in a file beside the project, linked."""
    project = tree / 'project'
    shutil.copytree(CASE, project)
    text = (project / 'experiments/spodi.edi').read_text()
    head, rows = text.split(
        'loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n'
    )
    (tree / 'measured.xye').write_text(rows)
    (project / 'experiments/spodi.edi').write_text(
        head + '_data_source.file_name measured.xye\n_data_source.path ../measured.xye\n'
    )
    return project


def _digest_lines(archive: Path) -> list[str]:
    with zipfile.ZipFile(archive) as opened:
        text = opened.read('experiments/spodi.edi').decode()
    return [line for line in text.splitlines() if line.startswith('_data_source.')]


def test_export_zip_after_save_as_keeps_the_linked_checksum(tmp_path: Path) -> None:
    project = edi.Project.load(str(_linked_project(tmp_path / 'tree')))
    measured = tmp_path / 'tree/measured.xye'
    original = hashlib.sha256(measured.read_bytes()).hexdigest()
    (tmp_path / 'out').mkdir()
    project.save_as(str(tmp_path / 'out/saved.zip'))
    assert f'_data_source.digest {original}' in _digest_lines(tmp_path / 'out/saved.zip')

    # Same size, other intensities: the export keeps the original checksum and skips the link.
    changed = measured.read_text().replace(' 1229 ', ' 9229 ', 1)
    assert len(changed) == len(measured.read_text())
    measured.write_text(changed)
    project.export_zip(str(tmp_path / 'out/exported.zip'))
    lines = _digest_lines(tmp_path / 'out/exported.zip')
    assert f'_data_source.digest {original}' in lines
    assert any(
        '.edi-link-not-found' in line for line in lines if line.startswith('_data_source.path')
    )
