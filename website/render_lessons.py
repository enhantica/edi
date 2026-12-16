#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Write the learning path's lessons into the site (edi ADR-0119), under each Tutorials menu.

The App and Command line pages come from the records (tools/docs/lesson_pages.py). The Python
page is the lesson's notebook, run by `pixi run lessons-run` into build/lessons and rendered as
the case notebooks are, with its download beside it; a notebook not run shows its code under a
note, and the published site refuses one. Pages and downloads are build outputs (.gitignore).
"""

from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

# The case notebooks' own page writer and its report views, so a lesson reads as a case does.
from edi_highlight import looks_like_cif
from render_experiments import replace
from render_notebook_pages import NOT_RUN, SKIPPED, colab_url, page
from render_notebook_pages import _Views as Views  # noqa: PLC2701 - same site, same rules

ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / 'website/surfaces/docs'
sys.path.insert(0, str(ROOT / 'tools/docs'))
import lesson_pages as lp  # noqa: E402 - tools/docs is put on the path above
from app_builtin_tutorials import BUILT_INS  # noqa: E402 - same roster as the App catalogue

# A record's interface and the site's folder for it.
FOLDERS = {'app': 'application', 'python': 'python', 'cli': 'cli'}
HEREDOC = re.compile(r"^cat (>>|>) (\S+) <<'?(\w+)'?$")
PYTHON_CLI = re.compile(r'^([ \t]*)python -m edi(?=[ \t]|$)')
# The Tutorials pages that list the lessons, by site folder, with the interface each links to
# (None: the user guide's page, which links every interface's page of a lesson).
LISTS = {'user-guide': None, 'application': 'app', 'python': 'python', 'cli': 'cli'}
INTRO = (
    'The lessons in order, section by section. Each builds on the ones before it; the app runs '
    'the same lessons from **Home → Tutorials**.\n'
)


def _relinked(text: str) -> str:
    """A record page's links to other lessons (`../app/3.1.md`) as links between site folders."""
    return re.sub(
        r'\]\(\.\./(app|python|cli)/([0-9.]+)\.md',
        lambda m: f'](../../../{FOLDERS[m[1]]}/tutorials/lessons/{m[2]}.md',
        text,
    )


def _bash(out: list[str], lines: list[str], indent: str, *, tabbed: bool = False) -> None:
    prefix = '    ' if tabbed else ''
    out.extend([
        f'{indent}{prefix}```bash',
        *(prefix + line for line in lines),
        f'{indent}{prefix}```',
        '',
    ])


def _flush(out: list[str], block: list[str], indent: str) -> None:
    """Keep shell context together and offer the standalone command where the block can run."""
    shown = [line for line in block if line.strip()]
    commands = [line[match.end() :].strip() for line in block if (match := PYTHON_CLI.match(line))]
    if shown and all(line.strip().startswith('#') for line in shown):
        out.extend([indent + ' '.join(line.strip().lstrip('#').strip() for line in shown), ''])
    elif commands:
        unsupported = {
            command.split()[0]
            for command in commands
            if command and command.split()[0] not in {'--help', '-h', 'fit'}
        }
        if any(command.startswith('fit ') for command in commands) and any(
            re.search(r'(?<![\w-])--stream\b', line)
            for line in block
            if not line.lstrip().startswith('#')
        ):
            unsupported.add('fit --stream')
        out.extend([f'{indent}=== "Standalone executable"', ''])
        if unsupported:
            names = ', '.join(f'`{name}`' for name in sorted(unsupported))
            message = f'The standalone executable has no equivalent for {names}. '
            message += 'Use the Python package.'
            out.extend([f'{indent}    {message}', ''])
        else:
            _bash(out, [PYTHON_CLI.sub(r'\1edi', line) for line in block], indent, tabbed=True)
        out.extend([f'{indent}=== "Python package"', ''])
        _bash(out, block, indent, tabbed=True)
    elif shown:
        _bash(out, block, indent)
    block.clear()


def _heredocs_as_files(text: str) -> str:
    """A command line page's bash blocks with each heredoc shown as the file it writes.

    As the case pages show a file (`Write project.edi ...`, then its text): the site colours every
    Edi block as the app's Text view does, which a heredoc inside a bash block would not get.
    """
    out: list[str] = []
    lines = text.split('\n')
    i = 0
    while i < len(lines):
        opening = re.match(r'^(\s*)```bash$', lines[i])
        if not opening:
            out.append(lines[i])
            i += 1
            continue
        indent = opening[1]
        block: list[str] = []
        i += 1
        while i < len(lines) and lines[i] != f'{indent}```':
            heredoc = HEREDOC.match(lines[i][len(indent) :])
            if heredoc is None:
                block.append(lines[i])
                i += 1
                continue
            _flush(out, block, indent)
            verb = 'Append to' if heredoc[1] == '>>' else 'Write'
            body = []
            i += 1
            while i < len(lines) and lines[i][len(indent) :] != heredoc[3]:
                body.append(lines[i])
                i += 1
            i += 1  # the terminator
            while body and not body[0].strip():
                body.pop(0)
            while body and not body[-1].strip():
                body.pop()
            out.extend([f'{indent}{verb} `{heredoc[2]}`:', '', f'{indent}```edi', *body])
            out.extend([f'{indent}```', ''])
        _flush(out, block, indent)
        i += 1  # the closing fence
    return '\n'.join(out)


