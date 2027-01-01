"""Presence and value oracles for the frozen powder projects' save additions."""

import math
from datetime import UTC, datetime, timedelta
from decimal import Decimal
from numbers import Integral

from tests.fixtures.project_save.completion import setting
from tests.fixtures.project_save.reference import declared_rule, saved_parameters, six_digits

# ADR-0016 and crysta's computed structure categories list the four structure outputs.
# ADR-0145 and ADR-0044 give the powder columns, including dots for excluded intensities.
CARTESIAN = ('axes', *(f'mat_{row}{column}' for row in '123' for column in '123'))
GEOMETRY_LOOPS = {
    '_space_group_symop': ('space_group_symop', 'id operation_xyz'),
    '_expanded_atom_site': (
        'expanded_atom_sites',
        (
            'id atom_site_id site_symmetry fract_x fract_y fract_z cartn_x cartn_y cartn_z '
            'occupancy u_iso cluster_id'
        ),
    ),
    '_geom_bond': (
        'geom_bond',
        (
            'id expanded_atom_site_id_1 expanded_atom_site_id_2 atom_site_label_1 '
            'atom_site_label_2 site_symmetry_1 site_symmetry_2 distance'
        ),
    ),
}
PATTERN = 'd_spacing intensity_calc intensity_bkg calc_status'
REFLECTION = (
    'id structure_id d_spacing sin_theta_over_lambda index_h index_k index_l f_calc f_squared_calc'
)
REFLECTION_AXES = ('two_theta', 'time_of_flight')
CALCULATED = {
    *(f'_atom_sites_cartn_transform.{item}' for item in CARTESIAN),
    *(
        f'{category}.{item}'
        for category, (_, names) in GEOMETRY_LOOPS.items()
        for item in names.split()
    ),
    *(f'_data.{item}' for item in PATTERN.split()),
    *(f'_refln.{item}' for item in (*REFLECTION.split(), *REFLECTION_AXES)),
}
CALCULATED_CATEGORIES = {
    '_atom_sites_cartn_transform',
    '_refln',
    *GEOMETRY_LOOPS,
}

# All remaining raw additions across the 23 frozen projects. They are checked
# against the archive's retained fields and, for defaults and generated items,
# against the block-specific rules below. Moved profile values still go through
# the schema-six reverse projection and frozen parameter check.
PROFILE_ITEMS = {
    '_peak_profile.cutoff_widths',
    '_peak_profile.function',
    *(
        '_instrument_profile.' + item
        for item in [
            'asym_fcj_dl',
            'asym_fcj_sl',
            'broad_gauss_sigma_0',
            'broad_gauss_sigma_1',
            'broad_gauss_sigma_2',
            'broad_gauss_u',
            'broad_gauss_v',
            'broad_gauss_w',
            'broad_lorentz_gamma_0',
            'broad_lorentz_gamma_1',
            'broad_lorentz_gamma_2',
            'broad_lorentz_x',
            'broad_lorentz_y',
            'decay_beta_0',
            'decay_beta_1',
            'rise_alpha_0',
            'rise_alpha_1',
        ]
    ),
}
METADATA = {
    '_metadata.name': 'untitled_project',
    '_metadata.title': '?',
    '_metadata.description': '?',
    '_metadata.timestamp': '?',
}
SAVE_DATES = {'_metadata.created', '_metadata.last_modified'}
WRITTEN_ITEMS = (
    PROFILE_ITEMS
    | METADATA.keys()
    | SAVE_DATES
    | {
        '_absorption.type',
        '_atom_site.adp_type',
        '_atom_site.multiplicity',
        '_background.id',
        '_calculator.type',
        '_data.id',
        '_edi.schema_version',
        '_fitting_mode.type',
        '_geom.bond_distance_inc',
        '_geom.min_bond_distance_cutoff',
        '_instrument.calib_d_to_tof_reciprocal',
        '_linked_structure.weight_fraction',
        '_space_group.coord_system_code',
        '_space_group.it_number',
        '_su_format.rule',
    }
)


def has_carried_pattern(documents):
    # ADR-0052 renews the project's carried calculation. An input reflection
    # list or geometry alone is not a current powder calculation (ADR-0016).
    return any(
        '_data.intensity_calc' in values
        for name, blocks in documents.items()
        if name.startswith('experiments/')
        for values, _ in blocks.values()
    )


