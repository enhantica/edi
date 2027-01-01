# SPDX-License-Identifier: BSD-3-Clause
"""Example calculation chips and unchanged committed fit results."""

import json
import re
from decimal import Decimal

import pytest

from tests.fixtures.example_catalogue.current_selection import (
    CERIA_ROUND_ROBIN,
    CERIA_ROUND_ROBIN_SAMPLE,
    LE_BAIL_APP,
    PAWLEY_APP,
    SUCROSE_PAWLEY,
)
from tests.fixtures.example_catalogue.fit_methods import LABELS, catalogue_rows, example_methods
from tests.fixtures.example_catalogue.fit_regression import (
    PINS,
    REGISTRY,
    ROOT,
    project_digest,
    result_digest,
)
from tests.fixtures.example_catalogue.fullprof_hold_references import retained_expected_bytes
from tests.fixtures.metadata_transition import fixed_copy_pins
from tools.dev.example_metadata import generate
from tools.testing.project_fixtures import fixture_case

CLI = ROOT / REGISTRY.parent
APP = ROOT / 'app/examples'
REGRESSION_PINS = json.loads(PINS.read_text(encoding='utf-8'))['projects']
DATA_LOOP = re.compile(r'^loop_\s*\n(?:_data\.\S+[^\S\n]*\n)+((?:[^_#\n][^\n]*\n)+)', re.MULTILINE)


def measured_points(case, bank):
    source = CLI / case / 'project/experiments' / f'{bank}.edi'
    match = DATA_LOOP.search(source.read_text(encoding='utf-8'))
    assert match, f'The committed experiment for {case} contains its measured points'
    return tuple(tuple(line.split()) for line in match[1].splitlines())


@pytest.mark.live_examples('The published app catalogue must expose its declared variants.')
def test_calculation_chip_definitions_reuse_the_structure_tone():
    vocabulary = json.loads((APP / 'tags.json').read_text(encoding='utf-8'))['tags']
    definitions = vocabulary.get('calculation', {})
    assert {method: entry['label'] for method, entry in definitions.items()} == LABELS, (
        'The app tag registry defines exactly the three user-facing calculation labels'
    )
    tone = vocabulary['structure']['crystal']['tone']
    assert all(entry['tone'] == tone for entry in definitions.values()), (
        'All three calculation chips use the same tone as structure chips'
    )


@pytest.mark.parametrize('surface', ['generator', 'bundled'])
@pytest.mark.live_examples('The published app catalogue must expose its declared variants.')
def test_example_calculation_metadata_matches_native_structure_records(surface):
    methods = example_methods()
    assert {method for listed in methods.values() for method in listed} == LABELS.keys(), (
        'The current example files exercise each of the three calculation methods'
    )
    metadata = (
        generate()
        if surface == 'generator'
        else json.loads((APP / 'metadata.json').read_text(encoding='utf-8'))
    )
    assert metadata['examples'].keys() == methods.keys(), (
        'The app catalogue includes every registered example as its own entry'
    )
    actual = {case: metadata['examples'][case]['values'].get('calculation') for case in methods}
    assert actual == methods, (
        'Each example has one calculation chip for each method of its native structures'
    )


@pytest.mark.live_examples('The published app catalogue must expose its declared variants.')
def test_only_the_approved_le_bail_and_pawley_examples_have_those_chips():
    methods = example_methods()
    assert {case for case, listed in methods.items() if 'le bail' in listed} == {
        CERIA_ROUND_ROBIN
    }, 'The CeO₂ round robin alone is the listed example with a Le Bail structure'
    assert methods[CERIA_ROUND_ROBIN] == ['rietveld', 'le bail'], (
        'Its sample is a Rietveld fit beside the standard'
    )
    assert {case for case, listed in methods.items() if 'pawley' in listed} == {SUCROSE_PAWLEY}, (
        'Sucrose on 11-BM alone is the listed Pawley example'
    )
    metadata = json.loads((APP / 'metadata.json').read_text(encoding='utf-8'))['examples']
    assert metadata[SUCROSE_PAWLEY]['values'].get('calculation') == ['pawley'], (
        'The bundled sucrose entry carries exactly one Pawley chip'
    )
    registry = {row['id']: row for row in catalogue_rows()}
    for case in (LE_BAIL_APP, PAWLEY_APP):
        assert case not in methods and registry[case]['executing'], (
            f'{case} stays an executing test project outside the example list'
        )


