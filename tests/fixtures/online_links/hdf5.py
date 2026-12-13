"""Read native HDF5 fixtures with the locked, standalone HDF5 tools."""

import os
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[3]
PROJECT_GROUP = '/entry/edi_project/'


def committed_project_source(case):
    folder = case / 'project'
    archive = case / 'project.h5'
    if archive.is_file():
        assert not folder.exists(), f'{case.name} must keep its NeXus project as one file'
        return archive
    assert folder.is_dir(), f'{case.name} must retain its project folder or NeXus file'
    assert not archive.exists(), f'{case.name} cannot have an invalid competing NeXus project'
    return folder


def h5dump(archive, *options):
    env = ROOT / '.pixi/envs/h5tools'
    tool = env / ('Library/bin/h5dump.exe' if os.name == 'nt' else 'bin/h5dump')
    assert tool.is_file(), 'Install the independent reader with pixi install --frozen -e h5tools'
    result = subprocess.run(
        [str(tool), *options, str(archive)], capture_output=True, timeout=6, check=False
    )
    assert result.returncode == 0, (
        'An independent HDF5 reader opens the archive: ' + result.stderr.decode()
    )
    return result.stdout


def archive_members(archive):
    return sorted(
        path.removeprefix(PROJECT_GROUP)
        for line in h5dump(archive, '-n').decode().splitlines()
        if (fields := line.split(maxsplit=1)) and fields[0] == 'dataset'
        if (path := fields[1]).startswith(PROJECT_GROUP)
    )


def archived_project_bytes(archive):
    files = {}
    with TemporaryDirectory() as directory:
        output = Path(directory) / 'member'
        for name in archive_members(archive):
            output.unlink(missing_ok=True)
            h5dump(archive, '-d', PROJECT_GROUP + name, '-b', 'LE', '-o', str(output))
            files[name] = output.read_bytes()
    return files
