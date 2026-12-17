#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Check the lesson records and write each lesson's App, Python and CLI pages from its record.

    python tools/docs/lesson_pages.py --check           # check the records and sections
    python tools/docs/lesson_pages.py OUTPUT            # write OUTPUT/<interface>/<id>.md
    python tools/docs/lesson_pages.py --words           # each lesson's App page words
    python tools/docs/lesson_pages.py --plan ID OUT.js  # a lesson's App plan
    python tools/docs/lesson_pages.py --notebooks OUT   # OUT/<id>.py, percent-format notebooks
    python tools/docs/lesson_pages.py --builtin         # write app/tutorials/lessons/<id>.json

The records are `docs/user/lessons/records/<id>.yml`, the order `docs/user/lessons/sections.yml`
(edi ADR-0119). The three pages of a lesson have the same headings and step anchors; a step an
interface does not support is marked on that interface's page. The App plan holds the steps whose
record gives App actions, in order, as the fast replay runs them (ADR-0060).
"""

from __future__ import annotations

import argparse
import json
import re
import sys
import zipfile
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[2]
LESSONS = ROOT / 'docs/user/lessons'
# A lesson whose record gives in-app callouts runs as a built-in tutorial from these steps
# (ADR-0082).
BUILTIN = ROOT / 'app/tutorials/lessons'
INTERFACES = {'app': 'App', 'python': 'Python', 'cli': 'Command line'}
REQUIRED = (
    'id',
    'section',
    'title',
    'level',
    'minutes',
    'prerequisites',
    'interfaces',
    'learn',
    'start',
    'steps',
)


class RecordError(ValueError):
    """A record or the sections file that breaks the format."""


def load(lessons: Path = LESSONS) -> tuple[list[dict], dict[str, dict]]:
    sections = yaml.safe_load((lessons / 'sections.yml').read_text(encoding='utf-8'))['sections']
    records = {}
    for path in sorted((lessons / 'records').glob('*.yml')):
        record = yaml.safe_load(path.read_text(encoding='utf-8'))
        if not isinstance(record, dict) or str(record.get('id')) != path.stem:
            raise RecordError(f'{path.name}: its id is not its file name')
        records[path.stem] = record
    return sections, records


def check_steps(where: str, record: dict) -> list[str]:
    """The steps' ids, actions and interfaces."""
    problems = []
    for number, step in enumerate(record['steps'], start=1):
        if step.get('id') != f'step-{number:02d}':
            problems.append(f'{where}: step {number} has id {step.get("id")!r}')
        if not step.get('action'):
            problems.append(f'{where}: {step.get("id")} has no action')
        if set(step.get('interfaces', [])) - set(record['interfaces']):
            problems.append(f'{where}: {step.get("id")} names an interface the lesson lacks')
        # A step offered in Python has its code.
        offered = 'python' in step.get('interfaces', record['interfaces'])
        if offered and not step.get('python'):
            problems.append(f'{where}: {step.get("id")} is offered in Python but has no code')
        for card in step.get('callouts', []):
            pin = f'{where}: {step["id"]} {card["title"]}'
            if not isinstance(card.get('target', ''), str):
                problems.append(f'{pin}: target must be an object name or an empty string')
            if 'expectChi2' in card:
                result = card['expectChi2']
                if type(result) not in {int, float} or not 0 <= result <= sys.float_info.max:
                    problems.append(f'{pin}: expectChi2 must be a nonnegative finite number')
            if 'expectPattern' in card:
                pattern = card['expectPattern']
                if (
                    not isinstance(pattern, dict)
                    or pattern.keys() != {'points', 'peakAngle', 'peakIntensity'}
                    or type(pattern['points']) is not int
                    or not 0 < pattern['points'] <= 2**31 - 1
                    or any(
                        type(pattern[key]) not in {int, float}
                        or not 0 <= pattern[key] <= sys.float_info.max
                        for key in ('peakAngle', 'peakIntensity')
                    )
                ):
                    problems.append(f'{pin}: expectPattern needs a count, angle and intensity')
    return problems


