"""Ephemeral ordinary-Save counterpart; immutable independent raw anchors stay FIRST.

This is a test-owned reference, not a golden generator. Old browser raw vectors
were not captured and are never reconstructed here. Only the two catalogue
cases are admitted. The additional written inventory closes three known holes
in scientific(); all other file/derived checks remain in the existing reopen owner.
"""

import argparse
import hashlib
import json
import math
import re
import shutil
import sys
import tempfile
from pathlib import Path

import edi
import gemmi
import numpy as np

from tests.fixtures import experiment_blocks
from tests.fixtures.e04_t11_wasm import iteration_domains, solver_vehicles
from tests.fixtures.e04_t11_wasm.generate_catalogue import CASES
from tests.fixtures.e04_t11_wasm.reopen import archive_files
from tests.fixtures.loop_parameter_ids.reference_paths import TOF_PHASE_FIELDS
from tests.fixtures.table_display.metadata_bytes import pre_catalogue_bytes
from tests.fixtures.web_parallel import numeric
from tests.fixtures.web_parallel import science_identity as identity
from tests.fixtures.web_parallel.numeric import (
    compare_scientific,
    scientific_rows,
)
from tools.testing.project_fixtures import CLI_DIR, fixture_project

EXTRA = {'_instrument', '_linked_structure', '_absorption'}
ARRAY_FIELDS = (
    'intensity_meas',
    'intensity_meas_su',
    'intensity_calc',
    'intensity_bkg',
    'calc_status',
)
_CW_PHASE_FIELDS = {'broad_lorentz_x': 'strain_lorentz', 'broad_lorentz_y': 'size_lorentz'}
_ASYMMETRY_FIELDS = {
    'asym_fcj_1': 'asym_fcj_sl',
    'asym_fcj_2': 'asym_fcj_dl',
    **{f'asym_beba_{field}': f'asym_bb_{field}' for field in ('a0', 'b0', 'a1', 'b1', 'limit')},
}
_PROFILE_PARAMETER = re.compile(
    r'(?:broad_gauss_(?:[uvw]|sigma_[012])|broad_lorentz_(?:[xyz]|gamma_[012])|'
    r'rise_alpha_[01]|decay_beta_[01]|asym_fcj_(?:sl|dl)|asym_bb_(?:a[01]|b[01]|limit))\Z'
)


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def files(root):
    return {
        path.relative_to(root).as_posix(): sha(path)
        for path in sorted(Path(root).rglob('*'))
        if path.is_file()
    }


def document(path, name):
    return parse_document(experiment_blocks.read_source(path).decode(), name)


def parse_document(text, name):
    return gemmi.cif.read_string(
        'data_written_observer\n' + text
        if name in {'project.edi', 'analysis/analysis.edi'}
        else text
    ).sole_block()


def blocks(root, names):
    return {
        name: '' if name == 'analysis/analysis.edi' else document(root / name, name).name
        for name in names
    }


def inputs(root, case):
    if case not in CASES:
        raise ValueError('written reference requires an admitted catalogue case')
    here = root / 'tests/fixtures/e04_t11_wasm/catalogue_scientific'
    fixture = json.loads((here / f'{case}-native.json').read_text())
    condition = json.loads((here / f'{case}-conditioning.json').read_text())
    raw_path = here / f'{case}-conditioning-raw.json'
    raw = json.loads(raw_path.read_text())
    if sha(raw_path) != condition['raw_capture_sha256']:
        raise ValueError('raw anchor bytes differ from the frozen conditioning capture')
    identity_path = CLI_DIR / CASES[case] / 'project'
    if identity_path != Path(fixture['project']):
        raise ValueError('written reference case cannot retarget the frozen input owner')
    source = fixture_project(CASES[case], root)
    digest = hashlib.sha256()
    for path in sorted(experiment_blocks.source_files(source, root=root)):
        digest.update(path.relative_to(source).as_posix().encode() + b'\0')
        digest.update(pre_catalogue_bytes(path))
    if digest.hexdigest() != fixture['project_sha256']:
        raise ValueError('written reference requires the exact authenticated catalogue input')
    domain = iteration_domains.historical(root, case, fixture, raw)
    names = blocks(source, fixture['scientific'])
    identity.conditioning_semantics(fixture['scientific'], condition, names)
    if raw['labels'] != condition['labels'] or raw['n_data'] != condition['n_data']:
        raise ValueError('raw labels and point count must authenticate to conditioning')
    fixture, raw = solver_vehicles.tight_stop(root, case, fixture, raw)
    fixture['_iteration_domain'] = domain
    banks = {
        name: (
            block,
            tuple(document(source / name, name).find_values('_linked_structure.structure_id')),
        )
        for name, block in names.items()
        if name.startswith('experiments/')
    }
    return fixture, raw, source, names, banks


