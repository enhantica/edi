"""Fields of each peak shape and instrument, and small readers of .edi text for other fixtures.

The field lists are transcribed from diffraction-lib 0ffba46f: peak/{cwl,tof}.py and *_mixins.py,
instrument/{cwl,tof}.py. The table of the example projects is made by example_table.py.
Nothing here imports edi.
"""

from __future__ import annotations

import hashlib
import importlib.util
import math
import re
import runpy
import shlex
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
REFERENCE = ROOT / 'tests/fixtures/report_units/iucr_reference.py'
SPEC = importlib.util.spec_from_file_location('display_rounding_reference', REFERENCE)
IUCR = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(IUCR)
CW = ['broad_gauss_u', 'broad_gauss_v', 'broad_gauss_w', 'broad_lorentz_x', 'broad_lorentz_y']
GAUSS = [
    'broad_gauss_sigma_0',
    'broad_gauss_sigma_1',
    'broad_gauss_sigma_2',
    'broad_gauss_size',
    'broad_gauss_strain',
]
LORENTZ = [
    'broad_lorentz_gamma_0',
    'broad_lorentz_gamma_1',
    'broad_lorentz_gamma_2',
    'broad_lorentz_size',
    'broad_lorentz_strain',
]
B2B = ['rise_alpha_0', 'rise_alpha_1', 'decay_beta_0', 'decay_beta_1']
FCJ = ['asym_fcj_1', 'asym_fcj_2']
BEBA = ['asym_beba_a0', 'asym_beba_b0', 'asym_beba_a1', 'asym_beba_b1', 'asym_beba_limit']
PROFILES = {
    # FullProf Npr 0 and 1 share the Caglioti width, with eta fixed to 0 and 1.
    'cwl-gaussian': CW[:3],
    'cwl-lorentzian': CW[:3],
    # FullProf Npr 5: Caglioti U/V/W and eta0 + eta1 * two-theta.
    'cwl-pseudo-voigt': CW[:3] + ['mixing_eta_0', 'mixing_eta_1'],
    'cwl-tch-pseudo-voigt': CW,
    'cwl-tch-pseudo-voigt-fcj': CW + FCJ,
    'cwl-pseudo-voigt-berar-baldinozzi': CW[:3] + ['mixing_eta_0', 'mixing_eta_1'] + BEBA,
    'tof-jorgensen': B2B + GAUSS,
    'tof-jorgensen-von-dreele': B2B + GAUSS + LORENTZ,
    'tof-ikeda-carpenter': [*B2B[:3], 'storage_kappa', *GAUSS, *LORENTZ],
    'tof-pseudo-voigt': GAUSS + LORENTZ,
}
INSTRUMENT = {
    # FullProf La11B6 corpus: SyCos/SySin are the declared displacement/
    # transparency fields (the case's PROVENANCE.md maps the original PCR).
    'cwl': [
        'setup_wavelength',
        'calib_twotheta_offset',
        'calib_sample_displacement',
        'calib_sample_transparency',
    ],
    'tof': [
        'setup_twotheta_bank',
        'calib_d_to_tof_offset',
        'calib_d_to_tof_linear',
        'calib_d_to_tof_quadratic',
        'calib_d_to_tof_reciprocal',
    ],
}


NUMBER = r'[-+]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][-+]?\d+)?'
MEASURED = re.compile(rf'({NUMBER})(?:\((\d*|{NUMBER})\))?')


def numeric(token):
    match = MEASURED.fullmatch(token)
    if match is None:
        return token
    raw, digits = match.groups()
    value = float(raw)
    exponent = int(raw.lower().split('e')[1]) if 'e' in raw.lower() else 0
    fraction = raw.lower().split('e')[0].partition('.')[2]
    uncertainty = (
        None
        if digits is not None and not digits
        else (
            (int(digits) * 10 ** (exponent - len(fraction)) if digits.isdigit() else float(digits))
            if digits
            else 0.0
        )
    )
    return {'value': value, 'free': digits is not None, 'uncertainty': uncertainty}


