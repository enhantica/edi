"""Command-line gates for the Moments default in ADR-0078 and ADR-0122."""

import subprocess
import sys
from pathlib import Path

import edi
import numpy as np

MEASURED_PARENT = (
    Path(__file__).resolve().parents[2] / 'fixtures/magnetic_type_iv/gui/find-k-gamma'
)
GAMMA = '0,0,0'


def _cli(action, project, *options):
    result = subprocess.run(
        [
            sys.executable,
            '-m',
            'edi',
            'magnetic',
            action,
            str(project),
            '--parent',
            'parent',
            '--k',
            GAMMA,
            *options,
        ],
        capture_output=True,
        text=True,
        timeout=20,
        check=False,
    )
    assert result.returncode == 0, (
        'The magnetic CLI must accept the declared workflow: ' + result.stderr
    )
    return result.stdout.splitlines()


def _group_rows(output):
    return [line.split('\t') for line in output if line.partition('\t')[0].isdigit()]


def test_cli_lists_the_same_groups_with_moment_components():
    project = MEASURED_PARENT
    groups = _group_rows(_cli('groups', project))
    with_moments = _group_rows(_cli('groups', project, '--moments'))
    assert len(groups) > 1, 'Both CLI views must offer the Pnma subgroup choices'
    assert [row[:-1] for row in with_moments] == groups, (
        'Adding allowed moments to the group listing must keep the same nodes, groups and edges'
    )
    assert any('Co1 ' in row[-1] for row in with_moments), (
        'The moment listing must describe the selected cobalt site'
    )


def test_cli_add_defaults_to_moments_after_reopening_the_saved_project(tmp_path):
    project = MEASURED_PARENT
    default = tmp_path / 'by-site'
    explicit_modes = tmp_path / 'by-mode'
    _cli('add', project, '--node', '0', '--output', str(default))
    loaded = edi.Project.load(str(default))
    children = [structure for structure in loaded.structures if structure.name != 'parent']
    assert len(children) == 1, 'CLI Add must save the requested child beside the crystal parent'
    child = children[0]
    assert list(child.mode_families) == [], 'CLI Add without a flag must save an atom-based child'
    _cli('add', project, '--node', '0', '--parameters', 'modes', '--output', str(explicit_modes))
    modes = edi.Project.load(str(explicit_modes)).structures[child.name]
    assert list(modes.mode_families) == ['mag'], (
        'The CLI mode option must save the same group with mag enabled'
    )
    for saved in (child, modes):
        sites = {moment.id: moment for moment in saved.atom_site_moment}
        assert set(sites) == {'Co1'}, 'Both saved forms must retain the selected cobalt site'
        cobalt = sites['Co1']
        assert (
            np.linalg.norm([
                cobalt.crystalaxis_x.value,
                cobalt.crystalaxis_y.value,
                cobalt.crystalaxis_z.value,
            ])
            > 1
        ), 'Both saved forms must retain a nonzero moment'
