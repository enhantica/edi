"""Write the small projects of one released version with that version's own wheel.

Download the published wheel and run, for example,

    python -I tests/fixtures/released_projects/generate.py 26.21 easydiffraction-26.21-*.whl

The script unpacks the wheel and imports `edi` from it, so every file and every number in
`expected.json` is the release's own output. Another version than the one named is refused.
"""

import hashlib
import json
import shutil
import subprocess
import sys
import tarfile
import tempfile
from importlib import metadata
from io import BytesIO
from pathlib import Path

if __name__ == '__main__':
    WHEEL = tempfile.TemporaryDirectory()
    shutil.unpack_archive(sys.argv[2], WHEEL.name, 'zip')
    sys.path.insert(0, WHEEL.name)

import edi
import numpy as np

HERE = Path(__file__).resolve().parent
COMMAND = 'python -I tests/fixtures/released_projects/generate.py {} {}'
# A structure whose CIF holds a mark in quotes where its parent belongs.
ORDINARY = """data_{name}
_cell_length_a 4
_cell_length_b 5
_cell_length_c 6
_cell_angle_alpha 90
_cell_angle_beta 90
_cell_angle_gamma 90
_space_group_name_H-M_alt 'P 1'
{parent}
loop_
_atom_site_label
_atom_site_type_symbol
_atom_site_fract_x
_atom_site_fract_y
_atom_site_fract_z
_atom_site_occupancy
_atom_site_B_iso_or_equiv
A Ho 0 0 0 1 0.5
"""
MAGNETIC = (
    ORDINARY
    + """loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
1 x,y,z,+1
loop_
_atom_site_moment.label
_atom_site_moment.crystalaxis_x
_atom_site_moment.crystalaxis_y
_atom_site_moment.crystalaxis_z
A 1.5 0 0
"""
)
NAME, NUMBER = '_parent_space_group.name_H-M_alt', '_parent_space_group.IT_number'
PARENTS = {
    'symbol_unknown': f"{NAME} '?'\n{NUMBER} 1",
    'symbol_none': f"{NAME} '.'\n{NUMBER} 1",
    'number_unknown': f"{NAME} 'P 1'\n{NUMBER} '?'",
    'number_none': f"{NAME} 'P 1'\n{NUMBER} '.'",
    'both_unknown': f"{NAME} '?'\n{NUMBER} '?'",
}
PATTERN = """data_bank
_easydiffraction_experiment_type.sample_form powder
_easydiffraction_experiment_type.beam_mode 'constant wavelength'
_easydiffraction_experiment_type.radiation_probe neutron
_easydiffraction_experiment_type.scattering_type bragg
_easydiffraction_peak.type cwl-gaussian
_diffrn_radiation_wavelength.value 1.54
loop_
_pd_phase_block.id
_pd_phase_block.scale
{links}
loop_
_pd_meas.2theta_scan
_pd_meas.intensity_total
_pd_meas.intensity_total_su
{points}
"""
NUCLEAR = """data_phase
_edi.schema_version 3
_cell.length_a 4
_cell.length_b 4
_cell.length_c 4
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m "P m -3 m"
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.wyckoff_letter
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
A Fe 0 0 0 a 1 0.5 Biso
"""
BANK = """data_bank
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.beam_mode "constant wavelength"
_peak.type cwl-tch-pseudo-voigt
_peak.broad_gauss_u 0
_peak.broad_gauss_v 0
_peak.broad_gauss_w 0.15
_peak.broad_lorentz_x 0
_peak.broad_lorentz_y 0
_peak.cutoff_fwhm 5
_instrument.setup_wavelength 1.54
_instrument.calib_twotheta_offset 0
loop_
_linked_structure.structure_id
_linked_structure.scale
phase 1.0()

_background.type line-segment
loop_
_background.id
_background.position
_background.intensity
1 18 20()
2 36 20

loop_
_data.two_theta
_data.intensity_meas
_data.intensity_meas_su
"""
ANALYSIS = '_edi.schema_version 3\n_fitting_mode.type {mode}\n_minimizer.max_iterations 40\n'
SCAN = '_sequential_fit.data_dir experiments/scan\n_sequential_fit.file_pattern *.xy\n'
OTHER_ATOM = 'B Fe 0.5 0.5 0.5 b 1 0.01 Uiso\n'
TIE = """
loop_
_alias.id
_alias.parameter_unique_name
a phase.atom_site.A.adp_iso
b phase.atom_site.B.adp_iso

loop_
_constraint.id
_constraint.expression
tie "b = a"
"""
# The peaks of the cell stand at 22.21 and 31.59 degrees.
GRID = [18 + 0.25 * step for step in range(73)]


def counts(height):
    """Two peaks on a flat background, in whole counts from a closed form."""
    return [
        round(
            20
            + height * np.exp(-(((x - 22.21) / 0.33) ** 2))
            + 1.4 * height * np.exp(-(((x - 31.59) / 0.33) ** 2))
        )
        for x in GRID
    ]


