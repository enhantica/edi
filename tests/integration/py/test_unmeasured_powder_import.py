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


def topas_copy(control):
    """The data rows of an exported TOPAS copy and the ranges its control file excludes."""
    statements = [line.split() for line in control.read_text(encoding='ascii').splitlines()]
    start = next(float(line[1]) for line in statements if line and line[0] == 'start_X')
    finish = next(float(line[1]) for line in statements if line and line[0] == 'finish_X')
    exclusions = [
        (float(line[1]), float(line[2])) for line in statements if line and line[0] == 'exclude'
    ]
    rows = [tuple(row) for row in np.loadtxt(next(control.parent.glob('*.xye'))).tolist()]
    return [row for row in rows if start <= row[0] <= finish], exclusions


def fitted_rows(project):
    """Every point a fit of the first experiment takes, with its counts and uncertainty."""
    experiment = project.experiments[0]
    data = experiment.data
    kept = set(restrict_to_included(experiment, data.axis()).tolist())
    rows = zip(data.axis(), data.intensity_meas, data.intensity_meas_su, strict=True)
    return [row for row in rows if row[0] in kept]


@pytest.mark.parametrize('program', ['TOPAS', 'FullProf'])
def test_unmeasured_singleton_is_absent_from_the_program_copy(tmp_path, program):
    control, dead = source_with_dead_channel(tmp_path, program)
    project = edi.Project.load(control)
    experiment = project.experiments[0]
    assert tuple(experiment.unmeasured_regions) == ((dead, dead),), (
        'An imported explicit zero s.u. lists exactly the sampled point as an unmeasured run'
    )
    assert not experiment.excluded_regions, 'Import leaves the stored user region table empty'
    assert_only_channel_excluded(project, dead)
    data = experiment.data
    source = zip(data.axis(), data.intensity_meas, data.intensity_meas_su, strict=True)
    measured = [row for row in source if row[0] != dead]
    authored = (
        [(x, 125, 4) for x in np.linspace(18, 30, 49) if x != dead]
        if program == 'TOPAS'
        else [row for row in powder.observations('tof') if row[0] != dead]
    )
    assert measured == authored, 'Import keeps every authored measured row unchanged'
    exported = Path(project.export(program, tmp_path / 'exported', fixed=True))
    if program == 'TOPAS':
        rows, exclusions = topas_copy(exported)
    else:
        reopened = edi.Project.load(exported)
        data = reopened.experiments[0].data
        rows = list(zip(data.axis(), data.intensity_meas, data.intensity_meas_su, strict=True))
        exclusions = list(reopened.experiments[0].excluded_regions)
        assert not reopened.experiments[0].unmeasured_regions, (
            'The unmeasured point does not come back with the copy'
        )
    assert rows == measured, (
        'The copy leaves out exactly the unmeasured point and keeps every measured row in place'
    )
    assert exclusions == [], 'The copy holds no excluded region that the user did not make'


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
    assert list(data.axis()) == [x for x, _, _ in included], (
        'The FullProf copy holds no row for a channel that was not measured'
    )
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
    # All rows except two derive their positive uncertainties. Only the two
    # explicitly supplied rows can mark a channel as unmeasured.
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
    path.write_text(original, encoding='ascii')
    imported = edi.Project.load(exported)
    imported.calculate()
    data = imported.experiments[0].data
    assert list(data.axis()) == [x for x, _, _ in rows], (
        'Import retains every authored observation'
    )
    expected_dead = [target] if supplied_positive else [target, positive]
    expected_sigma = [
        0 if x in expected_dead else su if x == positive else np.sqrt(y) for x, y, su in rows
    ]
    np.testing.assert_allclose(
        data.intensity_meas_su,
        expected_sigma,
        err_msg='Keep supplied zeros beside derived or supplied positive uncertainties',
    )
    assert [
        x for x, status in zip(data.axis(), data.calc_status, strict=True) if status == 'excl'
    ] == expected_dead, 'The calculated status marks only the supplied zeros as dead'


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
    return [x for x, _, _ in fitted_rows(project)]


