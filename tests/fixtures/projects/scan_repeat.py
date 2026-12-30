# SPDX-License-Identifier: BSD-3-Clause
"""Replay each scan point from its recorded start and refit its own endpoint."""

import csv
import json
import math
import re
import shutil
from pathlib import Path
from types import SimpleNamespace

import edi

from tools.testing.project_fixtures import live_case


def scan_rows(path):
    if not path.is_file():
        return []
    with path.open(newline='', encoding='utf-8') as stream:
        return list(csv.DictReader(stream))


def point_name(row):
    return Path(row['file_path']).name if 'file_path' in row else row['point']


def parameter_at(project, path):
    """The parameter a fit outcome names, including a background point's numeric ID."""
    found = project
    for part in re.findall(r'[^.\[\]]+(?:\[[^\]]+\])?', path):
        name, _, key = part.partition('[')
        found = getattr(found, name)
        if key:
            key = key.removesuffix(']')
            if name == 'background':
                found = next(point for point in found if str(point.id) == key)
            else:
                found = found[key]
    return found


def _point_columns(row, banks):
    columns = dict(row)
    for bank in banks:
        experiment = bank['experiment']
        for key, value in bank.items():
            short = key.removeprefix('start.')
            name = f'{experiment}.{short}'
            columns[f'start.{name}' if key.startswith('start.') else name] = value
    return columns


def _point_analysis(template, row, banks):
    starts = {
        key[6:]: value
        for key, value in _point_columns(row, banks).items()
        if key.startswith('start.') and value
    }
    aliases = ''.join(
        f'repeat_{i} {name}\n'
        for i, name in enumerate(
            term.replace(
                '.instrument.twotheta_offset', '.instrument.calib_twotheta_offset'
            ).replace('.instrument.d_to_tof_offset', '.instrument.calib_d_to_tof_offset')
            for term in starts
        )
    )
    header = '_alias.parameter_unique_name\n'
    if header in template:
        template = template.replace(header, header + aliases, 1)
    else:
        template += '\nloop_\n_alias.id\n' + header + aliases + '\n'
    return template, starts


def _load_point(analysis, template, row, banks):
    text, starts = _point_analysis(template, row, banks)
    analysis.write_text(text, encoding='utf-8')
    point = edi.Project.load(analysis.parents[1])
    if 'file_path' in row:
        point.analysis.sequential_fit.file_pattern = point_name(row)
    for i, value in enumerate(starts.values()):
        parameter = point.analysis.aliases[f'repeat_{i}'].param
        if parameter is not None:
            parameter.value = float(value)
    return point


def _published_endpoint(point, fit, row, banks):
    columns = _point_columns(row, banks)
    starts = [key[6:] for key, value in columns.items() if key.startswith('start.') and value]
    for index, name in enumerate(starts):
        parameter = point.analysis.aliases[f'repeat_{index}'].param
        if parameter is None:
            continue
        value = float(columns.get(name) or 'nan')
        if not math.isfinite(value):
            raise ValueError(f'{point_name(row)} has no fitted value for {name}')
        parameter.value = value
    return SimpleNamespace(
        success=fit.success,
        status=fit.status,
        reduced_chi_square=fit.reduced_chi_square,
        values={key: parameter_at(point, key).value for key in fit.values},
        uncertainty=fit.uncertainty,
    )


def _experiment_documents(folder):
    return [
        (path, path.read_text(encoding='utf-8')) for path in (folder / 'experiments').glob('*.edi')
    ]


def _point_experiment(text, filenames):
    blocks = re.split(r'(?m)(?=^data_\S+)', text)
    for index, block in enumerate(blocks):
        if not block.startswith('data_'):
            continue
        name = block.splitlines()[0].removeprefix('data_')
        filename = filenames.get(name, filenames.get(''))
        if filename is None:
            continue
        text = re.sub(r'(?m)^_data_source\.\S+ .*\n', '', block)
        text = re.sub(
            r'(?m)^loop_\n(?:_data\.\S+\n)+(?:(?!_\w|loop_|data_|\s*$)[^\n]+\n)*',
            '',
            text,
        )
        blocks[index] = (
            text.rstrip() + f'\n\n_data_source.file_name {filename}\n'
            f'_data_source.path "point-data/{filename}"\n\n'
        )
    return ''.join(blocks)


