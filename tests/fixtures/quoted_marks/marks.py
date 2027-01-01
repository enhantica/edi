"""Write each spelling of CIF's ? and . in place of one value, and read a saved one back.

CIF 1.1 and CIF 2.0: an unquoted ? is an unknown value and an unquoted . one that does not
apply. Between quotes or as a text field the same character is ordinary text.
"""

import json
import re
import shutil
import tempfile
import warnings
from dataclasses import dataclass
from functools import cache
from pathlib import Path

import edi
import gemmi

ROOT = Path(__file__).resolve().parents[3]
QUOTED = {
    'single': ("'?'", '?'),
    'double': ('"?"', '?'),
    'field': ('\n;?\n;\n', '?'),
    'dot': ("'.'", '.'),
}
BARE = {'unknown': '?', 'inapplicable': '.'}
REFUSALS = (ValueError, edi.IoError)
ITEMS = json.loads((Path(__file__).parent / 'items.json').read_text())['items']
# What version 27.1 is not required to do with a file written by hand, by the item.
LATER = json.loads((Path(__file__).parent / 'later.json').read_text())
COSIO = ROOT / 'tests/fixtures/magnetic_pnma/cosio/cosio1.mcif'
SMALL = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'


def tokens(text):
    """Return the place and kind of every CIF token."""
    at, found = 0, []
    while at < len(text):
        if text[at].isspace():
            at += 1
        elif text[at] == '#':
            at = text.find('\n', at) % (len(text) + 1)
        elif text[at] == ';' and (at == 0 or text[at - 1] == '\n'):
            end = text.index('\n;', at) + 2
            found.append((at, end, 'field'))
            at = end
        elif text[at] in '\'"':
            end = at + 1
            while not (
                text[end] == text[at] and (end + 1 == len(text) or text[end + 1].isspace())
            ):
                end += 1
            found.append((at, end + 1, 'quoted'))
            at = end + 1
        else:
            end = re.compile(r'\S+').match(text, at).end()
            found.append((at, end, 'bare'))
            at = end
    return found


def value_place(text, item):
    """Return the place of the first value of an item, in a loop or alone."""
    found = tokens(text)

    def word(index):
        start, end, kind = found[index]
        return text[start:end] if kind == 'bare' else None

    for index in range(len(found)):
        if word(index) != item:
            continue
        first = index
        while first > 0 and (word(first - 1) or '').startswith('_'):
            first -= 1
        if first == 0 or (word(first - 1) or '').lower() != 'loop_':
            return found[index + 1][:2]
        last = index
        while (word(last + 1) or '').startswith('_'):
            last += 1
        return found[last + 1 + index - first][:2]
    raise AssertionError(f'{item} is not in the text')


def with_token(text, item, token):
    start, end = value_place(text, item)
    return text[:start] + token + text[end:]


@dataclass
class Outcome:
    """What became of one spelling: the refusal, or what the saved file holds and what was said."""

    refusal: str | None
    saved: list
    told: str


def open_and_save(project, saved):
    """Open a project and save it elsewhere; return the warnings."""
    shutil.rmtree(saved, ignore_errors=True)
    with warnings.catch_warnings(record=True) as told:
        warnings.simplefilter('always')
        edi.Project.load(str(project)).save_as(str(saved))
    return ' '.join(str(each.message) for each in told)


@cache
def outcome(item, token):
    """Open and save the project of an item with `token` in place of its value."""
    entry = next(each for each in ITEMS if each['item'] == item)
    with tempfile.TemporaryDirectory() as folder:
        project, saved = Path(folder) / 'project', Path(folder) / 'saved'
        shutil.copytree(ROOT / entry['project'], project)
        file = project / entry['file']
        text = file.read_text()
        if 'added' in entry:
            text = text.rstrip() + '\n\n' + entry['added']
        file.write_text(with_token(text, item, token))
        try:
            told = open_and_save(project, saved)
        except REFUSALS as error:
            return Outcome(str(error), [], '')
        return Outcome(None, saved_tokens(saved / entry['file'], item)[:1], told)


def saved_tokens(path, item):
    """Return the tokens of an item as gemmi, an independent CIF reader, finds them."""
    text = path.read_text()
    if not re.match(r'\s*(#[^\n]*\n\s*)*data_', text):
        text = 'data_record\n' + text
    return [value for block in gemmi.cif.read_string(text) for value in block.find_values(item)]


def is_quoted(token):
    return token[0] in '\'";'


def is_text(saved, text):
    return saved in ([f"'{text}'"], [f'"{text}"'], [f';{text}\n;'])


def check_refused(item):
    """A quoted mark is no value of a number, a flag, a choice or a name of something else."""
    taken = {
        token: outcome(item, token).saved
        for token, _ in QUOTED.values()
        if outcome(item, token).refusal is None
    }
    assert not taken, f'{item} takes a quoted mark as its value or as none, saved as {taken}'


