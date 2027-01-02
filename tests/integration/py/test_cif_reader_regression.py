"""Main-reader regression pins retain the models the published files already gave."""

import gzip
import hashlib
import importlib
import json
import math
import re
from pathlib import Path

import pytest

from tests.fixtures import cif_import_cases as case
from tests.fixtures import wish_banks
from tests.fixtures.cif_import_baseline import generate_readers as reference
from tests.fixtures.cif_import_baseline import source_free_markers
from tests.fixtures.cif_import_baseline.canonical_positions import (
    SILICON,
    reader_values,
    restore_representative,
)
from tests.fixtures.cif_import_baseline.current_profile import schema_six
from tests.fixtures.cif_import_baseline.saved_dependencies import follows_calculated_dependencies
from tests.fixtures.fittability.saved_field_rules import same_double, within_last_printed_digit
from tests.fixtures.joint_series.oracle import reported_token
from tests.fixtures.metadata_transition import (
    example_constraints,
    latp_scan,
    shared_taurine,
    yap_padding,
)
from tests.fixtures.project_categories.historical_bytes import (
    historically_quoted_scalars,
    native_edi_bytes,
)
from tests.fixtures.project_save.authored_values import project_reader_values
from tools.testing.project_fixtures import fixed_source_path

BASE = Path(__file__).resolve().parents[2] / 'fixtures/cif_import_baseline'
PINS = json.loads(gzip.decompress((BASE / 'readers-before.json.gz').read_bytes()))
SAVE_TRANSITIONS = json.loads(
    gzip.decompress((BASE / 'rounded-save-transitions.json.gz').read_bytes())
)
TRANSITIONS = {(row['kind'], row['path']): row['changes'] for row in SAVE_TRANSITIONS['rows']}
CONTROLLED_COLUMNS = {
    (row['kind'], row['path'], row['field']): row
    for row in SAVE_TRANSITIONS.get('calculated_column_controls', ())
}


def reported_weight_fractions(expected):
    """A fraction is rounded as its uncertainty asks (the IUCr rule), to six digits without one."""
    name = '_linked_structure_weight_fraction'
    if name in expected:
        expected[name] = [
            reported_token(token) if '(' in token else f'{float(token):.6g}'
            for token in expected[name]
        ]


def changed_reader_values(expected, data):
    """An example may since hold a value that was free, or free one that was held."""
    earlier = example_constraints.previous_content(data)
    if earlier == data:
        return expected
    old, new = case.columns(earlier.decode()), case.columns(data.decode())
    assert old.keys() == new.keys(), 'The changed example keeps every column'
    result = {name: list(values) for name, values in expected.items()}
    for name, cells in old.items():
        assert len(cells) == len(new[name]), 'The changed example keeps every row'
        for index, (before, after) in enumerate(zip(cells, new[name], strict=True)):
            if before == after:
                continue
            assert before == after + '()' or after == before + '()', (
                'Only the free mark of a value may differ from the example as it was before'
            )
            assert result[name][index] == before, (
                'The stored model held this value as the example did before its change'
            )
            result[name][index] = after
    return result


def source_reader_values(row, data, expected):
    # The recorded source transitions are keyed by the shipped path, not by that of the fixed copy.
    name = reference.source_path(row['path']).relative_to(case.ROOT).as_posix()
    expected = source_free_markers.reader_values(name, expected, data)
    expected = shared_taurine.reader_values(name, expected, data)
    expected = yap_padding.reader_values(name, expected, data)
    expected = changed_reader_values(expected, data)
    if row['path'] == 'tests/fixtures/e02_t2_ncaf_5bank/published_cod_1000236.cif':
        symbol = '_atom_site_type_symbol'
        assert expected[symbol] == ['Ca', 'Al', 'Na', 'F', 'F', 'F'], (
            'COD 1000236 transition starts from the frozen neutral-element reader pin'
        )
        expected[symbol] = case.columns(data.decode())[symbol]
    return expected


def saved_reader_model(tmp_path, row, original, data):
    api = importlib.import_module(case.API)
    factory = api.StructureFactory if row['kind'] == 'structure' else api.ExperimentFactory
    linked_latp = Path(row['path']) == latp_scan.EXPERIMENT
    source = case.ROOT / fixed_source_path(latp_scan.EXPERIMENT) if linked_latp else original
    if not source.is_file():
        # The single-entity reader takes one file. Use the actual named block,
        # without reserializing it or changing its historical marker key.
        source = tmp_path / original.name
        source.write_bytes(data)
    obj = factory.from_cif_path(source)
    project = case.attach(api, row['kind'], obj)
    if linked_latp:
        assert latp_scan.archived_experiment(source.read_bytes()) == data, (
            'The linked LATP input recovers the complete held reader fixture'
        )
        project.analysis.sequential_fit.data_dir = latp_scan.SCAN_DIR.as_posix()
    project.save_as(tmp_path / 'saved')
    folder = tmp_path / 'saved' / ('structures' if row['kind'] == 'structure' else 'experiments')
    files = list(folder.glob('*.edi'))
    assert len(files) == 1, 'The regression observer reads exactly its one imported entity'
    content = files[0].read_bytes()
    if linked_latp:
        content = latp_scan.saved_experiment(native_edi_bytes(content))
    if row['kind'] == 'experiment':
        # The pins quote every experiment type word; crysta quotes a value only when CIF needs it.
        content = historically_quoted_scalars(content)
    return reference.normalized(content.decode())