def edi_text(path):
    reader = runpy.run_path(str(Path(__file__).with_name('cif_structure.py')))['edi_text']
    return reader(path)


def fixture_text(path):
    return edi_text(path) if path.suffix == '.cif' else path.read_text()


def scalars(path):
    result = {}
    for line in fixture_text(path).splitlines():
        if line.startswith('_'):
            tokens = shlex.split(line, comments=True)
            if len(tokens) == 2:
                result[tokens[0]] = numeric(tokens[1])
    return result


def tables(path, extra=()):
    wanted = {
        '_atom_site',
        '_background',
        '_excluded_region',
        '_preferred_orientation',
        '_linked_structure',
    }
    wanted.update(extra)
    # The owner's ASCII records contain CR as an in-row field separator.
    # LF ends a record; universal-newline decoding would invent another row.
    lines = (edi_text(path) if path.suffix == '.cif' else path.read_bytes().decode()).split('\n')
    result = {}
    index = 0
    while index < len(lines):
        if lines[index].strip() != 'loop_':
            index += 1
            continue
        index += 1
        headers = []
        while index < len(lines) and lines[index].startswith('_'):
            headers.append(lines[index].strip())
            index += 1
        category = headers[0].split('.')[0] if headers else ''
        values = []
        while (
            index < len(lines)
            and lines[index].strip()
            and not lines[index].startswith(('_', 'loop_'))
        ):
            row = shlex.split(lines[index], comments=True)
            if len(row) != len(headers):
                raise ValueError(f'fixture loop shape is ambiguous: {path}:{index + 1}')
            if category in wanted:
                values.append({
                    key.split('.')[1]: numeric(value)
                    for key, value in zip(headers, row, strict=True)
                })
            index += 1
        if category in wanted:
            result[category.removeprefix('_')] = values
    return result