def calculate_frozen_model(project, source):
    projected, _, _, _ = saved_parameters(project, declared_rule(source))
    for parameter, (value, _, _) in zip(project.parameters, projected['completed'], strict=True):
        if parameter.value != value:
            parameter.value = value
    assert tuple(p.value for p in project.parameters) == tuple(
        value for value, _, _ in projected['completed']
    ), 'The fresh calculation must start from the independently rounded frozen model'
    project.analysis.calculate()


def columns(prefix, view, items):
    return {f'{prefix}.{name}': tuple(getattr(view, name)) for name in items.split()}


def geometry_fields(structure):
    # The in-memory geometry has no file writer or saved-column reader involved.
    transform = structure.atom_sites_cartn_transform
    fields = {
        f'_atom_sites_cartn_transform.{key}': (getattr(transform, key),) for key in CARTESIAN
    }
    for category, (attribute, items) in GEOMETRY_LOOPS.items():
        view = getattr(structure, attribute)
        if len(view.id):
            fields.update(columns(category, view, items))
    return fields


def pattern_fields(experiment, axis):
    fields = columns('_data', experiment.data, PATTERN)
    if len(experiment.refln.id):
        fields.update(columns('_refln', experiment.refln, f'{REFLECTION} {axis}'))
    return fields


def generated_fields(project, name, block, original):
    if name.startswith('structures/'):
        return geometry_fields(project.structures[block])
    if name.startswith('experiments/'):
        axis = next(key for key in REFLECTION_AXES if f'_data.{key}' in original)
        return pattern_fields(project.experiments[block], axis)
    return {}


def saved_number(value):
    return six_digits(float(value)) if math.isfinite(value) else '.'


def saved_token(cell, sample):
    if isinstance(sample, str):
        return cell
    if cell == '.':
        return cell
    return int(cell) if isinstance(sample, Integral) else float(cell)


def projected_column(column):
    return tuple(
        value if isinstance(value, (str, Integral)) else saved_number(value) for value in column
    )


def require_column(tag, original, written, baseline, matching_rows):
    # Archived computed results are compared at the writer's precision where
    # they survive the ADR-0052 refresh. A stale archived value or reflection
    # population is replaced only by the independently calculated result.
    expected = projected_column(baseline)
    sample = baseline[0]
    seen = (saved_token(value, sample) for value in written)
    for index, (got, wanted) in enumerate(zip(seen, expected, strict=True)):
        if original is None:
            old = None
        else:
            earlier = index if matching_rows is None else matching_rows.get(index)
            old = saved_token(original[earlier], sample) if earlier is not None else None
            if isinstance(old, float):
                old = saved_number(old)
        if old == wanted:
            assert got == old, f'{tag} row {index + 1} changed a carried value'
        else:
            assert got == wanted, f'{tag} row {index + 1}: wrote {got!r}, expected {wanted!r}'


def match_carried_reflections(original, expected):
    # A powder reflection's ordinal is assigned anew. Only match the same
    # structure and Miller indices, and only if the archived key is unique.
    keys = [f'_refln.{key}' for key in ('structure_id', 'index_h', 'index_k', 'index_l')]
    if not all(key in original and key in expected for key in keys):
        return {}
    source_rows = {}
    for index, row in enumerate(zip(*(original[key] for key in keys), strict=True)):
        source_rows[row] = None if row in source_rows else index
    output = zip(*(expected[key] for key in keys), strict=True)
    return {i: source_rows.get(tuple(map(str, row))) for i, row in enumerate(output)}


def require_calculation(name, original, written, groups, expected):
    # Use the entire category for presence so an unknown field is reported by
    # its name even when the experiment was never calculated.
    actual = {
        key
        for key in written
        if key in CALCULATED or key.split('.', 1)[0] in CALCULATED_CATEGORIES
    }
    assert actual == expected.keys(), (
        f'{name}: unexpected calculated items {sorted(actual - expected.keys())}; '
        f'missing calculated items {sorted(expected.keys() - actual)}'
    )
    categories = {}
    for key in expected:
        category = key.split('.', 1)[0]
        if category != '_atom_sites_cartn_transform':
            categories.setdefault(category, set()).add(key)
    for category, items in categories.items():
        if category == '_data':
            items.add('_data.id')
        assert any(items <= group for group in groups), f'{name} splits calculated {category} rows'
    reflection_rows = match_carried_reflections(original, expected)
    for tag, values in expected.items():
        assert len(written[tag]) == len(values), f'{name} {tag} changed the calculated row count'
        earlier = original.get(tag)
        if tag == '_refln.id':
            earlier = None
        matching = reflection_rows if tag.startswith('_refln.') else None
        require_column(tag, earlier, written[tag], values, matching)


