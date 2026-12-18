"""Freeze  expectations from committed .edi text, never category APIs.

Run from the repository root with Python. The field declarations are transcribed
from diffraction-lib 0ffba46f peak/{cwl,tof}.py and *_mixins.py, instrument/{cwl,tof}.py,
plus accepted packet §2b divergences D-a..D-j. Fixture scalars/loops supply values.
No import of edi, and no screenshot is generated here.
"""

from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import math
import re
import runpy
import shlex
import shutil
import subprocess
from pathlib import Path

import gemmi
import yaml

from tests.fixtures.example_catalogue.current_selection import (
    APP_ONLY_IDS,
    CERIA_ROUND_ROBIN,
    CERIA_ROUND_ROBIN_SAMPLE,
    NIO_TYPE_IV,
    WISH_MODE_FIT,
    current_app_ids,
    current_cases,
    public_case_ids,
)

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


def numeric(token):
    number = r'[-+]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][-+]?\d+)?'
    match = re.fullmatch(rf'({number})(?:\((\d*|{number})\))?', token)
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


def structure_scalars(path):
    if path.name != 'Ho2BaCuO5.edi' or WISH_MODE_FIT not in path.parts:
        return scalars(path)
    block = gemmi.cif.read_file(str(path)).sole_block()
    values = {
        tag: numeric(gemmi.cif.as_string(value))
        for item in block
        if item.pair
        for tag, value in [item.pair]
    }
    # The published WISH FullProf project names BNS 14.77, P2_1'/c.
    # Its conventional non-magnetic family has ITA number 14 and setting b1.
    if block.find_value('_space_group_magn.number_BNS') != '14.77':
        raise ValueError(f'The WISH symmetry reference requires BNS 14.77: {path}')
    values['_space_group.name_h_m'] = 'P 1 21/c 1'
    return values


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


def measured_range(path):
    data = tables(path, ('_data',)).get('data', [])
    if not data:
        values = scalars(path)
        axis = 'two_theta' if '_data_range.two_theta_min' in values else 'time_of_flight'
        keys = [f'_data_range.{axis}_{field}' for field in ('min', 'max', 'step')]
        if not all(key in values for key in keys):
            return []
        low, high, step = [values[key]['value'] for key in keys]
        return [low, high, step, round((high - low) / step) + 1]
    axis = 'two_theta' if 'two_theta' in data[0] else 'time_of_flight'
    values = [row[axis]['value'] for row in data]
    return [values[0], values[-1], (values[-1] - values[0]) / (len(values) - 1), len(values)]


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
        # The owner rule skips negative scan points. The scan reference
        # in scan_template/REFERENCE.md uses Poisson sqrt(y), with tiny
        # sigma replaced below; the single-pattern importer differs.
        if row[1] < 0:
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


def profile_fixtures():
    # Keep every FullProf profile category covered without mislabeling a scan.
    projects = []
    for kind, profile in (
        ('eta', 'cwl-pseudo-voigt'),
        ('gaussian', 'cwl-gaussian'),
        ('lorentzian', 'cwl-lorentzian'),
    ):
        project = ROOT / 'tests/fixtures/e04_t1' / (kind + '-project')
        shutil.copytree(project.with_name('xray-project'), project, dirs_exist_ok=True)
        (project / 'project.edi').write_text(
            f'_edi.schema_version 3\n_metadata.name "{kind.title()} profile category witness"\n'
        )
        experiment = project / 'experiments/experiment.edi'
        text = experiment.read_text().replace('cwl-tch-pseudo-voigt', profile)
        text = (
            '\n'.join(
                line
                for line in text.splitlines()
                if not line.startswith(('_peak.broad_lorentz_x ', '_peak.broad_lorentz_y '))
            )
            + '\n'
        )
        # Nontrivial X-ray polarization input is transcribed from the saved LiF example.
        text += (
            '_instrument.setup_polarization_coefficient 0.4\n'
            '_instrument.setup_monochromator_twotheta 20\n'
        )
        if kind == 'eta':
            text += '_peak.mixing_eta_0 0.37\n_peak.mixing_eta_1 0.0023\n'
        experiment.write_text(text)
        projects.append(project)
    return projects


def report_cell(file):
    return rounded_report_cell(structure_scalars(file))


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


def app_only_ids(registry):
    identities = [row['id'] for row in registry if row.get('app-only')]
    if identities != list(APP_ONLY_IDS):
        message = 'Only sucrose and the measured WISH series are app-only'
        raise ValueError(message)
    return identities