def profile_suffix(field, path, source):
    """Resolve an archived coefficient using its declared bank and phase storage."""
    moved = TOF_PHASE_FIELDS.get(field)
    if moved or field in _CW_PHASE_FIELDS:
        block = document(source / path, path)
        if not moved:
            term = _CW_PHASE_FIELDS[field]
            if any(
                value not in {'.', '?'} and ('(' in value or float(value) != 0.0)
                for value in block.find_values('_microstructure.' + term)
            ):
                moved = term
        if moved:
            links = tuple(
                map(gemmi.cif.as_string, block.find_values('_linked_structure.structure_id'))
            )
            rows = tuple(
                map(gemmi.cif.as_string, block.find_values('_microstructure.structure_id'))
            )
            if len(links) != 1 or rows != links:
                raise ValueError('raw profile coefficient needs its single declared phase owner')
            return f'microstructure[{links[0]}].{moved}'
    field = _ASYMMETRY_FIELDS.get(field, field)
    if _PROFILE_PARAMETER.fullmatch(field):
        return 'instrument_profile.' + field
    if field in {'mixing_eta_0', 'mixing_eta_1'}:
        return 'peak_profile.' + field
    raise ValueError('raw profile coefficient has no declared current storage')


def raw_path(key, names, source):
    """Closed public storage spellings; no numeric identity matching or product resolver."""
    field = key.tag.split('.', 1)[1]
    row = dict(key.row)
    if key.document.startswith('structures/'):
        if sum(name.startswith('structures/') for name in names) != 1:
            raise ValueError('catalogue raw storage needs exactly one structure owner')
        if key.category == '_cell':
            return 'structure.cell.' + field
        for category, collection in (
            ('_atom_site', 'atom_sites'),
            ('_atom_site_aniso', 'atom_site_aniso'),
        ):
            if key.category == category:
                return 'structure.' + collection + '[' + row[category + '.id'] + '].' + field
    elif key.document.startswith('experiments/'):
        banks = [block for name, block in names.items() if name.startswith('experiments/')]
        prefix = 'experiment.' if len(banks) == 1 else 'experiments[' + key.block + '].'
        return prefix + raw_bank_suffix(key, field, row, source)
    raise ValueError('raw fitted storage is outside the two declared catalogue cases')


def raw_bank_suffix(key, field, row, source):
    if key.category == '_background':
        return 'background[' + row['_background.id'] + '].' + field
    if key.category == '_linked_structure':
        return 'linked_structures[' + row['_linked_structure.structure_id'] + '].' + field
    if key.category == '_peak':
        return profile_suffix(field, key.document, source)
    if key.category == '_microstructure':
        return f'microstructure[{row["_microstructure.structure_id"]}].{field}'
    if key.category in {'_instrument_profile', '_peak_profile', '_instrument', '_absorption'}:
        return key.category[1:] + '.' + field
    raise ValueError('raw bank field has no declared storage')


def raw_candidates(fixture, old, names, banks, source):
    index = identity.semantic_index(fixture['scientific'], names)
    candidates = {}
    for doc, row, token, column, *_ in fixture['native_precision_bindings']:
        candidates.setdefault(column, set()).add(
            raw_path(index.coordinates[doc, row, token], names, source)
        )
    for anchor in identity.omitted_raw_parameters(old, banks).values():
        candidates.setdefault(anchor.column, set()).add(raw_path(anchor.key, names, source))
    for column, label in enumerate(old['labels']):
        if column in candidates:
            continue
        # FIRST optional table: only declared NCAF bank-owned abscor1 is omitted
        # by the original whitelist, never every unknown remaining label.
        bank, separator, field = label.rpartition('.')
        owner = [
            name
            for name, block in names.items()
            if name.startswith('experiments/') and block == bank
        ]
        if separator != '.' or field != 'abscor1' or len(owner) != 1:
            raise ValueError('raw column has no declared fitted storage identity')
        value = document(source / owner[0], owner[0]).find_value('_absorption.abscor1')
        if not value or value in {'?', '.'}:
            raise ValueError('optional absorption must exist in its original declared bank')
        key = identity.Cell(owner[0], bank, '_absorption', (), '_absorption.abscor1')
        candidates[column] = {raw_path(key, names, source)}
    if set(candidates) != set(range(len(old['labels']))):
        raise ValueError('every independent raw column needs its own storage candidates')
    return candidates


def background_label_owns(label, path, names, source, prefix):
    number = label[11:-1]
    if not number.isdecimal():
        return False
    owned = [
        name
        for name, block in names.items()
        if name.startswith('experiments/')
        and (not prefix or prefix == 'experiments[' + block + '].')
    ]
    if len(owned) != 1:
        return False
    block = document(source / owned[0], owned[0])
    ids = list(block.find_values('_background.id'))
    if int(number) >= len(ids):
        return False
    stem = prefix or 'experiment.'
    return path == stem + 'background[' + ids[int(number)] + '].intensity'


