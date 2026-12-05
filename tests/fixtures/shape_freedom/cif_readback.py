"""Read the on-disk microstructure CIF loops independently of the project reader."""

import re

import gemmi

from tests.fixtures.shape_freedom.generate import CATEGORIES

LEGACY_CATEGORIES = {'sample_broadening', 'size_coefficient', 'strain_coefficient'}


def microstructure_loops(directory):
    text = (directory / 'experiments/pattern.edi').read_text(encoding='utf-8')
    # Calculated phase components and their order use CIF 2.0 lists. Quote those non-model
    # cells for Gemmi's CIF 1.1 lexer so it can check the scalar microstructure loops.
    text = re.sub(r'(?<=\s)(\[[\w .+,-]+\])(?=\s|$)', r"'\1'", text)
    block = gemmi.cif.read_string(text).sole_block()
    result = {}
    for item in block:
        tags = item.loop.tags if item.loop else ([item.pair[0]] if item.pair else [])
        names = {tag[1:].split('.')[0] for tag in tags}
        for category in names & (set(CATEGORIES) | LEGACY_CATEGORIES):
            assert item.loop is not None and names == {category} and category not in result, (
                'Each microstructure category writes exactly one CIF loop of its own.'
            )
            keys = [tag.split('.', 1)[1] for tag in tags]
            result[category] = [
                dict(zip(keys, item.loop.values[start : start + len(keys)], strict=True))
                for start in range(0, len(item.loop.values), len(keys))
            ]
    return result