def atom_count(file):
    loops = tables(file)
    fields = structure_scalars(file)
    method = fields.get('_structure.calc_method', fields.get('_edi_structure.calc_method'))
    if method in {'le_bail', 'pawley'}:
        return len(loops.get('atom_site', []))
    return len(loops['atom_site'])


def generate(  # noqa: PLR0912, PLR0914, PLR0915 - one input capture retains old witnesses
    warning_project=None,
    added_project=None,
    updated_project=None,
    output_dir=None,
    *,
    catalogue=False,
    current_catalogue=False,
):
    new_ids = [added_project] if isinstance(added_project, str) else (added_project or [])
    selected_project = new_ids or updated_project
    projects = []
    registry = yaml.safe_load((ROOT / 'docs/user/cli/projects.yml').read_text())['projects']
    app_only = app_only_ids(registry)
    selected = [
        entry
        for entry in registry
        if selected_project is None or entry['id'] in new_ids or entry['id'] == updated_project
    ]
    if selected_project is not None and len(selected) != (len(new_ids) or 1):
        raise ValueError('Project addition requires exactly one registered project')
    for entry in selected:
        project = ROOT / 'docs/user/cli' / entry['id'] / 'project'
        structures = [
            {
                'name': file.stem,
                'atoms': atom_count(file),
                'cellA': structure_scalars(file)['_cell.length_a']['value'],
                'displayCell': report_cell(file),
                'spaceGroup': structure_scalars(file)['_space_group.name_h_m'],
                'cell': [
                    structure_scalars(file)['_cell.' + field]['value']
                    for field in (
                        'length_a',
                        'length_b',
                        'length_c',
                        'angle_alpha',
                        'angle_beta',
                        'angle_gamma',
                    )
                ],
            }
            for file in sorted([
                *(project / 'structures').glob('*.edi'),
                *(project / 'structures').glob('*.cif'),
            ])
        ]
        files = sorted(project.glob('*.edi'))
        files += sorted([
            *(project / 'structures').glob('*.edi'),
            *(project / 'structures').glob('*.cif'),
        ])
        files += sorted((project / 'experiments').glob('*.edi'))
        files += sorted((project / 'analysis').glob('*.edi'))
        analysis = project / 'analysis/analysis.edi'
        projects.append({
            'id': entry['id'],
            'path': str(project.relative_to(ROOT)),
            'metadata': scalars(project / 'project.edi'),
            'analysis': scalars(analysis) if analysis.exists() else {},
            'structures': structures,
            'experiments': [p.stem for p in sorted((project / 'experiments').glob('*.edi'))],
            'datasets': scan_inputs(project, scalars(analysis) if analysis.exists() else {}),
            'series': series_inputs(project, scalars(analysis)) if analysis.exists() else None,
            'loaderWarning': loader_warning(
                scalars(analysis) if analysis.exists() else {},
                [scalars(file) for file in sorted((project / 'experiments').glob('*.edi'))],
                scalars(project / 'project.edi'),
                entry['id'],
            ),
            'files': {
                str(p.relative_to(project)): hashlib.sha256(p.read_bytes()).hexdigest()
                for p in files
            },
        })
    corpus = []
    corpus_projects = (
        [ROOT / 'docs/user/cli' / entry['id'] / 'project' for entry in selected]
        if selected_project is not None
        else [*sorted((ROOT / 'docs/user/cli').glob('*/project')), *profile_fixtures()]
    )
    for project in corpus_projects:
        for file in sorted((project / 'experiments').glob('*.edi')):
            fields = scalars(file)
            if fields.get('_experiment_type.sample_form') == 'single crystal':
                corpus.append({
                    'project': str(project.relative_to(ROOT)),
                    'experiment': file.stem,
                    'sha256': hashlib.sha256(file.read_bytes()).hexdigest(),
                    'singleCrystal': True,
                    'mode': 'tof'
                    if fields['_experiment_type.beam_mode'] == 'time-of-flight'
                    else 'cwl',
                    'peakType': '',
                    'scalars': fields,
                    'loops': tables(file, ('_refln',)),
                })
                continue
            profile = fields['_peak.type']
            mode = 'cwl' if profile.startswith('cwl-') else 'tof'
            expected = list(PROFILES[profile])
            # Unmodified CrySPY b37f9f3 powder_diffraction_tof.py calc_sigma/
            # calc_sigma_gamma defaults the optional size and strain terms to zero.
            for name in (
                'broad_gauss_size',
                'broad_gauss_strain',
                'broad_lorentz_size',
                'broad_lorentz_strain',
            ):
                if name in expected:
                    fields.setdefault(
                        '_peak.' + name, {'value': 0.0, 'free': False, 'uncertainty': None}
                    )
            unused = [
                name
                for name in CW + B2B + GAUSS + LORENTZ + FCJ + BEBA
                if name not in expected
                and isinstance(fields.get('_peak.' + name), dict)
                and fields['_peak.' + name]['free']
            ]
            corpus.append({
                'project': str(project.relative_to(ROOT)),
                'experiment': file.stem,
                'sha256': hashlib.sha256(file.read_bytes()).hexdigest(),
                'peakType': profile,
                'mode': mode,
                'peakFields': expected,
                'unusedFreeFields': unused,
                # Absent optional mixing / extra broadening is fixed neutral zero;
                # this is a declared input rule, not a calculated engine value.
                'peakDefaults': {
                    name: {'value': 0.0, 'free': False}
                    for name in (
                        'mixing_eta_0',
                        'mixing_eta_1',
                        'broad_gauss_size',
                        'broad_gauss_strain',
                        'broad_lorentz_size',
                        'broad_lorentz_strain',
                    )
                    if name in expected and '_peak.' + name not in fields
                },
                # FullProf shift and polarization fields are optional; include each
                # explicitly saved field once alongside the base instrument fields.
                'instrumentFields': [
                    name
                    for name in INSTRUMENT[mode]
                    if name not in {'calib_sample_displacement', 'calib_sample_transparency'}
                ]
                + [
                    name
                    for name in (
                        'calib_sample_displacement',
                        'calib_sample_transparency',
                        'setup_polarization_coefficient',
                        'setup_monochromator_twotheta',
                    )
                    if '_instrument.' + name in fields
                ],
                'range': measured_range(file),
                'scalars': fields,
                'loops': tables(file)
                if project.parent.name
                in {
                    'pd-neut-cwl_lbco-hrpt_start-2',
                    'pd-neut-tof_si-sepd_start-2',
                    'pd-neut-cwl_cosio-d20_start-1',
                }
                else {},
            })
    examples = [
        {
            'id': 'pd-neut-cwl_lbco-hrpt_start-2',
            'structure': 'lbco',
            'experiment': 'hrpt',
            'rows': 42,
            'free': 17,
            'atoms': 4,
            'background': 5,
            'excluded': 2,
            'texture': 1,
            'spaceGroup': 'P m -3 m',
            'code': '1',
            'system': 'cubic',
            'range': [10.0, 164.85, 0.05, 3098],
        },
        {
            'id': 'pd-neut-tof_si-sepd_start-2',
            'structure': 'si',
            'experiment': 'sepd',
            'rows': 45,
            'free': 23,
            'atoms': 1,
            'background': 14,
            'excluded': 0,
            'spaceGroup': 'F d -3 m',
            'code': '2',
            'system': 'cubic',
            'range': [2000.0, 29995.0, 5.0, 5600],
        },
        {
            'id': 'pd-neut-cwl_cosio-d20_start-1',
            'structure': 'cosio',
            'experiment': 'd20',
            'rows': 58,
            'free': 43,
            'atoms': 6,
            'background': 14,
            'excluded': 0,
            'texture': 0,
            'spaceGroup': 'P n m a',
            'code': 'abc',
            'system': 'orthorhombic',
            'range': [8.0953, 150.0953, 0.10021171489061398, 1418],
        },
    ]
    for example in examples:
        project = ROOT / 'docs/user/cli' / example['id'] / 'project'
        file = project / 'structures' / (example['structure'] + '.edi')
        example['structureScalars'] = scalars(file)
        example['structureLoops'] = tables(file)
        example['projectScalars'] = scalars(project / 'project.edi')
    data = {
        'source': ('diffraction-lib 0ffba46f declarations +  §2b D-a..D-j + CLI files'),
        'profiles': PROFILES,
        'instrument': INSTRUMENT,
        'examples': examples,
        'projects': projects,
        'corpus': corpus,
    }
    output = (Path(output_dir) if output_dir else Path(__file__).parent) / 'oracle.js'
    if warning_project is not None:
        data = warning_only_oracle(output, projects, warning_project)
    if added_project is not None:
        retained = json.loads(output.read_text().split('var frozen = ', 1)[1].rsplit(';', 1)[0])
        if any(row['id'] in new_ids for row in retained['projects']):
            # Re-run an uncommitted addition from its committed prior fixture;
            # never refresh a previously committed project's expectations.
            prior = subprocess.check_output(
                ['git', '-C', str(ROOT), 'show', 'HEAD:' + output.relative_to(ROOT).as_posix()],
                text=True,
            )
            retained = json.loads(prior.split('var frozen = ', 1)[1].rsplit(';', 1)[0])
            if any(row['id'] in new_ids for row in retained['projects']):
                raise ValueError('Project addition cannot replace a committed oracle row')
        by_id = {row['id']: row for row in [*retained['projects'], *projects]}
        included = [
            entry['id'] for entry in registry if entry['id'] != NIO_TYPE_IV or NIO_TYPE_IV in by_id
        ]
        if set(by_id) != set(included):
            raise ValueError('Project addition cannot omit or introduce another registry identity')
        retained['projects'] = [by_id[identity] for identity in included]
        retained['corpus'].extend(corpus)
        retained['profiles'].update({
            row['peakType']: PROFILES[row['peakType']] for row in corpus if row['peakType']
        })
        data = retained
    data = update_project_oracle(
        output, projects, corpus, updated_project, data, catalogue=catalogue
    )
    catalogue_ids = data.get('catalogue_ids') or [
        row['id']
        for row in json.loads(
            (ROOT / 'tests/fixtures/example_catalogue/catalogue-selection.json').read_text()
        )['cases']
    ]
    if current_catalogue:
        # Owner 2026-11-03: add 2.3 K and replace only the user-facing scan.
        catalogue_ids = [row['id'] for row in current_cases()]
        data['catalogue_ids'] = catalogue_ids
    if {WISH_MODE_FIT, CERIA_ROUND_ROBIN}.intersection(new_ids) or updated_project in {
        CERIA_ROUND_ROBIN,
        CERIA_ROUND_ROBIN_SAMPLE,
    }:
        frozen_ids = {row['id'] for row in data['projects']}
        catalogue_ids = [identity for identity in public_case_ids() if identity in frozen_ids]
        data['catalogue_ids'] = catalogue_ids
    update_app_membership(data, registry, catalogue_ids, app_only)
    if catalogue:
        metadata = json.loads((ROOT / 'app/examples/metadata.json').read_text())
        if list(metadata['examples']) != current_app_ids():
            raise ValueError(
                'Regenerate app metadata for the declared catalogue and app-only list'
            )
    extend_xray_instrument_oracle(data)
    output.write_text(
        '// Independent category oracle. Regenerate only with generate.py.\nvar frozen = '
        + json.dumps(data, indent=2, ensure_ascii=current_catalogue and not new_ids)
        + ';\n'
    )