def pinned_reader_model(row, data):
    expected = row['values']
    # Labelled regression pins: a save rounds values by the IUCr rule and recalculates
    # current results; reading a CIF fixes published parameters and infers absent letters.
    expected = dict(expected)
    for name, transition in TRANSITIONS.get((row['kind'], row['path']), {}).items():
        assert expected.get(name) == transition['before'], (
            'Every saved-field transition names its frozen pre-rounding value: ' + name
        )
        if transition['after'] is None:
            expected.pop(name)
        else:
            expected[name] = transition['after']
    expected = reader_values(row['path'], expected, row['values'])
    expected = source_reader_values(row, data, expected)
    if row['kind'] == 'experiment':
        source = reference.saved_columns(data.decode())
        # A legacy source must state Separate to move its TCH widths.
        # A migrated source already records its phase widths in the loop.
        mode = source.get('_peak_profile_width_model', [''])[0].strip('\'"')
        separate = mode == 'separate' or (not mode and '_microstructure_structure_id' in source)
        expected = schema_six(expected, separate=separate)
        reported_weight_fractions(expected)
    return expected


@pytest.mark.parametrize('row', PINS['rows'], ids=lambda row: row['kind'] + ':' + row['path'])
def test_main_reader_model_regression_pin_changes_only_published_parameter_state(tmp_path, row):
    original = reference.source_path(fixed_source_path(row['path']).as_posix())
    data = wish_banks.read_source(original)
    actual = saved_reader_model(tmp_path, row, original, data)
    expected = pinned_reader_model(row, data)
    historical = expected
    if row['kind'] == 'experiment':
        assert actual.get('_edi_schema_version') == ['6'], (
            'Every imported experiment saves in the canonical schema-six envelope'
        )
    if original.suffix == '.edi' or row['path'] == 'tests/fixtures/e02_t2_ncaf_5bank/ncaf.cif':
        previous_given_digits = {
            name: change['given_digits']
            for name, change in TRANSITIONS.get((row['kind'], row['path']), {}).items()
            if 'given_digits' in change
        }
        expected = project_reader_values(data, expected, actual, previous_given_digits)
    published = Path(row['path']).suffix.lower() == '.cif'
    assert set(actual) == set(expected), (
        'The regression pin retains exactly the declared saved model fields: '
        + repr((sorted(expected.keys() - actual.keys()), sorted(actual.keys() - expected.keys())))
    )
    for name, previous_values in expected.items():
        values = previous_values
        control = CONTROLLED_COLUMNS.get((row['kind'], row['path'], name))
        if control is not None:
            assert control['before'] == values, 'The rounded control uses the exact old column'
            assert len(control['controlled']) == len(values) == len(control['after']), (
                'The rounded control and the renewed pin keep every point in the old column'
            )
            assert all(
                old == restored or within_last_printed_digit(old, restored)
                for old, restored in zip(values, control['controlled'], strict=True)
            ), 'Rounding the input recovers each old calculated value to its last printed digit'
            values = control['after']
        found = actual[name]
        assert len(found) == len(values), (
            'The reader regression pin retains every row of every model column'
        )
        if (
            control is None
            and found != values
            and follows_calculated_dependencies(name, historical, actual)
        ):
            continue
        for before, after in zip(values, found, strict=True):
            if published:
                original = re.sub(r'\([^)]*\)', '', before)
                current = re.sub(r'\([^)]*\)', '', after)
            elif before.endswith('()'):
                assert after.endswith('()'), (
                    'The native empty-uncertainty save retains its declared free marker'
                )
                original, current = before[:-2], after[:-2]
            else:
                original, current = before, after
            if control is not None or name == '_data_time_of_flight':
                equal = same_double(original, current)
            else:
                try:
                    equal = math.isclose(
                        float(current), float(original), rel_tol=1e-12, abs_tol=1e-12
                    )
                except ValueError:
                    equal = current == original
            assert equal, (
                'The main-reader regression pin preserves scientific model '
                'values outside the declared rounded-save and published-state '
                'transitions: '
            ) + name


