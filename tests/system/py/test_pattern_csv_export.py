"""CSV contract from edi issue 223, and CIF parity with the report."""

import csv
import io
import math
import shutil
from pathlib import Path

import edi
import gemmi

ROOT = Path(__file__).resolve().parents[3]
COSIO = ROOT / 'docs/user/cli/pd-neut-cwl_cosio-d20_start-1/project'
MAGNETIC_COSIO = ROOT / 'docs/user/cli/pd-neut-cwl_cosio-d20_2k/project/structures/cosio.edi'
SILICON = ROOT / 'docs/user/cli/pd-neut-tof_si-sepd/project/structures/si.edi'


def test_mixed_pattern_csv_has_the_owner_example_columns(tmp_path):
    project_dir = tmp_path / 'mixed'
    shutil.copytree(COSIO, project_dir)
    shutil.copy(MAGNETIC_COSIO, project_dir / 'structures')
    shutil.copy(SILICON, project_dir / 'structures')
    experiment = project_dir / 'experiments/d20.edi'
    experiment.write_text(experiment.read_text().replace('cosio 10.()', 'cosio 10.()\nsi 7.'))
    project = edi.Project.load(project_dir)
    project.analysis.calculate()
    assert hasattr(project, '_experiment_csv'), (
        'A project exposes the displayed pattern CSV writer'
    )
    header, *rows = csv.reader(io.StringIO(project._experiment_csv(0)))
    assert header == [
        'two_theta',
        'intensity_meas',
        'intensity_meas_su',
        'intensity_calc',
        'intensity_bkg',
        'intensity_calc_nuclear[cosio]',
        'intensity_calc_nuclear[si]',
        'intensity_calc_magnetic[cosio]',
    ], 'CSV follows the prescribed column order and omits the Si magnetic column'
    values = [[float(value) for value in row] for row in rows]
    original = project.experiments['d20'].data
    assert [row[:3] for row in values] == [
        list(point)
        for point in zip(
            original.two_theta, original.intensity_meas, original.intensity_meas_su, strict=True
        )
    ], 'The CSV preserves the measured point, intensity, and uncertainty of every input row'
    assert all(
        math.isclose(total, math.fsum([background, nuclear, silicon, magnetic]), rel_tol=2e-12)
        for _, _, _, total, background, nuclear, silicon, magnetic in values
    ), 'Background and the three physical contributions reconstruct the total at every point'
    assert all(any(row[column] > 0 for row in values) for column in (5, 6, 7)), (
        'The fixture exercises all three nonzero contributions'
    )

    isolated = edi.Project.load(project_dir)
    isolated.experiments['d20'].linked_structures['cosio'].scale.value = 0
    isolated.analysis.calculate()
    silicon = isolated.experiments['d20'].data
    assert all(
        math.isclose(row[6], total - background, rel_tol=2e-11, abs_tol=8 * math.ulp(total))
        for row, total, background in zip(
            values, silicon.intensity_calc, silicon.intensity_bkg, strict=True
        )
    ), 'The Si column matches a separate calculation with the Co2SiO4 scale set to zero'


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
