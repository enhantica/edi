"""I23: held and saved freshness matches labelled pre-move observations."""

import json
import shutil
from pathlib import Path

import edi
import pytest

from tests.fixtures.c34_t28_baseline import generate_bytes as byte_reference
from tests.fixtures.c34_t28_baseline import generate_freshness as reference
from tests.fixtures.project_save.computed_columns import check as check_computed

ROOT = Path(__file__).resolve().parents[3]
BASELINE = json.loads((reference.HERE / 'freshness.json').read_text())


def test_python_freshness_inputs_and_route_inventory_stay_bound(tmp_path, monkeypatch):
    committed = reference.corpus_root(ROOT)
    # A prior fit may persist different values into the session scratch. It
    # cannot become the input oracle or the vehicle for these regression pins.
    scratch = tmp_path / 'mutated-corpus'
    scratch.mkdir()
    with monkeypatch.context() as isolated:
        isolated.setenv('EDI_CRYSTA_CORPUS_ROOT', str(scratch))
        assert reference.corpus_root(ROOT) == committed, (
            ' I23 persisted session scratch cannot replace committed freshness inputs'
        )
    assert BASELINE['source_commit'] == reference.BASE, (
        ' I23 Python freshness uses the named pre-move build'
    )
    assert set(BASELINE['routes']) == set(reference.ROUTES), (
        ' I23 every represented Python write route retains its baseline observation'
    )
    assert reference.hashes(reference.HERE / 'freshness-input') == BASELINE['input_sha256'], (
        ' I23 the controlled input bytes cannot drift beneath the observation'
    )
    single = reference.corpus_root(ROOT) / 'cosio-d20-s1/project'
    # Before: raw fit input hash. After : only the declared calculator
    # seed is reversed; every fit/undo input byte still meets the immutable pin.
    assert (
        byte_reference.legacy_input_hashes(single, 'corpus:cosio-d20-s1/project')
        == BASELINE['fit_sha256']
    ), ' I23 fit and undo inputs retain the complete committed corpus case'
    scan = reference.corpus_root(ROOT) / 'cosio-d20-scan-3f/project'
    extension = json.loads(
        (ROOT / 'tests/fixtures/constraint_expressions/byte-pins.json').read_text()
    )['cases']['corpus:cosio-d20-scan-3f/project']
    assert extension['before']['input_sha256'] == BASELINE['scan_sha256'], (
        'the scan model extension must retain the immutable earlier freshness input witness'
    )
    assert set(extension['after_input_sha256']) == set(BASELINE['scan_sha256']), (
        'the scan model extension must retain every sequential frame and file'
    )
    # Keep the historical pin; validate only excluded-cell conversions before
    # comparing the complete input bytes and inventory (ADR-0044).
    assert (
        reference.input_hashes(scan) == extension['after_input_sha256']
        or byte_reference.hashes(scan, excluded=True) == extension['after_input_sha256']
    ), ' I23 every sequential input, including each data frame, stays pinned'


def calculated_tables(folder):
    """The actual computed rows, with headers and values from the saved model."""
    found = {}
    for store, tags in {
        'structures': ('_expanded_atom_site.id',),
        'experiments': ('_data.intensity_calc', '_refln.id'),
    }.items():
        (file,) = (folder / store).glob('*.edi')
        for table in file.read_text().split('\n\n'):
            if not table.lstrip().startswith('loop_\n'):
                continue
            lines = table.splitlines()
            for tag in tags:
                if tag in lines:
                    assert tag not in found, 'The saved model contains each computed table once'
                    found[tag] = table
    return found