@pytest.mark.live_examples('The published app catalogue must expose its declared variants.')
def test_examples_have_no_variant_relation_or_same_data_line():
    entries = json.loads((APP / 'metadata.json').read_text(encoding='utf-8'))['examples']
    assert all(
        {'variant-of', 'variant', 'variantOf', 'variantIds', 'variantLabels'}.isdisjoint(row)
        for row in [*catalogue_rows(), *entries.values()]
    ), 'Example registry and bundled metadata contain independent entries without a variant link'
    presentation = [
        CLI / 'index.md',
        ROOT / 'app/qml/Pages/Project/ExamplesGroup.qml',
        ROOT / 'app/qml/Components/ExampleCell.qml',
        ROOT / 'app/src/example_list_model.cpp',
        ROOT / 'website/surfaces/docs/application/project/examples.md',
    ]
    assert all(
        re.search(r'\bsame\s+data\s*:', file.read_text(encoding='utf-8'), re.IGNORECASE) is None
        for file in presentation
    ), 'The app and docs catalogue contain no Same data line'


@pytest.mark.live_examples('The published app catalogue must expose its declared variants.')
def test_the_round_robin_example_holds_the_standard_and_the_sample():
    sample = measured_points(CERIA_ROUND_ROBIN, 'sample')
    assert measured_points(CERIA_ROUND_ROBIN, 'standard') != sample, (
        'The annealed standard and the broadened sample contain different measured points'
    )
    assert sample == measured_points(CERIA_ROUND_ROBIN_SAMPLE, 'sample'), (
        'The joined example keeps the points of the sample measured alone'
    )
    rows = {row['id']: row for row in catalogue_rows()}
    title = rows[CERIA_ROUND_ROBIN]['title'].casefold()
    assert all(re.search(term, title) for term in ('standard', 'nano', 'sample')), (
        'The title of the round robin names both specimens'
    )
    assert rows[CERIA_ROUND_ROBIN_SAMPLE]['executing'], (
        'The sample alone stays an executing test project outside the example list'
    )


@pytest.mark.parametrize('case', REGRESSION_PINS)
def test_saved_fit_regression_pins_remain_unchanged(case):
    pin = REGRESSION_PINS[case]
    folder = fixture_case(case)
    assert project_digest(folder) == pin['project'], (
        f'{case} must retain the saved model and data that determine its fit'
    )
    expected = folder / 'expected.json'
    retained = retained_expected_bytes(
        REGISTRY.parent / case / 'expected.json', expected.read_bytes()
    )
    assert result_digest(retained) == pin['expected'], (
        f'{case} must retain its committed result values, bounds and fit conditions'
    )


def _fixed_copy_documents(case):
    data = (fixture_case(case) / 'expected.json').read_bytes()
    before = fixed_copy_pins.previous_bytes(REGISTRY.parent / case / 'expected.json', data)
    assert before != data, 'The fixed copy is the one whose change is recorded'
    return json.loads(before), json.loads(data)


def test_the_fixed_lamn_strain_changed_its_unit_only():
    before, after = _fixed_copy_documents('pd-neut-cwl_lamn-3t2')
    assert after['source'].pop('strain_unit')['kind'] == 'unit-conversion', (
        'The fixed copy names its change as one of the unit'
    )
    (old, new) = (
        document['quantities'].pop('param.microstructure_strain_coefficient.S040.value')
        for document in (before, after)
    )
    # The variance of 1/d² in 1/Å⁴ is 4e-12 of FullProf's strain coefficient.
    for field in ('value', 'tol_abs'):
        assert Decimal(str(new.pop(field))) == Decimal(str(old.pop(field))) * Decimal('4e-12'), (
            f'{field} of the FullProf strain is the released one in the present unit'
        )
    assert old == new, 'The strain keeps its kind'
    assert before == after, 'Nothing else differs from the released pins'


def test_the_fixed_latp_pins_changed_without_asymmetry_only():
    before, after = _fixed_copy_documents('pd-xray-cwl_latp-bm01_scan')
    assert after['source'].pop('asymmetry_off')['kind'] == 'fit-rerun', (
        'The fixed copy names where its two pins come from'
    )
    changed = {}
    for document in (before, after):
        (variant,) = document['variants'].values()
        for name in ('iterations', 'reduced_chi_square'):
            pin = variant['quantities'][name]
            assert pin['kind'] == 'regression-pin', 'Only pins of edi itself may be taken again'
            changed.setdefault(name, []).append(pin.pop('value'))
    assert changed == {
        'iterations': [18.0, 17.0],
        'reduced_chi_square': [152450774.8, 152473216.1],
    }, 'The released program reports the present two values for its template'
    assert before == after, 'Nothing else differs from the released pins'


@pytest.mark.live_examples('The published catalogue declares the example fit cadence.')
def test_catalogue_fits_remain_in_their_existing_ci_cadence():
    registry = {row['id']: row for row in catalogue_rows()}
    for case, pin in REGRESSION_PINS.items():
        assert registry[case]['executing'] == pin['executing'], (
            f'{case} must retain its registered fit execution'
        )
        assert registry[case].get('offline', False) == pin['offline'], (
            f'{case} must retain its registered offline policy'
        )
