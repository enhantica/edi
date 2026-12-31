#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Count what is wrong with the ADRs in docs/dev/adrs, and write the page that finds one by task.

An ADR is in the new form (docs/dev/adrs/template.md) when its header has a `Built` field; every
other one is in the old form. Checks, each with its name in the output:

- numbers: two files carry one number;
- status: the header says Proposed or Not implemented and the source cites the number;
- not-built: an ADR is replaced by one that is not built, or is accepted and not built without a
  line "Until built: ..." that names the rule in force;
- double: the source cites a number that two files carry without saying which. `ADR-0017 "Name"`,
  with words of the title, or `ADR-0017-name`, the start of the file name, says it;
- size: more than 1,200 words, or 2,000 in a reference ADR;
- addenda: a heading or bold lead that says Amended, Addendum or a date;
- header, rule-numbers: new form only. A field is missing or has another word; a rule number is
  used twice, or is left out without "(removed)";
- references: a cited number has no file; a cited rule or old section of an ADR in the new form is
  not in it;
- table: an ADR of the old form without a full row in adrs.tsv, a row without its ADR;
- rule-line: an ADR of the old form with neither a forward constraint nor a Decision heading;
- page: by-task.md or a copied column of adrs.tsv differs from what --write makes.

Today's findings are in docs/dev/adrs/known-faults.tsv. The script only reports. With --gate it
fails on a fault that is not listed or has grown, and on a listed one that is gone.

It counts; it does not read. A contradiction, a wrong status nobody cites, a rule nothing follows,
a citation split over two lines, written without "ADR" or standing in a test or a notebook: the
script sees none of these.

Usage: adrs.py                  report, exit 0
       adrs.py --gate           fail on anything known-faults.tsv does not list
       adrs.py --write          fill `rule_line` and `built` in adrs.tsv, write by-task.md
       adrs.py --write-faults   list the faults of today
       adrs.py --lines 0017     where the source cites 0017 without saying which, or a missing one
       adrs.py --self-test      one made-up fault per check, each to be found
"""

from __future__ import annotations

import os
import re
import sys
from collections import Counter
from itertools import starmap
from pathlib import Path
from typing import TYPE_CHECKING

if TYPE_CHECKING:
    from collections.abc import Iterator

# Its ADRs are cited here too, with its name before the number, and are not counted.
OTHER = 'crysta'

ROOT = Path(__file__).resolve().parents[2]
ADRS = 'docs/dev/adrs'
SOURCE = ('app', 'core', 'include', 'lib', 'src', 'tools')
TEXT_FILE = re.compile(
    r'\.(?:bat|cmake|cpp|css|edi|frag|h|hpp|html|in|js|json|md|mjs|mm|py|qml|qs|sh|swift|sym|symtab'
    r'|toml|tsv|txt|ui|vert|yaml|yml)'
)
SKIPPED = frozenset({'__pycache__', 'build', 'node_modules', 'site'})
COLUMNS = ('number', 'rule_line', 'read_when', 'built', 'theme', 'second_theme')
NO_RULE = 'no rule line'
THEMES = (
    'boundaries and architecture',
    'files and formats',
    'project, saving and undo',
    'projects and files of other programs',
    'measured data and downloads',
    'structures, symmetry and scattering tables',
    'magnetism',
    'profiles and instruments',
    'fitting',
    'scans and joint fits',
    'results and uncertainty',
    'speed and threads',
    'app interface',
    'plots',
    'tutorials, examples and docs',
    'assistant',
    'Python and command line',
    'web app',
    'build, CI and release',
    'process',
)
CHECKS = (
    'numbers',
    'status',
    'not-built',
    'double',
    'size',
    'addenda',
    'header',
    'rule-numbers',
    'references',
    'table',
    'rule-line',
    'page',
)
FIELDS = {
    'Status': r'Proposed|Accepted|Replaced by \d{4}.*|Retired',
    'Built': r'yes|partly\b.*|no',
    'Date': r'\d{4}-\d\d-\d\d',
    'Decided by': r'.+',
    'Kind': r'rule|reference',
    'Read when': r'\S+(?:\s+\S+){0,24}',
    'Theme': '|'.join(map(re.escape, THEMES)),
    'Also under': '|'.join(map(re.escape, ('none', *THEMES))),
    'Binds': r'.+',
    'Check': r'.+',
    'Replaces': r'.+',
}
LIMITS = {'rule': 1200, 'reference': 2000}
MAX_READ_WHEN = 25  # words
MAX_LEAD = 5  # words of a bold lead such as "One reader.", which is no sentence yet
MAX_LINE = 60  # words of a rule line, which ends with a sentence

SENTENCE_END = re.compile(
    r'(?<!e\.g\.)(?<!i\.e\.)(?<!vs\.)(?<!cf\.)(?<!Appl\.)(?<!Cryst\.)(?<![ (][A-Z]\.)'
    r'(?<=[.!?])\s+(?=[A-Z`"(“])'
)
PAGE_HEAD = """# ADRs by task

