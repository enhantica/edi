"""Saved agreement figures belong to the observations of the accepted fit."""

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import gemmi
import pytest

from tests.fixtures.independent_experiments.reference import observations, project_files

ROOT = Path(__file__).resolve().parents[3]
ANALYSIS = Path('analysis/analysis.edi')
TABLES = ('results.csv', 'results_experiments.csv')
IDENTITY = ('points_digest', 'dataset_weight')
WEIGHTS = {'d1a': 0.5, 'lab': 1.75}
REFLECTIONS = tuple(row[0] for row in observations('amber')[:2])
CASES = (
    ('joint', 'weight'),
    ('single', 'points'),
    ('joint', 'points'),
    ('independent', 'points'),
    ('crystal', 'points'),
    ('single', 'sigma'),
    ('joint', 'sigma'),
    ('independent', 'sigma'),
    ('crystal', 'sigma'),
    ('joint', 'scale'),
    ('single', 'scale'),
    ('independent', 'scale'),
    ('single', 'settings'),
    ('joint', 'settings'),
    ('independent', 'settings'),
)


def write(path, text):
    path.write_text(text, encoding='utf-8', newline='\n')


def bank_of(mode, edit):
    return (
        'amber'
        if mode == 'crystal'
        else 'd1a'
        if mode == 'independent' and edit in {'points', 'sigma'}
        else 'lab'
    )


def make_project(root, mode):
    if mode == 'crystal':
        project_files(root, mode='single', selected='amber')
        return root
    example = ROOT / 'tests/fixtures/projects/pd-neut-xray-cwl_pbso4-d1a-lab/project'
    shutil.copytree(example, root)
    for path in (root / 'structures').glob('*.edi'):
        write(path, path.read_text().replace('()', ''))
    if mode == 'independent':
        structure = (root / 'structures/pbso4.edi').read_text()
        write(root / 'structures/pbso4_lab.edi', structure.replace('data_pbso4', 'data_pbso4_lab'))
    for path in (root / 'experiments').glob('*.edi'):
        if mode == 'single' and path.stem != 'lab':
            path.unlink()
            continue
        tag = 'loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n'
        model, measured = path.read_text().split(tag, 1)
        model = model.replace('()', '')
        if path.stem == 'lab':
            phase = 'pbso4_lab' if mode == 'independent' else 'pbso4'
            model = model.replace('\npbso4 0.001\n', f'\n{phase} 0.001()\n')
        rows = measured.splitlines()[::5]
        write(path, model + tag + '\n'.join(rows) + '\n')
    config = f'_edi.schema_version 6\n_fitting_mode.type {mode}\n'
    if mode == 'joint':
        config += 'loop_\n_joint_fit.experiment_id\n_joint_fit.weight\nd1a 0.5\nlab 1.75\n'
    write(root / ANALYSIS, config)
    return root


def experiment_file(root, bank):
    return root / 'experiments' / (bank + '.edi')


def blocks(raw):
    return re.split(rb'(?m)^loop_\r?\n', raw)


def record_bytes(root):
    raw = (root / ANALYSIS).read_bytes()
    scalars = tuple(
        line for line in raw.splitlines(keepends=True) if line.startswith(b'_fit_result.')
    )
    tables = tuple(
        re.split(rb'\r?\n\s*\r?\n', loop, maxsplit=1)[0]
        for loop in blocks(raw)[1:]
        if loop.startswith(b'_fit_result_')
    )
    assert scalars and tables, (
        'The fixture must have a fitted record before its figures are compared'
    )
    return scalars, tables


def fit_files(root):
    return record_bytes(root), tuple(
        (root / ANALYSIS.parent / name).read_bytes() for name in TABLES
    )


def result_block(root):
    return gemmi.cif.read_string('data_fit\n' + (root / ANALYSIS).read_text()).sole_block()


def identity(root, expected):
    table = result_block(root).find('_fit_result_bank.', ['experiment_id', *IDENTITY])
    rows = {row[0]: (row[1], float(row[2])) for row in table}
    assert sorted(row[0] for row in table) == sorted(expected), (
        'Fit identity has one row for every contributing experiment, including held banks'
    )
    assert all(value[0] not in {'', '.', '?'} for value in rows.values()), (
        'Every contributing experiment must retain its admitted-point digest'
    )
    assert {bank: value[1] for bank, value in rows.items()} == expected, (
        'Every bank must retain the weight used by the accepted objective'
    )
    return {bank: pair[0] for bank, pair in rows.items()}


