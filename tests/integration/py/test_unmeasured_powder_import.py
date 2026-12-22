"""One-point powder exclusions through TOPAS and FullProf interchange."""

import shutil
from pathlib import Path

import edi
import numpy as np
import pytest
from edi.verification import restrict_to_included

from tests.fixtures import unmeasured_visibility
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
    experiment = project.experiments[0]
    data = experiment.data
    axis = np.asarray(data.axis())
    np.testing.assert_array_equal(
        restrict_to_included(experiment, axis),
        axis[axis != dead],
        err_msg='Exactly the dead channel is outside the fit population',
    )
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
    experiment = project.experiments[0]
    assert tuple(experiment.unmeasured_regions) == ((dead, dead),), (
        'An imported explicit zero s.u. lists exactly the sampled point as an unmeasured run'
    )
    assert not experiment.excluded_regions, 'Import leaves the stored user region table empty'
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


def assert_observation_population(observed, expected):
    missing = expected.difference(observed)
    extra = set(observed).difference(expected)
    assert (missing, extra, len(observed)) == (set(), set(), len(expected)), (
        'The FullProf interchange preserves every included channel without restoring a dead one'
    )


def test_fullprof_authored_singleton_at_a_dead_channel_keeps_the_neighbours(tmp_path):
    rows = powder.observations('tof')
    dead, counts, sigma = rows[250]
    region = (
        'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
        f'1 {dead} {dead}\n'
    )
    native = powder.write_project(
        tmp_path / 'native', 'tof', experiment=powder.experiment_text('tof', sections=region)
    )
    project = edi.Project.load(native)
    control = Path(project.export('FullProf', tmp_path / 'fullprof', fixed=True))
    lines = control.read_text(encoding='ascii').splitlines()
    index = next(i for i, line in enumerate(lines) if line.startswith('! Excluded regions'))
    lines[index + 1] = f'{dead} {dead}'
    control.write_text('\n'.join(lines) + '\n', encoding='ascii')
    path = control.parent / 'pattern_1.dat'
    original = path.read_text(encoding='ascii')
    marked = original.replace(f'\n{dead} {counts} {sigma}\n', f'\n{dead} {counts} 0\n')
    assert marked != original, 'The FullProf input declares the singleton on the explicit zero row'
    path.write_text(marked, encoding='ascii')
    project = edi.Project.load(control)
    project.calculate()
    data = project.experiments[0].data
    observed = [x for x, y in zip(data.axis(), data.intensity_calc, strict=True) if np.isfinite(y)]
    assert_observation_population(observed, {x for x, _, _ in rows if x != dead})


def test_fullprof_tof_round_trip_keeps_dead_edge_channels_out(tmp_path):
    folder = unmeasured_visibility.materialize_fullprof_edges(tmp_path / 'fullprof-edges')
    project = edi.Project.load(folder)
    experiment = project.experiments[0]
    experiment.linked_structure.scale.value = 0
    experiment.background_terms[0].coef.free = True
    fit = project.analysis.fit()
    rows = unmeasured_visibility.tof_edge_samples()
    included = [(x, y, su) for x, y, su in rows if su > 0]
    weight = sum(1 / su**2 for _, _, su in included)
    mean = sum(y / su**2 for _, y, su in included) / weight
    chi = sum(((y - mean) / su) ** 2 for _, y, su in included)
    data = experiment.data
    kept = [x for x, y in zip(data.axis(), data.intensity_calc, strict=True) if np.isfinite(y)]
    assert_observation_population(kept, {x for x, _, _ in included})
    assert fit.reduced_chi_square == pytest.approx(chi / (len(included) - 1)), (
        'Fit quality uses only the authored measured population after FullProf readback'
    )