def label_owns(label, path, names, source):
    banks = [block for name, block in names.items() if name.startswith('experiments/')]
    prefix = ''
    if len(banks) > 1 and any(label.startswith(bank + '.') for bank in banks):
        bank, label = label.split('.', 1)
        prefix = 'experiments[' + bank + '].'
    if label.startswith('cell_'):
        return path == 'structure.cell.' + label[5:]
    if label.startswith('background[') and label.endswith(']'):
        return background_label_owns(label, path, names, source, prefix)
    if '.' in label:
        site, field = label.rsplit('.', 1)
        return path == 'structure.atom_sites[' + site + '].' + field
    return bank_label_owns(label, path, names, source, prefix)


def bank_label_owns(label, path, names, source, prefix):
    stem = prefix or 'experiment.'
    owners = [
        name
        for name, block in names.items()
        if name.startswith('experiments/') and (not prefix or prefix == f'experiments[{block}].')
    ]
    if len(owners) != 1:
        return False
    if label == 'scale':
        block = document(source / owners[0], owners[0])
        links = tuple(
            map(gemmi.cif.as_string, block.find_values('_linked_structure.structure_id'))
        )
        return len(links) == 1 and path == f'{stem}linked_structures[{links[0]}].scale'
    if label.startswith('calib_') or label == 'abscor1':
        category = 'absorption' if label == 'abscor1' else 'instrument'
        return path == stem + category + '.' + label
    try:
        return path == stem + profile_suffix(label, owners[0], source)
    except ValueError:
        return False


def raw_population(old, raw, candidates, names, source):
    """Resolve every original column to one finite public fitted value and SU."""
    values, uncertainty = raw['values'], raw['uncertainty']
    if (
        not isinstance(values, dict)
        or not isinstance(uncertainty, dict)
        or values.keys() != uncertainty.keys()
    ):
        raise ValueError('raw result needs complete value and SU path maps')
    selected = {}
    for column, choices in candidates.items():
        present = choices & values.keys()
        if len(present) != 1:
            raise ValueError('raw column must select exactly one actually fitted named path')
        path = present.pop()
        if not label_owns(old['labels'][column], path, names, source):
            raise ValueError('raw label differs from its declared bank/site/field owner')
        selected[column] = path
    if len(set(selected.values())) != len(selected) or set(selected.values()) != values.keys():
        raise ValueError('raw fitted population has missing, duplicate or unowned paths')
    for population in (values, uncertainty):
        if any(
            type(value) not in {int, float} or not math.isfinite(value)
            for value in population.values()
        ):
            raise ValueError('raw fitted operands must be finite numbers')
    if any(value < 0 for value in uncertainty.values()):
        raise ValueError('raw fitted uncertainties must be nonnegative')
    return selected


def qualify_raw(fixture, old, raw, report, candidates, names, source):
    """Assert every anchor; no recorded acceptance booleans or complete=True shortcut."""
    selected = raw_population(old, raw, candidates, names, source)
    if '_iteration_domain' in fixture:
        iteration_domains.current(fixture, raw, report)
    qualify_raw_numbers(fixture, old, raw, selected)
    qualify_terminal(old, raw, report)
    return selected


def validate_loaded(loaded, source, old, names, conditions):
    """Prove the complete pre-fit snapshot against the original source declarations."""
    analysis = document(source / 'analysis/analysis.edi', 'analysis/analysis.edi')
    expected = {
        'fitting_mode': 'single'
        if sum(name.startswith('experiments/') for name in names) == 1
        else 'joint',
        'su_rule': 'iucr_99',
        'free_count': len(old['labels']),
        'max_iterations': int(analysis.find_value('_minimizer.max_iterations') or '50'),
        'chi_square_tolerance': float(
            analysis.find_value('_minimizer.chi_square_tolerance') or '0'
        ),
        **conditions,
    }
    if conditions == solver_vehicles.HISTORICAL:
        expected['max_iterations'] = int(
            analysis.find_value('_minimizer.max_iterations') or '1000'
        )
        expected['chi_square_tolerance'] = solver_vehicles.historical_tolerance(
            old, expected['chi_square_tolerance']
        )
    if json.dumps(loaded, sort_keys=True, allow_nan=False) != json.dumps(expected, sort_keys=True):
        raise ValueError('Loaded solver vehicle changed an original input or declared condition')


def qualify_historical(  # noqa: PLR0913 - independent raw/reference operands and pre-fit snapshot
    fixture, old, raw, report, candidates, names, source, *, loaded
):
    """Execute the original whole-vector regression under its original conditions."""
    validate_loaded(loaded, source, old, names, solver_vehicles.HISTORICAL)
    solver_vehicles.historical(fixture, raw, report)
    solver_vehicles.qualify_historical_report(fixture, old, report)
    historical_fixture = dict(fixture)
    historical_fixture.pop('_iteration_domain', None)
    return qualify_raw(historical_fixture, old, raw, report, candidates, names, source)