def bank_counts(root):
    return {
        row[0]: int(row[1])
        for row in result_block(root).find('_fit_result_bank.', ['experiment_id', 'n_data_points'])
    }


def without_identity(root):
    file = root / ANALYSIS
    prelude, *loops = blocks(file.read_bytes())
    for i, loop in enumerate(loops):
        if not loop.startswith(b'_fit_result_bank.'):
            continue
        table, blank, rest = loop.partition(b'\n\n')
        lines = table.splitlines()
        first_row = next(j for j, line in enumerate(lines) if not line.startswith(b'_'))
        kept = [
            j
            for j, name in enumerate(lines[:first_row])
            if name.split(b'.')[-1].decode() not in IDENTITY
        ]
        if len(kept) == first_row:
            break
        rows = [line.split() for line in lines[first_row:] if line.strip()]
        columns = [lines[j] for j in kept]
        loops[i] = (
            b'\n'.join(columns + [b' '.join(row[j] for j in kept) for row in rows]) + blank + rest
        )
    file.write_bytes(b'loop_\n'.join([prelude, *loops]))


def native_command(*args):
    native = os.environ.get('EDI_CLI')
    cmd = [native] if native else [sys.executable, '-m', 'edi']
    outcome = subprocess.run(
        [*cmd, *map(str, args)], capture_output=True, text=True, timeout=30, check=False
    )
    assert outcome.returncode == 0, 'The command-line workflow must succeed: ' + outcome.stderr


def fit_python(root):
    from edi import Project  # noqa: PLC0415 - app-only collection need not import the binding

    model = Project.load(root)
    result = model.analysis.fit()
    assert result.success, 'A successful first fit must supply the agreement figures'
    model.save()
    return model


def model_at(root):
    from edi import Project  # noqa: PLC0415 - native support is only needed during replay

    return Project.load(root)


def admitted_pair(root, mode, edit):
    bank = bank_of(mode, edit)
    path = experiment_file(root, bank)
    if mode == 'crystal':
        return REFLECTIONS
    data = gemmi.cif.read_file(str(path)).sole_block()
    x = [float(value) for value in data.find_values('_data.two_theta')]
    start = [i for i, value in enumerate(x) if 30 < value < 32]
    a, b = [x[i] for i in start[2:4]]
    half_width = (b - a) / 4
    first, second = (a - half_width, a + half_width), (b - half_width, b + half_width)
    assert sum(first[0] <= point <= first[1] for point in x) == 1, (
        'The first exclusion must remove one authored observation'
    )
    assert sum(second[0] <= point <= second[1] for point in x) == 1, (
        'The moved exclusion must remove a different observation with the same count'
    )
    return first, second


def exclude(model, mode, edit, selection):
    bank = model.experiments[bank_of(mode, edit)]
    if mode == 'crystal':
        bank.excluded_reflections = [selection]
    else:
        kept = [row for row in bank.excluded_regions if not 30 < row[0] < 32]
        bank.excluded_regions = [*kept, selection]


def exclude_on_disk(path, mode, selection):
    text = path.read_text()
    if mode == 'crystal':
        tags = (
            '_excluded_reflection.index_h\n_excluded_reflection.index_k\n'
            '_excluded_reflection.index_l\n'
        )
        row = ' '.join(map(str, selection))
        text = re.sub(
            r'loop_\n(?:_excluded_reflection.id\n)?' + tags + r'[^\n]+\n',
            '',
            text,
        )
        text += '\nloop_\n' + tags + row + '\n'
    else:
        tag = '_excluded_region.end\n'
        prefix, found, tail = text.partition(tag)
        row = f'91 {selection[0]} {selection[1]}\n'
        if found:
            rows, separator, after = tail.partition('\n\n')
            kept = [line for line in rows.splitlines() if not 30 < float(line.split()[1]) < 32]
            rows = '\n'.join([*kept, row.rstrip('\n')])
            text = prefix + tag + rows + separator + after
        else:
            text += '\nloop_\n_excluded_region.id\n_excluded_region.start\n' + tag + row
    write(path, text)


def uncertainties(path, mode):
    """The row key and the uncertainty of each measured row, whatever columns the file has."""
    category, keys = (
        ('_refln.', ['index_h', 'index_k', 'index_l'])
        if mode == 'crystal'
        else ('_data.', ['two_theta'])
    )
    table = (
        gemmi.cif.read_file(str(path)).sole_block().find(category, [*keys, 'intensity_meas_su'])
    )
    return [(tuple(row)[:-1], float(row[len(keys)])) for row in table]


