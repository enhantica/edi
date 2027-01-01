"""Make the table of what every example project holds, from the project files alone.

    python -m tests.fixtures.e04_t1.example_table

Writes oracle.js, the values the app tests compare with, display_oracle.js, the read-only texts
each page shows, and app_selection.js, the listed examples in order. Never edit one by hand: run
this after an example changes. test_e04_t1_app_contract.py runs it again and compares.

gemmi reads the files; nothing here imports edi or crysta. Measured data files follow the written
rule for their uncertainties, worked out again here.
"""

from __future__ import annotations

import json
import math
import re
import statistics
from decimal import Decimal
from fnmatch import fnmatch
from functools import cache
from operator import itemgetter
from pathlib import Path

import gemmi
import yaml

from tests.fixtures.e04_t1.generate import CW, INSTRUMENT, numeric, rounded_report_cell
from tests.fixtures.e04_t1.generate import PROFILES as WRITTEN_PROFILES
from tests.fixtures.example_catalogue.current_selection import (
    APP_ONLY_IDS,
    current_app_ids,
    public_case_ids,
)

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
HEAD = '// Made by example_table.py from the example projects. Never edit it by hand.\n'
LISTED = '// live_examples: This table lists the examples the app ships.\n'
CLI = Path('tests/fixtures/projects')
LIVE = Path('docs/user/cli')
CELL = ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma')
# The peak shapes as the app names them.
# The app lists the wavelengths, the offset, the polarization, then the sample's shifts.
CWL_ORDER = [
    'setup_wavelength',
    'setup_wavelength_2',
    'setup_wavelength_2_to_1_ratio',
    'calib_twotheta_offset',
    'setup_polarization_coefficient',
    'setup_monochromator_twotheta',
    'calib_sample_displacement',
    'calib_sample_transparency',
]
# The asymmetry fields' names of the older files, with the ones the app and the present files use.
ASYMMETRY = {'asym_fcj_1': 'asym_fcj_sl', 'asym_fcj_2': 'asym_fcj_dl'} | {
    f'asym_beba_{name}': f'asym_bb_{name}' for name in ('a0', 'b0', 'a1', 'b1', 'limit')
}
# What the sample's size and strain add to a width is the linked structure's (ADR-0129).
OF_THE_SAMPLE = {
    'broad_gauss_size',
    'broad_gauss_strain',
    'broad_lorentz_size',
    'broad_lorentz_strain',
}
# Every constant-wavelength profile with Lorentzian widths X and Y lists the constant one, Z, too.
PROFILES = {
    name.replace('-', '_'): [
        ASYMMETRY.get(field, field) for field in fields if field not in OF_THE_SAMPLE
    ]
    + ['broad_lorentz_z'] * ('broad_lorentz_y' in fields)
    for name, fields in WRITTEN_PROFILES.items()
} | {
    # FullProf Npr 5 with the asymmetry of axial divergence.
    'cwl_pseudo_voigt_fcj': [
        *CW[:3],
        'mixing_eta_0',
        'mixing_eta_1',
        'asym_fcj_sl',
        'asym_fcj_dl',
    ],
}
OPTIONAL_PEAK = (
    'broad_lorentz_z',
    'mixing_eta_0',
    'mixing_eta_1',
)
OPTIONAL_INSTRUMENT = (
    'calib_sample_displacement',
    'calib_sample_transparency',
    'setup_polarization_coefficient',
    'setup_monochromator_twotheta',
)
# One name for a field that the present and the older files name differently.
RENAMED = {
    '_peak_profile.function': '_peak.type',
    '_peak_profile.mixing_eta_0': '_peak.mixing_eta_0',
    '_peak_profile.mixing_eta_1': '_peak.mixing_eta_1',
} | {f'_peak.{old}': f'_peak.{new}' for old, new in ASYMMETRY.items()}
# Three forms of the pd-neut-cwl_lbco-hrpt project whose data are not text: one NeXus file, a
# linked NeXus file and a web address.
WITHOUT_TEXT = tuple('pd-neut-cwl_lbco-hrpt_' + form for form in ('h5', 'nexus', 'web'))
ZERO = {'value': 0.0, 'free': False, 'uncertainty': None}
# The three projects whose every field and row the App screens are compared with. The counts, the
# International Tables setting code and the crystal system are stated here, read from no program.
EXAMPLES = [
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
    },
]


