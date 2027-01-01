"""Narrowly compare frozen CIF records after their documented writer transitions."""

import re
from decimal import Decimal

import gemmi

from tests.fixtures.c13_t12_ids.derived_save import CALCULATED
from tests.fixtures.project_save.completion import model_inputs
from tests.fixtures.project_save.reference import (
    declared_rule,
    require_optional_tokens,
    saved_parameters,
    six_digits,
)
from tests.fixtures.saved_spelling.reference import NUMBER, decode

# These are parameter slots checked independently against the frozen input model.
DECIMAL_PARAMETERS = {
    '_atom_site.adp_iso',
    '_atom_site.fract_x',
    '_atom_site.fract_y',
    '_atom_site.fract_z',
    '_background.intensity',
    '_cell.length_a',
    '_cell.length_b',
    '_cell.length_c',
    '_instrument.calib_d_to_tof_linear',
    '_instrument.calib_d_to_tof_offset',
    '_instrument.calib_twotheta_offset',
    '_instrument.setup_wavelength',
    '_linked_structure.scale',
    '_peak.broad_gauss_sigma_0',
    '_peak.broad_gauss_sigma_1',
    '_peak.broad_gauss_sigma_2',
    '_peak.broad_gauss_u',
    '_peak.broad_lorentz_y',
}


def unquote(token):
    if not token.startswith(('"', "'", ';')):
        return token
    value = gemmi.cif.as_string(token)
    return f'"{value}"' if value in {'.', '?'} else value


def cif_blocks(data):
    if not data.startswith(b'data_'):
        data = b'data_project_record\n' + data
    result = {}
    for block in gemmi.cif.read_string(data.decode()):
        assert block.name not in result, 'A saved block must have one identity'
        values, groups = {}, set()
        for item in block:
            if item.pair is not None:
                tag, token = item.pair
                assert tag not in values, f'Duplicate saved field {tag}'
                values[tag] = (unquote(token),)
                groups.add(frozenset({tag}))
            else:
                loop = item.loop
                tags = tuple(loop.tags)
                assert len(tags) == len(set(tags)) and values.keys().isdisjoint(tags), (
                    'Every saved loop column has one identity'
                )
                for index, tag in enumerate(tags):
                    values[tag] = tuple(
                        unquote(token) for token in loop.values[index :: len(tags)]
                    )
                groups.add(frozenset(tags))
        result[block.name] = values, groups
    return result


def same_numeric_slot(old, new):
    if re.fullmatch(NUMBER, old):
        return re.fullmatch(NUMBER, new) is not None and (
            Decimal(old) == Decimal(new) or six_digits(float(old)) == float(new)
        )
    if re.fullmatch(NUMBER, new):
        return False
    # IUCr 99 re-spells pairs from the unrounded frozen input. The separate
    # parameter oracle checks the exact new pair, including its uncertainty.
    decode(old)
    decode(new)
    return True


def keeps_the_given_text(old, new, given):
    """A value nobody fitted has the text of the file it came from (ADR-0152, point 7).

    The frozen save wrote `0` for a given `0.` or `0.0000`, and `0.0002` for `2e-04`.
    """
    return new == given and all(a == b or same_number(a, b) for a, b in zip(old, new, strict=True))


def same_number(old, new):
    """Two spellings of one number, both with the `()` of a free value or both without."""
    numbers = [text.removesuffix('()') for text in (old, new)]
    return (
        old.endswith('()') == new.endswith('()')
        and all(re.fullmatch(NUMBER, text) for text in numbers)
        and Decimal(numbers[0]) == Decimal(numbers[1])
    )


def legitimate_value_change(tag, old, new, source):
    if tag == '_edi.schema_version':
        return old in {('3',), ('4',)} and new in {('3',), ('4',), ('5',), ('6',)}
    if tag == '_su_format.rule':
        return new == (declared_rule(source),)
    if tag == '_metadata.title':
        record = source / 'project.edi'
        titles = (
            next(iter(cif_blocks(record.read_bytes()).values()))[0].get(tag, ('?',))
            if record.is_file()
            else ('?',)
        )
        return old == ('Untitled Project',) and new == ('?',) and titles in {('?',), ('',), ('.',)}
    if tag == '_data.time_of_flight':
        return len(old) == len(new) and all(
            Decimal(a) == Decimal(b) for a, b in zip(old, new, strict=True)
        )
    return (
        tag in DECIMAL_PARAMETERS
        and len(old) == len(new)
        and all(a == b or same_numeric_slot(a, b) for a, b in zip(old, new, strict=True))
    )


def require_retained_fields(name, archived, projected, source):
    old_blocks, new_blocks = map(cif_blocks, (archived, projected))
    record = source / name
    given = cif_blocks(record.read_bytes()) if record.is_file() else {}
    # Comment placement and block or column order outside the parsed model are free.
    assert old_blocks.keys() == new_blocks.keys(), (
        'The format transition retains every datablock identity and file association'
    )
    for block, (before, before_groups) in old_blocks.items():
        after, after_groups = new_blocks[block]
        removed = before.keys() - after.keys()
        assert not removed or (
            removed == {'_absorption.abscor2'}
            and tuple(map(Decimal, before['_absorption.abscor2'])) == (0,)
        ), f'{name} lost archived fields {sorted(removed)}'
        added = after.keys() - before.keys()
        # The independent calculation audit checks the presence and contents
        # of these exact items on the literal files, even for byte matches.
        unexpected = added - CALCULATED
        assert not unexpected, f'{name} added undeclared calculated fields {sorted(unexpected)}'
        expected_groups = {group - removed for group in before_groups if group - removed}
        actual_groups = {group - added for group in after_groups if group - added}
        assert actual_groups == expected_groups, f'{name} changed how retained fields share rows'
        for tag in before.keys() - removed:
            given_text = given.get(block, ({},))[0].get(tag)
            assert (
                before[tag] == after[tag]
                or keeps_the_given_text(before[tag], after[tag], given_text)
                or legitimate_value_change(tag, before[tag], after[tag], source)
            ), f'{name} changed {block} {tag}: {before[tag][:2]} -> {after[tag][:2]}'


def retain_symmetry_uncertainties(project, values, slots):
    for structure in project.structures:
        # I 21 3, Wyckoff 8a: (x, x, x). The latter two are fixed followers
        # in the file and recover their leader's uncertainty when reopened.
        if gemmi.SpaceGroup(structure.space_group.name_h_m).number != 199:
            continue
        for site in structure.atom_sites:
            if site.wyckoff_letter != 'a':
                continue
            prefix = f'{structure.name}.atom_site.{site.id}.fract_'
            x, su, _ = values[slots[prefix + 'x']]
            for axis in 'yz':
                index = slots[prefix + axis]
                assert values[index] == (x, None, False), 'The frozen site has two fixed followers'
                values[index] = x, su, False


def require_frozen_parameters(project, reopened, source):
    expected, _, identity, tokens = saved_parameters(project, declared_rule(source))
    parameters, slots, _, _, observed = model_inputs(reopened)
    assert observed == identity, 'Save retains all declared slots, links, aliases and constraints'
    require_optional_tokens(reopened, tokens)
    values = list(expected['loaded'])
    retain_symmetry_uncertainties(project, values, slots)
    assert [(p.value, p.uncertainty, p.free) for p in parameters] == values, (
        'Each reopened parameter, uncertainty and free mark equals the frozen input projection'
    )