def edit_sigma(path, mode):
    # Save adds columns to this loop, so the uncertainty is found by its name.
    category = '_refln.' if mode == 'crystal' else '_data.'
    before = uncertainties(path, mode)
    index = (
        2
        if mode == 'crystal'
        else next(i for i, (key, _) in enumerate(before) if 31 <= float(key[0]) <= 32)
    )
    text = path.read_text()
    loop = re.search(rf'(?m)^loop_\n((?:{re.escape(category)}\S+\n)+)', text)
    assert loop, 'The test must find the measured loop'
    column = loop[1].split().index(category + 'intensity_meas_su')
    rows = text[loop.end() :].splitlines(keepends=True)
    cells = rows[index].split()
    cells[column] = str(before[index][1] * 3)
    rows[index] = ' '.join(cells) + '\n'
    write(path, text[: loop.end()] + ''.join(rows))
    expected = [(key, value * 3 if i == index else value) for i, (key, value) in enumerate(before)]
    assert uncertainties(path, mode) == expected, (
        'The edit must triple one measured uncertainty and change no other'
    )


def select_weight(root, weight):
    path = root / ANALYSIS
    text, count = re.subn(r'(?m)^lab \S+$', f'lab {weight}', path.read_text(), count=1)
    assert count == 1, 'The edit must replace the saved joint weight for the laboratory bank'
    write(path, text)


def edit_scale(path):
    def change(match):
        return match[1] + str(1.7 * float(match[2])) + match[3]

    text, count = re.subn(
        r'(?m)^(pbso4(?:_lab)?\s+)([-+0-9.eE]+)([^\s]*)(?=\s|$)', change, path.read_text(), count=1
    )
    assert count == 1, 'The edit must change the fitted structural scale'
    write(path, text)


def edit_settings(root):
    path = root / ANALYSIS
    raw = re.sub(
        r'(?m)^_minimizer\.(?:max_iterations|chi_square_tolerance) [^\n]+\n', '', path.read_text()
    )
    write(path, raw + '\n_minimizer.max_iterations 17\n_minimizer.chi_square_tolerance 0.0004\n')
    path = root / 'project.edi'
    text = re.sub(
        r'(?m)^_metadata.title [^\n]+',
        '_metadata.title "Renamed specimen display"',
        path.read_text(),
    )
    write(path, text)
    path = experiment_file(root, 'lab')
    text, count = re.subn(
        r'(?m)^(pbso4(?:_lab)?\s+[-+0-9.eE]+)\([^)]*\)', r'\1', path.read_text(), count=1
    )
    assert count == 1, 'The settings edit must turn off the free scale without changing its value'
    write(path, text)

    path = root / 'structures/pbso4.edi'
    text = re.sub(r'(?m)^_geom\.bond_distance_inc [^\n]+\n', '', path.read_text())
    write(path, text + '\n_geom.bond_distance_inc 0.37\n')


def edit_on_disk(root, mode, edit, selection=None):
    target = experiment_file(root, bank_of(mode, edit))
    if edit == 'weight':
        select_weight(root, 3.25)
    elif edit == 'points':
        exclude_on_disk(target, mode, selection)
    elif edit == 'sigma':
        edit_sigma(target, mode)
    elif edit == 'scale':
        edit_scale(target)
    else:
        edit_settings(root)


def ordinary_save(root, route):
    if route == 'python':
        model_at(root).save()
    else:
        phase = 'phase_z' if experiment_file(root, 'amber').exists() else 'pbso4'
        native_command('bonds', 'margin', root, phase, 0.37)


def first_fit(root, route):
    if route == 'python':
        fit_python(root)
    else:
        native_command('fit', root, '--verbosity', 'off')


def weights_for(mode):
    if mode == 'crystal':
        return {'amber': 1.0}
    if mode == 'single':
        return {'lab': 1.0}
    return dict(WEIGHTS) if mode == 'joint' else {'d1a': 1.0, 'lab': 1.0}


