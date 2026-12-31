"""CSV contract from edi issue 223, and CIF parity with the report."""

import csv
import io
import math
import re
import shutil
from decimal import Decimal
from pathlib import Path

import edi
import gemmi
import pytest

from tools.testing.project_fixtures import fixture_project

ROOT = Path(__file__).resolve().parents[3]
COSIO = ROOT / 'tests/fixtures/projects/pd-neut-cwl_cosio-d20_start-1/project'
MAGNETIC_COSIO = fixture_project('pd-neut-cwl_cosio-d20_2k') / 'structures/cosio.edi'
SILICON = ROOT / 'tests/fixtures/projects/pd-neut-tof_si-sepd/project/structures/si.edi'
PATTERN_COLUMNS = [
    'two_theta',
    'intensity_meas',
    'intensity_meas_su',
    'intensity_calc',
    'intensity_bkg',
    'intensity_calc_nuclear[cosio]',
    'intensity_calc_nuclear[si]',
    'intensity_calc_magnetic[cosio]',
]


def write_mixed_project(project_dir):
    shutil.copytree(COSIO, project_dir)
    shutil.copy(MAGNETIC_COSIO, project_dir / 'structures')
    shutil.copy(SILICON, project_dir / 'structures')
    experiment = project_dir / 'experiments/d20.edi'
    experiment.write_text(experiment.read_text().replace('cosio 10.()', 'cosio 10.()\nsi 7.'))


def test_mixed_pattern_csv_has_the_owner_example_columns(tmp_path):
    project_dir = tmp_path / 'mixed'
    write_mixed_project(project_dir)
    project = edi.Project.load(project_dir)
    project.analysis.calculate()
    assert hasattr(project, '_experiment_csv'), (
        'A project exposes the displayed pattern CSV writer'
    )
    header, *rows = csv.reader(io.StringIO(project._experiment_csv(0)))
    assert header == PATTERN_COLUMNS, (
        'CSV follows the prescribed column order and omits the Si magnetic column'
    )
    values = [[float(value) for value in row] for row in rows]
    original = project.experiments['d20'].data
    assert [row[:3] for row in values] == [
        list(point)
        for point in zip(
            original.two_theta, original.intensity_meas, original.intensity_meas_su, strict=True
        )
    ], 'The CSV preserves the measured point, intensity, and uncertainty of every input row'
    measured_decimals = [
        -Decimal(str(value)).as_tuple().exponent for value in original.intensity_meas
    ]
    decimals = max(2, *measured_decimals)
    half_unit = Decimal(5).scaleb(-decimals - 1)
    # Each of the four addends and the total can round by half a unit independently.
    rounded = [tuple(map(Decimal, row[3:])) for row in rows]
    assert all(abs(total - sum(parts)) <= 5 * half_unit for total, *parts in rounded), (
        'The four physical addends reconstruct the total within their combined CSV rounding'
    )
    assert all(any(row[column] > 0 for row in values) for column in (5, 6, 7)), (
        'The fixture exercises all three nonzero contributions'
    )

    isolated = edi.Project.load(project_dir)
    isolated.experiments['d20'].linked_structures['cosio'].scale.value = 0
    isolated.analysis.calculate()
    silicon = isolated.experiments['d20'].data
    assert all(
        math.isclose(
            row[6], total - background, rel_tol=0, abs_tol=float(half_unit) + 8 * math.ulp(total)
        )
        for row, total, background in zip(
            values, silicon.intensity_calc, silicon.intensity_bkg, strict=True
        )
    ), 'Within half a CSV unit, Si matches the calculation with the Co2SiO4 scale set to zero'


@pytest.mark.parametrize(('late_intensity', 'decimals'), [('104', 2), ('104.125', 3)])
def test_calculated_csv_precision_follows_measured_intensities(tmp_path, late_intensity, decimals):
    project_dir = tmp_path / 'mixed'
    write_mixed_project(project_dir)
    experiment_path = project_dir / 'experiments/d20.edi'
    document = gemmi.cif.read_file(str(experiment_path))
    block = document.sole_block()
    measured = block.find_loop('_data.intensity_meas')
    for index, value in enumerate(measured):
        measured[index] = str(round(float(value)))
    measured[len(measured) - 2] = late_intensity
    excluded = (24, 26)
    regions = block.init_loop('_excluded_region.', ['id', 'start', 'end'])
    regions.add_row(['mask', *(str(bound) for bound in excluded)])
    expected_points = [
        tuple(map(Decimal, point))
        for point in zip(
            block.find_loop('_data.two_theta'),
            measured,
            block.find_loop('_data.intensity_meas_su'),
            strict=True,
        )
    ]
    document.write_file(str(experiment_path))

    project = edi.Project.load(project_dir)
    project.analysis.calculate()
    header, *rows = csv.reader(io.StringIO(project._experiment_csv(0)))
    assert header == PATTERN_COLUMNS, (
        'The precision fixture exercises total, background and every structure column'
    )
    assert [tuple(map(Decimal, row[:3])) for row in rows] == expected_points, (
        'CSV preserves each authored coordinate, measured intensity and uncertainty'
    )
    mask = [excluded[0] <= point[0] <= excluded[1] for point in expected_points]
    assert any(mask) and not all(mask), (
        'The authored range contains both excluded and included rows'
    )
    assert all(not any(row[3:]) for row, masked in zip(rows, mask, strict=True) if masked), (
        'Every excluded calculated and per-structure cell is blank'
    )
    fixed = re.compile(rf'-?\d+\.\d{{{decimals}}}')
    data = project.experiments['d20'].data
    for row, masked, total, background in zip(
        rows, mask, data.intensity_calc, data.intensity_bkg, strict=True
    ):
        if masked:
            continue
        assert all(fixed.fullmatch(cell) for cell in row[3:]), (
            'Every included calculated cell uses the same measured-intensity decimal precision'
        )
        assert row[3:5] == [f'{value:.{decimals}f}' for value in (total, background)], (
            'CSV rounds the independently retrieved total and background at the chosen precision'
        )


def test_structure_cif_matches_the_report_structure_block(tmp_path):
    project_dir = tmp_path / 'report'
    shutil.copytree(COSIO, project_dir)
    project = edi.Project.load(project_dir)
    assert hasattr(project, '_structure_cif_text'), 'Structure export provides a standalone CIF'
    standalone = gemmi.cif.read_string(project._structure_cif_text(0))
    report = gemmi.cif.read_string(project._report_cif_text())
    structure = standalone.find_block('cosio')
    assert structure is not None, 'The structure export includes the chosen Co2SiO4 datablock'
    report_structure = report.find_block(structure.name)
    assert report_structure is not None, (
        'The same structure datablock appears in the complete report CIF'
    )
    assert structure.as_string() == report_structure.as_string(), (
        'Standalone CIF preserves every structure item and loop written by the report'
    )