This page finds an ADR. The rule is in the ADR.

"Read when" is a guide and binds nothing. "Rule" is copied from the ADR; it may be only the first
sentence, and "..." marks a text that goes on. An ADR with a second theme is listed under both.
`python3 tools/checks/adrs.py --write` makes this page from `adrs.tsv` and the ADRs.
"""
Lines = list[tuple[str, str]]  # (file and line number, text)

CITED = re.compile(
    rf'(?<![\w-])({OTHER}(?:\'s)?\s+)?'
    r'ADRs?[- ]?(0\d{3}(?!\d)(?:(?:/|, | and | or )0\d{3}(?!\d))*)'
    r'(-[a-z]\w*|\s*\(?["“][^"”]+["”])?'
    r'(?:,?\s*\(?(§|rule|section|decision|point|item)\s*(\d+))?'
)
DATED = r'(?:Amended|Amendment|Addendum|\b20\d\d-\d\d)'
ADDENDUM = re.compile(
    rf'^\s*(?:#{{2,}} .*{DATED}|(?:(?:[-*]|\d+\.) +)?\*\*[^*\n]*{DATED})',
    re.MULTILINE | re.IGNORECASE,
)


def words(text: str) -> int:
    """Count words as wc does."""
    return len(text.split())


def field(text: str, name: str) -> str:
    """Return a header field's value over its lines, '' when the header has none."""
    head = re.split(r'^## (?!Status)', text, maxsplit=1, flags=re.MULTILINE)[0]
    found = re.search(
        rf'^(?:[-*] )?(?:\*\*)?{name}(?:\s*\([^)\n]*\))?(?::\*\*|\*\*:|:)[ \t]*'
        r'(.*(?:\n(?![-*#>|]|\w[\w ]*:|\s*\n).*)*)',
        head,
        re.MULTILINE,
    )
    return ' '.join(found[1].split()) if found else ''


class Adr:
    """One ADR's file, read in either form."""

    def __init__(self, name: str, text: str) -> None:
        self.name = name
        self.text = text
        self.number = name[:4]
        self.key = self.number  # with the first words of the name when two files carry the number
        title = re.search(r'^# +(?:ADR-)?(?:\d{4})?[\s.:\u2014\u2013-]*(.+)$', text, re.MULTILINE)
        self.title = title[1].strip() if title else name
        self.new = bool(field(text, 'Built'))
        self.status = field(text, 'Status') or self.old_status()
        self.built = self.built_word()

    def old_status(self) -> str:
        """Read a status that stands under its own heading."""
        found = re.search(r'^## Status\s+(.+)$', self.text, re.MULTILINE)
        return found[1] if found else ''

    def built_word(self) -> str:
        """Say yes, partly, no or not stated, from the header."""
        if self.new:
            return field(self.text, 'Built').split()[0].strip('.,;')
        said = field(self.text, 'Implementation') or self.status
        for word, pattern in (
            ('no', r'⬜|🔴|⏳|not (?:implemented|started|built)'),
            ('partly', r'🟡|🚧|partial|in part\b|in progress|pending|remain'),
            ('yes', r'✅|🟢|implemented|built'),
        ):
            if re.match(pattern, said, re.IGNORECASE):
                return word
        for word, pattern in (
            ('partly', r'partial|in part\b|pending|remain|follow'),
            ('yes', r'implemented|complete'),
        ):
            if re.search(pattern, said, re.IGNORECASE):
                return word
        return 'not stated'

    def section(self, heading: str) -> str:
        """Return the text under a heading of the second level."""
        found = re.search(
            rf'^## {heading}\b[^\n]*\n(.*?)(?=^## |\Z)', self.text, re.MULTILINE | re.DOTALL
        )
        return found[1] if found else ''

    def rules(self) -> list[tuple[int, str]]:
        """Return the numbered rules of the new form."""
        found = re.finditer(
            r'^(\d+)\. (.*(?:\n(?!\d+\. |\s*\n).*)*)', self.section('Rule'), re.MULTILINE
        )
        return [(int(rule[1]), rule[2]) for rule in found]

    def rule_line(self) -> str:
        """Copy the ADR's own one-line rule: its constraint or the start of its Decision."""
        if self.new:
            rules = self.rules()
            return shorten(rules[0][1], 1) if rules else NO_RULE
        constraint = field(self.text, 'Forward constraint')
        if constraint:
            return shorten(constraint)
        blocks = re.sub(r':\s*\n\s*\n(?!\s*(?:\||```|~~~))', ':\n', self.section('Decision'))
        for block in re.split(r'\n\s*\n', blocks):
            if block.strip() and not re.match(r'\s*(?:#|\||```|~~~|<!--|\$\$)', block):
                return shorten(block.strip(), 1)
        return NO_RULE