@pytest.mark.parametrize(
    'route', [r for r in reference.ROUTES if r not in {'sequential', 'fit', 'undo'}]
)
def test_python_write_keeps_the_pre_move_freshness_regression_pin(tmp_path, route):
    expected = BASELINE['routes'][route]
    project, window = reference.prepared(edi, tmp_path / route, route, ROOT)
    before = reference.state(project, window, tmp_path / 'before')
    assert before == expected['before'], 'The input has a live calculation and geometry'
    assert expected['refused'] is None, 'The fixture records an admitted Python write'
    reference.mutate(project, route)

    # ADR-0016: this reader requires an already-current result and never calculates.
    # The old save observation is still the pin for invalidation before Save.
    experiment = project.experiment.name
    structure = project.structure.name
    assert expected['after']['pattern_saved'] == expected['after']['reflections_saved']
    keeps_pattern = route == 'whole-structure' or expected['after']['pattern_saved']
    if keeps_pattern:
        edi.magnetic_unexplained_peaks(project, experiment, structure)
    else:
        with pytest.raises(ValueError, match='calculate the current pattern'):
            edi.magnetic_unexplained_peaks(project, experiment, structure)
    # Assigning the structure to itself leaves that same geometry current.
    expected_current = route == 'whole-structure' or expected['after']['held_window_current']
    assert bool(window.is_current()) is expected_current, (
        'The retained geometry keeps the pre-move invalidation rule'
    )

    # ADR-0052: Save renews carried results from the values actually written.
    # Their presence alone would also accept the stale pre-edit columns.
    destination = tmp_path / 'after'
    after = reference.state(project, window, destination)
    assert after == (
        expected['after']
        | {
            'held_window_current': expected_current,
            'geometry_saved': True,
            'pattern_saved': True,
            'reflections_saved': True,
        }
    ), 'Saving refreshes the carried calculation without reviving a stale held window'
    check_computed(destination, edi)
    actual = calculated_tables(destination)
    assert set(actual) == {'_expanded_atom_site.id', '_data.intensity_calc', '_refln.id'}, (
        'Save As writes all three previously calculated units after the input edit: ' + route
    )
    reopened = edi.Project.load(destination)
    reopened.analysis.calculate()
    _ = reopened.structure.expanded_atom_sites
    control = tmp_path / 'recalculated'
    reopened.save_as(control)
    assert actual == calculated_tables(control), (
        'The geometry, pattern and reflection rows agree with recalculation of the saved inputs: '
        + route
    )


@pytest.mark.parametrize('route', ['fit', 'undo'])
def test_scale_only_fit_and_undo_preserve_held_geometry(tmp_path, route):
    # ADR-0078 section 7 writes a completed dependent only when its value changes.
    # Retain the old observation; replace only its blanket held-window renewal.
    expected = json.loads(json.dumps(BASELINE['routes'][route]))
    assert expected['after']['held_window_current'] is False, (
        'the pre-feature witness must still record its original blanket geometry renewal'
    )
    expected['after']['held_window_current'] = True
    project, window = reference.prepared(edi, tmp_path / route, route, ROOT)
    before = geometry_inputs(project)
    before_state = reference.state(project, window, tmp_path / 'before')
    scale_before = project.experiment.linked_structure.scale.value
    reference.mutate(project, route)
    assert geometry_inputs(project) == before, (
        'the scale-only fit and undo witness must leave every stored geometry input unchanged'
    )
    assert project.experiment.linked_structure.scale.value != scale_before, (
        'the scale-only witness must actually move or undo its independent scale'
    )
    observed = {
        'before': before_state,
        'after': reference.state(project, window, tmp_path / 'after'),
        'refused': None,
    }
    assert observed == expected, (
        'a scale-only fit or undo keeps held geometry current and preserves every saved unit'
    )


def geometry_inputs(project):
    cell = project.structure.cell
    return tuple(
        getattr(cell, name).value
        for name in (
            'length_a',
            'length_b',
            'length_c',
            'angle_alpha',
            'angle_beta',
            'angle_gamma',
        )
    ) + tuple(
        getattr(site, name).value
        for site in project.structure.atom_sites
        for name in ('fract_x', 'fract_y', 'fract_z', 'occupancy', 'adp_iso')
    )


@pytest.mark.parametrize('route', ['fit', 'undo'])
@pytest.mark.parametrize(('field', 'offset'), [('fract_x', 0.015), ('adp_iso', 0.35)])
def test_geometry_changing_fit_and_undo_stale_held_geometry(tmp_path, route, field, offset):
    # These are input and currentness invariants, never fitted-number regression pins.
    source = reference.corpus_root(ROOT) / 'cosio-d20-s1/project'
    directory = tmp_path / 'input'
    shutil.copytree(source, directory)
    project = edi.Project.load(directory)
    for parameter in project.parameters:
        parameter.free = False
    parameter = getattr(project.structure.atom_sites['Co2'], field)
    parameter.free = True
    parameter.value += offset
    if route == 'undo':
        project.analysis.fit()
    project.analysis.calculate()
    window = project.structure.geometry()
    before = geometry_inputs(project)
    assert window.is_current(), 'the geometry-changing witness must begin with a current window'
    reference.mutate(project, route)
    assert geometry_inputs(project) != before, (
        'each coordinate and ADP fit/undo control must actually change its geometry inputs'
    )
    assert not window.is_current(), (
        'a fit or undo that moves a coordinate or ADP must stale its retained geometry window'
    )