def check_record(lesson: str, record: dict, sections: list[dict], records: dict) -> list[str]:
    """One record against the format, its section and the lessons it names."""
    where = f'{lesson}.yml'
    missing = [key for key in REQUIRED if key not in record]
    if missing:
        return [f'{where}: no {", ".join(missing)}']
    problems = []
    section = next((s for s in sections if lesson in [str(i) for i in s['lessons']]), None)
    if section is None:
        problems.append(f'{where}: no section lists it')
    elif section['id'] != record['section']:
        problems.append(f'{where}: section {record["section"]}, listed in {section["id"]}')
    named = [*record['prerequisites'], *([record['next']] if record.get('next') else [])]
    problems.extend(
        f'{where}: names lesson {other}, which has no record'
        for other in named
        if str(other) not in records
    )
    needs_assistant = record.get('requires_assistant', False)
    if not isinstance(needs_assistant, bool):
        problems.append(f'{where}: requires_assistant must be true or false')
    elif needs_assistant and 'app' not in record['interfaces']:
        problems.append(f'{where}: an assistant lesson needs the App interface')
    if 'cli_verify' in record:
        verifier = record['cli_verify']
        if (
            'cli' not in record['interfaces']
            or not isinstance(verifier, str)
            or not verifier.strip()
        ):
            problems.append(
                f'{where}: cli_verify needs shell commands and the Command line interface'
            )
    unknown = set(record['interfaces']) - set(INTERFACES)
    if unknown:
        problems.append(f'{where}: unknown interfaces {sorted(unknown)}')
    problems.extend(check_steps(where, record))
    problems.extend(check_purpose(where, record))
    problems.extend(check_tags(where, record))
    problems.extend(check_summary(where, record))
    if not record['start'].get('cases') and not record['start'].get('note'):
        problems.append(f'{where}: no starting state')
    return problems


def check(sections: list[dict], records: dict[str, dict]) -> list[str]:
    """Every way the records break the format, empty when they keep it."""
    problems = []
    listed = [str(lesson) for section in sections for lesson in section['lessons']]
    if len(listed) != len(set(listed)):
        problems.append('sections.yml lists a lesson twice')
    problems.extend(
        f'sections.yml lists {i}, which has no record' for i in listed if i not in records
    )
    for lesson, record in records.items():
        problems.extend(check_record(lesson, record, sections, records))
    if not problems:
        import lesson_execution  # noqa: PLC0415 - only validation needs the execution inventory

        problems.extend(lesson_execution.check(records))
    return problems


def lesson_title(record: dict) -> str:
    """A lesson's number and title as every interface writes it: "3.3. Your first fit"."""
    return f'{record["id"]}. {record["title"]}'


def step_text(step: dict) -> str:
    """A step's action, then its one-sentence explanation where it has one."""
    return f'{step["action"]} {step["explain"]}' if step.get('explain') else step['action']


def cli_lines(commands: str) -> list[str]:
    """A step's shell commands, indented to sit inside its list item."""
    return [f'    {line}'.rstrip() for line in commands.rstrip().splitlines()]


def link(other: dict, interface: str) -> str:
    """A link to another lesson in this interface, else to its App page."""
    if interface in other['interfaces']:
        return f'[{lesson_title(other)}](../{interface}/{other["id"]}.md)'
    return f'[{lesson_title(other)}](../app/{other["id"]}.md) (App only)'


def next_for(record: dict, interface: str, records: dict[str, dict]) -> dict | None:
    """Follow the lesson sequence until the learner's interface is available again."""
    seen = {str(record['id'])}
    target = record.get('next')
    while target and str(target) not in seen:
        seen.add(str(target))
        candidate = records[str(target)]
        if interface in candidate['interfaces']:
            return candidate
        target = candidate.get('next')
    return None


def starting_state(record: dict) -> list[str]:
    """The starting conditions and complete case input list."""
    lines = ['## Starting state', '']
    if record['start'].get('note'):
        lines += [record['start']['note'], '']
    for case in record['start'].get('cases', []):
        lines += [f'- Case `{case["case"]}`: ' + ', '.join(f'`{f}`' for f in case['files'])]
    return lines


def prepare_start(record: dict, destination: Path) -> Path | None:
    """Extract the published saved starting project into an isolated replay folder."""
    if not (name := record['start'].get('prepared')):
        return None
    if not re.fullmatch(r'[a-z0-9_]+', name):
        raise RecordError(f'invalid prepared project name {name!r}')
    archive = ROOT / 'website/surfaces/docs/assets/lessons' / f'{name}.zip'
    with zipfile.ZipFile(archive) as prepared:
        members = [Path(member) for member in prepared.namelist()]
        if any(member.parts[:1] != (name,) or '..' in member.parts for member in members):
            raise RecordError(f'{archive.name}: unexpected file outside {name}/')
        prepared.extractall(destination)
    return destination / name