def table_name(tag):
    """One name for a field, whichever of the two file versions wrote it."""
    return RENAMED.get(tag, tag.replace('_instrument_profile.', '_peak.'))


def token(value):
    """A value as the file writes it; ? and . mean that nothing is given."""
    return numeric(value if value in {'?', '.'} else gemmi.cif.as_string(value))


def scalars(block):
    """The single values of a block, numbers with their free flag and uncertainty."""
    result = {table_name(item.pair[0]): token(item.pair[1]) for item in block if item.pair}
    if isinstance(result.get('_peak.type'), str):
        result['_peak.type'] = result['_peak.type'].replace('-', '_')
    return result


def loop(block, category):
    """The rows of a loop, keyed by field; none when the block has no such loop."""
    table = block.find_mmcif_category(category + '.')
    names = [table_name(tag).split('.')[1] for tag in table.tags]
    return [{name: token(value) for name, value in zip(names, row, strict=True)} for row in table]


@cache
def blocks(folder):
    """Every block of a folder's files, in the order the files give them."""
    files = sorted([*folder.glob('*.edi'), *folder.glob('*.cif')])
    return [block for file in files for block in gemmi.cif.read_file(str(file))]


def one_block(file):
    """The one block of a file, or of the project and analysis files, which may have no heading."""
    text = file.read_text(encoding='utf-8')
    if not any(line.startswith('data_') for line in text.splitlines()):
        text = 'data_file\n' + text
    return gemmi.cif.read_string(text).sole_block()


def axis_range(values):
    """First, last, mean step and number of points."""
    step = (values[-1] - values[0]) / (len(values) - 1)
    return [values[0], values[-1], step, len(values)]


def numbers(line):
    fields = line.split()
    if len(fields) not in {2, 3}:
        return None
    try:
        return [float(field) for field in fields]
    except ValueError:
        return None


def typical_share(rows):
    """The median of uncertainty / sqrt(intensity); none when the column holds placeholders."""
    counted = [(y, s) for _, y, s in rows if y > 0 and s > 0]
    real = [y for y, s in counted if 1e-9 <= s / y < 1]
    if real:
        top = max(real)
        near = [(y, s) for y, s in counted if top * 1e-6 <= y <= top]
        counted = near if 2 * len(near) > len(counted) else counted
    if not counted or statistics.median(s / y for y, s in counted) < 1e-9:
        return None
    return statistics.median(s / math.sqrt(y) for y, s in counted)


def measured_points(file):
    """The rows [x, intensity, uncertainty] a scan takes from a pattern file."""
    rows = [row for line in file.read_text(encoding='utf-8').split('\n') if (row := numbers(line))]
    # A negative intensity stays beside an uncertainty of its own, also a zero one: that bin was
    # not measured (ADR-0126, ADR-0136).
    rows = [row for row in rows if row[1] >= 0 or len(row) == 3]
    if any(len(row) != len(rows[0]) for row in rows):
        raise ValueError(f'{file} mixes rows with and without an uncertainty')
    supplied = len(rows[0]) == 3
    positive = {row[2] for row in rows if row[2] > 0} if supplied else set()
    typical = typical_share(rows) if len(positive) > 1 else None
    lowest = min(row[1] for row in rows if row[1] > 0)
    points = []
    for x, y, *given in rows:
        if typical is not None and given[0] >= 0:
            if given[0] / math.sqrt(max(y, lowest)) < 1e-5 * typical:
                points.append([x, y, 0.0])  # not measured: kept, with no uncertainty
            else:
                # Also at or below zero: without these only the high half of a weak pattern's noise
                # would be left.
                points.append([x, y, given[0]])
        elif y > 0:
            points.append([x, y, math.sqrt(y)])
    points.sort(key=itemgetter(0))
    if len({row[0] for row in points}) != len(points):
        raise ValueError(f'{file} repeats a point')
    return points