def rows(values, uncertainty=lambda _, value: f'{max(value, 1) ** 0.5:.3f}'):
    return [
        f'{x:g} {value} {uncertainty(index, value)}'
        for index, (x, value) in enumerate(zip(GRID, values, strict=True))
    ]


def nuclear(root, points, mode='single'):
    """Write a project's input by hand; the release then opens it."""
    for folder in ('structures', 'experiments', 'analysis'):
        (root / folder).mkdir(parents=True)
    (root / 'project.edi').write_text('_edi.schema_version 3\n_metadata.name small\n')
    (root / 'structures/phase.edi').write_text(NUCLEAR)
    (root / 'experiments/bank.edi').write_text(BANK + '\n'.join(points) + '\n')
    (root / 'analysis/analysis.edi').write_text(ANALYSIS.format(mode=mode))
    return root


def parent_marks(_):
    """Import each CIF the release takes; from 26.18.2 on it refuses the magnetic ones."""
    project = edi.Project()
    project.experiments.clear()
    project.structures.clear()
    for prefix, text in (('ordinary', ORDINARY), ('magnetic', MAGNETIC)):
        for name, parent in PARENTS.items():
            try:
                project.structures.add_from_cif_str(
                    text.format(name=f'{prefix}_{name}', parent=parent)
                )
            except (ValueError, edi.IoError) as refusal:
                print(f'{prefix}_{name} is not imported: {refusal}')
    links = '\n'.join(f'{structure.name} 1' for structure in project.structures)
    points = '\n'.join(f'{13 + 0.25 * step:g} {20 + step} 5' for step in range(41))
    pattern = PATTERN.format(links=links, points=points)
    try:
        project.experiments.add_from_cif_str(pattern)
    except edi.IoError:  # 2026.11.14 asks for the offset of the angle
        offset = '_diffrn_radiation_wavelength.value 1.54\n_pd_calib.2theta_offset 0\n'
        project.experiments.add_from_cif_str(
            pattern.replace('_diffrn_radiation_wavelength.value 1.54\n', offset)
        )
    return project


def fitted(root):
    project = edi.Project.load(str(nuclear(root, rows(counts(400)))))
    project.analysis.fit()
    return project


def scan(root):
    nuclear(root, rows(counts(400)), 'sequential')
    with (root / 'analysis/analysis.edi').open('a') as analysis:
        analysis.write(SCAN)
    (root / 'experiments/scan').mkdir()
    for index, height in enumerate((400, 440, 480), start=1):
        text = '\n'.join(rows(counts(height))) + '\n'
        (root / f'experiments/scan/{index:02d}.xy').write_text(text)
    project = edi.Project.load(str(root))
    project.analysis.fit()
    return project


def zero_counts(root):
    return edi.Project.load(str(nuclear(root, rows([0] * len(GRID)))))


def not_measured(root):
    """Keep three points without an uncertainty, which 26.20.2 was the first to open."""
    points = rows(
        counts(400), lambda index, value: 0 if index < 3 else f'{max(value, 1) ** 0.5:.3f}'
    )
    return edi.Project.load(str(nuclear(root, points)))


def mixed_displacements(root):
    """Fit with a B tied to a U, which 26.21 was the last to do."""
    nuclear(root, rows(counts(400)))
    structure = root / 'structures/phase.edi'
    structure.write_text(
        NUCLEAR.rstrip('\n').replace('0.5 Biso', '0.5() Biso') + '\n' + OTHER_ATOM
    )
    with (root / 'analysis/analysis.edi').open('a') as analysis:
        analysis.write(TIE)
    project = edi.Project.load(str(root))
    project.analysis.fit()
    return project


# What an earlier Save report left in the folder: the page, and the list that names it.
SAVED_REPORT = {
    'reports/small.html': b'<html>The report saved before</html>\n',
    'reports/report.edi': b"""_edi.schema_version 3

loop_
_report_file.format
_report_file.name
_report_file.saved
_report_file.project_last_modified
_report_file.digest
html small.html 2026-12-20T10:00:00Z 2026-12-20T09:00:00Z 6934ae4d8f553636
""",
}


def replaced(files, path, old, new):
    if files[path].count(old) != 1:
        raise ValueError(f'The release saved {old!r} once in {path}')
    files[path] = files[path].replace(old, new)