def powder_source(directory, mode, rows, *, background='line-segment', sections=''):
    """A powder project of `rows`, whose background spans the whole authored grid."""
    first, last = rows[0][0], rows[-1][0]
    if background == 'chebyshev':
        setup = powder.experiment_text(
            mode,
            sections=sections,
            overrides={'_background.x_min': first, '_background.x_max': last},
        )
    else:
        setup = powder.experiment_text(
            mode,
            sections=sections,
            background=f'1 {first} 10\n2 {last} 10',
            overrides={
                '_background.type': 'line-segment',
                '_background.x_min': None,
                '_background.x_max': None,
            },
        ).replace(
            '_background.order\n_background.coef', '_background.position\n_background.intensity'
        )
    header, separator, _ = setup.partition('_data.intensity_meas_su\n')
    table = ''.join(f'{x} {y} {su}\n' for x, y, su in rows)
    return powder.write_project(directory, mode, experiment=header + separator + table)


@pytest.mark.parametrize('mode', ['neutron', 'tof'])
@pytest.mark.parametrize('background', ['line-segment', 'chebyshev'])
def test_fullprof_copy_ends_at_the_last_measured_point(tmp_path, mode, background):
    rows = powder.observations(mode)
    x, y, _ = rows[-1]
    rows[-1] = (x, y, 0)
    source = powder_source(tmp_path / 'native', mode, rows, background=background)
    exported = edi.Project.load(source).export('FullProf', tmp_path / 'copy', fixed=True)
    assert fitted_rows(edi.Project.load(exported)) == rows[:-1], (
        'A FullProf copy fits the measured rows alone when the last point was not measured'
    )


@pytest.mark.parametrize('mode', ['neutron', 'tof'])
@pytest.mark.parametrize('edges', ['measured', 'unmeasured'])
def test_fullprof_data_file_has_six_lines_before_the_first_measured_point(tmp_path, mode, edges):
    rows = powder.observations(mode)
    measured = rows
    if edges == 'unmeasured':
        measured = rows[1:-1]
        rows = [(*rows[0][:2], 0), *measured, (*rows[-1][:2], 0)]
    source = powder_source(tmp_path / 'native', mode, rows)
    control = Path(edi.Project.load(source).export('FullProf', tmp_path / 'copy', fixed=True))
    lines = (control.parent / 'pattern_1.dat').read_text(encoding='ascii').splitlines()
    # FullProf 8.50 takes the first six lines of an XYDATA file for its heading, whatever they
    # hold: a run of fp2k on a file with five such lines leaves out the first point.
    assert lines[0].split()[0] == 'XYDATA', 'The heading names the format'
    points = [tuple(float(value) for value in line.split()) for line in lines[6:]]
    assert points[0] == measured[0], 'The first measured point is the seventh line'
    assert points[-1] == measured[-1], 'The last measured point is the last line'
    assert points == measured, 'Every measured point is in the file once, in place'


@pytest.mark.parametrize('program', ['FullProf', 'TOPAS', 'GSAS-II', 'cryspy'])
def test_many_empty_bins_leave_only_the_user_regions_in_a_copy(tmp_path, program):
    # 60 separate empty bins, a gap of 20 and one bin inside the user's first region.
    # FullProf 8.50 stops above 30 excluded regions in a pattern.
    dead = {*range(100, 400, 5), *range(1000, 1020), 410}
    rows = [
        (x, 0 if i in dead else y, 0 if i in dead else su)
        for i, (x, y, su) in enumerate(powder.observations('neutron'))
    ]
    # Row i lies at 10 + i / 20 degrees: rows 405 to 415, and row 1500 alone.
    regions = [(30.25, 30.75), (85, 85)]
    table = 'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
    table += ''.join(f'{i} {start} {end}\n' for i, (start, end) in enumerate(regions, start=1))
    measured = [row for i, row in enumerate(rows) if i not in dead | {*range(405, 416), 1500}]
    project = edi.Project.load(powder_source(tmp_path / 'native', 'neutron', rows, sections=table))
    assert len(project.experiments[0].unmeasured_regions) == 62, (
        'Python lists each of the 62 unmeasured places, the one inside a user region too'
    )
    assert fitted_rows(project) == measured, (
        'The project fits the measured rows outside the regions'
    )
    exported = Path(project.export(program, tmp_path / 'copy', fixed=True))
    if program == 'TOPAS':
        written, exclusions = topas_copy(exported)
        copied = [
            row for row in written if not any(low <= row[0] <= high for low, high in exclusions)
        ]
    else:
        reopened = edi.Project.load(exported)
        exclusions = list(reopened.experiments[0].excluded_regions)
        copied = fitted_rows(reopened)
    assert len(exclusions) == len(regions), 'The copy holds the two user regions and no other'
    assert copied == measured, 'The copy fits every measured row, none lost, moved or added'