def qualify_current(  # noqa: PLR0913 - independent raw/reference operands and pre-fit snapshot
    fixture, old, raw, report, candidates, names, source, *, loaded
):
    """Check the untouched default fit after the independent historical vehicle."""
    validate_loaded(loaded, source, old, names, fixture['_iteration_domain']['conditions'])
    selected = raw_population(old, raw, candidates, names, source)
    solver_vehicles.current_references(fixture, source)
    expected = json.loads((source.parent / 'expected.json').read_text())
    solver_vehicles.current(fixture, old, raw, report, selected, expected)
    qualify_terminal(old, raw, report)
    return selected


def qualify_raw_numbers(fixture, old, raw, selected):
    values, uncertainty = raw['values'], raw['uncertainty']
    n = len(old['labels'])
    reach = solver_vehicles.stop_reach(old)
    if len(old['values']) != n or len(old['covariance']) != n * n:
        raise ValueError('independent raw vectors must retain their original dimensions')
    for column, path in selected.items():
        av, au = values[path], uncertainty[path]
        diagonal = old['covariance'][column * n + column]
        if (
            diagonal < 0
            or any(type(x) not in {int, float} or not math.isfinite(x) for x in (av, au))
            or au < 0
        ):
            raise ValueError('raw fitted operands must be finite with nonnegative SU')
        sigma = math.sqrt(diagonal)
        value_bound = max(
            fixture['relative_tolerance'] * abs(old['values'][column]),
            fixture['absolute_tolerance'],
        )
        su_bound = max(numeric._UNCERTAINTY_RELATIVE * sigma, numeric._UNCERTAINTY_ABSOLUTE)
        if (
            abs(av - old['values'][column]) > value_bound + reach * sigma
            or abs(au - sigma) > su_bound + reach * sigma
        ):
            raise ValueError('raw value or SU differs from the independent original anchor')
    for name, expected in fixture['native_start_and_finish'].items():
        if name == 'iterations' and (
            '_iteration_domain' in fixture or not solver_vehicles.compares_iterations(old)
        ):
            # The authenticated historical count is checked by historical(); current()
            # checks actual callbacks/history/count in the declared continuation domain.
            continue
        actual = raw[name]
        if (
            type(actual) not in {int, float}
            or not math.isfinite(actual)
            or not math.isclose(
                actual,
                expected,
                rel_tol=fixture['relative_tolerance'],
                abs_tol=fixture['absolute_tolerance'],
            )
        ):
            raise ValueError('raw global fit anchor differs from the independent capture')


def qualify_terminal(old, raw, report):
    fields = {}
    for line in report.splitlines():
        if '=' in line:
            name, value = line.split('=', 1)
            if name in fields:
                raise ValueError('machine report must not duplicate fields')
            fields[name] = value
    count = fields.get('n_points_fitted', '')
    if not re.fullmatch(r'[1-9][0-9]*', count) or int(count) != old['n_data']:
        raise ValueError('raw machine-report fitted point count must match conditioning exactly')
    if (
        raw.get('converged') is not True
        or raw.get('status') != 'FitStatus.DONE'
        or fields.get('status') != 'done'
        or fields.get('converged') != 'true'
    ):
        raise ValueError('written reference requires a genuinely completed converged native fit')


def saved_documents(root):
    """Keep the saved file and block identity for each scientific document."""
    documents = {}
    for path in sorted(root.rglob('*.edi')):
        name = path.relative_to(root).as_posix()
        if name.startswith('experiments/'):
            data = path.read_bytes()
            banks = experiment_blocks.unpack(data)
            if len(banks) > 1:
                for bank, block in banks.items():
                    experiment_blocks.historical_bank_bytes(block, path.stem)
                    bank_name = path.with_name(f'{bank}.edi').relative_to(root).as_posix()
                    if bank_name in documents:
                        raise ValueError('Saved bank document paths must be unique')
                    documents[bank_name] = block.decode()
                continue
        if name in documents:
            raise ValueError('Saved bank document paths must be unique')
        documents[name] = path.read_text()
    return documents


def saved_science(documents):
    return {name: rows for name, text in documents.items() if (rows := scientific_rows(text))}


def saved_blocks(documents, names):
    return {
        name: '' if name == 'analysis/analysis.edi' else parse_document(documents[name], name).name
        for name in names
    }


def extra_records(root, *, documents=None):
    """All fields of the three named missing categories, with exact owned loop rows."""
    records, order = {}, {}
    if documents is None:
        documents = saved_documents(root)
    for name, text in documents.items():
        block = parse_document(text, name)
        for item in block:
            if item.pair is not None:
                tag, value = item.pair
                if tag.partition('.')[0] in EXTRA:
                    key = name, block.name, (), tag
                    if key in records:
                        raise ValueError('written extra scalar is duplicated')
                    records[key] = value
            elif item.loop is not None:
                extra_loop(item.loop, name, block.name, records, order)
    return records, order