def project_files(name):
    """The files of a project here that a test may ask to fit.

    edi refuses the ones with a B tied to a U, which also hold a saved report, and fits
    `fitted` and `untied_scan`, the same commands on a project that waits for nothing.
    """
    source = {
        'fitted': 'fitted',
        'mixed_displacements': 'mixed_displacements',
        'another_number': 'mixed_displacements',
        'untied_scan': 'scan',
        'tied_scan': 'scan',
    }.get(name)
    if source is None:
        return {}
    root = Path(__file__).parent / '26.21' / source
    files = {
        path.relative_to(root).as_posix(): path.read_bytes()
        for path in root.rglob('*')
        if path.is_file()
    }
    structure, analysis = 'structures/phase.edi', 'analysis/analysis.edi'
    if name == 'another_number':
        # B has a number of its own, so that a tie worked out again at the open would show.
        replaced(files, structure, b' 1.54(16) Uiso', b' 0.77(5) Uiso')
    if source == 'scan':
        atom = b'A Fe 0 0 0 a 1 1 0.5 Biso\n'
        replaced(files, structure, atom, atom + b'B Fe 0.5 0.5 0.5 b 1 1 0.5 Uiso\n')
    if name == 'tied_scan':
        mode = b'_fitting_mode.type sequential\n'
        replaced(files, analysis, mode, mode + TIE.encode())
    if name not in {'fitted', 'untied_scan'}:
        files.update(SAVED_REPORT)
    return files


CASES = {
    'parent_marks': parent_marks,
    'fitted': fitted,
    'scan': scan,
    'zero_counts': zero_counts,
    'not_measured': not_measured,
    'mixed_displacements': mixed_displacements,
}
OPENS_NOT_MEASURED = ('26.20.2', '26.21')

# Small examples of the releases, one for each kind the projects above do not have.
EXAMPLES = {
    '2026.11.14': {
        'single_crystal': 'sc-neut-cwl_pr2nio4-5c2',
        'anisotropic_displacements': 'sc-neut-cwl_tb2ti2o7-heidi_anisotropic-adp',
        'time_of_flight': 'pd-neut-tof_diamond-dream_mcstas',
        'x_ray_doublet': 'pd-xray-cwl_lam7o3-p021',
        'two_vectors_asymmetric_peaks': 'pd-neut-cwl_cosio-d20_2k',
    },
    '26.19': {
        'magnetic': 'pd-neut-cwl_ho2banio5-d1b',
        'le_bail': 'pd-neut-cwl_lbco-hrpt_le-bail',
        'strain_coefficients': 'pd-neut-cwl_lamn-3t2',
    },
}


def example(version, name, folder):
    """Open an example as the release shipped it, from its tag."""
    source = f'docs/user/cli/{name}/project'
    archive = subprocess.check_output(
        ['git', 'archive', f'v{version}', source], cwd=HERE.parents[2], timeout=60
    )
    with tarfile.open(fileobj=BytesIO(archive)) as tar:
        tar.extractall(folder, filter='data')
    project = edi.Project.load(str(folder / source))
    project.analysis.calculate()
    return project


def free_parameters(project):
    """Return the value and uncertainty of each free parameter, in the project's order."""
    return [
        [parameter.value, parameter.uncertainty or None]
        for parameter in project.parameters
        if parameter.free
    ]


def facts(project):
    """Return the names, and the points and chi-square of each pattern as it is drawn."""
    project.analysis.calculate()
    banks = {}
    for experiment in project.experiments:
        # A single crystal has a list of reflections in place of a pattern.
        table = experiment.data if hasattr(experiment.data, 'intensity_calc') else experiment.refln
        measured, calculated, su = (
            np.asarray(getattr(table, column), dtype=float)
            for column in ('intensity_meas', 'intensity_calc', 'intensity_meas_su')
        )
        used = (su > 0) & np.isfinite(calculated)  # an excluded point is not calculated
        residual = (measured[used] - calculated[used]) / su[used]
        banks[experiment.name] = {
            'points': int(used.sum()),
            'chi_square': float(residual @ residual),
        }
    return {'structures': sorted(s.name for s in project.structures), 'datasets': banks}


def main(version, wheel):
    if metadata.version('easydiffraction') != version:
        raise SystemExit(f'{wheel} is not version {version}')
    target = HERE / version
    shutil.rmtree(target, ignore_errors=True)
    expected = {
        'version': version,
        'command': COMMAND.format(version, wheel.name),
        'wheel_sha256': hashlib.sha256(wheel.read_bytes()).hexdigest(),
        'projects': {},
    }
    for name, write in CASES.items():
        if name == 'not_measured' and version not in OPENS_NOT_MEASURED:
            continue
        with tempfile.TemporaryDirectory() as folder:
            write(Path(folder) / 'input').save_as(str(target / name))
        expected['projects'][name] = facts(edi.Project.load(str(target / name)))
    for name, source in EXAMPLES.get(version, {}).items():
        with tempfile.TemporaryDirectory() as folder:
            example(version, source, Path(folder)).save_as(str(target / name))
        expected['projects'][name] = facts(edi.Project.load(str(target / name)))
    for name, record in expected['projects'].items():
        record['free'] = free_parameters(edi.Project.load(str(target / name)))
    (target / 'expected.json').write_text(json.dumps(expected, indent=1) + '\n')


if __name__ == '__main__':
    main(sys.argv[1], Path(sys.argv[2]))
