"""A quoted ? or . is text, a bare one is no value: every item of a saved project.

The expected outcome of an item follows from CIF 1.1 and 2.0, from the engine's ADR-0106 and
ADR-0108 (section 12), and from what the engine's dictionary says the item holds. None is read
off edi.
"""

import pytest

from tests.fixtures.quoted_marks.marks import (
    BARE,
    ITEMS,
    is_quoted,
    outcome,
    quoted_outcomes,
)

# The refusals that say in other words which item is wrong.
SAID_AS = {
    '_alias.id': 'alias',
    '_alias.parameter_unique_name': 'alias',
    '_atom_site_aniso.id': '_atom_site_aniso row',
    '_constraint.expression': 'constraint',
    '_extracted_intensity.structure_id': '_extracted_intensity',
    '_fit_result_parameter.uncertainty': 'uncertainty',
    '_microstructure_strain_coefficient.basis_label': 'strain coefficient',
    '_peak.type': '_peak_profile.function',
    '_space_group.coord_system_code': 'coordinate-system code',
    '_space_group.name_h_m': 'space group',
}


def items(*kinds):
    return [each['item'] for each in ITEMS if each['kind'] in kinds]


def is_text(saved, text):
    return saved in ([f"'{text}'"], [f'"{text}"'], [f';{text}\n;'])


@pytest.mark.parametrize('mark', ['?', '.'], ids=['question', 'dot'])
@pytest.mark.parametrize('item', items('value'))
def test_quoted_mark_is_no_value(item, mark):
    found = quoted_outcomes(item, mark)
    taken = {token: each.saved for token, each in found.items() if each.refusal is None}
    if item == '_atom_site.wyckoff_letter':
        # ADR-0106 section 6: a letter that cannot be restored is reported.
        taken = {
            token: saved for token, saved in taken.items() if 'yckoff' not in found[token].told
        }
    assert not taken, f'{item} takes a quoted mark as its value or as none, saved as {taken}'


@pytest.mark.parametrize('mark', ['?', '.'], ids=['question', 'dot'])
@pytest.mark.parametrize('item', items('value'))
def test_refusal_names_the_item(item, mark):
    for token, each in quoted_outcomes(item, mark).items():
        if each.refusal is None:
            continue  # the test above judges it
        assert SAID_AS.get(item, item).lower() in each.refusal.lower(), (
            f'The refusal of {token!r} does not name {item}: {each.refusal}'
        )


# A data_dir of one dot is the project's own folder, which holds no series.
@pytest.mark.parametrize(
    ('item', 'mark'),
    [
        pytest.param(item, mark, id=f'{item}-{name}')
        for item in items('text')
        for name, mark in (('question', '?'), ('dot', '.'))
        if (item, mark) != ('_sequential_fit.data_dir', '.')
    ],
)
def test_quoted_mark_stays_text(item, mark):
    for token, each in quoted_outcomes(item, mark).items():
        assert each.refusal is None, f'{item} holds any text: {each.refusal}'
        assert is_text(each.saved, mark), (
            f'{item} given as {token!r} is saved as {each.saved}, not as the text {mark}'
        )


@pytest.mark.parametrize('mark', ['?', '.'], ids=['question', 'dot'])
@pytest.mark.parametrize('item', items('name'))
def test_quoted_mark_stays_a_name_or_is_refused(item, mark):
    for token, each in quoted_outcomes(item, mark).items():
        if each.refusal is not None:
            assert item.lower() in each.refusal.lower(), (
                f'The refusal of {token!r} does not name {item}: {each.refusal}'
            )
            continue
        assert is_text(each.saved, mark), (
            f'{item} given as {token!r} is saved as {each.saved}, not as the name {mark}'
        )


@pytest.mark.parametrize('item', items('value', 'text', 'name'))
def test_bare_mark_never_becomes_text(item):
    for mark in BARE.values():
        saved = outcome(item, mark).saved
        assert not (saved and is_quoted(saved[0]) and saved[0].strip('\'";\n') in {'', mark}), (
            f'{item} given as a bare {mark} is saved as the text {saved}'
        )
