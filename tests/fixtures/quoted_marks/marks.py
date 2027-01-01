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
    'single-dot': ("'.'", '.'),
    'double-dot': ('"."', '.'),
    'field-dot': ('\n;.\n;\n', '.'),
}
BARE = {'unknown': '?', 'inapplicable': '.'}
REFUSALS = (ValueError, edi.IoError)
ITEMS = json.loads((Path(__file__).parent / 'items.json').read_text())['items']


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
def outcomes(item):
    """Open and save the project of an item once with each spelling in place of its value."""
    entry = next(each for each in ITEMS if each['item'] == item)
    with tempfile.TemporaryDirectory() as folder:
        project, saved = Path(folder) / 'project', Path(folder) / 'saved'
        shutil.copytree(ROOT / entry['project'], project)
        file = project / entry['file']
        text = file.read_text()
        if 'added' in entry:
            text = text.rstrip() + '\n\n' + entry['added']
        file.write_text(text)
        open_and_save(project, saved)  # the value as it stands is read
        found = {}
        for name, token in {**{key: token for key, (token, _) in QUOTED.items()}, **BARE}.items():
            file.write_text(with_token(text, item, token))
            try:
                told = open_and_save(project, saved)
            except REFUSALS as error:
                found[name] = Outcome(str(error), [], '')
                continue
            found[name] = Outcome(None, saved_tokens(saved / entry['file'], item)[:1], told)
    return found


def saved_tokens(path, item):
    """Return the tokens of an item as gemmi, an independent CIF reader, finds them."""
    text = path.read_text()
    if not re.match(r'\s*(#[^\n]*\n\s*)*data_', text):
        text = 'data_record\n' + text
    return [value for block in gemmi.cif.read_string(text) for value in block.find_values(item)]


def is_quoted(token):
    return token[0] in '\'";'