def data_file(file):
    points = measured_points(file)
    return {
        'file': file.name,
        'range': axis_range([row[0] for row in points]),
        'samples': [
            {'index': index, 'values': points[index]}
            for index in sorted({0, len(points) // 2, len(points) - 1})
        ],
    }


def scan_folder(project, analysis):
    folder = analysis.get('_sequential_fit.data_dir')
    if not folder:
        return None
    # A published scan keeps its files beside the project, where the collection has them.
    return project / folder if (project / folder).is_dir() else project.parent / 'scan'


def scan_files(folder, pattern, analysis):
    files = sorted(file for file in folder.iterdir() if fnmatch(file.name, pattern))
    return files[::-1] if analysis.get('_sequential_fit.reverse') == 'true' else files


def scan_datasets(project, analysis):
    """Every file of a one-pattern scan in order; the first, middle and last with their points."""
    pattern = analysis.get('_sequential_fit.file_pattern')
    if not pattern:
        return []
    files = scan_files(scan_folder(project, analysis), pattern, analysis)
    shown = {0, len(files) // 2, len(files) - 1}
    return [
        data_file(file) if index in shown else {'file': file.name}
        for index, file in enumerate(files)
    ]


def joint_series(project, analysis, block, experiments):
    """The points of a scan that has a file for each of its patterns."""
    patterns = {
        row['experiment_id']: row['file_pattern']
        for row in loop(block, '_sequential_fit_experiment')
    }
    if not patterns:
        return None
    banks = [row['experiment_id'] for row in loop(block, '_joint_fit')] or experiments
    folder = scan_folder(project, analysis)
    found = {
        bank: {
            file.name[: -len(patterns[bank].lstrip('*'))]: file
            for file in scan_files(folder, patterns[bank], analysis)
        }
        for bank in banks
    }
    points = [point for point in found[banks[0]] if all(point in found[bank] for bank in banks)]
    return {
        'banks': banks,
        'points': points,
        'first_point': {bank: data_file(found[bank][points[0]]) for bank in banks},
    }


def structure(block):
    fields = scalars(block)
    result = {
        'name': block.name,
        'atoms': len(loop(block, '_atom_site')),
        'cellA': fields['_cell.length_a']['value'],
        'displayCell': rounded_report_cell(fields),
    }
    # A magnetic structure may name its magnetic group alone.
    if bns := block.find_value('_space_group_magn.number_BNS'):
        result['magneticGroup'] = gemmi.cif.as_string(bns)
    if symbol := fields.get('_space_group.name_h_m'):
        result['spaceGroup'] = symbol
        result['spaceGroupNumber'] = gemmi.SpaceGroup(symbol).number
    if not bns and not symbol:
        raise ValueError(f'{block.name} names no space group')
    return result


def powder_fields(fields, mode):
    profile = fields['_peak.type']
    expected = PROFILES[profile]
    known = {name for names in PROFILES.values() for name in names}
    # A size or strain width the file leaves out is a fixed zero.
    absent = [n for n in OPTIONAL_PEAK if n in expected and '_peak.' + n not in fields]
    instrument = [name for name in INSTRUMENT[mode] if name not in OPTIONAL_INSTRUMENT]
    if mode == 'cwl':
        # A sample shift the file leaves out is a fixed zero, listed like a declared one.
        for name in ('calib_sample_displacement', 'calib_sample_transparency'):
            fields.setdefault('_instrument.' + name, ZERO)
    if fields.get('_experiment_type.radiation_probe') == 'xray':
        # So are a second wavelength and the polarization an X-ray file leaves out.
        added = ('setup_wavelength_2', 'setup_wavelength_2_to_1_ratio')
        for name in (*added, 'setup_polarization_coefficient', 'setup_monochromator_twotheta'):
            fields.setdefault('_instrument.' + name, ZERO)
        instrument += added
    instrument += [name for name in OPTIONAL_INSTRUMENT if '_instrument.' + name in fields]
    if mode == 'cwl':
        instrument.sort(key=CWL_ORDER.index)
    return {
        'peakType': profile,
        'peakFields': expected,
        'unusedFreeFields': sorted(
            name
            for name in known - set(expected)
            if isinstance(fields.get('_peak.' + name), dict) and fields['_peak.' + name]['free']
        ),
        'peakDefaults': {name: {'value': 0.0, 'free': False} for name in absent},
        'instrumentFields': instrument,
    }


@cache
def experiment(block, path):
    fields = scalars(block)
    mode = 'tof' if fields.get('_experiment_type.beam_mode') == 'time-of-flight' else 'cwl'
    result = {'project': path.as_posix(), 'experiment': block.name, 'mode': mode}
    if fields.get('_experiment_type.sample_form') == 'single crystal':
        reflections = loop(block, '_refln')
        return result | {
            'singleCrystal': True,
            'peakType': '',
            'scalars': fields,
            'loops': {'refln': reflections} if reflections else {},
            'extinctionFields': list(EXTINCTION[fields.get('_extinction.type', 'none')]),
        }
    if fields['_peak.type'].startswith('tof_'):
        result['mode'] = mode = 'tof'
    axis = 'time_of_flight' if mode == 'tof' else 'two_theta'
    values = [float(value) for value in block.find_values('_data.' + axis)]
    if values:
        result['range'] = axis_range(values)
    elif '_data_range.' + axis + '_min' in fields:
        low, high, step = [
            fields[f'_data_range.{axis}_{name}']['value'] for name in ('min', 'max', 'step')
        ]
        result['range'] = [low, high, step, round((high - low) / step) + 1]
    else:
        result['range'] = []
    offset = fields.get('_instrument.calib_twotheta_offset')
    if mode == 'cwl' and offset:
        outside = sum(not 0 < angle - offset['value'] < 180 for angle in values)
        if outside:
            result['angleCorrection'] = {'offset': offset['value'], 'excluded': outside}
    result |= powder_fields(fields, mode)
    background = loop(block, '_background')
    return result | {
        'scalars': fields,
        'loops': {'background': background} if background else {},
    }


def switched_off(observed):
    """The structures no experiment calculates with."""
    links = [
        (row['structure_id'], row.get('enabled', 'true'))
        for block in observed
        for row in loop(block, '_linked_structure')
    ]
    used = {name for name, flag in links if flag != 'false'}
    return sorted({name for name, _ in links} - used)


def loader_warning(metadata, analysis, patterns, structures):
    """What the program says at the open: each unknown engine, each value out of its range."""
    warnings = [
        f'Warning: {block.name}.atom_site.{row["id"]}.adp_iso = {row["adp_iso"]["value"]} is '
        'outside its admissible range [0, 10]; loaded as saved (a fit may leave a value there)'
        for block in structures
        for row in loop(block, '_atom_site')
        if row.get('adp_type') == 'Biso' and row['adp_iso']['value'] < 0
    ]
    calculators = dict.fromkeys(fields.get('_calculator.type', 'crysta') for fields in patterns)
    minimizer = analysis.get('_minimizer.type', 'crysta')
    warnings += [
        f'Warning: unsupported _{kind}.type "{name}" - using crysta'
        for kind, name in [
            *(('calculator', name) for name in calculators),
            ('minimizer', minimizer),
        ]
        if name != 'crysta'
    ]
    renderer = metadata.get('_rendering_plot.type', 'auto')
    if renderer not in {'auto', '?', ''}:
        warnings.append(f'Warning: unsupported _rendering_plot.type "{renderer}" - using auto')
    return '\n'.join(warnings)


def project_rows(row, root=CLI):
    path = root / row['id'] / 'project'
    project = ROOT / path
    metadata = scalars(one_block(project / 'project.edi'))
    analysis_file = project / 'analysis/analysis.edi'
    analysis_block = (
        one_block(analysis_file) if analysis_file.is_file() else gemmi.cif.Block('none')
    )
    analysis = scalars(analysis_block)
    structures = blocks(project / 'structures')
    observed = blocks(project / 'experiments')
    experiments = [experiment(block, path) for block in observed]
    names = [case['experiment'] for case in experiments]
    series = joint_series(project, analysis, analysis_block, names)
    return {
        'id': row['id'],
        'path': path.as_posix(),
        'verification': row.get('verification') is True,
        'metadata': {
            key: metadata[key] for key in ('_metadata.name', '_metadata.title') if key in metadata
        },
        'analysis': analysis,
        'structures': [structure(block) for block in structures],
        'hiddenStructures': switched_off(observed),
        'experiments': names,
        'datasets': [] if series else scan_datasets(project, analysis),
        'series': series,
        'loaderWarning': loader_warning(
            metadata, analysis, [case['scalars'] for case in experiments], structures
        ),
    }, experiments


def detailed_example(example, corpus):
    path = CLI / example['id'] / 'project'
    block = one_block(ROOT / path / 'structures' / (example['structure'] + '.edi'))
    pattern = next(
        case
        for case in corpus
        if case['project'] == path.as_posix() and case['experiment'] == example['experiment']
    )
    return example | {
        'range': pattern['range'],
        'structureScalars': scalars(block),
        'structureLoops': {'atom_site': loop(block, '_atom_site')},
        'projectScalars': scalars(one_block(ROOT / path / 'project.edi')),
    }


@cache
def table():
    registry = yaml.safe_load((ROOT / CLI / 'projects.yml').read_text(encoding='utf-8'))[
        'projects'
    ]
    read = [row for row in registry if row['id'] not in WITHOUT_TEXT]
    projects, corpus = [], []
    for row in read:
        project, experiments = project_rows(row)
        projects.append(project)
        corpus += experiments
    # Three small projects hold the peak shapes no example uses.
    for shape in ('eta', 'gaussian', 'lorentzian'):
        path = HERE.relative_to(ROOT) / f'{shape}-project'
        corpus += [experiment(block, path) for block in blocks(ROOT / path / 'experiments')]
    return {
        'source': 'fixed example project files; field lists of diffraction-lib 0ffba46f',
        'profiles': PROFILES,
        'instrument': INSTRUMENT,
        'examples': [detailed_example(example, corpus) for example in EXAMPLES],
        'projects': projects,
        'corpus': corpus,
        'catalogue_ids': public_case_ids(),
        'app_only_ids': list(APP_ONLY_IDS),
        'app_ids': current_app_ids(),
    }


# The setting shown when a file names none: CrySPY b37f9f31, function_2_space_group,
# get_default_it_coordinate_system_code_by_it_number. The groups with two origins take the second.
DEFAULT_CODES = {'monoclinic': 'b1', 'orthorhombic': 'abc', 'cubic': '1'}
SECOND_ORIGIN = {227: '2'}
# The words of the crysta dictionary for the values of the experiment type.
WORDS = {
    'powder': 'Powder',
    'single crystal': 'Single crystal',
    'constant wavelength': 'Constant wavelength',
    'time-of-flight': 'Time-of-flight',
    'neutron': 'Neutron',
    'xray': 'X-ray',
    'bragg': 'Bragg',
}
EXTINCTION = {
    'none': (),
    'becker-coppens': ('radius', 'mosaicity'),
    'becker-coppens-mixed': ('domain_radius', 'mosaic_spread', 'crystal_radius'),
    'larson-anisotropic': tuple(
        'coefficient_' + component for component in ('11', '22', '33', '12', '13', '23')
    ),
}


def shown_space_group(block):
    fields = scalars(block)
    name = fields.get('_space_group.name_h_m')
    # The page of a magnetic structure has its magnetic space group in this place.
    if name is None or block.find_value('_space_group_magn.number_BNS'):
        return None
    group = gemmi.SpaceGroup(name)
    number, system = group.number, group.crystal_system_str()
    if fields.get('_space_group.it_number', {'value': number})['value'] != number:
        raise ValueError(f'{block.name} names {name} with another number')
    code = fields.get('_space_group.coord_system_code')
    if code is None:
        # P b n m is group 62 with its axes in the order cab.
        axes = group.qualifier if system == 'orthorhombic' else ''
        code = axes or SECOND_ORIGIN.get(number) or DEFAULT_CODES[system]
    if isinstance(code, dict):
        code = str(int(code['value']))
    return [
        ['spaceGroup.crystalSystem', system, 'readonly'],
        ['spaceGroup.itNumber', str(number), 'text'],
        ['spaceGroup.nameHM', name, 'text'],
        ['spaceGroup.coordSystemCode', code, 'text'],
    ]


def shown_type(case, *, measured):
    fields = case['scalars']
    beam = 'time-of-flight' if case['mode'] == 'tof' else 'constant wavelength'
    axes = [
        ('sampleForm', 'sample_form', 'powder'),
        ('beamMode', 'beam_mode', beam),
        ('radiationProbe', 'radiation_probe', 'neutron'),
        ('scatteringType', 'scattering_type', 'bragg'),
    ]
    # Measured data fix the type; without them it can still be chosen.
    kind = 'disabled' if measured else 'choice'
    return [
        [f'experimentType.{role}', WORDS[fields.get(f'_experiment_type.{tag}', usual)], kind]
        for role, tag, usual in axes
    ]


def six_digits(value):
    """A number without an uncertainty, as a field shows it (ADR-0017, 21)."""
    return format(Decimal(f'{float(value):.6g}').normalize(), 'f')


def shown_step(values, *, time):
    """The mean step, or the smallest and the largest where the item's format tells them apart.

    The dictionary writes a step in angle with four decimals and one in time with two; below
    0.001 and from 1000 on such a text keeps three significant digits. A step has no uncertainty,
    so no zeros stay at its end (ADR-0017, 21).
    """
    steps = [right - left for left, right in zip(values, values[1:], strict=False)]
    low, high = (
        format(
            Decimal(
                f'{float(step):.{2 if time else 4}f}'
                if Decimal('0.001') <= step < 1000
                else f'{step:.3g}'
            ).normalize(),
            'f',
        )
        for step in (min(steps), max(steps))
    )
    return (
        six_digits((values[-1] - values[0]) / len(steps))
        if low == high
        else f'{low}\N{EN DASH}{high}'
    )


def shown_range(block, pattern, file):
    """The tab, the group and the fields of the range, taken from a data file if one is named."""
    time = pattern['mode'] == 'tof'
    values = block.find_values('_data.' + ('time_of_flight' if time else 'two_theta'))
    written = [Decimal(value) for value in values]
    if file:
        written = [Decimal(str(row[0])) for row in measured_points(file)]
    low, high, step, count = pattern['range']
    step = six_digits(step)
    if written:
        low, high, count = float(written[0]), float(written[-1]), len(written)
        step = shown_step(written, time=time)
    fields = [
        ['range.minimum', low, 'number'],
        ['range.maximum', high, 'number'],
        ['range.step', step, 'number'],
        ['range.points', count, 'number'],
    ]
    # A pattern that is only calculated has its range among the main groups, to edit.
    return ('info', 'data', fields) if written else ('basic', 'data_range', fields)


def first_patterns(project, analysis_block, names):
    """The file of the first pattern of each experiment of a scan, which the app opens on."""
    analysis = scalars(analysis_block)
    if series := joint_series(project, analysis, analysis_block, names):
        folder = scan_folder(project, analysis)
        return {bank: folder / point['file'] for bank, point in series['first_point'].items()}
    if pattern := analysis.get('_sequential_fit.file_pattern'):
        return {names[0]: scan_files(scan_folder(project, analysis), pattern, analysis)[0]}
    return {}


def display_cases(path, structures, observed, analysis, first):
    """What the read-only fields of each page show for one project."""

    def case(page, tier, group, fields, selection=None):
        tag = f'{path.as_posix()}:{group}' + (f':{selection}' if selection else '')
        return {
            'tag': tag,
            'path': path.as_posix(),
            'page': page,
            'tier': tier,
            'group': group,
            'selection': selection,
            'fields': fields,
        }

    cases = [
        case('structure', 'basic', 'space_group', fields, block.name)
        for block in structures
        if (fields := shown_space_group(block))
    ]
    for block in observed:
        pattern = experiment(block, path)
        of_scan = {'scan': True} if block.name in first else {}
        measured = block.name in first or any(
            block.find_values(f'_{name}.intensity_meas') for name in ('data', 'refln')
        )
        fields = shown_type(pattern, measured=measured)
        shown = case('experiment', 'basic', 'experiment_type', fields, block.name)
        cases.append(shown | of_scan)
        values = pattern['scalars']
        if pattern.get('singleCrystal'):
            fields = [
                ['extinction.' + name, values['_extinction.' + name]['value'], 'parameter']
                for name in EXTINCTION[values['_extinction.type']]
            ]
            cases.append(case('experiment', 'basic', 'extinction', fields, block.name))
        elif pattern['range']:
            place = shown_range(block, pattern, first.get(block.name))
            cases.append(case('experiment', *place, block.name) | of_scan)
    if analysis.get('_fitting_mode.type') == 'sequential':
        fields = [
            [f'sequentialFit.{role}', analysis['_sequential_fit.' + tag], kind]
            for role, tag, kind in (
                ('dataDir', 'data_dir', 'text'),
                ('filePattern', 'file_pattern', 'text'),
                ('reverse', 'reverse', 'check'),
            )
            if '_sequential_fit.' + tag in analysis
        ]
        cases.append(case('analysis', 'extras', 'sequential_fit', fields))
    # Every project runs with the one engine, whichever a file names.
    engines = [['statusBar.' + role, 'crysta', 'label'] for role in ('calculator', 'minimizer')]
    return [*cases, case('analysis', 'extras', 'engines', engines)]


def display_table(data):
    paths = [Path(project['path']) for project in data['projects']]
    paths += [
        HERE.relative_to(ROOT) / f'{name}-project' for name in ('xray', 'editable', 'warning')
    ]
    cases = []
    for path in paths:
        file = ROOT / path / 'analysis/analysis.edi'
        analysis = one_block(file) if file.is_file() else gemmi.cif.Block('none')
        observed = blocks(ROOT / path / 'experiments')
        first = first_patterns(ROOT / path, analysis, [block.name for block in observed])
        cases += display_cases(
            path, blocks(ROOT / path / 'structures'), observed, scalars(analysis), first
        )
    return cases


def project_text():
    """The projects, a line for each."""
    lines = []
    for key, value in table().items():
        if key in {'projects', 'corpus', 'examples'}:
            rows = ',\n'.join(json.dumps(row, ensure_ascii=False) for row in value)
            lines.append(f'"{key}": [\n{rows}\n]')
        else:
            lines.append(f'"{key}": {json.dumps(value, ensure_ascii=False)}')
    return HEAD + 'var frozen = {\n' + ',\n'.join(lines) + '\n};\n'


def page_text():
    """What the pages show, a line for each page of a project."""
    rows = ',\n'.join(json.dumps(case, ensure_ascii=False) for case in display_table(table()))
    return f'{HEAD}var frozen = {{"cases": [\n{rows}\n]}};\n'


def lesson_starts():
    """The examples that are built into the app itself."""
    text = (ROOT / 'app/CMakeLists.txt').read_text(encoding='utf-8')
    return re.search(r'set\(_lesson_starts ([^)]+)\)', text).group(1).split()


def list_text():
    """The examples the app lists, and the rows of those built into it, as they are now.

    The tested app opens the others from a collection that tools/ci/app-test.sh makes of the fixed
    copies, so their rows are those of oracle.js.
    """
    names = table()['app_ids']
    lines = [f'"ids": {json.dumps(names, indent=2)}']
    inside = lesson_starts()
    assert set(inside) <= set(names), 'The app lists every example that is built into it'
    read = [project_rows({'id': name}, LIVE) for name in inside]
    for key, values in (
        ('projects', [project for project, _ in read]),
        ('corpus', [row for _, experiments in read for row in experiments]),
    ):
        rows = ',\n'.join(json.dumps(row, ensure_ascii=False) for row in values)
        lines.append(f'"{key}": [\n{rows}\n]')
    return f'{HEAD}{LISTED}.pragma library\nvar live = {{' + ',\n'.join(lines) + '};\n'


FILES = {
    'oracle.js': project_text,
    'display_oracle.js': page_text,
    'app_selection.js': list_text,
}

if __name__ == '__main__':
    for name, text in FILES.items():
        (HERE / name).write_text(text(), encoding='utf-8')
