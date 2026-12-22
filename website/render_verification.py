# SPDX-License-Identifier: BSD-3-Clause
"""Write the Physics > Verification pages from the run verification notebooks.

Each page is a notebook under docs/user/verification that switches on a group of features
together. The single-feature cases of docs/dev/verification stay on the development site. ``pixi
run verification-run`` writes each notebook into build/verification with two hidden cells, the
install cell and one that fetches the reference files when the notebook runs outside this
repository, and runs it there (run_notebooks.py). This step reads the run notebooks: every
pattern's numbers come from the agreement table printed after it, its chart is the comparison view
``project.display.pattern_comparison()`` showed (edi ADR-0079), and the text around them comes
from website/verification.yml. A page not run shows a note instead.
"""

from __future__ import annotations

import html
import json
import os
import re
import shutil
import subprocess
import zipfile
from pathlib import Path

import yaml
from prepare_notebooks import notebook_from_source
from render_experiments import TYPE_TOKENS, badge
from render_notebook_pages import FRAME, colab_url
from render_notebook_pages import _buttons as buttons  # noqa: PLC2701 - same site, same rules
from render_notebook_pages import (
    _view_fonts as view_fonts,  # noqa: PLC2701 - same site, same rules
)

ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / 'website/surfaces/docs'
CASES = ROOT / 'docs/user/verification'
RUN = ROOT / 'build/verification'
RECORDS = ROOT / 'website/verification.yml'
PAGES = DOCS / 'physics/verification'
ASSETS = DOCS / 'assets/verification'
RAW = 'https://raw.githubusercontent.com/enhantica/edi/{ref}/{path}'
# The FullProf projects a page reads, and every other repository path it names.
REFERENCE = re.compile(r"^FULLPROF_PROJECT_DIR = '([^']+)'", re.MULTILINE)
REPOSITORY_PATH = re.compile(r"'((?:docs|knowledge|website)/[^'\n]+)'")
METRICS = 4
# One row of the agreement table assert_patterns_agree prints (lib/edi/verification.py).
METRIC = re.compile(
    r'(Profile diff \(%\)|Max deviation \(%\)|Area ratio|Shape correlation)\s+.*?'
    r'(-?[0-9.]+|nan)\s+(✅|❌)\s*$',
    re.MULTILINE,
)
NOT_RUN = (
    '!!! note "Not run"\n\n'
    '    This case has not been run in this build, so its numbers and chart are missing. '
    'Run `pixi run verification-run` to see them.\n'
)
SKIPPED = (
    '!!! note "Skipped in this build"\n\n'
    '    This build left out the notebooks (`--no-notebooks`). A full build shows the numbers '
    'and the chart here.\n'
)
AGREEMENT = {
    'agrees': ('yes', '✓ agrees'),
    'close': ('close', '≈ close'),
    'differs': ('no', '✗ differs'),
    'not run': ('none', 'not run'),
}


def docs_ref() -> str:
    """The version a page's notebook fetches its reference files from.

    EDI_DOCS_REF (a tag, say) when set, else the built commit.
    """
    ref = os.environ.get('EDI_DOCS_REF', '').strip()
    if ref:
        return ref
    command = ['git', '-C', str(ROOT), 'rev-parse', 'HEAD']
    return subprocess.check_output(command, text=True).strip()


def records() -> list[dict]:
    """The groups of verification cases, each case with its type tokens from its id."""
    groups = yaml.safe_load(RECORDS.read_text(encoding='utf-8'))['groups']
    for group in groups:
        for case in group['cases']:
            if not (CASES / f'{case["case"]}.py').is_file():
                raise SystemExit(f'{RECORDS.name}: no case {case["case"]} in {CASES}')
            case['types'] = case['case'].split('_', 1)[0].split('-')
            if any(token not in TYPE_TOKENS for token in case['types']):
                raise SystemExit(f'{RECORDS.name}: {case["case"]} has an unknown type')
    return groups


