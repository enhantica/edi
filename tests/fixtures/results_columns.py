"""Committed examples with a few free values each, to see what the results files hold of a fit."""

import re
import shutil
import tempfile
from pathlib import Path

PROJECTS = Path(__file__).parent / 'projects'
LAMN = 'pd-neut-cwl_lamn-3t2'
WISH = 'pd-neut-tof_ho2bacuo5-wish'
Z_LINE = '_instrument_profile.broad_lorentz_y 0\n'
SIZE_ROWS = (
    'loop_\n_microstructure_size_coefficient.structure_id\n'
    '_microstructure_size_coefficient.basis_label\n_microstructure_size_coefficient.value\n'
    'LaMnO3 S11 23\nLaMnO3 S22 23\nLaMnO3 S33 23\n'
)
SIZE_MODEL = (
    'loop_\n_microstructure.structure_id\n_microstructure.size_model\n'
    '_microstructure.strain_model\n_microstructure.size_mixing\n_microstructure.strain_mixing\n'
    'LaMnO3 ellipsoid stephens 0.5() 0.5()\n\n' + SIZE_ROWS
)
DATA = re.compile(r'(?m)^loop_\n((?:_(?:data|refln)\.\w+\n)+)((?:(?!_|loop_|\n).+\n?)+)')

# The example, its one experiment kept, the tags of the values a fit varies beside the scale, and
# how the names of those values end.
CASES = {
    'crystal-extinction': (
        'sc-neut-cwl_tb2ti2o7-heidi_isotropic-extinction',
        'heidi',
        ('_extinction.domain_radius', '_extinction.mosaic_spread'),
        ('extinction.domain_radius', 'extinction.mosaic_spread'),
    ),
    'crystal-extinction-by-direction': (
        'sc-neut-cwl_cosio-heidi',
        'heidi_2k5',
        tuple(f'_extinction.coefficient_{axis}{axis}' for axis in '123'),
        tuple(f'extinction.coefficient_{axis}{axis}' for axis in '123'),
    ),
    'powder-extinction': (WISH, 'wish_2_9', ('_linked_structure.extinction',), ('.extinction',)),
    'mode-amplitudes': (
        'pd-neut-cwl_ceb6-d20',
        'd20',
        ('_iso_magneticmode_value',),
        ('iso_magneticmode.1.value', 'iso_magneticmode.2.value'),
    ),
    'special-reflections': (
        WISH,
        'wish_2_9',
        ('_special_reflection.broad_lorentz_gamma_0', '_special_reflection.calib_d_to_tof_offset'),
        (
            'special_reflection.1.broad_lorentz_gamma_0',
            'special_reflection.1.calib_d_to_tof_offset',
        ),
    ),
    'bank-calibration': (
        WISH,
        'wish_2_9',
        ('_instrument.calib_d_to_tof_offset', '_instrument.calib_d_to_tof_quadratic'),
        ('instrument.calib_d_to_tof_offset', 'instrument.calib_d_to_tof_quadratic'),
    ),
    'lorentzian-z': (LAMN, 'pattern', (), ('instrument_profile.broad_lorentz_z',)),
    'size-and-strain-mixing': (LAMN, 'pattern', (), ('.size_mixing', '.strain_mixing')),
}

LOCKED = '_instrument_file.name given.irf\n_instrument_file.locked yes\n'
# A case with one more value marked free in its file, and how the name of that value ends. The size
# of the first is one number, which no mixing divides; the others stand beside an instrument file
# an older edi locked.
MARKED = {
    'idle-mixing': ('size-and-strain-mixing', '.size_mixing'),
    'locked-peak-correction': ('size-and-strain-mixing', 'peak_correction.broad_gauss_w'),
    'locked-instrument-correction': (
        'bank-calibration',
        'instrument_correction.calib_d_to_tof_linear',
    ),
}


def _mark(text, name):
    if name == 'idle-mixing':
        text = text.replace(SIZE_ROWS, '')
        return text.replace('LaMnO3 ellipsoid', 'LaMnO3 isotropic')
    line = {
        'locked-peak-correction': '_peak_correction.broad_gauss_w 0.01()\n',
        'locked-instrument-correction': '_instrument_correction.calib_d_to_tof_linear 1.5()\n',
    }[name]
    return text.replace('\n_absorption.type', f'\n{LOCKED}{line}\n_absorption.type')