def shorten(text: str, sentences: int = 99) -> str:
    """Cut a paragraph to its first sentences, as plain text on one line."""
    items = re.split(r'\n(?=\s*(?:[-*]|\d+\.) )', text)
    text = items[0]
    if text.rstrip().endswith(':') and len(items) > 1:  # "The rule is:" needs its first item
        text += ' ' + re.sub(r'^\s*(?:[-*]|\d+\.) +', '', items[1])
    text = re.sub(r'^\s*(?:[-*]|\d+\.) +', '', text)
    text = re.sub(r'\[([^\]]+)\]\([^)\s]+\)', r'\1', text).replace('**', '')
    text = ' '.join(text.split())
    parts = SENTENCE_END.split(text)
    line = parts[0]
    taken = 1
    while taken < len(parts) and (
        words(line) <= MAX_LEAD
        or (taken < sentences and words(line) + words(parts[taken]) <= MAX_LINE)
    ):
        line += ' ' + parts[taken]
        taken += 1
    return line + (' ...' if sentences > 1 and taken < len(parts) else '')


def load(files: dict[str, str]) -> list[Adr]:
    """Read the ADRs and give each a key of its own."""
    adrs = list(starmap(Adr, sorted(files.items())))
    for adr in adrs:
        others = [a.name for a in adrs if a.number == adr.number and a is not adr]
        parts = adr.name[: -len('.md')].split('-')
        count = 1
        while any(
            other[: -len('.md')].split('-')[:count] == parts[:count] for other in others
        ) and count < len(parts):
            count += 1
        adr.key = '-'.join(parts[:count])
    return adrs


def citations(
    lines: Lines, adrs: list[Adr]
) -> Iterator[tuple[str, str, bool, str | None, int | None]]:
    """Every citation of one of our ADRs: (place, number, says which, sort of part, part)."""
    titles = {}
    for adr in adrs:
        titles.setdefault(adr.number, []).append(adr)
    for place, line in lines:
        for found in CITED.finditer(line):
            if found[1]:
                continue
            numbers = re.findall(r'\d{4}', found[2])
            named = (found[3] or '').strip(' ("“”').lower()
            for number in numbers:
                last = number == numbers[-1]
                which = [
                    adr
                    for adr in titles.get(number, [])
                    if last
                    and named
                    and (adr.name.startswith(number + named) or named in adr.title.lower())
                ]
                yield (
                    place,
                    number,
                    len(which) == 1,
                    found[4] if last else None,
                    int(found[5]) if last and found[5] else None,
                )