def _cif_outputs_as_edi(text: str) -> str:
    """A notebook page's printed outputs that are project text (rows of a .edi file) fenced as edi.

    The lessons print saved files to check them, and the site colours every CIF or Edi block as
    the app's Text view does.
    """

    def fence(match: re.Match) -> str:
        if not looks_like_cif(match[3]):
            return match[0]
        return f'{match[1]}edi\n{match[3]}{match[1]}'

    return re.sub(r'(?m)^(`{3,})(text)?\n(.*?)^\1$', fence, text, flags=re.DOTALL)


def _published_wheel(source: Path, notebook: dict) -> None:
    """Reject source or candidate proof when the public site publishes the lesson."""
    if os.environ.get('EDI_REQUIRE_RELEASED_LESSONS') != '1':
        return
    receipt = source.parent / 'wheel-run.json'
    if not receipt.is_file():
        raise SystemExit('Published lesson notebooks need the released-wheel run receipt')
    run = json.loads(receipt.read_text(encoding='utf-8'))
    lessons = run.pop('lessons', [])
    head = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
    if (
        run.get('mode') != 'released-wheel'
        or run.get('lesson_commit') != head
        or source.stem not in lessons
        or notebook['metadata'].get('edi_execution') != run
    ):
        raise SystemExit(f'{source}: no matching released-wheel result')


def _python_page(
    record: dict,
    records: dict,
    notebooks: Path,
    *,
    require_outputs: bool,
    base_url: str | None = None,
) -> str:
    source = notebooks / f'lesson-{record["id"]}.ipynb'
    title = lp.lesson_title(record)
    if not source.is_file():
        if require_outputs or os.environ.get('EDI_REQUIRE_RELEASED_LESSONS') == '1':
            raise SystemExit(f'{source} is missing: run `pixi run lessons-run` first')
        # No notebook written: the record's page, under the note a notebook not run gets.
        text = _relinked(lp.page(record, 'python', records))
        heading = text.split('\n', 1)[0] + '\n'
        return text.replace(heading, heading + '\n' + NOT_RUN, 1)
    notebook = json.loads(source.read_text(encoding='utf-8'))
    _published_wheel(source, notebook)
    run = any(cell.get('outputs') for cell in notebook['cells'])
    if not run and require_outputs:
        raise SystemExit(f'{source} has no outputs: run `pixi run lessons-run` first')
    downloads = DOCS / 'assets/tutorials/lessons'
    downloads.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, downloads / source.name)
    case = {'id': f'lesson-{record["id"]}', 'title': title, 'tutorials': {'python': source.name}}
    text, _ = page(
        notebook,
        case,
        f'../../../assets/tutorials/lessons/{source.name}',
        Views(
            DOCS / 'assets/tutorials/views' / case['id'],
            f'../../../assets/tutorials/views/{case["id"]}/',
        ),
        colab=colab_url(f'assets/tutorials/lessons/{source.name}', base_url),
    )
    if not run:
        heading = f'# {title}\n'
        text = text.replace(heading, heading + '\n' + NOT_RUN, 1)
    return _relinked(_cif_outputs_as_edi(text))


def _index(interface: str, sections: list[dict], records: dict) -> str:
    lines = ['# Learning path\n', INTRO]
    if interface == 'app':
        lines += _tour_list('tours/')
    for section in sections:
        lessons = [records[str(i)] for i in section['lessons']]
        lessons = [r for r in lessons if interface in r['interfaces']]
        if lessons:
            lines.append(f'## {section["id"]}. {section["title"]}\n')
            lines.extend(f'- [{lp.lesson_title(r)}]({r["id"]}.md)' for r in lessons)
            lines.append('')
    return '\n'.join(lines)


def _tour_list(prefix: str) -> list[str]:
    return [
        '## App tours',
        '',
        *(f'- [{title}]({prefix}{key}.md)' for key, title, *_ in BUILT_INS),
        '',
    ]


