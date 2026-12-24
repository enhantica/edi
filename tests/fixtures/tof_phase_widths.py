"""Edit archived TOF width cells and walk present phase-owned widths by linked ID."""

import re

from tests.fixtures.loop_parameter_ids.reference_paths import TOF_PHASE_FIELDS

WIDTH_FIELDS = tuple(TOF_PHASE_FIELDS.values())
GAUSSIAN_TOKENS = {'broad_gauss_size': '2.50(3)', 'broad_gauss_strain': '0.14'}
LORENTZIAN_TOKENS = {'broad_lorentz_size': '1.250(20)', 'broad_lorentz_strain': '0.000(30)'}
WIDTH_TRIPLETS = {
    'size_gauss': (2.50, 0.03, True),
    'strain_gauss': (0.14, None, False),
    'size_lorentz': (1.25, 0.02, True),
    'strain_lorentz': (0.0, 0.03, True),
}
FIXED_ZERO = (0.0, None, False)


def replace_legacy_widths(text, tokens):
    for field, value in tokens.items():
        tag = f'_peak.{field}'
        replacement = '' if value is None else f'{tag} {value}\n'
        text, count = re.subn(rf'(?m)^{re.escape(tag)}[ \t]+\S+[ \t]*\n', replacement, text)
        assert count == 1, f'The legacy input must contain exactly one {tag} cell'
    return text


def linked_width_rows(experiment):
    linked = tuple(link.structure_id for link in experiment.linked_structures)
    keys = set(experiment.microstructure.keys())
    assert keys <= set(linked), 'Every sample width row belongs to a linked structure'
    return [(phase, experiment.microstructure[phase]) for phase in linked if phase in keys]


def width_triplets(row):
    return {
        name: (parameter.value, parameter.uncertainty, parameter.free)
        for name in WIDTH_FIELDS
        if (parameter := getattr(row, name)) is not None
    }
