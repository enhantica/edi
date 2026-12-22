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
    assert_retained_dead_row(project, rows, (dead, counts, sigma), tmp_path / 'saved')


def assert_retained_dead_row(project, rows, original, saved):
    dead, counts, _ = original
    index = rows.index(original)
    data = project.experiments[0].data
    np.testing.assert_array_equal(
        data.axis(),
        [x for x, _, _ in rows],
        err_msg='The FullProf reader keeps the dead observation and its measured neighbours',
    )
    actual = data.intensity_meas[index], data.intensity_meas_su[index], data.calc_status[index]
    assert actual == (counts, 0, 'excl'), (
        'The dead observation keeps its original count and uncertainty and is marked excluded'
    )
    project.save_as(saved)
    restored = edi.Project.load(saved).experiments[0].data
    dead_rows = [
        (x, su)
        for x, su in zip(restored.axis(), restored.intensity_meas_su, strict=True)
        if su == 0
    ]
    assert dead_rows == [(dead, 0)], 'Native save and reopen retain the imported dead observation'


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


@pytest.mark.parametrize('padded', [False, True], ids=['gap-only', 'gap-and-dead-channels'])
def test_fullprof_round_trip_preserves_measured_channels_on_nonuniform_grid(tmp_path, padded):
    axis = [9, 10, 11, 11.5, 12, 22, 34] if padded else [10, 11, 12, 22]
    dead = {9, 11.5, 34} if padded else set()
    rows = [(x, 400 + x, 0 if x in dead else 4) for x in axis]
    region = 'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n1 19 20\n'
    setup = powder.experiment_text(
        'neutron',
        sections=region,
        background='1 9 10\n2 34 10',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
    )
    header = setup.split('_data.intensity_meas_su\n', 1)[0].replace(
        '_background.order\n_background.coef', '_background.position\n_background.intensity'
    )
    source = powder.write_project(
        tmp_path / 'native',
        'neutron',
        experiment=header
        + '_data.intensity_meas_su\n'
        + ''.join(f'{x} {y} {su}\n' for x, y, su in rows),
    )
    project = edi.Project.load(source)
    exported = Path(project.export('FullProf', tmp_path / 'fullprof', fixed=True))
    restored = edi.Project.load(exported)
    restored.calculate()
    data = restored.experiments[0].data
    observed = [x for x, y in zip(data.axis(), data.intensity_calc, strict=True) if np.isfinite(y)]
    assert_observation_population(observed, set(axis) - dead)


@pytest.mark.parametrize(
    'supplied_positive', [False, True], ids=['only-supplied-zero', 'mixed-supplied']
)
def test_fullprof_xydata_classifies_only_supplied_uncertainties(tmp_path, supplied_positive):
    project = edi.Project.load(powder.write_project(tmp_path / 'native', 'tof'))
    exported = Path(project.export('FullProf', tmp_path / 'fullprof', fixed=True))
    path = exported.parent / 'pattern_1.dat'
    original = path.read_text(encoding='ascii')
    # All rows except two are two-column. Their derived weights cannot establish
    # that the supplied third-column weights contain a positive value.
    rows = powder.observations('tof')
    target, positive = (rows[i][0] for i in [31, 83])
    for x, y, su in rows:
        if x == target or (x == positive and not supplied_positive):
            replacement = f'{x} {y} 0'
        elif x == positive:
            continue
        else:
            replacement = f'{x} {y}'
        old = f'\n{x} {y} {su}\n'
        assert old in original, (
            'The independently authored row is present before editing its columns'
        )
        original = original.replace(old, f'\n{replacement}\n', 1)
    # The XYDATA closing coordinate is a sentinel outside the range, without supplied sigma.
    lines = original.splitlines()
    lines[-1] = ' '.join(lines[-1].split()[:2])
    path.write_text('\n'.join(lines) + '\n', encoding='ascii')
    imported = edi.Project.load(exported)
    imported.calculate()
    data = imported.experiments[0].data
    assert list(data.axis()) == [x for x, _, _ in rows], (
        'Import retains every authored observation'
    )
    if supplied_positive:
        expected_dead = [target]
        expected_sigma = [
            0 if x == target else su if x == positive else np.sqrt(y) for x, y, su in rows
        ]
    else:
        expected_dead = []
        expected_sigma = [1 if x in {target, positive} else np.sqrt(y) for x, y, _ in rows]
    np.testing.assert_allclose(
        data.intensity_meas_su,
        expected_sigma,
        err_msg='Only supplied uncertainties participate in the all-zero fallback decision',
    )
    assert [
        x for x, status in zip(data.axis(), data.calc_status, strict=True) if status == 'excl'
    ] == (expected_dead), (
        'The calculated status marks only rows with a mixed-column supplied zero as dead'
    )


@pytest.mark.parametrize('program', ['FullProf', 'GSAS-II'])
def test_tof_offset_padding_preserves_fitted_rows_on_interchange(tmp_path, program):
    offset = 37
    measured = [(7000 + 40 * i, 80 + i % 7, 4) for i in range(41)]
    rows = [(offset, 0, 0), *measured]
    setup = powder.experiment_text(
        'tof',
        links='salt 1',
        background='1 7000 10\n2 8600 10',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
            '_instrument.calib_d_to_tof_offset': offset,
            '_instrument.calib_d_to_tof_quadratic': 0,
        },
    )
    header = setup.split('_data.intensity_meas_su\n', 1)[0].replace(
        '_background.order\n_background.coef', '_background.position\n_background.intensity'
    )
    source = powder.write_project(
        tmp_path / 'native',
        'tof',
        experiment=header
        + '_data.intensity_meas_su\n'
        + ''.join(f'{x} {y} {su}\n' for x, y, su in rows),
    )
    project = edi.Project.load(source)
    project.calculate()
    expected = [x for x, _, _ in measured]
    assert fitted_coordinates(project) == expected, (
        'The native pattern fits all measured rows above the calibration offset'
    )
    control = Path(project.export(program, tmp_path / 'exported', fixed=True))
    reopened = edi.Project.load(control)
    reopened.calculate()
    assert fitted_coordinates(reopened) == expected, (
        'Interchange preserves every fitted observation even when padding cannot be represented'
    )


def fitted_coordinates(project):
    experiment = project.experiments[0]
    return restrict_to_included(experiment, experiment.data.axis()).tolist()