def extra_loop(loop, name, block_name, records, order):
    categories = {tag.partition('.')[0] for tag in loop.tags}
    if not categories & EXTRA:
        return
    if categories != {'_linked_structure'} or '_linked_structure.structure_id' not in loop.tags:
        raise ValueError('written extra category has an undeclared loop shape')
    tags = list(loop.tags)
    if len(set(tags)) != len(tags):
        raise ValueError('written linked storage has duplicate columns')
    column = tags.index('_linked_structure.structure_id')
    ids = []
    for row in range(loop.length()):
        values = loop.values[row * len(tags) : (row + 1) * len(tags)]
        link = values[column]
        if link in {'?', '.'} or link in ids:
            raise ValueError('written linked storage needs unique available structure IDs')
        ids.append(link)
        for tag, value in zip(tags, values, strict=True):
            key = name, block_name, (link,), tag
            if key in records:
                raise ValueError('written extra storage cell is duplicated')
            records[key] = value
    order[name, block_name] = tuple(ids)


def compare_written(actual_root, reference_root, fixture):
    actual_documents = saved_documents(actual_root)
    expected_documents = saved_documents(reference_root)
    actual = saved_science(actual_documents)
    expected = saved_science(expected_documents)
    aligned = identity.align_to_frozen(
        actual,
        expected,
        actual_blocks=saved_blocks(actual_documents, actual),
        frozen_blocks=saved_blocks(expected_documents, expected),
    )
    compare_scientific(
        aligned, expected, fixture['relative_tolerance'], fixture['absolute_tolerance']
    )
    actual_extra, actual_order = extra_records(actual_root, documents=actual_documents)
    expected_extra, expected_order = extra_records(reference_root, documents=expected_documents)
    if (
        not expected_extra
        or actual_extra.keys() != expected_extra.keys()
        or actual_order != expected_order
    ):
        raise ValueError('written instrument/link/absorption inventory or row order changed')
    compare_scientific(
        {'extras': [[key[-1], actual_extra[key]] for key in expected_extra]},
        {'extras': [[key[-1], value] for key, value in expected_extra.items()]},
        fixture['relative_tolerance'],
        fixture['absolute_tolerance'],
    )
    # Opaque assets and whole-file reopen semantics remain the existing owner;
    # this comparison does not invent parity rules for unrelated metadata.
    actual_files = {
        p.relative_to(actual_root).as_posix() for p in actual_root.rglob('*') if p.is_file()
    }
    expected_files = {
        p.relative_to(reference_root).as_posix() for p in reference_root.rglob('*') if p.is_file()
    }
    if actual_files != expected_files:
        raise ValueError(
            'written project file inventory changed: '
            f'missing {sorted(expected_files - actual_files)!r}, '
            f'unexpected {sorted(actual_files - expected_files)!r}'
        )
    return {'scientific_documents': len(expected), 'extra_cells': len(expected_extra)}


def validate_capture_flags(flags):
    required = {'raw', 'ordinary_save', 'reopen', 'arrays', 'source_unchanged'}
    if (
        not isinstance(flags, dict)
        or flags.keys() != required
        or any(value is not True for value in flags.values())
    ):
        raise ValueError('written reference is incomplete')