def _repository_files(case: str) -> list[str]:
    """The repository files a case reads, which its notebook fetches when run elsewhere."""
    text = (CASES / f'{case}.py').read_text(encoding='utf-8')
    folders = [f'knowledge/verification/fullprof/{name}' for name in REFERENCE.findall(text)]
    folders += REPOSITORY_PATH.findall(text)
    if not folders:
        raise SystemExit(f'{case}: no reference folder found')
    folders = list(dict.fromkeys(folders))
    listed = subprocess.check_output(
        ['git', '-C', str(ROOT), 'ls-files', '--', *folders], text=True
    )
    # The comparison is calculated against calculated: the measured data stays out.
    return [name for name in listed.split() if not name.endswith('.dat')]


def _fetch_cell(case: str, ref: str) -> str:
    files = ',\n'.join(f'    {name!r}' for name in _repository_files(case))
    url = RAW.format(ref=ref, path='{name}')
    return (
        '# %% tags=["hide-in-docs"]\n'
        "# Get the reference files this notebook reads, unless it runs inside edi's repository.\n"
        'from pathlib import Path\n'
        'from urllib.request import urlretrieve\n'
        '\n'
        f'FILES = [\n{files},\n]\n'
        "if not any((Path(up) / 'knowledge/verification').is_dir() for up in ('.', '../..')):\n"
        '    for name in FILES:\n'
        '        Path(name).parent.mkdir(parents=True, exist_ok=True)\n'
        f"        urlretrieve(f'{url}', name)\n"
        '\n'
    )


def write_sources(ids: list[str]) -> list[Path]:
    """Write each case's notebook source into build/verification, the fetch cell first."""
    known = [case['case'] for group in records() for case in group['cases']]
    missing = [case for case in ids if case not in known]
    if missing:
        raise SystemExit(f'no verification case {", ".join(missing)}')
    RUN.mkdir(parents=True, exist_ok=True)
    ref = docs_ref()
    written = []
    for case in ids or known:
        for old in RUN.glob(f'{case}.*'):
            old.unlink()
        target = RUN / f'{case}.py'
        source = (CASES / f'{case}.py').read_text(encoding='utf-8')
        target.write_text(_fetch_cell(case, ref) + source, encoding='utf-8')
        written.append(target)
    return written


def seed(folder: Path) -> None:
    """A run's folder sees the repository's references and delivered projects, as a checkout."""
    for name in ('knowledge', 'docs', 'website'):
        (folder / name).symlink_to(ROOT / name, target_is_directory=True)


def _text(value: str | list[str]) -> str:
    return value if isinstance(value, str) else ''.join(value)


def _outputs(notebook: dict) -> list[dict]:
    return [o for cell in notebook['cells'] for o in cell.get('outputs', [])]


def _comparisons(notebook: dict) -> list[dict]:
    """Each comparison the run reached: its view, the text around it and the error that ended it.

    A comparison is finished when a cell has printed its agreement table. An error in that same
    cell is still its own, being the check that failed. An error in a later cell belongs to the
    next comparison, which then has no view if it stopped before drawing one.
    """
    comparisons, before, finished = [], '', False
    for cell in notebook['cells']:
        if (
            comparisons
            and not finished
            and len(METRIC.findall(comparisons[-1]['after'])) >= METRICS
        ):
            before, finished = '', True
        for output in cell.get('outputs', []):
            kind = output.get('output_type')
            if kind == 'stream':
                text = _text(output.get('text', ''))
                before += text
                if comparisons and not finished:
                    comparisons[-1]['after'] += text
                continue
            if kind == 'error':
                if not comparisons or finished:
                    comparisons.append(_comparison(before))
                comparisons[-1]['error'] = output.get('evalue', '') or output.get('ename', '')
                continue
            match = FRAME.search(_text(output.get('data', {}).get('text/html', '')))
            if match is not None:
                source = match.group(2) if match.group(2) is not None else match.group(3)
                comparisons.append(_comparison(before, html.unescape(source), match.group(1)))
                before, finished = '', False
    return comparisons


def _comparison(before: str, document: str | None = None, attributes: str = '') -> dict:
    return {
        'document': document,
        'attributes': attributes,
        'before': before,
        'after': '',
        'error': None,
    }