def update_app_membership(data, registry, catalogue_ids, app_only):
    data['app_only_ids'] = list(app_only)
    data['app_ids'] = [
        entry['id'] for entry in registry if entry['id'] in {*catalogue_ids, *app_only}
    ]


def capture_app_membership():
    output = Path(__file__).with_name('oracle.js')
    header, payload = output.read_text().split('var frozen = ', 1)
    data = json.loads(payload.removesuffix(';\n'))
    registry = yaml.safe_load((ROOT / 'docs/user/cli/projects.yml').read_text())['projects']
    data['catalogue_ids'] = [
        identity for identity in data['catalogue_ids'] if identity in public_case_ids()
    ]
    update_app_membership(data, registry, data['catalogue_ids'], app_only_ids(registry))
    output.write_text(
        header + 'var frozen = ' + json.dumps(data, indent=2, ensure_ascii=False) + ';\n'
    )


def app_structure(file):
    block = gemmi.cif.read_file(str(file))[0]
    fields = {
        item.pair[0]: numeric(gemmi.cif.as_string(item.pair[1])) for item in block if item.pair
    }
    atoms = block.find_values('_atom_site.id') or block.find_values('_atom_site.label')
    structure = {
        'name': block.name,
        'atoms': len(atoms),
        'cellA': fields['_cell.length_a']['value'],
        'displayCell': rounded_report_cell(fields),
    }
    bns = block.find_value('_space_group_magn.number_BNS')
    if bns:
        structure['magneticGroup'] = gemmi.cif.as_string(bns)
    else:
        symbol = gemmi.cif.as_string(block.find_value('_space_group.name_h_m'))
        structure['spaceGroupNumber'] = gemmi.SpaceGroup(symbol).number
    return structure


