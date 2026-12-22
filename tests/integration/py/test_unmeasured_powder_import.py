"""One-point powder exclusions through TOPAS and FullProf interchange."""

import shutil
from pathlib import Path

import edi
import numpy as np
import pytest

from tests.fixtures.project_exports import powder

ROOT = Path(__file__).resolve().parents[3]
TOPAS = ROOT / 'tests/fixtures/legacy_powder_projects/topas/one.inp'


def source_with_dead_channel(tmp_path, program):
    if program == 'TOPAS':
        source = tmp_path / 'one.inp'
        shutil.copyfile(TOPAS, source)
        data = tmp_path / 'observed.xye'
        data.write_text(
            ''.join(f'{x} 125 {0 if x == 20 else 4}\n' for x in np.linspace(18, 30, 49)),
            encoding='ascii',
        )
        return source, 20
    mode = 'tof'
    source = powder.write_project(tmp_path / 'native', mode)
    project = edi.Project.load(source)
    destination = tmp_path / 'source'
    control = Path(project.export(program, destination, fixed=True))
    data = destination / 'pattern_1.dat'
    original = data.read_text(encoding='ascii')
    # The row at index 250 follows the authored periodic counts and s.u. in powder.observations.
    x, y, su = powder.observations(mode)[250]
    marked = original.replace(f'\n{x} {y} {su}\n', f'\n{x} {y} 0\n')
    assert marked != original, (
        'The independently positioned FullProf observation now supplies zero sigma'
    )
    data.write_text(marked, encoding='ascii')
    return control, x


def assert_only_channel_excluded(project, dead):
    project.calculate()
    data = project.experiments[0].data
    axis = np.asarray(data.axis())
    masked = axis[~np.isfinite(data.intensity_calc)]
    np.testing.assert_array_equal(
        masked, [dead], err_msg='Exactly the dead channel is masked in the calculated pattern'
    )


def assert_topas_export_masks_only_channel(control, dead):
    statements = [line.split() for line in control.read_text(encoding='ascii').splitlines()]
    start = next(float(line[1]) for line in statements if line and line[0] == 'start_X')
    finish = next(float(line[1]) for line in statements if line and line[0] == 'finish_X')
    exclusions = [
        (float(line[1]), float(line[2])) for line in statements if line and line[0] == 'exclude'
    ]
    data_path = next(control.parent.glob('*.xye'))
    x, _, sigma = np.loadtxt(data_path, unpack=True)
    np.testing.assert_array_equal(
        x, np.linspace(18, 30, 49), err_msg='TOPAS export preserves the authored observation grid'
    )
    masked = [
        angle
        for angle in x
        if not start <= angle <= finish or any(low <= angle <= high for low, high in exclusions)
    ]
    assert masked == [dead], 'The exported TOPAS ranges mask exactly the unmeasured channel'
    np.testing.assert_array_equal(
        sigma,
        np.where(x == dead, 1, 4),
        err_msg='The TOPAS export substitutes sigma only at the masked row',
    )


@pytest.mark.parametrize('program', ['TOPAS', 'FullProf'])
def test_unmeasured_singleton_survives_program_round_trip(tmp_path, program):
    control, dead = source_with_dead_channel(tmp_path, program)
    project = edi.Project.load(control)
    assert tuple(project.experiments[0].excluded_regions) == ((dead, dead),), (
        'An imported explicit zero s.u. produces exactly the sampled point as a region'
    )
    assert_only_channel_excluded(project, dead)
    exported = Path(project.export(program, tmp_path / 'exported', fixed=True))
    if program == 'TOPAS':
        assert_topas_export_masks_only_channel(exported, dead)
    else:
        assert_only_channel_excluded(edi.Project.load(exported), dead)


def test_fullprof_tof_round_trip_masks_only_the_exported_singleton(tmp_path):
    dead = 7500
    regions = (
        'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
        f'1 {dead} {dead}\n'
    )
    source = powder.write_project(
        tmp_path / 'native', 'tof', experiment=powder.experiment_text('tof', sections=regions)
    )
    project = edi.Project.load(source)
    assert_only_channel_excluded(project, dead)
    exported = Path(project.export('FullProf', tmp_path / 'exported', fixed=True))
    assert_only_channel_excluded(edi.Project.load(exported), dead)