def _outcome(text: str, error: str | None) -> dict:
    """One comparison's numbers, whether it agrees, and why not, from what the run printed."""
    rows = METRIC.findall(text)
    complete = len(rows) >= METRICS
    within = complete and all(mark == '✅' for _, _, mark in rows)
    known = re.search(r'Known discrepancy: (.+)', text)
    heading, cause = 'Does not agree', None
    if error is not None:
        # An error is never the difference the notebook expects: it is shown, not the known reason.
        stopped = 'at a check' if complete else 'before it was compared'
        cause = f'The run that built this page stopped {stopped}: {" ".join(error.split())}'
        if not complete:
            heading = 'Not compared'
        elif within:
            heading = 'Unexpected result'
    elif known:
        cause = known.group(1).strip()
    elif not complete:
        cause = 'Its notebook has no agreement check.'
    elif not within:
        cause = 'A number is outside the limit its notebook sets.'
    return {
        'metrics': {name: float(v) for name, v, _ in rows[:METRICS]} if complete else None,
        'passed': cause is None,
        'stated': bool(known) and error is None,
        'heading': heading,
        'cause': None if cause is None else html.escape(cause, quote=False),
    }


def results(notebook: dict) -> dict:
    """The outcome of each comparison, in the order shown, and whether all of them agree."""
    comparisons = _comparisons(notebook)
    if len(comparisons) < 2:
        # A page with one pattern has its numbers wherever they were printed, also without a chart.
        printed = ''.join(_text(o.get('text', '')) for o in _outputs(notebook))
        outcomes = [_outcome(printed, comparisons[0]['error'] if comparisons else None)]
    else:
        outcomes = [_outcome(each['after'], each['error']) for each in comparisons]
    return {
        'passed': all(outcome['passed'] for outcome in outcomes),
        'metrics': [outcome['metrics'] for outcome in outcomes],
        'failed': any(each['error'] is not None for each in comparisons),
        'outcomes': outcomes,
    }


def _chart(pattern: dict, case: str, number: int) -> str:
    """One comparison view, written to a file of its own and loaded when in view."""
    document = pattern['document'].replace('</head>', view_fonts() + '</head>', 1)
    folder = ASSETS / 'views'
    folder.mkdir(parents=True, exist_ok=True)
    name = f'{case}-{number}.html'
    (folder / name).write_text(document, encoding='utf-8')
    compared = re.search(r'data-comparison="([^"]*)"', document)
    grid = json.loads(html.unescape(compared.group(1)))['x'] if compared else []
    left_out = re.findall(
        r"FullProf's point at (\S+) holds its background alone", pattern['before']
    )
    return (
        '<div class="ed-notebook-output ed-verification-chart" markdown="0">\n'
        f'<iframe {pattern["attributes"]}loading="lazy" '
        f'src="../../../assets/verification/views/{name}"></iframe>\n</div>\n'
    ), (grid, left_out)


def _compared_range(grid: list[float], left_out: list[str], against: str) -> str:
    """The sentence naming the range the numbers and the chart cover."""
    if not grid:
        return ''
    # A 2θ range ends at 180° at most, a time of flight in the thousands.
    tof = grid[-1] > 180
    shown = (lambda v: f'{v:,.0f}') if tof else (lambda v: f'{v:.2f}')
    unit = ' \u00b5s' if tof else '°'
    axis = 'TOF' if tof else '2θ'
    # Only a FullProf input lists regions it leaves out.
    excluded = ', less its excluded regions' if against == 'FullProf' else ''
    text = (
        f'Compared over {axis} {shown(grid[0])}{unit} to {shown(grid[-1])}{unit}: the points '
        f'{against} calculated{excluded}.'
    )
    if left_out:
        points = ', '.join(f'{v}{unit}' for v in left_out)
        text += (
            f' FullProf writes only the background at the end of its range ({axis} {points}), '
            'so that point is left out.'
        )
    return f'<p class="ed-verification-range">{text}</p>\n'


def _chips(types: list[str], prefix: str) -> str:
    return ' '.join(badge(*TYPE_TOKENS[token], prefix=prefix) for token in types)


def _agreement_chip(state: str, *, against: str = '') -> str:
    tone, label = AGREEMENT[state]
    if against and state != 'not run':
        # A page agrees with, is close to or differs from the other program.
        joined = {'agrees': 'with', 'close': 'to', 'differs': 'from'}[state]
        label += f' {joined} {against}'
    return f'<span class="ed-agreement ed-agreement--{tone}">{label}</span>'