def notebook_link(other: dict, interface: str, label: str = '') -> str:
    """A published lesson link that also works in a standalone notebook download."""
    surface = {'app': 'application', 'python': 'python', 'cli': 'cli'}
    destination = interface if interface in other['interfaces'] else 'app'
    url = f'https://easydiffraction.org/{surface[destination]}/tutorials/lessons/{other["id"]}/'
    return f'[{label or lesson_title(other)}]({url})'


def page(record: dict, interface: str, records: dict[str, dict]) -> str:
    """One interface's page of a lesson: the headings and step anchors every interface shares."""
    lines = [f'# {lesson_title(record)}', '']
    others = ' · '.join(
        f'[{INTERFACES[name]}](../{name}/{record["id"]}.md)'
        for name in record['interfaces']
        if name != interface
    )
    lines += [
        f'**Level** {record["level"]} · **Interfaces** '
        + ', '.join(INTERFACES[name] for name in record['interfaces'])
        + (f' · Also as: {others}' if others else ''),
        '',
    ]
    if record.get('interfaces_note'):
        lines += [record['interfaces_note'], '']
    if record['prerequisites']:
        before = ', '.join(link(records[str(p)], interface) for p in record['prerequisites'])
        lines += [f'**Before this** {before}', '']
    lines += ['## What you will learn', ''] + [f'- {item}' for item in record['learn']] + ['']
    lines += [*starting_state(record), '', '## Steps', '']
    for number, step in enumerate(record['steps'], start=1):
        text = step_text(step)
        if interface not in step.get('interfaces', record['interfaces']):
            text += f' *Not available in the {INTERFACES[interface]} version.*'
        lines.append(f'{number}. <a id="{step["id"]}"></a>{text}')
        if interface == 'app' and (callouts := step.get('callouts')):
            instructions = [
                '    - ' + card['text'].replace('\n', '\n      ')
                for card in callouts
                if card['text'] != text
            ]
            if instructions:
                lines += ['', *instructions, '']
        if interface == 'cli' and step.get('cli'):
            lines += ['', '    ```bash', *cli_lines(step['cli']), '    ```', '']
    lines += ['']
    if record.get('results'):
        lines += ['## Result', ''] + [f'- {item}' for item in record['results']] + ['']
    if interface == 'cli' and (verifier := record.get('cli_verify')):
        lines += ['Verify the saved result.', '', '```bash', verifier.rstrip(), '```', '']
    if nxt := next_for(record, interface, records):
        lines += [
            '## Next',
            '',
            link(nxt, interface),
            '',
        ]
    return '\n'.join(lines)


def notebook(record: dict, records: dict[str, dict] | None = None) -> str:
    """A lesson's notebook in the percent format: the page's frame and steps, each one's code."""
    if records is None:
        _, records = load()

    def markdown(lines: list[str]) -> list[str]:
        return ['# %% [markdown]', *[f'# {line}'.rstrip() for line in lines], '']

    out = [f'"""{lesson_title(record)}."""']
    head = [f'# {lesson_title(record)}', '']
    head += [f'Level {record["level"]}.', '']
    others = [name for name in record['interfaces'] if name != 'python']
    if others:
        available = ' · '.join(notebook_link(record, name, INTERFACES[name]) for name in others)
        head += [f'Other interfaces: {available}', '']
    if record['prerequisites']:
        before = ', '.join(
            notebook_link(records[str(p)], 'python') for p in record['prerequisites']
        )
        head += [f'**Before this** {before}', '']
    head += ['## What you will learn', '', *[f'- {item}' for item in record['learn']]]
    out += markdown(head)
    out += markdown(starting_state(record))
    out += markdown(['## Steps'])
    out += ['# %%', 'import easydiffraction as edi', '']
    for number, step in enumerate(record['steps'], start=1):
        text = f'<a id="{step["id"]}"></a>{number}. {step_text(step)}'
        if 'python' not in step.get('interfaces', record['interfaces']):
            text += ' *Not available in the Python version.*'
        out += markdown([text])
        if step.get('python'):
            out += ['# %%', step['python'], '']
    if record.get('results'):
        out += markdown(['## Result', '', *[f'- {item}' for item in record['results']]])
    if nxt := next_for(record, 'python', records):
        out += markdown(['## Next', '', notebook_link(nxt, 'python')])
    return '\n'.join(out)