def admit(root, case, reference):
    fixture, old, source, names, banks = inputs(root, case)
    producer_path, result_path = reference / 'producer.json', reference / 'result.json'
    producer, result = json.loads(producer_path.read_text()), json.loads(result_path.read_text())
    expected = {
        'case': case,
        'project': fixture['project'],
        'source_files': files(source),
        'current_files': solver_vehicles.current_references(fixture, source),
        'fixture_files': {
            name: sha(
                root / 'tests/fixtures/e04_t11_wasm/catalogue_scientific' / (case + '-' + name)
            )
            for name in ('native.json', 'conditioning.json', 'conditioning-raw.json')
        },
    }
    if producer.get('schema') != 'ordinary-native-written/3' or any(
        producer.get(k) != v for k, v in expected.items()
    ):
        raise ValueError('written reference producer does not own this authenticated input')
    if result.get('producer_sha256') != sha(producer_path) or result.get('files') != files(
        reference / 'project'
    ):
        raise ValueError('written reference capture custody changed')
    validate_capture_flags(result.get('capture_flags'))
    if (
        producer.get('recorder_sha256') != sha(__file__)
        or producer.get('iteration_checker_sha256') != sha(iteration_domains.__file__)
        or producer.get('solver_checker_sha256') != sha(solver_vehicles.__file__)
        or producer.get('iteration_domains_sha256')
        != sha(iteration_domains.HERE / 'iteration-domains.json')
    ):
        raise ValueError('written reference recorder differs from the reviewed source')
    for field in ('module_sha256', 'module_path', 'build_commit', 'python', 'recorder_path'):
        if not isinstance(producer.get(field), str) or not producer[field]:
            raise ValueError('written reference is missing early primitive producer identity')
    for name, digest in result['captures'].items():
        if (
            name
            not in {
                'historical/loaded.json',
                'historical/raw.json',
                'historical/machine.txt',
                'loaded.json',
                'raw.json',
                'machine.txt',
                'raw-arrays.npz',
                'written-arrays.npz',
                'reopened-arrays.npz',
            }
            or sha(reference / name) != digest
        ):
            raise ValueError('written reference retained capture changed')
    if set(result['captures']) != {
        'historical/loaded.json',
        'historical/raw.json',
        'historical/machine.txt',
        'loaded.json',
        'raw.json',
        'machine.txt',
        'raw-arrays.npz',
        'written-arrays.npz',
        'reopened-arrays.npz',
    }:
        raise ValueError('written reference requires every captured domain')
    loaded = json.loads((reference / 'loaded.json').read_text())
    analysis = document(source / 'analysis/analysis.edi', 'analysis/analysis.edi')
    if loaded != {
        'fitting_mode': 'single' if case == 'lbco' else 'joint',
        'su_rule': 'iucr_99',
        'free_count': len(old['labels']),
        'max_iterations': int(analysis.find_value('_minimizer.max_iterations') or '50'),
        'chi_square_tolerance': float(
            analysis.find_value('_minimizer.chi_square_tolerance') or '0'
        ),
        **fixture['_iteration_domain']['conditions'],
    }:
        raise ValueError('written reference loaded state differs from the source declarations')
    historical_loaded = json.loads((reference / 'historical/loaded.json').read_text())
    if historical_loaded != {
        **loaded,
        **solver_vehicles.HISTORICAL,
        'max_iterations': 1000,
        'chi_square_tolerance': solver_vehicles.historical_tolerance(
            old, loaded['chi_square_tolerance']
        ),
    }:
        raise ValueError('Historical loaded state changed the original non-solver declarations')
    qualify_historical(
        fixture,
        old,
        json.loads((reference / 'historical/raw.json').read_text()),
        (reference / 'historical/machine.txt').read_text(),
        raw_candidates(fixture, old, names, banks, source),
        names,
        source,
        loaded=historical_loaded,
    )
    raw = json.loads((reference / 'raw.json').read_text())
    qualify_current(
        fixture,
        old,
        raw,
        (reference / 'machine.txt').read_text(),
        raw_candidates(fixture, old, names, banks, source),
        names,
        source,
        loaded=loaded,
    )
    iteration_domains.saved(reference / 'project', raw, (reference / 'machine.txt').read_text())
    validate_arrays(reference, banks, fixture)
    return fixture


def validate_arrays(reference, banks, fixture):
    expected = {
        bank + '__' + field for bank, _ in banks.values() for field in (*ARRAY_FIELDS, 'axis')
    }
    with (
        np.load(reference / 'raw-arrays.npz', allow_pickle=False) as raw,
        np.load(reference / 'written-arrays.npz', allow_pickle=False) as written,
        np.load(reference / 'reopened-arrays.npz', allow_pickle=False) as reopened,
    ):
        if any(set(capture.files) != expected for capture in (raw, written, reopened)):
            raise ValueError('native array captures must retain every bank and public field')
        for key in expected:
            a, b = written[key], reopened[key]
            if not a.size or a.shape != b.shape or a.dtype != b.dtype:
                raise ValueError('written/reopened native arrays changed dimensions or type')
            same = (
                np.allclose(
                    a,
                    b,
                    rtol=fixture['relative_tolerance'],
                    atol=fixture['absolute_tolerance'],
                    equal_nan=True,
                )
                if a.dtype.kind in 'biufc'
                else np.array_equal(a, b)
            )
            if not same:
                raise ValueError('ordinary written-model reopening changed native arrays')
            if key.endswith((
                '__axis',
                '__intensity_meas',
                '__intensity_meas_su',
                '__calc_status',
            )):
                original = raw[key]
                same_input = (
                    np.array_equal(original, a, equal_nan=True)
                    if a.dtype.kind in 'biufc'
                    else np.array_equal(original, a)
                )
                if original.shape != a.shape or original.dtype != a.dtype or not same_input:
                    raise ValueError('ordinary Save changed measured input or mask arrays')


def capture_arrays(owner, output, banks, name):
    data = {}
    patterns = experiment_blocks.patterns(owner)
    if len(patterns) != len(banks) or {pattern.name for pattern in patterns} != {
        block for block, _ in banks.values()
    }:
        raise ValueError('live native arrays changed experiment bank inventory')
    for experiment in patterns:
        bank = experiment.name
        for field in ARRAY_FIELDS:
            data[bank + '__' + field] = np.asarray(getattr(experiment.data, field)).copy()
        data[bank + '__axis'] = np.asarray(experiment.data.axis()).copy()
    np.savez_compressed(output / name, **data)
    return data