def check_stays_text(item):
    for token, text in QUOTED.values():
        if (item, text) == ('_sequential_fit.data_dir', '.'):
            continue  # the project's own folder, which holds no series
        found = outcome(item, token)
        assert found.refusal is None, f'{item} holds any text: {found.refusal}'
        assert is_text(found.saved, text), (
            f'{item} given as {token!r} is saved as {found.saved}, not as the text {text}'
        )


def check_name(item):
    """A name of its own is any text, or the file is refused."""
    for token, text in QUOTED.values():
        found = outcome(item, token)
        assert found.refusal is not None or is_text(found.saved, text), (
            f'{item} given as {token!r} is saved as {found.saved}, not as the name {text}'
        )


def check_not_given(item):
    """A quoted mark of an item that older versions saved so is read as not given."""
    for token, _ in QUOTED.values():
        found = outcome(item, token)
        assert found.refusal is None, f'{item} given as {token!r} must open: {found.refusal}'
        assert found.saved == [], (
            f'{item} given as {token!r} is saved as {found.saved}, not left out'
        )


def check_bare(item):
    for mark in BARE.values():
        saved = outcome(item, mark).saved
        assert not (saved and is_quoted(saved[0]) and saved[0].strip('\'";\n') in {'', mark}), (
            f'{item} given as a bare {mark} is saved as the text {saved}'
        )


def files_of(folder):
    """Return every saved byte but the time of the save."""
    return {
        str(path.relative_to(folder)): re.sub(
            rb'(?m)^(_metadata\.(?:last_modified|created)\s).*$', rb'\1', path.read_bytes()
        )
        for path in sorted(folder.rglob('*'))
        if path.is_file()
    }


def save_with_import(cif, folder):
    """Import a structure beside a project's own and save; return the new structure's file."""
    project = edi.Project.load(str(SMALL))
    project.structures.add_from_cif_str(cif)
    project.save_as(str(folder))
    own = {path.name for path in (SMALL / 'structures').glob('*.edi')}
    (file,) = (path for path in (folder / 'structures').glob('*.edi') if path.name not in own)
    return file


def magnetic_cif(item, token):
    """Return the published CoSiO structure with one of its magnetic items given as `token`."""
    text = COSIO.read_text()
    if item in text:
        return with_token(text, item, token)
    line = '_space_group_magn.number_BNS 62.441\n'
    assert text.count(line) == 1, 'The published CoSiO file gives one BNS number'
    return text.replace(line, f'{line}{item} {token}\n')


def check_import_keeps(item, spelling, folder):
    """A magnetic CIF's quoted mark is text through two saves, the second with the same bytes."""
    token, text = QUOTED[spelling]
    first, second = folder / 'first', folder / 'second'
    structure = save_with_import(magnetic_cif(item, token), first)
    assert is_text(saved_tokens(structure, item), text), (
        f'The save must write the text {text} of {item} in quotes'
    )
    edi.Project.load(str(first)).save_as(str(second))
    assert files_of(second)[f'structures/{structure.name}'] == structure.read_bytes(), (
        'A save after opening the saved project must write the same bytes'
    )


def check_published(name):
    """A published structure is imported with the sites that gemmi reads."""
    document = gemmi.cif.read_file(str(ROOT / name))
    blocks = [block for block in document if block.find_values('_atom_site_label')]
    if len(blocks) > 1:  # the WISH parents, of which the second has the group's standard setting
        block = blocks[1]
        structure = edi.StructureFactory.from_cif_str(block.as_string())
    else:
        (block,) = blocks
        structure = edi.StructureFactory.from_cif_path(str(ROOT / name))
    sites = [gemmi.cif.as_string(label) for label in block.find_values('_atom_site_label')]
    assert list(structure.atom_sites.names) == sites, 'The import must hold the sites gemmi reads'


def check_refused_file_changes_nothing(kind, item, spelling, folder):
    """A refused structure or experiment file leaves the names and the saved bytes as they were."""
    project = edi.Project.load(str(SMALL))
    project.save_as(str(folder / 'before'))
    (file,) = (SMALL / kind).glob('*.edi')
    text = re.sub(r'(?m)^data_\S+', 'data_another', file.read_text(), count=1)
    if item not in text:
        text += f'\n{item} snip\n'
    given = folder / 'another.edi'
    given.write_text(with_token(text, item, QUOTED[spelling][0]))
    names = [list(project.structures.names), list(project.experiments.names)]
    try:
        getattr(project, kind).add_from_edi_path(str(given))
    except REFUSALS:
        pass
    else:
        raise AssertionError(f'The file with {item} given as a quoted mark must be refused')
    assert [list(project.structures.names), list(project.experiments.names)] == names, (
        'A refused file must add no block'
    )
    project.save_as(str(folder / 'after'))
    assert files_of(folder / 'after') == files_of(folder / 'before'), (
        'A save after a refused file must write the project as it was'
    )