def app_experiments(project, path):
    for file in sorted((project / 'experiments').glob('*.edi')):
        blocks = gemmi.cif.read_file(str(file))
        for block in blocks:
            profile = block.find_value('_peak_profile.function') or block.find_value('_peak.type')
            mode = 'tof' if profile.startswith('tof') else 'cwl'
            axis = '_data.time_of_flight' if mode == 'tof' else '_data.two_theta'
            values = list(map(float, block.find_values(axis)))
            if len(values) > 1:
                step = (values[-1] - values[0]) / (len(values) - 1)
                endpoints = [values[0], values[-1], step, len(values)]
            else:
                endpoints = measured_range(file) if len(blocks) == 1 else []
            record = {
                'project': path.as_posix(),
                'experiment': block.name,
                'peakType': profile,
                'mode': mode,
                'range': endpoints,
            }
            names = list(block.find_values('_linked_structure.structure_id'))
            flags = list(block.find_values('_linked_structure.enabled'))
            record['links'] = (
                dict(zip(names, flags, strict=True)) if flags else dict.fromkeys(names, 'true')
            )
            if mode == 'cwl' and (offset := block.find_value('_instrument.calib_twotheta_offset')):
                offset = numeric(offset)['value']
                excluded = sum(not 0 < angle - offset < 180 for angle in values)
                if excluded:
                    record['angleCorrection'] = {'offset': offset, 'excluded': excluded}
            yield record