def find_faults(
    adrs: list[Adr], source: Lines, docs: Lines, table: list[dict[str, str]], page: str
) -> tuple[Counter, Counter]:
    """Count the faults as {(check, ADR or number): how much}, and what is only counted."""
    faults: Counter = Counter()
    counted: Counter = Counter()
    by_number: dict[str, list[Adr]] = {}
    for adr in adrs:
        by_number.setdefault(adr.number, []).append(adr)
    for number, same in by_number.items():
        if len(same) > 1:
            faults['numbers', number] = len(same)

    cited = check_citations(adrs, by_number, source, docs, faults, counted)
    for adr in adrs:
        check_adr(adr, by_number, cited, faults)
        if adr.new:
            check_new_form(adr, faults, counted)
    check_table(adrs, table, faults)
    if page != by_task(adrs, table):
        faults['page', 'by-task.md'] = 1
    return faults, counted


def check_citations(
    adrs: list[Adr],
    by_number: dict[str, list[Adr]],
    source: Lines,
    docs: Lines,
    faults: Counter,
    counted: Counter,
) -> set[str]:
    """Check every citation, and return the numbers the source cites."""
    cited = set()
    for _, number, named, _, _ in citations(source, adrs):
        cited.add(number)
        counted['citations in the source'] += 1
        if len(by_number.get(number, ())) > 1 and not named:
            faults['double', number] += 1
    for _, number, _, sort, part in citations(source + docs, adrs):
        counted['citations of a section, in the source and docs'] += sort is not None
        if not resolves(by_number.get(number, []), sort, part):
            faults['references', number] += 1
    return cited


def cited_at(number: str, adrs: list[Adr], source: Lines, docs: Lines) -> list[str]:
    """List the places behind the double and references counts of a number."""
    same = [adr for adr in adrs if adr.number == number]
    double = [
        f'{place}: double'
        for place, cited, named, _, _ in citations(source, adrs)
        if cited == number and len(same) > 1 and not named
    ]
    return double + [
        f'{place}: references'
        for place, cited, _, sort, part in citations(source + docs, adrs)
        if cited == number and not resolves(same, sort, part)
    ]


def resolves(same: list[Adr], sort: str | None, part: int | None) -> bool:
    """Whether a citation finds its ADR and, in the new form, its rule or old section."""
    if len(same) != 1 or not same[0].new or sort is None:
        return bool(same)
    if sort == 'rule':
        return any(n == part and '(removed)' not in rule for n, rule in same[0].rules())
    old = same[0].section('Old sections')
    return bool(re.search(rf'^[^:\n]*(?<!\d){part}(?!\d)[^:\n]*:', old, re.MULTILINE))


def check_table(adrs: list[Adr], table: list[dict[str, str]], faults: Counter) -> None:
    """Compare adrs.tsv with the ADRs of the old form."""
    rows = {row['number']: row for row in table}
    for adr in adrs:
        row = rows.pop(adr.key, None)
        if adr.new:  # its header says it all
            if row:
                faults['table', adr.key] = 1
        elif row is None or not (
            1 <= words(row['read_when']) <= MAX_READ_WHEN
            and row['theme'] in THEMES
            and row['second_theme'] in {'', *THEMES}
        ):
            faults['table', adr.key] = 1
        elif (row['rule_line'], row['built']) != (adr.rule_line(), adr.built):
            faults['page', adr.key] = 1
    for key in rows:
        faults['table', key] = 1


def check_adr(adr: Adr, by_number: dict[str, list[Adr]], cited: set[str], faults: Counter) -> None:
    """Check what holds in either form."""
    open_status = re.match(r'Proposed', adr.status, re.IGNORECASE) or adr.built == 'no'
    if open_status and adr.number in cited:
        faults['status', adr.key] = 1
    after = re.match(r'(?:Replaced|Superseded) by \D*(\d{4})', adr.status, re.IGNORECASE)
    if after and all(a.built == 'no' for a in by_number.get(after[1], [])):
        faults['not-built', adr.key] = 1
    if (
        re.match(r'Accepted', adr.status, re.IGNORECASE)
        and adr.built == 'no'
        and not re.search(r'^\W*Until built:', adr.text, re.MULTILINE)
    ):
        faults['not-built', adr.key] = 1
    limit = LIMITS['reference' if field(adr.text, 'Kind') == 'reference' else 'rule']
    if words(adr.text) > limit:
        faults['size', adr.key] = words(adr.text)
    addenda = len(ADDENDUM.findall(adr.text))
    if addenda:
        faults['addenda', adr.key] = addenda
    if not adr.new and adr.rule_line() == NO_RULE:
        faults['rule-line', adr.key] = 1