def _state(case: dict, result: dict | None) -> str:
    if result is None:
        return 'not run'
    if not result['passed']:
        return 'differs'
    return case.get('agreement', 'agrees')


def _percent(value: float) -> str:
    # The case prints two decimals, so a smaller difference reads as below the last digit.
    return '< 0.01 %' if value < 0.005 else f'{value:.2f} %'


def _numbers(metrics: dict) -> str:
    boxes = (
        (_percent(metrics['Profile diff (%)']), 'profile difference'),
        (_percent(metrics['Max deviation (%)']), 'largest point difference'),
        (f'{metrics["Area ratio"]:.4f}', 'ratio of areas'),
    )
    cells = ''.join(
        f'<div class="ed-verification-number"><strong>{value}</strong><span>{label}</span></div>'
        for value, label in boxes
    )
    return f'<div class="ed-verification-numbers" markdown="0">{cells}</div>\n'


def _download_assets(case: dict, ref: str) -> tuple[str, str]:
    """The case's notebook, without outputs, and its FullProf project as a ZIP."""
    stem = case['case']
    ASSETS.mkdir(parents=True, exist_ok=True)
    source = RUN / f'{stem}.py'
    if not source.is_file():
        (RUN / f'{stem}.py').parent.mkdir(parents=True, exist_ok=True)
        source.write_text(
            _fetch_cell(stem, ref) + (CASES / f'{stem}.py').read_text(encoding='utf-8'),
            encoding='utf-8',
        )
    notebook = notebook_from_source(source)
    (ASSETS / f'{stem}.ipynb').write_text(
        json.dumps(notebook, ensure_ascii=False, indent=1) + '\n', encoding='utf-8'
    )
    files = [name for name in _repository_files(stem) if name.startswith('knowledge/')]
    against = case.get('against', 'FullProf')
    archive = ASSETS / f'{stem}-{against.lower()}.zip'
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as bundle:
        for name in files:
            info = zipfile.ZipInfo(name.removeprefix('knowledge/verification/fullprof/'))
            info.date_time = (2026, 1, 1, 0, 0, 0)
            info.compress_type = zipfile.ZIP_DEFLATED
            bundle.writestr(info, (ROOT / name).read_bytes())
    return f'{stem}.ipynb', archive.name


def _case_page(
    case: dict, notebook: dict | None, ref: str, base_url: str | None, *, skip: bool
) -> tuple[str, str]:
    result = results(notebook) if notebook is not None else None
    state = _state(case, result)
    against = case.get('against', 'FullProf')
    notebook_file, archive = _download_assets(case, ref)
    # Colab opens the notebook as the site serves it.
    row = buttons(
        f'../../assets/verification/{notebook_file}',
        colab_url(f'assets/verification/{notebook_file}', base_url),
    )
    files = (
        f'[:fa5-download: {against} files](../../assets/verification/{archive})'
        '{ .md-button .ed-tutorial-button download }\n'
    )
    row = row.replace('ed-tutorial-buttons"', 'ed-tutorial-buttons ed-verification-buttons"', 1)
    row = row.replace('</div>\n', files + '</div>\n', 1)
    parts = [
        '---\ntemplate: physics.html\n---\n',
        # The buttons first, then the title, as on the lesson pages.
        row,
        f'# {case["title"]}\n',
        '<p class="ed-verification-tags">'
        + _chips(case['types'], '../../')
        + ' '
        + _agreement_chip(state, against=against)
        + '</p>\n',
        case['lead'].strip() + '\n',
    ]
    if skip:
        parts.append(SKIPPED)
    elif notebook is None:
        parts.append(NOT_RUN)
    else:
        parts += _pattern_sections(case, notebook, result, against)
    rows = [f'| Quantity | EasyDiffraction | {against} |', '| --- | --- | --- |']
    rows += [f'| {name} | {ours} | {theirs} |' for name, ours, theirs in case['compared']]
    parts.append('## What was compared\n\n' + '\n'.join(rows) + '\n')
    return '\n'.join(parts), state