def builtin_steps(record: dict) -> str:
    """A lesson's built-in tutorial steps: its callouts in order, as the tour's file holds them."""
    steps = []
    for step in record['steps']:
        for card in step.get('callouts', []):
            exported = dict(card)
            exported.setdefault('target', '')
            steps.append(exported)
    return (
        json.dumps({'pages': [{'page': 'project', 'steps': steps}]}, indent=2, ensure_ascii=False)
        + '\n'
    )


TIMING = ROOT / 'docs/user/lessons/timing.tsv'


def minutes_by_id(path: Path = TIMING) -> dict[str, int]:
    """Each lesson's and tour's estimated minutes (tools/docs/lesson_estimates.py)."""
    out = {}
    if not path.is_file():
        return out
    for line in path.read_text(encoding='utf-8').splitlines():
        if line.startswith(('#', 'id\t')):
            continue
        parts = line.split('\t')
        out[parts[0]] = int(parts[9])
    return out


def calibrated() -> bool:
    """Whether the estimated minutes are calibrated against measured runs, so shown to learners."""
    if str(Path(__file__).parent) not in sys.path:
        sys.path.insert(0, str(Path(__file__).parent))
    import lesson_estimates  # noqa: PLC0415 - it imports this module, so imported when asked for

    return lesson_estimates.CALIBRATED


def time_tag(minutes: int | None) -> list[str]:
    """The tag the Tutorials list shows beside Lesson or Tour, "≈ 12 min"; none uncalibrated."""
    return [] if minutes is None or not calibrated() else [f'time:≈ {minutes} min']


TAGS = ROOT / 'app/examples/tags.json'
# The facet that says what a lesson is for. A lesson takes it from its record's `purpose`, by what
# it teaches, never from its start cases: opening and saving a fitted example is not fitting.
PURPOSE = 'purpose'
FITTING_MODE = 'fittingMode'


def lesson_tags(record: dict) -> list[str]:
    """The tag Lesson, its purpose, then its own tags: what it teaches, never its start case."""
    facets = json.loads(TAGS.read_text(encoding='utf-8'))['tags']
    purpose = record.get(PURPOSE) or []
    own = record.get('tags') or {}
    tags = ['tutorial:Lesson', *time_tag(minutes_by_id().get(record['id']))]
    for facet in facets:
        values = purpose if facet == PURPOSE else own.get(facet, [])
        for value in values:
            if value and f'{facet}:{value}' not in tags:
                tags.append(f'{facet}:{value}')
    return tags


def check_summary(where: str, record: dict) -> list[str]:
    """A lesson's one-line summary for the Tutorials list: short imperative clauses, no full stop.

    Its width at the list's width is checked in the app, with its own font
    (tests/fixtures/app_cases/tst_tutorials_one_line.qml).
    """
    summary = record.get('summary')
    if not isinstance(summary, str) or not summary.strip():
        return [f'{where}: no summary (one line for the Tutorials list)']
    if summary.endswith('.') or '(' in summary:
        return [f'{where}: summary ends with a full stop or has a parenthesis']
    return []


def check_tags(where: str, record: dict) -> list[str]:
    """A lesson's own `tags`: each facet one of the catalogue's, each value from its vocabulary."""
    facets = json.loads(TAGS.read_text(encoding='utf-8'))['tags']
    own = record.get('tags')
    if not isinstance(own, dict):
        return [f'{where}: no tags (a map of facet to values, from what the lesson teaches)']
    problems = []
    # A fitting lesson names how it fits, so every Fitting entry of the list carries its mode.
    if 'fitting' in (record.get(PURPOSE) or []) and not own.get(FITTING_MODE):
        problems.append(f'{where}: a Fitting lesson without its fittingMode tag')
    for facet, values in own.items():
        if facet == PURPOSE or facet not in facets:
            problems.append(f'{where}: tags has facet {facet!r}, not a descriptive one')
            continue
        vocabulary = facets[facet].get('values', facets[facet])
        problems += [
            f'{where}: tag {facet}:{value} is not in its vocabulary'
            for value in values
            if value not in vocabulary
        ]
    return problems