def capture_loaded(project, source, case, old, output, conditions):
    if (
        project.analysis.fitting_mode != ('single' if case == 'lbco' else 'joint')
        or project.su_rule != 'iucr_99'
    ):
        raise ValueError('native reference changed the declared case mode or uncertainty rule')
    analysis = document(source / 'analysis/analysis.edi', 'analysis/analysis.edi')
    expected_max = int(analysis.find_value('_minimizer.max_iterations') or '50')
    expected_tolerance = float(analysis.find_value('_minimizer.chi_square_tolerance') or '0')
    if conditions == solver_vehicles.HISTORICAL:
        expected_max = int(analysis.find_value('_minimizer.max_iterations') or '1000')
        expected_tolerance = solver_vehicles.historical_tolerance(old, expected_tolerance)
    loaded = {
        'fitting_mode': project.analysis.fitting_mode,
        'su_rule': project.su_rule,
        'free_count': len(project.free_parameters),
        'max_iterations': project._minimizer_max_iterations or 50,
        'chi_square_tolerance': project._minimizer_chi_square_tolerance,
        'descent': project.analysis.descent,
        'stop_rules': project.analysis.stop_rules,
    }
    if (
        loaded['free_count'] != len(old['labels'])
        or loaded['max_iterations'] != expected_max
        or loaded['chi_square_tolerance'] != expected_tolerance
    ):
        raise ValueError('reference changed the original free set or minimizer declarations')
    if {key: loaded[key] for key in ('descent', 'stop_rules')} != conditions:
        raise ValueError('reference changed the declared current descent or stop rules')
    (output / 'loaded.json').write_text(json.dumps(loaded, indent=2, allow_nan=False) + '\n')
    return loaded


def fit_with_trace(project, loaded):
    starts, callbacks = [], []
    result = project.analysis.fit(
        on_start=lambda preamble: starts.append(preamble.pre_fit.reduced_chi_square),
        on_iteration=lambda record: callbacks.append({
            'iteration': record.iteration,
            'rwp': record.rwp,
            'reduced_chi_square': record.reduced_chi_square,
        }),
    )
    if len(starts) != 1:
        raise ValueError('native reference needs exactly one actual fit preamble')
    raw = {
        'initial_reduced_chi_square': starts[0],
        'final_reduced_chi_square': result.reduced_chi_square,
        'rwp': result.rwp,
        'iterations': result.iterations,
        'iteration_domain': {
            'conditions': {
                key: loaded[key] for key in ('descent', 'stop_rules', 'max_iterations')
            },
            'callbacks': callbacks,
        },
        'converged': result.converged,
        'status': str(result.status),
        'values': dict(result.values),
        'uncertainty': dict(result.uncertainty),
    }
    return raw, result


def capture_historical(case, fixture, old, source, names, banks, output):
    """Retain the independently anchored regression before touching the default run."""
    output.mkdir()
    with tempfile.TemporaryDirectory(prefix='native-written-historical-') as scratch:
        project = edi.Project.load(shutil.copytree(source, Path(scratch) / 'project'))
        analysis = document(source / 'analysis/analysis.edi', 'analysis/analysis.edi')
        project._minimizer_max_iterations = int(
            analysis.find_value('_minimizer.max_iterations') or '1000'
        )
        project._minimizer_chi_square_tolerance = solver_vehicles.historical_tolerance(
            old, project._minimizer_chi_square_tolerance
        )
        project.analysis.descent = solver_vehicles.HISTORICAL['descent']
        project.analysis.stop_rules = solver_vehicles.HISTORICAL['stop_rules']
        loaded = capture_loaded(project, source, case, old, output, solver_vehicles.HISTORICAL)
        raw, result = fit_with_trace(project, loaded)
        report = edi.machine_report(project, result, edi.VerbosityEnum.FULL)
    (output / 'raw.json').write_text(json.dumps(raw, indent=2, allow_nan=False) + '\n')
    (output / 'machine.txt').write_text(report)
    qualify_historical(
        fixture,
        old,
        raw,
        report,
        raw_candidates(fixture, old, names, banks, source),
        names,
        source,
        loaded=loaded,
    )