def check_new_form(adr: Adr, faults: Counter, counted: Counter) -> None:
    """Check the header and the rule numbers."""
    for name, pattern in FIELDS.items():
        value = field(adr.text, name)
        if not re.fullmatch(pattern, value):
            faults['header', adr.key] += 1
        if name in {'Binds', 'Check'} and value == 'pending':
            counted['Binds or Check still pending'] += 1
    numbers = [n for n, _ in adr.rules()]
    if numbers != list(range(1, len(numbers) + 1)) or not numbers:
        faults['rule-numbers', adr.key] = 1


def by_task(adrs: list[Adr], table: list[dict[str, str]]) -> str:
    """Write the page: the ADRs by theme, each again under its second one."""
    rows = {row['number']: row for row in table}
    listed: dict[str, list[str]] = {theme: [] for theme in THEMES}
    for adr in adrs:
        row = rows.get(adr.key)
        if adr.new:
            read, rule = field(adr.text, 'Read when'), adr.rule_line()
            themes = [field(adr.text, 'Theme'), field(adr.text, 'Also under')]
        elif row:
            read, rule = row['read_when'], row['rule_line']
            themes = [row['theme'], row['second_theme']]
        else:
            continue
        status = re.match(r'(?:(?:Replaced|Superseded) by \D*\d{4}|\w+)?', adr.status)[0]
        status = re.sub(r'\[|ADR-', '', status) or 'no status'
        status = status[0].upper() + status[1:]
        entry = (
            f'- **[{adr.key}]({adr.name}) {adr.title}** ({status}; built: {adr.built})\n'
            f'    - Read when {read}\n'
            f'    - Rule: {rule}\n'
        )
        for theme in dict.fromkeys(themes):
            if theme in listed:
                listed[theme].append(entry)
    out = PAGE_HEAD
    for theme, entries in listed.items():
        if entries:
            out += f'\n## {theme[0].upper()}{theme[1:]}\n\n' + ''.join(entries)
    return out


def read_table(path: Path, columns: tuple[str, ...]) -> list[dict[str, str]]:
    """Read a tab-separated table, without its first line."""
    if not path.is_file():
        return []
    lines = path.read_text(encoding='utf-8').splitlines()[1:]
    return [
        dict(zip(columns, (*line.split('\t'), *[''] * len(columns)), strict=False))
        for line in lines
        if line
    ]


def write_table(path: Path, columns: tuple[str, ...], rows: list[dict[str, str]]) -> None:
    """Write a tab-separated table with its first line."""
    lines = ['\t'.join(columns), *('\t'.join(row[name] for name in columns) for row in rows)]
    path.write_text('\n'.join(lines) + '\n', encoding='utf-8')


def lines_with_adr(folders: tuple[str, ...]) -> Lines:
    """Collect the lines that say ADR, without the ones this script and the template make up."""
    own = {'tools/checks/adrs.py', *(f'{ADRS}/{n}' for n in ('by-task.md', 'template.md'))}
    lines = []
    for folder in folders:
        for where, inner, names in os.walk(ROOT / folder):
            inner[:] = [name for name in inner if name[0] != '.' and name not in SKIPPED]
            for path in (Path(where, name) for name in names):
                shown = path.relative_to(ROOT).as_posix()
                if (
                    not TEXT_FILE.fullmatch(path.suffix)
                    or not path.is_file()  # a link to nothing
                    or shown in own
                    or shown == f'{ADRS}/adrs.tsv'
                ):
                    continue
                text = path.read_text(encoding='utf-8', errors='replace')
                if 'ADR' in text:
                    lines += [
                        (f'{shown}:{number}', line)
                        for number, line in enumerate(text.splitlines(), 1)
                        if 'ADR' in line
                    ]
    return lines


def compare(faults: dict[tuple[str, str], int], known: dict[tuple[str, str], int]) -> list[str]:
    """List what is not in known-faults.tsv, or no longer true of it."""
    out = []
    for check, key in sorted(faults.keys() | known.keys(), key=lambda k: (CHECKS.index(k[0]), k)):
        now, listed = faults.get((check, key), 0), known.get((check, key), 0)
        if now and not listed:
            out.append(f'{check} {key}: {now}, not listed')
        elif now > listed:
            out.append(f'{check} {key}: {now}, listed with {listed}')
        elif not now:
            out.append(f'{check} {key}: gone, delete its line in known-faults.tsv')
    return out