def _write_app_tours(target: Path) -> list[tuple[str, str, str]]:
    tours = target / 'tours'
    tours.mkdir()
    entries = []
    for key, title, description, _, uses_project in BUILT_INS:
        lines = [
            f'# {title}',
            '',
            f'{description}.',
            '',
            f'In the app, open **Home → Tutorials** and choose **{title}**.',
        ]
        if uses_project:
            lines += ['', 'The tour opens a temporary example beside your project.']
        (tours / f'{key}.md').write_text('\n'.join(lines) + '\n', encoding='utf-8')
        entries.append(('App tours', title, f'application/tutorials/lessons/tours/{key}.md'))
    return entries


def _lesson_text(
    record: dict, records: dict, interface: str, notebooks: Path, **options: bool | str | None
) -> str:
    if interface == 'python' and options['skip']:
        return f'# {lp.lesson_title(record)}\n\n{SKIPPED}'
    if interface == 'python':
        return _python_page(
            record,
            records,
            notebooks,
            require_outputs=options['require_outputs'],
            base_url=options['base_url'],
        )
    text = _relinked(lp.page(record, interface, records))
    return _heredocs_as_files(text) if interface == 'cli' else text


def check_lesson_steps(built: Path, *, skip_notebooks: bool = False) -> None:
    """Compare rendered step IDs and order with the records for every advertised interface."""
    _, records = lp.load()
    findings = []
    for lesson, record in records.items():
        expected = [step['id'] for step in record['steps']]
        for interface in record['interfaces']:
            if skip_notebooks and interface == 'python':
                continue
            page = built / FOLDERS[interface] / 'tutorials' / 'lessons' / lesson / 'index.html'
            text = page.read_text(encoding='utf-8') if page.is_file() else ''
            found = re.findall(r'\bid="(step-[0-9]+)"', text)
            if found != expected:
                findings.append(f'{interface} {lesson}: expected {expected}, found {found}')
    if findings:
        raise SystemExit('Published lesson step IDs disagree: ' + '; '.join(findings[:5]))


def render_lessons(
    notebooks: Path,
    *,
    require_outputs: bool = False,
    skip: bool = False,
    base_url: str | None = None,
) -> dict[str, list[tuple[str, str, str]]]:
    """Write every lesson's pages; per site folder, its (section, title, page), index first."""
    sections, records = lp.load()
    written: dict[str, list[tuple[str, str, str]]] = {}
    shutil.rmtree(DOCS / 'assets/tutorials/lessons', ignore_errors=True)
    for interface, folder in FOLDERS.items():
        target = DOCS / folder / 'tutorials/lessons'
        shutil.rmtree(target, ignore_errors=True)
        target.mkdir(parents=True)
        (target / 'index.md').write_text(_index(interface, sections, records), encoding='utf-8')
        entries = [('', 'Learning path', f'{folder}/tutorials/lessons/index.md')]
        if interface == 'app':
            entries.extend(_write_app_tours(target))
        for section in sections:
            name = f'{section["id"]}. {section["title"]}'
            for lesson in map(str, section['lessons']):
                record = records[lesson]
                if interface not in record['interfaces']:
                    continue
                text = _lesson_text(
                    record,
                    records,
                    interface,
                    notebooks,
                    require_outputs=require_outputs,
                    skip=skip,
                    base_url=base_url,
                )
                (target / f'{lesson}.md').write_text(text, encoding='utf-8')
                page_path = f'{folder}/tutorials/lessons/{lesson}.md'
                entries.append((name, lp.lesson_title(record), page_path))
        written[folder] = entries
    return written


def _listed(record: dict, interface: str | None) -> str:
    """One lesson in a Tutorials page's list: its title, linked, and its level."""
    level = record['level']
    if interface:
        return f'- [{lp.lesson_title(record)}](lessons/{record["id"]}.md): {level}'
    links = ' · '.join(
        f'[{lp.INTERFACES[name]}](../../{FOLDERS[name]}/tutorials/lessons/{record["id"]}.md)'
        for name in record['interfaces']
    )
    return f'- {lp.lesson_title(record)} ({level}): {links}'


def write_lesson_lists() -> None:
    """List the App tours and the supported lessons on the Tutorials pages."""
    sections, records = lp.load()
    for folder, interface in LISTS.items():
        lines = []
        if interface == 'app':
            lines += _tour_list('lessons/tours/')
        if interface is None:
            lines += _tour_list('../../application/tutorials/lessons/tours/')
        for section in sections:
            lessons = [records[str(i)] for i in section['lessons']]
            lessons = [r for r in lessons if interface is None or interface in r['interfaces']]
            if lessons:
                lines += [f'## {section["id"]}. {section["title"]}', '']
                lines += [_listed(record, interface) for record in lessons]
                lines.append('')
        replace(DOCS / folder / 'tutorials/index.md', 'lesson-list', '\n'.join(lines).rstrip())