def app_population_project(identity):
    path = Path('docs/user/cli') / identity / 'project'
    project = ROOT / path
    observations = list(app_experiments(project, path))
    links = {link for record in observations for link in record.pop('links').items()}
    disabled = {name for name, flag in links if flag == 'false'} - {
        name for name, flag in links if flag != 'false'
    }
    experiments = [row['experiment'] for row in observations]
    analysis = scalars(project / 'analysis/analysis.edi')
    metadata = scalars(project / 'project.edi')
    series = series_inputs(project, analysis, experiment_names=experiments)
    if series:
        del series['files']
    return {
        'id': identity,
        'path': path.as_posix(),
        'metadata': {key: metadata[key] for key in ('_metadata.name', '_metadata.title')},
        'structures': [
            app_structure(file) for file in sorted((project / 'structures').glob('*.edi'))
        ],
        'experiments': experiments,
        'series': series,
        'hiddenStructures': sorted(disabled),
    }, observations


def capture_app_population():
    """Keep the original project corpus and supplement it from the newer native inputs."""
    oracle = Path(__file__).with_name('oracle.js')
    frozen = json.loads(oracle.read_text().split('var frozen = ', 1)[1].removesuffix(';\n'))
    retained = {project['id'] for project in frozen['projects']}
    ids = current_app_ids()
    projects, corpus = [], []
    for identity in (case for case in ids if case not in retained):
        project, observations = app_population_project(identity)
        projects.append(project)
        corpus.extend(observations)
    output = Path(__file__).with_name('app_selection.js')
    payload = json.dumps(
        {'ids': ids, 'projects': projects, 'corpus': corpus}, indent=2, ensure_ascii=False
    )
    output.write_text(
        '// Generated by generate.py --app-population from the independent roster and inputs.\n'
        '.pragma library\nvar live = ' + payload + ';\n',
        encoding='utf-8',
    )


def update_project_oracle(output, projects, corpus, project_id, data, *, catalogue=False):
    if catalogue:
        from catalogue_oracle import merge_category  # noqa: PLC0415

        return merge_category(output, data)
    if project_id is None:
        return data
    retained = json.loads(output.read_text().split('var frozen = ', 1)[1].rsplit(';', 1)[0])
    if sum(row['id'] == project_id for row in retained['projects']) != 1:
        raise ValueError('Project update requires exactly one existing oracle row')
    retained['projects'] = [
        projects[0] if row['id'] == project_id else row for row in retained['projects']
    ]
    if project_id == CERIA_ROUND_ROBIN_SAMPLE:
        retained['projects'].remove(projects[0])
        ids = [row['id'] for row in retained['projects']]
        retained['projects'].insert(ids.index(CERIA_ROUND_ROBIN) + 1, projects[0])
    target = projects[0]['path']
    fresh = {row['experiment']: row for row in corpus}
    previous = {row['experiment'] for row in retained['corpus'] if row['project'] == target}
    ceria_split = (
        project_id == CERIA_ROUND_ROBIN
        and previous == {'standard', 'sample'}
        and fresh.keys() == {'standard'}
    )
    if previous != set(fresh) and not ceria_split:
        raise ValueError('Project update must preserve the declared experiment population')
    retained['corpus'] = [
        fresh[row['experiment']] if row['project'] == target else row
        for row in retained['corpus']
        if row['project'] != target or row['experiment'] in fresh
    ]
    return retained