def say(line: str) -> None:
    """Print a line."""
    sys.stdout.write(line + '\n')


def self_test() -> int:
    """Find one made-up fault per check, and none in sound ADRs."""
    old = (
        '# 0001. Old\n\n- **Status:** Accepted\n- **Implementation:** ✅ Implemented\n'
        '- **Forward constraint (binding on new features):** one reader.\n\n## Decision\n\nRead.\n'
    )
    new = (
        '# 0002. New\n\n- **Status:** Accepted\n- **Built:** yes\n- **Date:** 2026-12-24\n'
        '- **Decided by:** the owner\n- **Kind:** rule\n- **Read when:** you add a reader\n'
        '- **Theme:** plots\n- **Also under:** none\n- **Binds:** core\n- **Check:** pending\n'
        '- **Replaces:** none\n\n## Rule\n\n1. One reader reads a file.\n2. (removed)\n'
        '3. It refuses an unknown word.\n\n## Why\n\nOne place.\n\n'
        '## Old sections\n\n- §4: rule 1\n'
    )
    row = dict(
        zip(COLUMNS, ('0001', 'one reader.', 'you add a reader', 'yes', 'plots', ''), strict=True)
    )
    good = {'0001-old.md': old, '0002-new.md': new}

    def run(
        files: dict[str, str] | None = None,
        cites: str = 'ADR-0001, ADR-0002 rule 3, ADR-0002 §4',
        rows: tuple[dict[str, str], ...] = (row,),
        page: str | None = None,
    ) -> set[str]:
        adrs = load({**good, **(files or {})})
        rows = list(rows)
        page = by_task(adrs, rows) if page is None else page
        return {check for check, _ in find_faults(adrs, [('a.cpp:1', cites)], [], rows, page)[0]}

    def changed(text: str, before: str, after: str) -> str:
        if before not in text:
            raise ValueError(before)
        return text.replace(before, after)

    unbuilt = changed(new, 'Built:** yes', 'Built:** no')
    bad = {
        'numbers': run({'0001-twice.md': old}),
        'status': run({'0001-old.md': changed(old, 'Accepted', 'Proposed')}),
        'not-built': run({'0002-new.md': unbuilt}, cites=''),
        'double': run({'0001-twice.md': old}),
        'size': run({'0001-old.md': old + 'word ' * 1200}),
        'addenda': run({'0001-old.md': old + '\n**Amended 2026-12-24:** two readers.\n'}),
        'header': run({'0002-new.md': changed(new, '- **Binds:** core\n', '')}),
        'rule-numbers': run({'0002-new.md': changed(new, '2. (removed)\n', '')}),
        'references': run(cites='ADR-0003'),
        'table': run(rows=()),
        'rule-line': run({
            '0001-old.md': changed(old, '## Decision', '## Text').replace('Forward', 'Old')
        }),
        'page': run(page='old'),
    }
    template = (ROOT / ADRS / 'template.md').read_text(encoding='utf-8')
    example = re.search(r'```markdown\n(.*?)```', template, re.DOTALL)
    problems = [
        f'{check}: a made-up fault is not found' for check in CHECKS if check not in bad[check]
    ]
    more = {
        'a sound pair': (run(), set()),
        "the template's example": (
            run({'0170-one.md': example[1]}) if example else 'none',
            set(),
        ),
        'a replaced ADR whose successor is not built': (
            run(
                {
                    '0001-old.md': changed(old, 'Accepted', 'Superseded by 0002'),
                    '0002-new.md': changed(unbuilt, '\n## Rule', '\nUntil built: 0001\n\n## Rule'),
                },
                cites='',
            ),
            {'not-built'},
        ),
        'a removed rule': (run(cites='ADR-0002 rule 2'), {'references'}),
        'an unknown old section': (run(cites='ADR-0002 §5'), {'references'}),
        f'an ADR of {OTHER}': (run(cites=f'{OTHER} ADR-0009'), set()),
        'a double with its name': (
            run({'0001-twice.md': old.replace('Old', 'Twice')}, cites='ADR-0001 "Twice"'),
            {'numbers', 'table'},
        ),
    }
    problems += [f'{name}: {sorted(got)}' for name, (got, want) in more.items() if got != want]
    listed = {('size', '0001'): 1300, ('status', '0002'): 1}
    grown_new_and_gone = compare({('size', '0001'): 1301, ('page', '0001'): 1}, listed)
    if len(grown_new_and_gone) != len({*listed, 'new'}):
        problems.append('gate: a grown, a new and a gone fault are not all refused')
    twice = load({**good, '0001-twice.md': old})
    two = [('a.cpp:7', 'ADR-0002'), ('a.cpp:9', 'ADR-0001, ADR-0001 "Old", ADR-0003')]
    if cited_at('0001', twice, two, []) != ['a.cpp:9: double'] * 2 or cited_at(
        '0003', twice, two, []
    ) != ['a.cpp:9: references']:
        problems.append('lines: the place of a citation is wrong')
    if compare({('size', '0001'): 1299, ('status', '0002'): 1}, listed):
        problems.append('gate: a listed fault that shrank is refused')
    say('\n'.join(problems) or f'adrs self-test: {len(CHECKS)} checks each find their fault')
    return 1 if problems else 0