def capture(root, case, output, module_sha256, build_commit):
    fixture, old, source, names, banks = inputs(root, case)
    extension = Path(edi._edi.__file__).resolve()
    if (
        extension.suffix not in {'.so', '.pyd'}
        or sha(extension) != module_sha256
        or edi.__build_commit__ != build_commit
    ):
        raise ValueError('native module differs from the root-elected actual build identity')
    if not output.is_absolute() or output.resolve().is_relative_to(source.resolve()):
        raise ValueError('reference output must be absolute and outside the authenticated input')
    output.mkdir(mode=0o700)  # Exclusive, never reuse a previous failed/reference capture.
    producer = {
        'schema': 'ordinary-native-written/3',
        'case': case,
        'project': fixture['project'],
        'source_files': files(source),
        'module_path': str(extension),
        'module_sha256': sha(extension),
        'build_commit': str(edi.__build_commit__),
        'python': str(Path(sys.executable).resolve()),
        'recorder_path': str(Path(__file__).resolve()),
        'recorder_sha256': sha(__file__),
        'iteration_checker_sha256': sha(iteration_domains.__file__),
        'solver_checker_sha256': sha(solver_vehicles.__file__),
        'iteration_domains_sha256': sha(iteration_domains.HERE / 'iteration-domains.json'),
        'current_files': solver_vehicles.current_references(fixture, source),
        'fixture_files': {
            name: sha(
                root / 'tests/fixtures/e04_t11_wasm/catalogue_scientific' / (case + '-' + name)
            )
            for name in ('native.json', 'conditioning.json', 'conditioning-raw.json')
        },
    }
    # Persist and serialize BEFORE load/fit/Save: enum-bearing late metadata cannot
    # discard actual producer custody as it did in root497.
    (output / 'producer.json').write_text(json.dumps(producer, indent=2) + '\n')
    # Both fits can publish result records next to the project they load.
    capture_historical(case, fixture, old, source, names, banks, output / 'historical')
    with tempfile.TemporaryDirectory(prefix='native-written-current-') as scratch:
        project = edi.Project.load(shutil.copytree(source, Path(scratch) / 'current'))
        loaded = capture_loaded(
            project, source, case, old, output, fixture['_iteration_domain']['conditions']
        )
        raw, result = fit_with_trace(project, loaded)
        (output / 'raw.json').write_text(json.dumps(raw, indent=2, allow_nan=False) + '\n')
        report = edi.machine_report(project, result, edi.VerbosityEnum.FULL)
        (output / 'machine.txt').write_text(report)
        qualify_current(
            fixture,
            old,
            raw,
            report,
            raw_candidates(fixture, old, names, banks, source),
            names,
            source,
            loaded=loaded,
        )

        capture_arrays(project, output, banks, 'raw-arrays.npz')
        destination = output / 'project'
        project.save_as(destination)
        iteration_domains.saved(destination, raw, report)
        capture_arrays(project, output, banks, 'written-arrays.npz')
    opened = edi.Project.load(destination)
    capture_arrays(opened, output, banks, 'reopened-arrays.npz')
    iteration_domains.saved(destination, raw, report)
    validate_arrays(output, banks, fixture)
    if files(source) != producer['source_files']:
        raise ValueError('reference operations changed the original catalogue input')
    record = {
        'producer_sha256': sha(output / 'producer.json'),
        'files': files(destination),
        'captures': {
            name: sha(output / name)
            for name in (
                'historical/loaded.json',
                'historical/raw.json',
                'historical/machine.txt',
                'loaded.json',
                'raw.json',
                'machine.txt',
                'raw-arrays.npz',
                'written-arrays.npz',
                'reopened-arrays.npz',
            )
        },
        'capture_flags': {
            'raw': True,
            'ordinary_save': True,
            'reopen': True,
            'arrays': True,
            'source_unchanged': True,
        },
    }
    (output / 'result.json').write_text(json.dumps(record, indent=2) + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('operation', choices=('capture', 'admit', 'compare', 'offline'))
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--case', choices=tuple(CASES), required=True)
    parser.add_argument('--reference', type=Path, required=True)
    parser.add_argument('--module-sha256')
    parser.add_argument('--build-commit')
    parser.add_argument('--archive', type=Path)
    parser.add_argument('--raw', type=Path)
    parser.add_argument('--machine', type=Path)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    if args.operation == 'capture':
        capture(args.root, args.case, args.reference, args.module_sha256, args.build_commit)
    else:
        if args.operation == 'offline':
            fixture, old, source, names, banks = inputs(args.root, args.case)
            qualify_raw(
                fixture,
                old,
                json.loads(args.raw.read_text()),
                args.machine.read_text(),
                raw_candidates(fixture, old, names, banks, source),
                names,
                source,
            )
        else:
            fixture = admit(args.root, args.case, args.reference)
        if args.operation in {'compare', 'offline'}:
            with tempfile.TemporaryDirectory(prefix='written-browser-') as temp:
                actual = Path(temp)
                for name, data in archive_files(args.archive).items():
                    target = actual / name
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(data)
                compare_written(actual, args.reference / 'project', fixture)
                if args.output is not None:
                    args.output.write_text(json.dumps(saved_science(saved_documents(actual))))
    print(
        'OFFLINE scientific relationships only; historical producer custody remains missing'
        if args.operation == 'offline'
        else 'Qualified ordinary native-written reference; '
        'browser raw vectors are not reconstructed'
    )


if __name__ == '__main__':
    main()