def check_purpose(where: str, record: dict) -> list[str]:
    """A record's `purpose`: a list of the purpose facet's values, empty for neither."""
    # The examples say `refinement` for the same thing (ADR-0031); a lesson says `fitting`.
    allowed = [
        value
        for value in json.loads(TAGS.read_text(encoding='utf-8'))['tags'][PURPOSE]
        if value != 'refinement'
    ]
    purpose = record.get(PURPOSE)
    if not isinstance(purpose, list):
        return [f'{where}: no purpose list (values {", ".join(allowed)}, or [] for neither)']
    return [
        f'{where}: purpose {value!r} is not one of {", ".join(allowed)}'
        for value in purpose
        if value not in allowed
    ]


def builtin_entries() -> list[dict]:
    """The in-app list's entries of the lessons that run in the app, in the path's order."""
    sections, records = load()
    entries = []
    for section in sections:
        for lesson in map(str, section['lessons']):
            record = records[lesson]
            if not any(step.get('callouts') for step in record['steps']):
                continue
            entries.append({
                'id': f'lesson-{lesson}',
                'title': lesson_title(record),
                'description': record['summary'],
                'project': 'temporary',
                'start': 'aside',
                'completion': ['keep', 'discard'],
                'stop': 'restore-user-project',
                'tour': f'lessons/{lesson}.json',
                'tags': lesson_tags(record),
                **({'requiresAssistant': True} if record.get('requires_assistant') else {}),
            })
    return entries


def reason_kinds() -> set[str]:
    """The check kinds the tutorial card can say a reason for (waitReason in TutorialPanel.qml)."""
    source = (ROOT / 'app/qml/Components/TutorialPanel.qml').read_text(encoding='utf-8')
    body = source[source.index('function waitReason') :]
    body = body[: body.index('default:')]
    return set(re.findall(r'case "([a-z0-9-]+)":', body))


def check_reasons(records: dict[str, dict]) -> list[str]:
    """Every card check a lesson uses has its own Next reason, never the generic one."""
    known = reason_kinds()
    problems = []
    for lesson, record in records.items():
        for step in record['steps']:
            for callout in step.get('callouts', []):
                for part in filter(None, (callout.get('check') or '').split(';')):
                    kind = part.strip().split(':', 1)[0]
                    if kind not in known:
                        problems.append(f'{lesson} {step["id"]}: check {kind} has no Next reason')
    return problems


INDEX = LESSONS / 'index.md'


def lessons_index(sections: list[dict], records: dict[str, dict]) -> str:
    """The docs lesson table: each section's lessons, their level and, calibrated, their time."""
    # The times show once they are calibrated against measured runs (lesson_estimates.CALIBRATED).
    minutes = minutes_by_id() if calibrated() else None
    intro = (
        'The learning path, section by section. Each lesson also runs in the app, from '
        '**Home → Tutorials**.'
    )
    if minutes is not None:
        intro += ' The time is an estimate for working through it in the app.'
    lines = ['# Lessons', '', intro, '']
    for section in sections:
        lines += [f'## {section["id"]}. {section["title"]}', '']
        if minutes is None:
            lines += ['| Lesson | Level |', '| --- | --- |']
        else:
            lines += ['| Lesson | Level | Time |', '| --- | --- | --- |']
        for lesson in map(str, section['lessons']):
            record = records[lesson]
            row = f'| {lesson_title(record)} | {record["level"]} |'
            if minutes is not None:
                row += f' {f"≈ {minutes[lesson]} min" if lesson in minutes else ""} |'
            lines.append(row)
        lines.append('')
    return '\n'.join(lines)


def check_builtins(records: dict[str, dict]) -> list[str]:
    """Every lesson with callouts has its steps file, written from its record, never by hand."""
    problems = []
    for lesson, record in records.items():
        if not any(step.get('callouts') for step in record['steps']):
            continue
        path = BUILTIN / f'{lesson}.json'
        if not path.is_file() or path.read_text(encoding='utf-8') != builtin_steps(record):
            problems.append(f'{path.relative_to(ROOT)} differs from its record; run --builtin')
    return problems