def load_folder() -> list[Adr]:
    """Read the ADRs of the repository."""
    return load({
        path.name: path.read_text(encoding='utf-8', errors='replace')
        for path in (ROOT / ADRS).glob('[0-9]*.md')
        if path.is_file()
    })


def show_lines(numbers: list[str]) -> int:
    """Print where the double and broken citations of the given numbers stand."""
    adrs, source, docs = load_folder(), lines_with_adr(SOURCE), lines_with_adr(('docs',))
    for number in numbers:
        places = cited_at(number, adrs, source, docs)
        say('\n'.join(places) or f'adrs: every citation of {number} finds its ADR')
    return 0


def main() -> int:
    """Report, write or test."""
    options = sys.argv[1:]
    if options[:1] == ['--lines'] and options[1:]:
        return show_lines(options[1:])
    if set(options) - {'--gate', '--write', '--write-faults', '--self-test'}:
        sys.stderr.write(__doc__)
        return 2
    if '--self-test' in options:
        return self_test()
    folder = ROOT / ADRS
    adrs = load_folder()
    table = read_table(folder / 'adrs.tsv', COLUMNS)
    page = folder / 'by-task.md'
    if '--write' in options:
        by_key = {adr.key: adr for adr in adrs}
        for row in table:
            adr = by_key.get(row['number'])
            if adr:
                row['rule_line'], row['built'] = adr.rule_line(), adr.built
        write_table(folder / 'adrs.tsv', COLUMNS, table)
        page.write_text(by_task(adrs, table), encoding='utf-8')
    faults, counted = find_faults(
        adrs,
        lines_with_adr(SOURCE),
        lines_with_adr(('docs',)),
        table,
        page.read_text(encoding='utf-8') if page.is_file() else '',
    )
    names = ('check', 'number', 'value')
    if '--write-faults' in options:
        order = sorted(faults, key=lambda k: (CHECKS.index(k[0]), k))
        write_table(
            folder / 'known-faults.tsv',
            names,
            [dict(zip(names, (*key, str(faults[key])), strict=True)) for key in order],
        )
    known = {
        (row['check'], row['number']): int(row['value'])
        for row in read_table(folder / 'known-faults.tsv', names)
        if row['check'] in CHECKS and row['value'].isdecimal()
    }
    for check in CHECKS:
        keys = [key for name, key in faults if name == check]
        total = (
            f', {sum(faults["double", key] for key in keys)} citations'
            if check == 'double'
            else ''
        )
        say(f'adrs: {check}: {len(keys)}{total}')
    for name, count in counted.items():
        say(f'adrs: {count} {name}')
    new = compare(faults, known)
    say('\n'.join(f'adrs: {line}' for line in new) or 'adrs: nothing beyond known-faults.tsv')
    return 1 if new and '--gate' in options else 0


if __name__ == '__main__':
    sys.exit(main())
