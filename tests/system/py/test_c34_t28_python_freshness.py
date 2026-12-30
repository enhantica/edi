"""I23: held and saved freshness matches labelled pre-move observations."""

import json
import math
import shutil
from pathlib import Path

import edi
import gemmi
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


def saved_part(folder, part):
    (path,) = (folder / part).glob('*.edi')
    return gemmi.cif.read_file(str(path)).sole_block()


def check_saved_inputs(folder, route):
    structure = saved_part(folder, 'structures')
    experiment = saved_part(folder, 'experiments')
    # These are the authored edits to the frozen single-site fixture.
    cell_a = {'cell-changed': '4.125', 'free-flag': '4()'}.get(route, '4')
    assert structure.find_value('_cell.length_a') == cell_a, f'{route} saves the intended cell'
    offset = 0.415 if route == 'offset' else 0.29
    assert float(experiment.find_value('_instrument.calib_twotheta_offset')) == offset, (
        f'{route} saves the intended zero offset'
    )
    background = 0.125 if route == 'background' else 0
    assert [float(row[0]) for row in experiment.find('_background.', ['intensity'])] == [
        background,
        0,
    ], f'{route} saves the intended background anchors'
    site = 'renamed' if route == 'site-id-changed' else 'Si'
    assert list(structure.find_values('_atom_site.id')) == [site], f'{route} saves the site ID'
    if route == 'geom-changed':
        assert float(structure.find_value('_geom.bond_distance_inc')) == 0.3125, (
            'Save As persists the edited bond distance increment'
        )
    if route == 'fit-start':
        # Analysis is stored as a headerless CIF fragment.
        source = (folder / 'analysis/analysis.edi').read_text()
        analysis = gemmi.cif.read_string('data_analysis\n' + source).sole_block()
        starts = analysis.find('_fit_parameter.', ['id', 'start_value', 'start_uncertainty'])
        assert [tuple(row) for row in starts] == [('structure.cell.length_a', '3.75', '0')], (
            'Save As persists the authored fit start and zero uncertainty'
        )


def saved_110(experiment):
    reflections = experiment.find(
        '_refln.', ['index_h', 'index_k', 'index_l', 'd_spacing', 'f_calc', 'two_theta']
    )
    (reflection,) = [row for row in reflections if tuple(row)[:3] == ('1', '1', '0')]
    return tuple(map(float, tuple(reflection)[3:]))


def check_independent_saved_output(folder, before, route):
    structure = saved_part(folder, 'structures')
    experiment = saved_part(folder, 'experiments')
    cell_a = 4.125 if route == 'cell-changed' else 4
    site = 'renamed' if route == 'site-id-changed' else 'Si'
    expanded = structure.find('_expanded_atom_site.', ['atom_site_id', 'fract_x', 'cartn_x'])
    assert {row[0] for row in expanded} == {site}, (
        f'{route} writes expanded sites for the input ID'
    )
    assert {float(row[2]) for row in expanded if row[1] == '1'} == {cell_a}, (
        f'{route} writes the translated site at the saved cubic cell edge'
    )

    # Cubic (110) spacing and the neutron amplitude of one Si site at the origin.
    # The fixture specifies occupancy .75, Biso .6 Å² and b = 4.1491 fm. The table uses 10 fm.
    spacing = cell_a / math.sqrt(2)
    amplitude = 0.75 * 0.41491 * math.exp(-0.6 / (4 * spacing**2))
    d_saved, f_saved, reflection_angle = saved_110(experiment)
    assert (d_saved, f_saved) == pytest.approx((spacing, amplitude), rel=5e-6), (
        f'{route} writes the analytical cubic spacing and single-site neutron amplitude'
    )
    if route == 'offset':
        _, _, before_angle = saved_110(saved_part(before, 'experiments'))
        assert reflection_angle - before_angle == pytest.approx(0.125, abs=1e-4), (
            'The same saved reflection moves by the authored two-theta offset'
        )

    # This fixture has two line-segment anchors at 20° and 75° and three included data rows.
    data = experiment.find('_data.', ['two_theta', 'intensity_bkg', 'calc_status'])
    included = [(float(row[0]), float(row[1])) for row in data if row[2] == 'incl']
    assert len(included) == 3, 'The fixture supplies three saved background witnesses'
    first_anchor = 0.125 if route == 'background' else 0
    for angle, saved_background in included:
        assert saved_background == pytest.approx(first_anchor * (75 - angle) / 55, rel=5e-6), (
            f'{route} writes the analytical interpolation of the authored background anchors'
        )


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
    check_saved_inputs(destination, route)
    check_independent_saved_output(destination, tmp_path / 'before', route)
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