def _point_data(source, row, banks):
    files = [Path(member['file_path']) for member in banks or [row]]
    return [
        source / file if not file.is_absolute() else source.parent / 'scan' / file.name
        for file in files
    ]


def _filenames(row, banks):
    if banks:
        return {bank['experiment']: Path(bank['file_path']).name for bank in banks}
    return {'': point_name(row)}


def _select_data(source, folder, row, banks, documents):
    selected = folder / 'point-data'
    selected.mkdir(exist_ok=True)
    for path in selected.iterdir():
        path.unlink()
    files = _point_data(source, row, banks)
    for file in files:
        shutil.copy2(file, selected / file.name)
    filenames = _filenames(row, banks)
    for path, text in documents:
        path.write_text(_point_experiment(text, filenames), encoding='utf-8')


def _point_template(template, name, row):
    template = re.sub(
        r'(?m)^_sequential_fit\.data_dir .*$', '_sequential_fit.data_dir point-data', template
    )
    if 'file_path' in row:
        template = re.sub(
            r'(?m)^_sequential_fit\.template_file .*$',
            f'_sequential_fit.template_file {name}',
            template,
        )
    return template


def _files(folder):
    return {
        path.relative_to(folder).as_posix(): path.read_bytes()
        for path in folder.rglob('*')
        if path.is_file()
    }


def project_files(_name):
    return {}


def staged_project_files(staged):
    """Reconstruct the only allowed scan replay transformation of a catalogue input."""
    if staged.name != 'point-replay':
        return {}
    case, name = json.loads((staged.parent / 'point-replay.json').read_text(encoding='utf-8'))
    source = live_case(case) / 'project'
    scanned = staged.parent / 'project' / 'analysis'
    (row,) = [row for row in scan_rows(scanned / 'results.csv') if point_name(row) == name]
    banks = [
        bank for bank in scan_rows(scanned / 'results_experiments.csv') if bank['point'] == name
    ]
    expected = _files(source)
    analysis = 'analysis/analysis.edi'
    template = expected[analysis].decode()
    for file in _point_data(source, row, banks):
        expected[f'point-data/{file.name}'] = file.read_bytes()
    for path, text in _experiment_documents(source):
        expected[path.relative_to(source).as_posix()] = _point_experiment(
            text, _filenames(row, banks)
        ).encode()
    template = _point_template(template, name, row)
    expected[analysis] = _point_analysis(template, row, banks)[0].encode()
    return expected


def _clear_replay_rows(folder):
    analysis = folder / 'analysis'
    for path in analysis.glob('results*.csv'):
        path.unlink()
    (analysis / 'scan-notes.csv').unlink(missing_ok=True)


def repeat_points(source, scanned, rows, inspect):
    """Yield the accepted inputs, raw replay and immediate refit for each published point."""
    folder = shutil.copytree(source, scanned.with_name('point-replay'))
    analysis = folder / 'analysis/analysis.edi'
    template = analysis.read_text(encoding='utf-8')
    bank_rows = scan_rows(scanned / 'analysis/results_experiments.csv')
    documents = _experiment_documents(folder)
    for row in rows:
        name = point_name(row)
        banks = [bank for bank in bank_rows if bank['point'] == name]
        _clear_replay_rows(folder)
        _select_data(source, folder, row, banks, documents)
        point_template = _point_template(template, name, row)
        (scanned.parent / 'point-replay.json').write_text(
            json.dumps([source.parent.name, name]), encoding='utf-8'
        )
        point = _load_point(analysis, point_template, row, banks)
        first = point.analysis.fit()
        for key, value in first.values.items():
            parameter_at(point, key).value = value
        published = _published_endpoint(point, first, row, banks)
        endpoint = inspect(point, first)
        _clear_replay_rows(folder)
        yield name, row, banks, endpoint, published, point.analysis.fit()