def extend_xray_instrument_oracle(data):
    # The doublet adds two X-ray slots, with exact fixed-zero defaults when absent.
    # This declaration view changes no original input digest or numerical output.
    for row in data['corpus']:
        fields = row['scalars']
        if fields.get('_experiment_type.radiation_probe') == 'xray':
            for name in ('setup_wavelength_2', 'setup_wavelength_2_to_1_ratio'):
                if name not in row['instrumentFields']:
                    row['instrumentFields'].append(name)
                fields.setdefault(
                    '_instrument.' + name,
                    {
                        'value': 0.0,
                        'free': False,
                        'uncertainty': None,
                    },
                )


def warning_only_oracle(output, projects, project_id):
    retained = json.loads(output.read_text().split('var frozen = ', 1)[1].rsplit(';', 1)[0])
    previous = [row for row in retained['projects'] if row['id'] == project_id]
    current = [row for row in projects if row['id'] == project_id]
    if len(previous) != 1 or len(current) != 1:
        raise ValueError('Warning-only generation requires one existing project id')
    if previous[0]['files'] != current[0]['files']:
        raise ValueError('Warning-only generation requires unchanged selected project inputs')
    previous[0]['loaderWarning'] = current[0]['loaderWarning']
    return retained


def loader_warning(analysis, experiments, metadata, project_id=None):
    #  idea 26: independent file declarations determine calculator and
    # minimizer warning bodies. Never ask the loader to generate its own oracle.
    warnings = []
    if project_id == 'pd-neut-cwl_yap-spodi_3k':
        # The retained FullProf yap_3k.pcr Al1 Biso is negative. Preserve the
        # saved value and require its exact diagnostic, only for this example.
        path = ROOT / 'docs/user/cli' / project_id / 'project/structures/Al2O3.edi'
        al1 = next(row for row in tables(path)['atom_site'] if row['id'] == 'Al1')
        if al1['adp_iso']['value'] != -0.13591 or al1['adp_type'] != 'Biso':
            raise ValueError('YAP warning witness must retain the FullProf Al1 Biso')
        warnings.append(
            'Warning: Al2O3.atom_site.Al1.adp_iso = -0.13591 '
            'is outside its admissible range [0, 10]; loaded as saved '
            '(a fit may leave a value there)'
        )
    seen = set()
    for experiment in experiments:
        calculator = experiment.get('_calculator.type', 'crysta')
        if calculator != 'crysta' and calculator not in seen:
            warnings.append(f'Warning: unsupported _calculator.type "{calculator}" - using crysta')
            seen.add(calculator)
    minimizer = analysis.get('_minimizer.type', 'crysta')
    if minimizer != 'crysta':
        warnings.append(f'Warning: unsupported _minimizer.type "{minimizer}" - using crysta')
    # Idea 26's third unsupported-but-loadable declaration lives in project.edi.
    renderer = metadata.get('_rendering_plot.type', 'auto')
    if renderer not in {'auto', '?', ''}:
        warnings.append(f'Warning: unsupported _rendering_plot.type "{renderer}" - using auto')
    return '\n'.join(warnings)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--catalogue', action='store_true')
    parser.add_argument('--app-membership-only', action='store_true')
    parser.add_argument('--app-population', action='store_true')
    parser.add_argument('--current-catalogue', action='store_true')
    parser.add_argument('--loader-warning-only', metavar='PROJECT_ID')
    parser.add_argument('--add-project', metavar='PROJECT_ID', nargs='+')
    parser.add_argument('--update-project', metavar='PROJECT_ID')
    args = parser.parse_args()
    if (
        sum(
            bool(value)
            for value in (args.loader_warning_only, args.add_project, args.update_project)
        )
        > 1
    ):
        parser.error('warning adaptation and project addition are separate operations')
    if args.app_population:
        capture_app_population()
    elif args.app_membership_only:
        capture_app_membership()
    else:
        generate(
            args.loader_warning_only,
            args.add_project,
            args.update_project,
            catalogue=args.catalogue,
            current_catalogue=args.current_catalogue,
        )