@pytest.mark.parametrize('route', ['python', 'cli'])
@pytest.mark.parametrize(('mode', 'edit'), CASES)
def test_save_preserves_the_previous_fit(tmp_path, route, mode, edit):
    root = make_project(tmp_path / 'project', mode)
    if edit == 'points':
        initial, changed = admitted_pair(root, mode, edit)
        exclude_on_disk(experiment_file(root, bank_of(mode, edit)), mode, initial)
    else:
        changed = None
    first_fit(root, route)
    before = fit_files(root)
    if route == 'python' and edit in {'weight', 'points', 'scale'}:
        loaded = model_at(root)
        bank = loaded.experiments[bank_of(mode, edit)]
        if edit == 'weight':
            bank.dataset_weight = 3.25
        elif edit == 'points':
            exclude(loaded, mode, edit, changed)
        else:
            bank.linked_structure.scale.value *= 1.7
        loaded.save()
    else:
        edit_on_disk(root, mode, edit, changed)
        ordinary_save(root, route)
    assert fit_files(root) == before, (
        'Saving after the edit must retain the original fit record and both CSVs byte for byte'
    )
    if edit != 'settings':
        ordinary_save(root, route)
        assert fit_files(root) == before, (
            'A second save after opening must still retain the original fit record and both CSVs'
        )
    if edit == 'weight':
        select_weight(root, WEIGHTS['lab'])
        ordinary_save(root, route)
        assert fit_files(root) == before, (
            'Restoring the fitted joint weight must retain the original agreement figures'
        )


@pytest.mark.parametrize('route', ['python', 'cli'])
@pytest.mark.parametrize('mode', ['single', 'joint', 'independent', 'crystal'])
def test_published_fit_identity_has_a_row_for_every_bank(tmp_path, route, mode):
    root = make_project(tmp_path / 'project', mode)
    first_fit(root, route)
    identity(root, weights_for(mode))


@pytest.mark.parametrize('route', ['python', 'cli'])
@pytest.mark.parametrize('mode', ['single', 'joint', 'independent'])
def test_legacy_record_keeps_figures_then_gains_identity_on_refit(tmp_path, route, mode):
    root = make_project(tmp_path / 'project', mode)
    first_fit(root, route)
    without_identity(root)
    if mode == 'joint':
        select_weight(root, 3.25)
    captured = fit_files(root)
    ordinary_save(root, route)
    assert fit_files(root) == captured, (
        'A legacy fit has unknown identity and Save must keep its figures'
    )
    first_fit(root, route)
    expected = weights_for(mode)
    if mode == 'joint':
        expected['lab'] = 3.25
    identity(root, expected)


@pytest.mark.parametrize('mode', ['single', 'joint', 'independent', 'crystal'])
def test_different_equal_count_selections_have_different_digests(tmp_path, mode):
    bank = bank_of(mode, 'points')
    seed = make_project(tmp_path / 'seed', mode)
    pair = admitted_pair(seed, mode, 'points')
    projects, counts = [], []
    for index, selection in enumerate(pair):
        root = tmp_path / str(index)
        shutil.copytree(seed, root)
        exclude_on_disk(experiment_file(root, bank), mode, selection)
        fit_python(root)
        counts.append(bank_counts(root))
        projects.append(root)
    assert counts[0] == counts[1] and counts[0][bank] > 0, (
        'The fits must replace one admitted observation by another at the same sample size'
    )
    digests = [identity(project, weights_for(mode)) for project in projects]
    assert digests[0][bank] != digests[1][bank], (
        'Different admitted rows must have different identities even with equal counts'
    )
    assert {key: value for key, value in digests[0].items() if key != bank} == {
        key: value for key, value in digests[1].items() if key != bank
    }, 'The other banks must retain their identities when the selected bank alone changes'


def test_digest_is_independent_of_linked_data_file_spelling(tmp_path):
    seed = make_project(tmp_path / 'seed', 'single')
    path = experiment_file(seed, 'lab')
    config, raw = path.read_text().split('loop_\n_data.two_theta\n', 1)
    data = gemmi.cif.read_string('data_points\nloop_\n_data.two_theta\n' + raw).sole_block()
    cells = data.find('_data.', ['two_theta', 'intensity_meas', 'intensity_meas_su'])
    write(path, config + '_data_source.path measured.xye\n')
    plain = ''.join(' '.join(row) + '\n' for row in cells)
    exponent = ''.join(
        '\t'.join(f'{float(value):.17e}' for value in row) + '\r\n' for row in cells
    )
    observed = []
    for name, payload in [('plain', plain), ('crlf', exponent)]:
        root = tmp_path / name
        shutil.copytree(seed, root)
        (root / 'measured.xye').write_bytes(payload.encode('ascii'))
        fit_python(root)
        observed.append(root)
    observed = [identity(project, {'lab': 1.0}) for project in observed]
    assert observed[0] == observed[1], (
        'Decimal and exponent spellings, tabs and CRLF preserve the parsed point digest'
    )
