"""Project the retained schema-three reader witness through renamed profile fields."""

import re

from tests.fixtures.project_categories.legacy_cw_projection import pure_lorentzian_report
from tests.fixtures.project_categories.profile_spelling import ARCHIVED_INSTRUMENT_FIELDS
from tests.fixtures.project_save.reference import six_digits

PROFILE = {
    'type': 'function',
    'cutoff_fwhm': 'cutoff_widths',
    'mixing_eta_0': 'mixing_eta_0',
    'mixing_eta_1': 'mixing_eta_1',
}
INSTRUMENT = {archived: current for current, archived in ARCHIVED_INSTRUMENT_FIELDS.items()}
_FIXED_ZERO = re.compile(r'0(?:\.0*)?')
_CWL_PHASE_FAMILIES = {'cwl-tch-pseudo-voigt', 'cwl-tch-pseudo-voigt-fcj'}


def _zero(tokens):
    return len(tokens) == 1 and _FIXED_ZERO.fullmatch(tokens[0]) is not None


def _phase_widths(columns, function, *, separate):
    moved = {}
    for model in ('size', 'strain'):
        width = {}
        for component in ('gauss', 'lorentz'):
            old = f'_peak_broad_{component}_{model}'
            if old in columns:
                width[component] = columns.pop(old)
        if separate and function in _CWL_PHASE_FAMILIES:
            instrument = '_peak_broad_lorentz_' + ('y' if model == 'size' else 'x')
            value = columns[instrument]
            if not _zero(value):
                width = {'gauss': ['0'], 'lorentz': value}
                columns[instrument] = ['0']
        if any(not _zero(value) for value in width.values()):
            assert set(width) == {'gauss', 'lorentz'}, (
                'Each active archived phase model must declare its complete width pair'
            )
            moved[f'_microstructure_{model}_model'] = ['isotropic']
            moved.update({f'_microstructure_{model}_{key}': value for key, value in width.items()})
    if moved:
        phases = columns['_linked_structure_structure_id']
        assert len(phases) == 1, 'Archived scalar widths belong to the single linked phase'
        moved['_microstructure_structure_id'] = phases
        for model in ('size', 'strain'):
            moved.setdefault(f'_microstructure_{model}_model', ['none'])
    return moved


def _reflection_widths(columns, moved):
    phases = columns.get('_refln_structure_id', ())
    if not phases or '_microstructure_structure_id' not in moved:
        return {}
    values = {}
    for model in ('size', 'strain'):
        width = moved.get(f'_microstructure_{model}_lorentz', ['0'])
        values[model] = float(width[0].partition('(')[0])
    wavelength = float(columns['_instrument_setup_wavelength'][0].partition('(')[0])
    quantities = pure_lorentzian_report(values['size'], values['strain'], wavelength)
    if quantities:
        assert set(phases) == set(moved['_microstructure_structure_id']), (
            'New reflection widths belong to the same phase as every archived reflection row'
        )
    return {
        tag.decode().replace('.', '_'): [str(six_digits(value))] * len(phases)
        for tag, value in quantities.items()
    }


def schema_six(columns, *, separate):
    """Keep the original column values and move each archived width to its current owner."""
    columns = dict(columns)
    assert columns['_edi_schema_version'] in (['3'], ['4']), (
        'The reader witness retains the archived epoch or its exact recorded epoch-four transition'
    )
    columns['_edi_schema_version'] = ['6']
    function = columns.get('_peak_type', [''])[0]
    moved = _phase_widths(columns, function, separate=separate)
    if function in _CWL_PHASE_FAMILIES:
        moved.update(_reflection_widths(columns, moved))
    for name in tuple(columns):
        if name.startswith('_peak_table_'):
            target = name.replace('_peak_table_', '_instrument_profile_table_', 1)
            moved[target] = columns.pop(name)
        elif name.startswith('_peak_'):
            field = name.removeprefix('_peak_')
            value = columns.pop(name)
            if field in PROFILE:
                target = '_peak_profile_' + PROFILE[field]
                moved[target] = [function.replace('-', '_')] if field == 'type' else value
            else:
                target = '_instrument_profile_' + INSTRUMENT.get(field, field)
                if field.endswith('_law') and value == ['tan']:
                    value = ['tan_theta']
                moved[target] = value
    assert moved.keys().isdisjoint(columns), (
        'Each archived profile field must move to a previously unoccupied current column'
    )
    return columns | moved