def require_structure_identity(structure, written):
    (number, code), group = setting(structure)
    assert written['_space_group.it_number'] == (str(number),), '_space_group.it_number'
    assert written['_space_group.coord_system_code'][0].casefold() == code, (
        '_space_group.coord_system_code'
    )
    sites = list(structure.atom_sites)
    assert written['_atom_site.id'] == tuple(site.id for site in sites), '_atom_site.id'
    assert written['_atom_site.multiplicity'] == tuple(
        str(group['sites'][site.wyckoff_letter][0]) for site in sites
    ), '_atom_site.multiplicity must follow the frozen space group and Wyckoff site'
    types = tuple(site.adp_type or '?' for site in sites)
    wanted = types if any(item != '?' for item in types) else None
    assert written.get('_atom_site.adp_type') == wanted, (
        '_atom_site.adp_type must follow the frozen sites'
    )


def require_experiment_items(original, written):
    assert written['_calculator.type'] == ('crysta',), '_calculator.type'
    axis = next(key for key in REFLECTION_AXES if f'_data.{key}' in original)
    grid = original[f'_data.{axis}']
    assert decimal_values(written[f'_data.{axis}']) == decimal_values(grid), (
        'Save must retain the entire archived measured grid'
    )
    assert written['_data.id'] == tuple(str(index) for index in range(1, len(grid) + 1)), (
        '_data.id'
    )
    for field in ('intensity_meas', 'intensity_meas_su'):
        tag = f'_data.{field}'
        assert decimal_values(written[tag]) == decimal_values(original[tag]), tag
    if '_absorption.type' not in original:
        assert written.get('_absorption.type') == ('none',), '_absorption.type default is none'
    reciprocal = '_instrument.calib_d_to_tof_reciprocal'
    if reciprocal in written and reciprocal not in original:
        assert written[reciprocal] == ('0',), f'{reciprocal} defaults to zero'


def decimal_values(values):
    return tuple(value if value in {'?', '.'} else Decimal(value) for value in values)


def require_project_items(source, original, written, save_clock):
    assert written['_su_format.rule'] == (declared_rule(source),), '_su_format.rule'
    for tag, default in METADATA.items():
        if tag not in original:
            assert written[tag] == (default,), f'{tag} default must be {default}'
    stamps = {}
    for tag in SAVE_DATES:
        (value,) = written[tag]
        layout = '%d %b %Y %H:%M:%S'
        stamp = datetime.strptime(value, layout).replace(tzinfo=UTC)
        assert stamp.strftime(layout) == value, tag
        stamps[tag] = stamp
    # ADR-0073 keeps creation unchanged and advances modification by at least
    # one stored second, even when the previous stamp is ahead of the clock.
    created, previous, started, finished = save_clock
    earliest = previous + timedelta(seconds=1)
    assert stamps['_metadata.created'] == created, '_metadata.created must be preserved'
    assert (
        max(started, earliest) <= stamps['_metadata.last_modified'] <= max(finished, earliest)
    ), '_metadata.last_modified must advance at this save'


def require_save_additions(source, source_files, written_files, project, save_clock):
    carried = has_carried_pattern(source_files)
    if carried:
        calculate_frozen_model(project, source)
    inventory = {}
    for name, blocks in written_files.items():
        for block, (written, groups) in blocks.items():
            original, _ = source_files.get(name, {}).get(block, ({}, ()))
            expected = generated_fields(project, name, block, original) if carried else {}
            require_calculation(name, original, written, groups, expected)
            added = written.keys() - original.keys()
            unexpected = added - WRITTEN_ITEMS - expected.keys()
            assert not unexpected, (
                f'{name} introduced items without a save rule: {sorted(unexpected)}'
            )
            if name.startswith('structures/'):
                require_structure_identity(project.structures[block], written)
            elif name.startswith('experiments/'):
                require_experiment_items(original, written)
            elif name == 'project.edi':
                require_project_items(source, original, written, save_clock)
            elif name == 'analysis/analysis.edi' and '_fitting_mode.type' in added:
                assert written['_fitting_mode.type'] == ('single',), '_fitting_mode.type'
            schema = (
                '6'
                if name.startswith('experiments/')
                else ('4' if '_expanded_atom_site.id' in expected else '3')
            )
            assert written['_edi.schema_version'] == (schema,), f'{name} _edi.schema_version'
            inventory[f'{name}:{block}'] = sorted(added | expected.keys())
    return inventory
