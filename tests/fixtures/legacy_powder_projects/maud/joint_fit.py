"""Materialize the reopened two-dataset MAUD input for the fit-policy registry."""

import re
from pathlib import Path
from tempfile import TemporaryDirectory

import edi

PROJECT_NAME = 'maud-joint'


def repeated_dataset(contents):
    first = '#subordinateObject_lab\n'
    last = '#end_subordinateObject_lab\n'
    original = first + contents.split(first, 1)[1].split(last, 1)[0] + last
    repeat = (
        original
        .replace('Object_lab', 'Object_repeat')
        .replace("'lab'", "'repeat'")
        .replace('observed.xye', 'repeat.xye')
    )
    return original, repeat


def materialize(root):
    contents = Path(__file__).with_name('one.par').read_text(encoding='ascii')
    contents = (
        contents
        .replace('_cell_length_a 5.4(1)', '_cell_length_a 5.4')
        .replace('_atom_site_fract_x 0.19(1)', '_atom_site_fract_x 0.19')
        .replace('_atom_site_B_iso_or_equiv 0.24(2)', '_atom_site_B_iso_or_equiv 0.24')
        .replace('_riet_par_phase_scale_factor 0.6', '_riet_par_phase_scale_factor 0.6(1)')
    )
    original, repeat = repeated_dataset(contents)
    repeat = (
        repeat
        .replace('_pd_meas_number_of_points 8', '_pd_meas_number_of_points 7')
        .replace('20 85 0.142857142857\n', '')
        .replace('19 110 0.2', '19 160 0.2')
    )
    source = root / 'joint.par'
    source.write_text(contents.replace(original, original + repeat), encoding='ascii')
    native = root / PROJECT_NAME
    edi.Project.load(source).save_as(native)
    metadata = native / 'project.edi'
    text = metadata.read_text(encoding='ascii')
    # The policy compares the whole tree and both copies are saved on their own clocks.
    text = re.sub(
        r'(?m)^(_metadata\.(?:created|last_modified))[^\n]*',
        r'\1 ?',
        text,
    )
    metadata.write_text(text, encoding='ascii')
    return native


def project_files(case_id):
    # Admit only a fresh native save of this fixed MAUD source, with no external data dependencies.
    if case_id != PROJECT_NAME:
        return {}
    with TemporaryDirectory() as scratch:
        native = materialize(Path(scratch))
        return {
            path.relative_to(native).as_posix(): path.read_bytes()
            for path in native.rglob('*')
            if path.is_file()
        }