def words(text: str) -> int:
    """The words a learner reads: the page without anchors, link targets and Markdown marks."""
    text = re.sub(r'<a id="[^"]*"></a>', '', text)
    text = re.sub(r'\]\([^)]*\)', ']', text)
    return len(re.findall(r"[A-Za-z0-9][A-Za-z0-9'\u2019.,_/-]*", text))


def app_plan(record: dict, prepared: Path | None = None) -> str:
    """The schema 2 plan of a lesson's replayable App steps (ADR-0060), one shot per step."""
    cases = record['start'].get('cases', [])
    example = cases[0]['case'] if cases else ''
    shots = [
        {
            'id': step['id'],
            'page': step.get('page', 'project'),
            'description': step_text(step),
            'actions': [
                f'open-project:{prepared}'
                if prepared is not None and action == f'open-project:{prepared.name}'
                else action
                for action in step['app']
            ],
            'highlights': [],
            'sidebar': '',
            'capture': False,
        }
        for step in record['steps']
        if step.get('app')
    ]
    # A lesson that opens its example from Project > Examples, as a learner does, is a tutorial
    # plan; one that opens the bundled project directly is a reference plan (ADR-0060).
    actions = [action for step in record['steps'] for action in step.get('app', [])]
    opens = any(action.startswith('examples.open.') for action in actions)
    workflow = 'tutorial' if opens else 'reference'
    return (
        f'// The App plan of lesson {record["id"]}, written from its record (lesson_pages.py).\n'
        f'({{schema: 2, workflow: "{workflow}", example: {json.dumps(example)}, '
        f'build: function (capture) {{ return {json.dumps(shots, indent=1)}; }}}})\n'
    )


def write_notebooks(
    records: dict[str, dict], folder: Path, selected: list[str] | None = None
) -> None:
    """Every lesson with Python code has a notebook; a record with none yet has no notebook."""
    for lesson in selected or records:
        record = records[lesson]
        if any(step.get('python') for step in record['steps']):
            path = folder / f'lesson-{record["id"]}.py'
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(notebook(record, records), encoding='utf-8')


def write_builtins(records: dict[str, dict]) -> None:
    for lesson, record in records.items():
        if any(step.get('callouts') for step in record['steps']):
            BUILTIN.mkdir(parents=True, exist_ok=True)
            (BUILTIN / f'{lesson}.json').write_text(builtin_steps(record), encoding='utf-8')


def write_pages(records: dict[str, dict], folder: Path) -> None:
    for record in records.values():
        for interface in record['interfaces']:
            path = folder / interface / f'{record["id"]}.md'
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(page(record, interface, records), encoding='utf-8')


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('output', nargs='?', type=Path)
    parser.add_argument('--check', action='store_true')
    parser.add_argument('--words', action='store_true')
    parser.add_argument('--plan', nargs=2, metavar=('ID', 'OUT'))
    parser.add_argument('--notebooks', type=Path)
    parser.add_argument('--builtin', action='store_true')
    args = parser.parse_args(argv)
    try:
        sections, records = load()
    except (OSError, KeyError, yaml.YAMLError, RecordError) as error:
        print(f'lesson_pages: {error}', file=sys.stderr)
        return 1
    if args.builtin:
        write_builtins(records)
        INDEX.write_text(lessons_index(sections, records), encoding='utf-8')
    problems = check(sections, records) + check_builtins(records) + check_reasons(records)
    if not INDEX.is_file() or INDEX.read_text(encoding='utf-8') != lessons_index(
        sections, records
    ):
        problems.append(f'{INDEX.relative_to(ROOT)} differs from the records; run --builtin')
    for problem in problems:
        print(f'lesson_pages: {problem}', file=sys.stderr)
    if problems:
        return 1
    if args.words:
        for section in sections:
            for lesson in section['lessons']:
                print(f'{lesson}\t{words(page(records[str(lesson)], "app", records))}')
    if args.plan:
        lesson, out = args.plan
        Path(out).write_text(app_plan(records[lesson]), encoding='utf-8')
    if args.notebooks:
        write_notebooks(records, args.notebooks)
    if args.output:
        write_pages(records, args.output)
    if args.check and not (args.words or args.plan or args.output):
        print(f'lesson_pages: {len(records)} records in {len(sections)} sections')
    return 0


if __name__ == '__main__':
    sys.exit(main())