def ascii_dataset(file, *, samples=True):
    rows = []
    for line in file.read_bytes().decode().split('\n'):
        fields = line.split()
        if len(fields) not in {2, 3}:
            continue
        try:
            row = [float(field) for field in fields]
        except ValueError:
            continue
        # A negative scan point without an uncertainty is left out. The scan reference
        # in scan_template/REFERENCE.md uses Poisson sqrt(y), with tiny
        # sigma replaced below; the single-pattern importer differs.
        if row[1] < 0 and not (len(row) == 3 and row[2] > 0):
            continue
        if len(row) == 2:
            row.append(math.sqrt(row[1]))
        rows.append(row)
    if len(rows) < 2:
        raise ValueError('Scan range witness requires independent measured ASCII rows')
    axis = [row[0] for row in rows]
    dataset = {
        'file': file.name,
        'sha256': hashlib.sha256(file.read_bytes()).hexdigest(),
        'range': [axis[0], axis[-1], (axis[-1] - axis[0]) / (len(axis) - 1), len(axis)],
    }
    if samples:
        # Independent ASCII convention: diffraction-lib bragg_pd.py,
        # as cited in scan_template/REFERENCE.md; never an app-generated value.
        dataset['samples'] = [
            {
                'index': index,
                'values': [
                    rows[index][0],
                    rows[index][1],
                    1.0 if rows[index][2] < 0.0001 else rows[index][2],
                ],
            }
            for index in sorted({0, len(rows) // 2, len(rows) - 1})
        ]
    return dataset


def series_inputs(project, analysis, *, experiment_names=()):  # noqa: PLR0912 - validate each input boundary
    """Independent grouped file identities from the authored per-bank declarations."""
    if not (project / 'analysis/analysis.edi').is_file():
        return None
    declared = tables(
        project / 'analysis/analysis.edi', ('_joint_fit', '_sequential_fit_experiment')
    )
    rows = declared.get('sequential_fit_experiment', [])
    if not rows:
        return None
    banks = [row['experiment_id'] for row in declared.get('joint_fit', [])] or list(
        experiment_names
    )
    patterns = {row['experiment_id']: row['file_pattern'] for row in rows}
    if (
        not banks
        or len(banks) != len(set(banks))
        or len(rows) != len(patterns)
        or set(banks) != set(patterns)
    ):
        raise ValueError('Every declared joint-series bank needs exactly one file pattern')
    relative = analysis.get('_sequential_fit.data_dir')
    if not isinstance(relative, str) or not relative or Path(relative).is_absolute():
        raise ValueError('A joint series has a project-relative data directory')
    directory = project / relative
    if experiment_names and not directory.is_dir():
        # Published linked scans keep their collection files alongside the project.
        directory = project.parent / 'scan'
    if not directory.resolve().is_relative_to(
        (project.parent if experiment_names else project).resolve()
    ):
        raise ValueError('The declared series data directory stays inside its project')
    points = None
    files = {}
    for bank in banks:
        pattern = patterns[bank]
        if not isinstance(pattern, str) or not pattern.startswith('*') or pattern.count('*') != 1:
            raise ValueError('The authored series witness uses one leading point-key wildcard')
        matches = sorted(directory.glob(pattern))
        keys = []
        for file in matches:
            if (
                not file.is_file()
                or file.is_symlink()
                or file.parent.resolve() != directory.resolve()
            ):
                raise ValueError('Every series input is a regular file in its declared directory')
            key = file.name[: -len(pattern[1:])] if pattern[1:] else file.name
            if not key:
                raise ValueError('An authored joint-series point key is nonempty')
            keys.append(key)
            base = directory.parent if experiment_names else project
            files[file.relative_to(base).as_posix()] = hashlib.sha256(
                file.read_bytes()
            ).hexdigest()
        if not keys or len(keys) != len(set(keys)):
            raise ValueError('Every series point contains every declared bank exactly once')
        if points is None:
            points = keys
        elif experiment_names:
            points = sorted(set(points) & set(keys))
        elif points != keys:
            raise ValueError('Every series point contains every declared bank exactly once')
    if not points:
        raise ValueError('The series needs at least one complete measured point')
    if analysis.get('_sequential_fit.reverse') == 'true':
        points.reverse()
    return {
        'banks': banks,
        'points': points,
        'files': files,
        'first_point': {
            bank: ascii_dataset(directory / patterns[bank].replace('*', points[0]))
            for bank in banks
        },
    }


def scan_inputs(project, analysis):
    """Independent file catalogue and measured-range witnesses; never import the app."""
    if series_inputs(project, analysis) is not None:
        return []
    keys = ('_sequential_fit.data_dir', '_sequential_fit.file_pattern')
    declared = [key in analysis for key in keys]
    if not any(declared):
        return []
    if not all(declared) or not all(
        isinstance(analysis[key], str) and analysis[key] for key in keys
    ):
        raise ValueError('A scan source needs its declared data directory and file pattern')
    directory = project / analysis['_sequential_fit.data_dir']
    files = sorted(directory.glob(analysis['_sequential_fit.file_pattern']))
    if analysis.get('_sequential_fit.reverse') == 'true':
        files.reverse()
    datasets = []
    selected = {0, len(files) // 2, len(files) - 1}
    for file_index, file in enumerate(files):
        dataset = ascii_dataset(file, samples=file_index in selected)
        datasets.append(dataset)
    return datasets


def rounded_report_cell(values):
    fields = ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma')
    shown = [
        IUCR.rounded_pair(values['_cell.' + key]['value'], values['_cell.' + key]['uncertainty'])[
            0
        ]
        for key in fields
    ]
    group = values.get('_space_group.name_h_m', '')
    if group in {'P m -3 m', 'F m -3 m', 'F d -3 m', 'I m -3 m', 'I a -3', 'I 21 3'}:
        shown[1:3] = [shown[0], shown[0]]
    elif group.startswith(('R ', 'P 6')):
        shown[1] = shown[0]
    return shown
