"""NiO as two phases: the nuclear one, and one of magnetic peaks alone in the magnetic cell.

The pattern is the simulated one of the example pd-neut-cwl_nio-d20_synthetic. Its PROVENANCE.md
gives the values it was calculated from. Unpolarised neutrons add the two kinds of peaks, so the
two phases together give the same pattern as the one structure of the example.
"""

import shutil
from pathlib import Path
from tempfile import TemporaryDirectory

import edi

ROOT = Path(__file__).parents[3]
EXAMPLE = ROOT / 'tests/fixtures/projects/pd-neut-cwl_nio-d20_synthetic/project'
MOMENT = 1.911  # Bohr magnetons, the size of the Ni moment the pattern was calculated from
NUCLEAR = """data_nio

_space_group.name_H-M_alt "F m -3 m"
_space_group.IT_coordinate_system_code 1

_cell.length_a 4.175
_cell.length_b 4.175
_cell.length_c 4.175
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90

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
Ni Ni 0 0 0 a 1 0.3 Biso
O O 0.5 0.5 0.5 b 1 0.4 Biso

_edi.schema_version 3
"""
IRON_SCALE = 20
WIDTH_W = 0.41  # that of the pattern; the project starts at 0.6
IRON = """data_iron

_space_group.name_H-M_alt "I m -3 m"
_space_group.IT_coordinate_system_code 1

_cell.length_a 2.866
_cell.length_b 2.866
_cell.length_c 2.866
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90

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
Fe Fe 0 0 0 a 1 0.35 Biso

_edi.schema_version 3
"""
NO_NUCLEAR_PEAKS = """
loop_
_scattering_length.type_symbol
_scattering_length.length_fm
Ni 0
O 0

_structure_view"""


# The start of the moment along a of each project, in Bohr magnetons.
STARTS = {'moment-none': 0.0, 'moment-small': 0.1, 'moment-large': 2.0, 'beside-iron': 0.0}


def project_files(name):
    """Return the named project's files by their path, or none for an unknown name."""
    if name not in STARTS:
        return {}
    with TemporaryDirectory() as parent:
        folder = Path(parent) / name
        iron = name == 'beside-iron'
        write_project(folder, STARTS[name], iron=iron)
        if iron:
            add_iron(folder, edi.Project.load(str(folder)))
        return {
            path.relative_to(folder).as_posix(): path.read_bytes()
            for path in folder.rglob('*')
            if path.is_file()
        }


def _replaced(text, old, new):
    assert text.count(old) == 1, f'The example has one {old!r}'
    return text.replace(old, new)


def write_project(folder, along, *, iron=False):
    """Write the project; `along` is the start of the moment along a, in Bohr magnetons.

    With `iron` the project has a second nuclear phase. The caller adds its peaks to the pattern.
    """
    shutil.copytree(EXAMPLE, folder)
    structure = folder / 'structures/nio.edi'
    text = _replaced(structure.read_text('utf-8'), 'data_nio\n', 'data_nio_magnetic\n')
    text = _replaced(text, '\n_structure_view', NO_NUCLEAR_PEAKS)
    text = _replaced(
        text,
        'Ni 0.5 0.5() -1 My,My,Mz 1.22474 144.7356 45',
        f'Ni {along} {along}() {-2 * along} My,My,Mz . . .',
    )
    (folder / 'structures/nio_magnetic.edi').write_text(text, 'utf-8')
    structure.write_text(NUCLEAR, 'utf-8')
    if iron:
        (folder / 'structures/iron.edi').write_text(IRON, 'utf-8')
    experiment = folder / 'experiments/d20.edi'
    # The magnetic cell holds 8 nuclear cells, so its scale is 64 times smaller.
    scales = 'nio 4.5()\nnio_magnetic 0.0703125\n' + ('iron 1\n' if iron else '')
    text = _replaced(experiment.read_text('utf-8'), 'nio 0.07()\n', scales)
    experiment.write_text(text, 'utf-8')
    analysis = folder / 'analysis/analysis.edi'
    text = analysis.read_text('utf-8').replace(' nio.', ' nio_magnetic.')
    analysis.write_text(text, 'utf-8')


def add_iron(folder, project):
    """Add the peaks of the iron phase to the measured points of the saved project.

    They are calculated by the program, so they only make the second phase visible. The moment
    a test compares with is still that of the simulated pattern.
    """
    bank = project.experiments[0]
    bank.linked_structures['nio'].scale.value = 0
    bank.linked_structures['nio_magnetic'].scale.value = 0
    for point in bank.background:
        point.intensity.value = 0
    bank.linked_structures['iron'].scale.value = IRON_SCALE
    bank.instrument_profile.broad_gauss_w.value = WIDTH_W
    project.calculate()
    peaks = iter(bank.data.intensity_calc)
    experiment = folder / 'experiments/d20.edi'
    head, mark, rows = experiment.read_text('utf-8').partition('_data.intensity_meas_su\n')
    lines = []
    for row in rows.splitlines():
        cells = row.split()
        if len(cells) != 3:
            lines.append(row)
            continue
        total = float(cells[1]) + next(peaks)
        lines.append(f'{cells[0]} {total:.3f} {total**0.5:.3f}')
    assert next(peaks, None) is None, 'Each point of the pattern has its peaks added'
    text = head.replace('()', '') + mark + '\n'.join(lines) + '\n'
    experiment.write_text(text, 'utf-8')
    for path in (folder / 'structures').glob('*.edi'):
        path.write_text(path.read_text('utf-8').replace('()', ''), 'utf-8')
