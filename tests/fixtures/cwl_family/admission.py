"""Declared slot groups from the profile-family contract; no engine introspection."""

from tests.fixtures.cwl_family import profiles

GROUPS = {
    'lorentz': (('broad_lorentz_x', 'broad_lorentz_y'), (4, 5)),
    'mixing': (('mixing_eta_0', 'mixing_eta_1'), (2, 3)),
    'fcj': (('asym_fcj_sl', 'asym_fcj_dl'), (5,)),
    'beba': (
        ('asym_bb_a0', 'asym_bb_b0', 'asym_bb_a1', 'asym_bb_b1', 'asym_bb_limit'),
        (3,),
    ),
}
CASES = [
    (token, group)
    for i, token in enumerate(profiles.TOKENS)
    for group, (_, owners) in GROUPS.items()
    if i not in owners
]
DECLARATIONS = [(token, group, field) for token, group in CASES for field in GROUPS[group][0]]
LEGACY_FIELDS = {
    'asym_fcj_sl': 'asym_fcj_1',
    'asym_fcj_dl': 'asym_fcj_2',
    **{f'asym_bb_{key}': f'asym_beba_{key}' for key in ('a0', 'a1', 'b0', 'b1', 'limit')},
}
DECLARATION_IDS = [
    f'{token}-{group}-{LEGACY_FIELDS.get(field, field)}' for token, group, field in DECLARATIONS
]
# Independent FullProf fixed-setup line and upstream metadata: limit_setting.json.
SETTINGS = frozenset({'asym_bb_limit'})
FIELDS = tuple(field for fields, _ in GROUPS.values() for field in fields)


def owned_fields(token):
    index = profiles.TOKENS.index(token)
    return tuple(
        field for fields, owners in GROUPS.values() if index in owners for field in fields
    )


def owner(experiment, field):
    return (
        experiment.peak_profile
        if field.startswith('mixing_eta_')
        else experiment.instrument_profile
    )


def classic(text):
    for field in FIELDS:
        text = text.replace(
            profiles.tag(field), '_easydiffraction_peak.' + LEGACY_FIELDS.get(field, field)
        )
    for token in sorted(profiles.TOKENS, key=len, reverse=True):
        text = text.replace(profiles.selector(token), token)
    return (
        text
        .replace('_edi.schema_version 6', '_edi.schema_version 3')
        .replace('_experiment_type.', '_easydiffraction_experiment_type.')
        .replace('_peak_profile.function', '_easydiffraction_peak.type')
        .replace('_peak_profile.cutoff_widths', '_easydiffraction_peak.cutoff_fwhm')
        .replace('_instrument_profile.', '_easydiffraction_peak.')
        .replace('_instrument.setup_wavelength', '_diffrn_radiation_wavelength.value')
        .replace('_instrument.calib_twotheta_offset', '_pd_calib.2theta_offset')
    )


def declaration(field, shape, *, classic_field=False):
    tag = (
        '_easydiffraction_peak.' + LEGACY_FIELDS.get(field, field)
        if classic_field
        else profiles.tag(field)
    )
    if shape.endswith('scalar'):
        return f'\n{tag} .031\n'
    if shape.endswith('mixed'):
        return f'\nloop_\n{tag}\n_foreign_probe.label\n.031 observed\n'
    return f'\nloop_\n{tag}\n.031\n'