def _pattern_sections(case: dict, notebook: dict, result: dict, against: str) -> list[str]:
    """Each comparison: its title if there are several, its warning, numbers, range and chart."""
    patterns = _comparisons(notebook)
    titles = case.get('patterns', [None])
    if len(patterns) != len(titles) and not result['failed']:
        raise SystemExit(f'{case["case"]}: {len(patterns)} patterns run, {len(titles)} listed')
    parts = []
    for index, title in enumerate(titles):
        if title:
            parts.append(f'## {title}\n')
        if index >= len(result['outcomes']):
            parts.append(_warning('Not compared', 'The run stopped before this pattern.'))
            continue
        outcome = result['outcomes'][index]
        if outcome['cause'] is not None:
            stated = f'Differs from {against}, as expected'
            parts.append(
                _warning(stated if outcome['stated'] else outcome['heading'], outcome['cause'])
            )
        if outcome['metrics'] is not None:
            parts.append(_numbers(outcome['metrics']))
        if index < len(patterns) and patterns[index]['document'] is not None:
            chart, (grid, left_out) = _chart(patterns[index], case['case'], index + 1)
            parts.append(_compared_range(grid, left_out, against) + chart)
    # The notebook can also stop after its last comparison.
    parts += [
        _warning('The run stopped', outcome['cause'])
        for outcome in result['outcomes'][len(titles) :]
    ]
    return parts


def _warning(title: str, text: str) -> str:
    return f'!!! warning "{title}"\n\n    {text}\n'


INTRO = (
    'Each page switches on a group of features together, calculates the pattern with '
    'EasyDiffraction and compares it with the one an independent program calculated. The pages '
    "against FullProf use the values of FullProf's input, with nothing fitted; the published "
    'study compares two separately refined models. Each page shows the two patterns, their '
    'difference, and three numbers: the profile difference (the root-mean-square difference as '
    "a share of the reference's), the largest difference at one point (as a share of the "
    'highest peak) and the ratio of the two areas. Both patterns are calculated; no measured '
    'data is compared, and only the points the other program calculated are used.\n'
)


def _index(rows: list[str]) -> str:
    table = [
        '| Page | What it checks | Compared with | Agreement |',
        '| --- | --- | --- | --- |',
        *rows,
    ]
    return '\n'.join([
        '---\ntemplate: physics.html\n---\n',
        '# Verification\n',
        INTRO,
        '\n'.join(table) + '\n',
    ])


def _nav_titles() -> dict[str, str]:
    """The case pages the site's menu lists, with their titles."""
    config = (ROOT / 'website/surfaces/mkdocs.yml').read_text(encoding='utf-8')
    return {
        page: title
        for title, page in re.findall(
            r'^ +- (.+?): physics/verification/([\w.-]+)\.md$', config, re.MULTILINE
        )
    }


def render_verification(
    *, require_outputs: bool = False, skip: bool = False, base_url: str | None = None
) -> None:
    """Write the Overview and the pages, with their downloads and chart files."""
    groups = records()
    shutil.rmtree(PAGES, ignore_errors=True)
    shutil.rmtree(ASSETS, ignore_errors=True)
    PAGES.mkdir(parents=True)
    ref = docs_ref()
    menu = _nav_titles()
    listed = {case['case']: case['title'] for group in groups for case in group['cases']}
    if menu != listed:
        raise SystemExit('mkdocs.yml: the Verification menu must list website/verification.yml')
    rows = []
    for group in groups:
        for case in group['cases']:
            stem = case['case']
            run = RUN / f'{stem}.ipynb'
            notebook = None
            if not skip and run.is_file():
                notebook = json.loads(run.read_text(encoding='utf-8'))
            if require_outputs and not (notebook and any(_outputs(notebook))):
                raise SystemExit(f'{run} has no outputs: run `pixi run verification-run` first')
            text, state = _case_page(case, notebook, ref, base_url, skip=skip)
            (PAGES / f'{stem}.md').write_text(text, encoding='utf-8')
            against = case.get('against', 'FullProf')
            rows.append(
                f'| [{case["title"]}]({stem}.md)<br>{_chips(case["types"], "../../")} '
                f'| {case["checks"]} | {against} | {_agreement_chip(state)} |'
            )
    rows.append('| Single crystal | No page yet | | not yet |')
    (PAGES / 'index.md').write_text(_index(rows), encoding='utf-8')