def _free(text, tag):
    """Mark the values of one tag free: a line of its own, or a column of its loop."""
    text, lines = re.subn(rf'(?m)^({re.escape(tag)} +[-+.\deE]+)$', r'\1()', text)
    if lines:
        return text
    found = re.search(
        rf'(?m)^loop_\n((?:_.*\n)*{re.escape(tag)}\n(?:_.*\n)*)((?:(?!_|loop_|\n).+\n?)+)', text
    )
    if not found:
        return text
    place, rows = found[1].split().index(tag), []
    for row in found[2].splitlines():
        fields = re.findall(r'"[^"]*"|\S+', row)
        if fields[place] not in {'.', '?'}:
            fields[place] += '()'
        rows.append(' '.join(fields))
    return text[: found.start(2)] + '\n'.join(rows) + '\n' + text[found.end(2) :]


def _long_spacings(text, shortest=20000):
    """The measured points above a flight time, where few reflections lie (about 2 Å here)."""
    found = DATA.search(text)
    if not found:
        return text
    place = [tag.split('.')[1] for tag in found[1].split()].index('time_of_flight')
    rows = [
        row for row in found[2].splitlines(keepends=True) if float(row.split()[place]) >= shortest
    ]
    return text[: found.start(2)] + ''.join(rows) + text[found.end(2) :]


def _write(root, case):
    example, experiment, tags, _ = CASES[case]
    shutil.copytree(PROJECTS / example / 'project', root)
    for file in (root / 'experiments').glob('*.edi'):
        blocks = re.split(r'(?m)^(?=data_)', file.read_text(encoding='utf-8'))
        kept = [block for block in blocks if block.split('\n', 1)[0] == f'data_{experiment}']
        if kept:
            file.write_text(kept[0], encoding='utf-8')
        else:
            file.unlink()
    (source,) = (root / 'experiments').glob('*.edi')
    linked = source.read_text(encoding='utf-8')
    for file in (root / 'structures').glob('*.edi'):
        if not re.search(
            rf'(?m)^{re.escape(file.stem)} |structure_id +{re.escape(file.stem)}$', linked
        ):
            file.unlink()
    for file in (*(root / 'experiments').glob('*.edi'), *(root / 'structures').glob('*.edi')):
        text = re.sub(r'(?<=[\d.])\(\d*\)(?=\s)', '', file.read_text(encoding='utf-8'))
        if case == 'lorentzian-z':
            text = text.replace(Z_LINE, f'{Z_LINE}_instrument_profile.broad_lorentz_z 0.01()\n')
        if case == 'size-and-strain-mixing':
            text = re.sub(r'loop_\n(?:_microstructure\.\w+\n)+LaMnO3 .*\n', SIZE_MODEL, text)
        for tag in ('_linked_structure.scale', *tags):
            text = _free(text, tag)
        if example == WISH:
            text = _long_spacings(text)
        file.write_text(text, encoding='utf-8')
    (root / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type single\n'
        '_minimizer.max_iterations 5\n_minimizer.chi_square_tolerance 1e-3\n',
        encoding='utf-8',
    )


def _as_scan(root):
    """The same project as a scan of two copies of its own measured data."""
    (source,) = (root / 'experiments').glob('*.edi')
    head, rows = DATA.search(source.read_text(encoding='utf-8')).groups()
    tags = [tag.split('.')[1] for tag in head.split()]
    axis = next((tag for tag in ('two_theta', 'time_of_flight') if tag in tags), None)
    columns = [axis] if axis else ['index_h', 'index_k', 'index_l']
    places = [tags.index(tag) for tag in (*columns, 'intensity_meas', 'intensity_meas_su')]
    suffix = 'xye' if axis else 'hkl'
    lines = []
    for row in rows.splitlines():
        fields = row.split()
        lines.append(' '.join(fields[place] for place in places))
    (root / 'scan').mkdir()
    for name in ('01', '02'):
        (root / f'scan/{name}.{suffix}').write_text('\n'.join(lines) + '\n', encoding='utf-8')
    analysis = root / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text(encoding='utf-8').replace('type single', 'type sequential')
        + f'_sequential_fit.data_dir scan\n_sequential_fit.file_pattern *.{suffix}\n',
        encoding='utf-8',
    )


def project(folder, name):
    """The project of a case, or of `scan-<case>`, in the folder under its own name."""
    root = Path(folder) / name
    case = name.removeprefix('scan-')
    _write(root, MARKED[case][0] if case in MARKED else case)
    if case in MARKED:
        (file,) = (root / 'experiments').glob('*.edi')
        file.write_text(_mark(file.read_text(encoding='utf-8'), case), encoding='utf-8')
    if name.startswith('scan-'):
        _as_scan(root)
    return root


def project_files(name):
    """What the fit policy compares a project with before a test may fit it (fit-sites.yml)."""
    if name.removeprefix('scan-') not in {*CASES, *MARKED}:
        return {}
    with tempfile.TemporaryDirectory() as folder:
        root = project(folder, name)
        return {
            path.relative_to(root).as_posix(): path.read_bytes()
            for path in sorted(root.rglob('*'))
            if path.is_file()
        }