def test_reader_regression_pin_population_is_not_empty():
    assert within_last_printed_digit('154.118', '154.117'), 'One last printed digit is allowed'
    assert not within_last_printed_digit('154.118', '154.11699'), 'A greater change is a finding'
    assert within_last_printed_digit('200.004', '200.003'), 'Trailing places set the actual limit'
    assert not within_last_printed_digit('200.004', '200.000'), (
        'A wider tolerance would hide a change'
    )
    assert same_double('40094.52341631884', '40094.523416318843'), (
        'Reader text can spell the same floating-point value in two ways'
    )
    assert not same_double('40094.52341631884', '40094.52341631886'), (
        'A different double is still a different measured value'
    )
    control = '#\\#CIF_2.0\ndata_control\nloop_\n_x\n_y\n1 [1.0 2.0]\n2 [. .]\n'
    assert reference.saved_columns(control) == {
        '_x': ['1', '2'],
        '_y': ['[1.0 2.0]', '[. .]'],
    }, 'The saved-model observer keeps each CIF2 list in exactly one loop cell'
    quoted = control + "_note 'literal [brackets]'\n# ignored [brackets]\n"
    assert reference.saved_columns(quoted)['_note'] == ["'literal [brackets]'"], (
        'List observation leaves quoted scalar brackets and comments intact'
    )
    for broken in (control.replace('2 [. .]', '2'), control.replace('[. .]', '[. .')):
        with pytest.raises(ValueError, match=r'Wrong number|Unterminated'):
            reference.saved_columns(broken)
    unrelated = {'_atom_site_fract_' + axis: ['0'] for axis in 'xyz'}
    assert reader_values(SILICON + '/structures/lbco.edi', unrelated, unrelated) == unrelated, (
        'An orbit transition must not alter another structure in the same project'
    )
    retired = {'_absorption_abscor2': ['0'], '_absorption_abscor1': ['0.25']}
    assert reader_values('retired-zero.edi', retired, retired) == {
        '_absorption_abscor1': ['0.25']
    }, 'Only the retired exact-zero field leaves; active absorption values remain exact'
    for changed in (['1'], ['0', '0']):
        with pytest.raises(ValueError, match='fixed-zero'):
            reader_values('changed.edi', {'_absorption_abscor2': changed}, retired)
    before = b'Si Si 0 0 0 a 8 1 0.5 Biso\n'
    after = b'Si Si 0.25 0.25 0.25 a 8 1 0.5 Biso\n'
    assert restore_representative(after, SILICON) == before, (
        'The orbit adapter reverses exactly the independently checked representative'
    )
    for damaged in (after.replace(b'0.25', b'0.5', 1), after + after, b''):
        with pytest.raises(ValueError, match=r'representative|Exactly one'):
            restore_representative(damaged, SILICON)
    changed_adp = after.replace(b'0.5 Biso', b'0.6 Biso')
    assert hashlib.sha256(restore_representative(changed_adp, SILICON)).digest() != (
        hashlib.sha256(before).digest()
    ), 'An unrelated ADP byte change must still escape no immutable saved-file hash'
    assert PINS['rows'], 'The frozen reader baseline must contain real tracked entity documents'
    assert any(Path(row['path']).suffix.lower() == '.cif' for row in PINS['rows']), (
        'The baseline includes successfully read published CIF structures'
    )
    old_profile = {
        '_edi_schema_version': ['3'],
        '_linked_structure_structure_id': ['quartz'],
        '_peak_type': ['cwl-tch-pseudo-voigt-fcj'],
        '_peak_broad_lorentz_x': ['0'],
        '_peak_broad_lorentz_y': ['0()'],
        '_peak_asym_fcj_1': ['0.065(3)'],
    }
    active = schema_six(old_profile, separate=True)
    assert active == {
        '_edi_schema_version': ['6'],
        '_linked_structure_structure_id': ['quartz'],
        '_peak_profile_function': ['cwl_tch_pseudo_voigt_fcj'],
        '_instrument_profile_broad_lorentz_x': ['0'],
        '_instrument_profile_broad_lorentz_y': ['0'],
        '_instrument_profile_asym_fcj_sl': ['0.065(3)'],
        '_microstructure_structure_id': ['quartz'],
        '_microstructure_size_model': ['isotropic'],
        '_microstructure_strain_model': ['none'],
        '_microstructure_size_gauss': ['0'],
        '_microstructure_size_lorentz': ['0()'],
    }, 'The current reader retains the linked free zero and the FCJ uncertainty'
    assert schema_six(old_profile, separate=False) == {
        '_edi_schema_version': ['6'],
        '_linked_structure_structure_id': ['quartz'],
        '_peak_profile_function': ['cwl_tch_pseudo_voigt_fcj'],
        '_instrument_profile_broad_lorentz_x': ['0'],
        '_instrument_profile_broad_lorentz_y': ['0()'],
        '_instrument_profile_asym_fcj_sl': ['0.065(3)'],
    }, 'Combined widths retain the free zero and save no microstructure fields'
