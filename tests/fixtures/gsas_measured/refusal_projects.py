"""Projects that refer to a GSAS file in place, for the refusal checks.

A project directory is named <kind>-<banks>-<extension>: kind is `single` (one
experiment linking the file) or `scan` (a scan whose second member is the file).
tests/fit-sites.yml names this file, so a refused fit may start from them.
"""

import tempfile
from pathlib import Path

from tests.fixtures.online_links.project import (
    NAMES,
    link_experiment,
    scan_project,
    write_members,
)

PLAIN = ((3000, 20, 2), (3002, 48, 4), (3006, 128, 8), (3014, 1000, 1))


def columns(rows):
    return ''.join(f'{x} {y} {su}\n' for x, y, su in rows)


def bank_file(banks):
    return 'Synthetic TOF counts integrated over bin widths\n' + ''.join(
        f'BANK {number} 4 4 RALF {(3000 + offset) * 32} 64 96000 0.00069 FXYE\n'
        + columns((x + offset, y * number, su) for x, y, su in PLAIN)
        for number, offset in enumerate((0, 1000)[:banks], 1)
    )


def stage(root, kind, banks, extension):
    project = Path(root) / f'{kind}-{banks}-{extension}'
    multiple = kind == 'scan'
    members = scan_project(project, template=NAMES[0] if multiple else None)
    leaf = f'p002-{banks}-banks.{extension}'
    body = bank_file(banks).encode()
    if multiple:
        write_members(project, {NAMES[0]: members[NAMES[0]], leaf: body})
    else:
        analysis = project / 'analysis/analysis.edi'
        analysis.write_text('_edi.schema_version 3\n_fitting_mode.type single\n')
        (project / leaf).write_bytes(body)
        link_experiment(project, path=leaf)
    return project, leaf


def project_files(name):
    kind, banks, extension = name.split('-')
    with tempfile.TemporaryDirectory() as root:
        project, _ = stage(root, kind, int(banks), extension)
        return {
            path.relative_to(project).as_posix(): path.read_bytes()
            for path in project.rglob('*')
            if path.is_file()
        }
