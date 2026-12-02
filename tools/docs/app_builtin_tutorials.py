#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Write the app's built-in tutorials from the cases' docs plans (edi ADR-0082).

Each case's docs plan (tools/docs/app_tutorial_plan.py) is the walkthrough its app page shows. This
turns each plan step into the steps the tutorial panel runs (TutorialPanel.qml): a control to point
at, the app page's sentence, and a check, one of the panel's step kinds, that the user's action
satisfies and Next performs. The three tours stay as written; the cases follow them, LBCO on HRPT
first.

    python tools/docs/app_builtin_tutorials.py          # write app/tutorials/manifest.json
    python tools/docs/app_builtin_tutorials.py --check  # refuse a manifest that differs
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/docs'))
sys.path.insert(0, str(ROOT / 'website'))

import lesson_pages  # noqa: E402
from app_groups import Tracker, dictionary, load_case, unrolled  # noqa: E402

DICTIONARY = dictionary()
from app_tutorial_plan import CLI_PAGES, free_lists, plan, relations  # noqa: E402
from render_app_tutorials import stage_sentence  # noqa: E402
from render_cli_tutorials import stages  # noqa: E402

MANIFEST = ROOT / 'app/tutorials/manifest.json'
METADATA = ROOT / 'app/examples/metadata.json'
TUTORIALS = ROOT / 'docs/user/tutorials'
CLI = ROOT / 'docs/user/cli'
GETTING_STARTED = 'pd-neut-cwl_lbco-hrpt'
# Kept as they are: the three tours, written from the app's layout (tools/docs/interface_tours.py).
# The learning path's lessons follow them, from their records (tools/docs/lesson_pages.py).
BUILT_INS = ('interface', 'tour-sidebar', 'tour-preferences')
# The LBCO simulation teaches building a simulation by hand (owner record 70c8d4339): these steps
# stand in for opening its example.
BY_HAND_SIMULATION = ROOT / 'app/tutorials/lbco-simulation-by-hand.json'
SIMULATION_CASE = 'pd-neut-cwl_lbco_simulation'
# The stop rules' names as the Minimizer group's selector shows them.
STOP_RULES = {'chi_square_change': 'χ² change', 'shift_su': 'Shift/s.u.'}
# Each kind's From web… entry in its Load ▾ menu (TutorialPanel.webEntries).
WEB_ENTRIES = {
    'structure': 'structures.load.web',
    'experiment': 'experiments.load.experimentWeb',
    'data': 'experiments.load.dataWeb',
}
TAGS = ROOT / 'app/examples/tags.json'
# The first experiment's Data file cell: Load data… ▾ without data, ⋯ to replace it.
DATA_OPENER = 'experiments.loadData.0'
DATA_REPLACER = 'experiments.dataMore.0'


# The longest step title, in characters, that fits the popup's line beside "Step 107 of 109"
# (the replay also refuses a title the popup elides).
TITLE_LIMIT = 32
# What a stage's out-of-bounds result means (app_tutorial_notes.yml).
NOTES = yaml.safe_load(
    (Path(__file__).parent / 'app_tutorial_notes.yml').read_text(encoding='utf-8')
)
NOOPS = {
    tuple(line.split('\t', 1))
    for line in (Path(__file__).parent / 'app_tutorial_noops.tsv')
    .read_text(encoding='utf-8')
    .splitlines()
    if line and not line.startswith('#')
}


def step(title: str, text: str, page: str, target: str, check: str, **extra: object) -> dict:
    """One tutorial step as the manifest holds it."""
    out = {'title': title, 'text': text, 'page': page, 'target': target}
    if check:
        out['check'] = check
    out.update(extra)
    return out


def need(where: str, actions: list[str], prefix: str) -> list[str]:
    """The step's actions starting with `prefix`; none is a refusal naming it."""
    found = [action for action in actions if action.startswith(prefix)]
    if not found:
        raise SystemExit(f'{where}: no {prefix!r} action')
    return found


def fills(actions: list[str]) -> dict[str, str]:
    """The values a plan step types: control name to text."""
    return dict(a.removeprefix('fill:').split('=', 1) for a in actions if a.startswith('fill:'))


DEFAULT_MAX_ITERATIONS = 50


def stage_iterations(case: str) -> int:
    """The most iterations any fit on the case's Command line page took."""
    text = (CLI_PAGES / f'{case}.md').read_text(encoding='utf-8')
    return max((int(n) for n in re.findall(r'done · \w+ · (\d+) iters', text)), default=0)


def minimizer_steps(case: str, actions: list[str]) -> list[dict]:
    """The stop rule and the iteration limit the case's project declares."""
    out = []
    for action in actions:
        if action.startswith('choose-token:minimizer.descent='):
            descent = action.split('=', 1)[1]
            shown = option_words('minimizer.descent', descent)
            text = f'On **Analysis → Extra**, choose **{shown}** as the **Descent**.'
            out.append(
                step(
                    'Descent',
                    text,
                    'analysis',
                    'minimizer.descent',
                    f'descent:{descent}',
                    tab='extras',
                )
            )
        if action.startswith('fill:minimizer.chiSquareTolerance='):
            tolerance = action.split('=', 1)[1]
            text = f'Set the **χ² change** tolerance to **{tolerance}** in **Minimizer**.'
            out.append(
                step(
                    'Tolerance',
                    text,
                    'analysis',
                    'minimizer.stopRule',
                    f'chi-tolerance:{tolerance}',
                    tab='extras',
                )
            )
        if action.startswith('choose-token:minimizer.stopRule='):
            rule = action.split('=', 1)[1]
            label = STOP_RULES.get(rule, rule)
            text = f'On **Analysis → Extra**, choose **{label}** as the **Stop rules**.'
            out.append(
                step(
                    'Stop rule',
                    text,
                    'analysis',
                    'minimizer.stopRule',
                    f'stop-rule:{rule}',
                    tab='extras',
                )
            )
    bound = fills(actions).get('minimizer.maxIterations')
    # The plan sets the limit the project declares, even where no step shows it.
    analysis = CLI / case / 'project/analysis/analysis.edi'
    text = analysis.read_text(encoding='utf-8') if analysis.is_file() else ''
    declared = re.search(r'(?m)^_minimizer\.max_iterations (\d+)$', text)
    if declared and bound != declared[1]:
        raise SystemExit(
            f'{case}: the plan does not set the iteration limit {declared[1]} the project declares'
        )
    needed = stage_iterations(case)
    # The limit only when a stage needs more than the app's default (the owner, 2026-11-11).
    if bound and needed > DEFAULT_MAX_ITERATIONS:
        text = (
            f'Set **Max iterations** to **{bound}** in **Minimizer**, because a stage needs '
            f'{needed} iterations, more than the default {DEFAULT_MAX_ITERATIONS}.'
        )
        out.append(
            step(
                'Iteration limit',
                text,
                'analysis',
                'minimizer.maxIterations',
                f'max-iterations:{bound}',
                tab='extras',
            )
        )
    return out


# What a plan action may be without a step of its own: where the capture looks (a page, a
# sidebar tab, a scrolled or unfolded group, a key closing a field) or how it takes its picture.
# None of them changes the project, so the tutorial needs no step for them.
INERT = re.compile(
    r'(appBar\.tab\.\w+|sideBar\.tab\.\w+|reveal:.+|expand:.+|show:.+|key:(Return|Escape)'
    r'|platform:\w+|theme:\w+|pin-time:.+|wait-fit|wait-online|close-fit-results'
    r'|parameters\.clearFilters|mainArea\.tab\.pattern)'
)
# The other actions of each plan step that its branch in plan_step turns into tutorial steps. A
# new project's title and folder are the capture's own (`@`), the tutorial's project is temporary.
TRANSLATED = {
    r'home': r'',
    r'example-open': r'home\.start|fill:examples\.search=.+|examples\.open\..+',
    r'project-details': (
        r'home\.start|project\.create|fill:createProject\.name=.+'
        r'|fill:createProject\.(title|location)=@\w+'
    ),
    r'project-created': r'createProject\.accept',
    r'(structure|experiment)-web-\d+|data-web': (
        r'structures\.load(\.web)?|experiments\.load(\.experimentWeb|\.dataWeb)?'
        r'|experiments\.loadData\.0'
        r'|onlineLoad\.(source|search)|choose:EasyDiffraction Database'
        r'|fill:onlineLoad\.field\.id=.+'
    ),
    r'(structure|experiment)-loaded-\d+|data-loaded': r'onlineLoad\.row\.0',
    r'data-from-file': r'reveal:experiments\.dataMore\.0|experiments\.dataMore\.0',
    r'data-from-file-closed': r'',
    r'fitting-mode-\w+|scan-mode': r'fittingMode\.type|choose-token:fittingMode\.type=\w+',
    r'minimizer': (
        r'minimizer\.stopRule|choose-token:minimizer\.(stopRule|descent)=\w+'
        r'|fill:minimizer\.maxIterations=\d+|fill:minimizer\.chiSquareTolerance=\S+'
    ),
    r'stage-\d+-fit|scan-fit': r'statusBar\.fit\.button',
    r'correlations': r'mainArea\.tab\.correlations',
    r'calculated|report': r'',
}
# The plan steps whose actions set up a stage: walked action by action (setup_steps).
WALKED = re.compile(
    r'nothing-free|relations-start|shared-start(-clear)?|joint-weights|reflection-cutoff|background-estimate-.+|stage-\d+-free|group-filter'
    r'|group-free-all'
    r'|structure-(created|cell|sites|adp)|experiment-(created|instrument|background|linked)'
)


def untranslated(case: str, item: dict) -> None:
    """Refuse a plan step holding an action no tutorial step performs and that is not inert."""
    ident = item['id']
    pattern = next((p for key, p in TRANSLATED.items() if re.fullmatch(key, ident)), None)
    if pattern is None:
        raise SystemExit(f'{case}: plan step {ident!r} has no translation into tutorial steps')
    for action in item['actions']:
        if not INERT.fullmatch(action) and not (pattern and re.fullmatch(pattern, action)):
            raise SystemExit(f'{case}: plan step {ident!r}: no tutorial step performs {action!r}')


# The by-hand steps and every stage's setup, one tutorial step per control action (owner record
# 59bd5f473): a field typed, an option chosen, a button pressed, the Free header's menu opened and
# its choice made. Navigation (pages, tabs, reveals, commit keys, waits) moves the callout only.
NAVIGATION = re.compile(
    r'(appBar\.tab\.\w+|sideBar\.tab\.\w+|reveal:.+|expand:.+|show:.+|key:Return'
    r'|platform:\w+|theme:\w+|pin-time:.+|wait-fit|wait-online|close-fit-results'
    r'|mainArea\.tab\.pattern)'
)
# A button that adds a row, and the field naming each new row's index.
APPENDS = {
    'aliases.append': 'alias.id',
    'constraints.append': 'constraint.id',
    'atomSites.append': 'atomSite.label',
    'background.append': 'background.position',
    'excludedRegions.append': 'excludedRegion.start',
    'structures.create': 'structures.name',
    'experiments.create': 'experiments.name',
}
WORDS = {
    'atomSite.label': 'the label of site {n}',
    'atomSite.typeSymbol': 'the element of site {n}',
    'atomSite.wyckoffLetter': 'the Wyckoff position of site {n}',
    'atomSite.fractX': 'x of site {n}',
    'atomSite.fractY': 'y of site {n}',
    'atomSite.fractZ': 'z of site {n}',
    'atomSite.occupancy': 'the occupancy of site {n}',
    'atomSiteAdp.iso': 'the isotropic displacement of site {n}',
    'atomSiteAdp.type': 'the displacement type of site {n}',
    'alias.id': 'the id of alias {n}',
    'alias.parameter': 'the parameter of alias {n}',
    'constraint.id': 'the id of constraint {n}',
    'constraint.expression': 'the expression of constraint {n}',
    'background.position': 'the position of background point {n}',
    'background.intensity': 'the intensity of background point {n}',
    'excludedRegion.start': 'the start of excluded region {n}',
    'excludedRegion.end': 'the end of excluded region {n}',
    'structures.name': 'the structure name',
    'experiments.name': 'the experiment name',
    'linkedStructure.scale': 'the scale',
    'parameters.nameFilter': 'the name filter above the **Parameters** table',
    'parameters.value': "the shown parameter's value",
    'parameters.category': 'the category filter above the **Parameters** table',
    'parameters.datablock': (
        'the datablock filter (one structure or experiment) above the **Parameters** table'
    ),
    'spaceGroup.nameHM': 'the space group',
    'cell.length_a': 'the cell length a',
    'background_estimate.n_points': '**Anchor points** in **Background estimation**',
    'refine_ls.thresholdSigma': 'the s.u. cutoff of **Fitted reflections**',
    'peak.cutoff_fwhm': '**Cutoff (FWHM)** under **Peak cutoff** on **Experiment → Extra**',
    'background_estimate.use_model': '**Calculated peaks** in **Background estimation**',
}
APPEND_WORDS = {
    'aliases.append': 'Click **+** under **Aliases** to add an alias.',
    'constraints.append': 'Click **+** under **Constraints** to add a constraint.',
    'atomSites.append': (
        'Click **+** under **Atom sites** to add a site. It starts as a random element at a '
        'random position; the next steps make it the site this structure needs.'
    ),
    'background.append': 'Click **+** under **Background** to add a point.',
    'excludedRegions.append': 'Click **+** under **Excluded regions** to add a region.',
    'structures.create': 'Click **Create** to add a structure.',
    'experiments.create': 'Click **Create** to add an experiment.',
}
PAGES = {'structure', 'experiment', 'analysis', 'project', 'report', 'home'}


def dictionary_item(control: str) -> dict | None:
    """The dictionary entry a control edits (experimentType.beamMode is beam_mode)."""
    uid = re.sub(r'(?<=[a-z0-9])([A-Z])', r'_\1', control).lower()
    return next(
        (i for i in [*DICTIONARY['items'], *DICTIONARY['parameters']] if i.get('uid') == uid), None
    )


def control_words(control: str, case: str = '') -> str:
    """How a callout names a control: as its label reads, with its row's number or owner."""
    match = re.fullmatch(r'(.+)\.(\d+)', control)
    base, row = (match[1], int(match[2])) if match else (control, 0)
    if base in WORDS:
        return WORDS[base].format(n=row + 1)
    if base == 'jointFit.weight' and case:
        # The joint-fit table lists the experiments in the project's order.
        names = [item.name for item in load_case(case).experiments]
        return f'the weight of **{names[row]}**' if row < len(names) else f'weight {row + 1}'
    item = dictionary_item(base)
    if item is not None:
        return f'**{item["display_name"][:1].upper()}{item["display_name"][1:]}**'
    return f'`{control.split(".", 1)[-1]}`'


def option_words(control: str, token: str) -> str:
    """A choice as its selector lists it ("fast_descent" is "Fast descent")."""
    item = dictionary_item(control)
    for option in (item or {}).get('options') or []:
        if option.get('token') == token:
            return option.get('display_name') or token
    return token


def action_steps(case: str, item: dict, title: str, context: dict) -> list[dict]:  # noqa: PLR0912, PLR0914, PLR0915 - one branch per action family
    """A plan step's actions, each control action its own tutorial step; anything else refused."""
    actions = item['actions']
    out: list[dict] = []
    where = f'{case}: plan step {item["id"]!r}'

    def add(text: str, target: str, check: str) -> None:
        extra = {'tab': context['tab']} if context.get('tab') else {}
        out.append(
            step(
                relation_title(title, target, check), text, context['page'], target, check, **extra
            )
        )

    index = 0
    while index < len(actions):
        action = actions[index]
        following = actions[index + 1] if index + 1 < len(actions) else ''
        if match := re.fullmatch(r'appBar\.tab\.(\w+)', action):
            context['page'] = match[1] if match[1] in PAGES else context['page']
        elif match := re.fullmatch(r'sideBar\.tab\.(\w+)', action):
            context['tab'] = match[1]
        if NAVIGATION.fullmatch(action):
            index += 1
            continue
        if action in APPENDS:
            prefix = APPENDS[action]
            rows = [
                int(m[1])
                for a in actions[index + 1 :]
                if (m := re.fullmatch(rf'fill:{re.escape(prefix)}\.(\d+)=.*', a))
            ]
            if not rows:
                raise SystemExit(
                    f'{where}: {action!r} without a {f"fill:{prefix}.<row>"!r} after it'
                )
            add(APPEND_WORDS[action], action, f'rows:{action}={rows[0] + 1}')
            index += 1
        elif action.startswith('fill:'):
            control, value = action.removeprefix('fill:').split('=', 1)
            if control == 'parameters.nameFilter':
                context['word'] = value
            add(
                f'Enter **{value}** as {control_words(control, case)}.',
                control,
                f'field:{control}={value}',
            )
            out[-1]['text'] += exclusion_words(case, actions, control, value)
            index += 1
        elif following.startswith('type:') and not action.startswith(('fill:', 'type:', 'choose')):
            text = following.removeprefix('type:')
            add(
                f'Choose **{text.rstrip(":")}** as {control_words(action, case)}.',
                action,
                f'pick:{action}={text}',
            )
            index += 2
        elif following.startswith('choose:') and not action.startswith((
            'fill:',
            'type:',
            'choose',
        )):
            chosen = following.removeprefix('choose:')
            # A filter already showing that choice needs no step (the earlier stage chose it).
            if (
                action in {'parameters.category', 'parameters.datablock'}
                and context.get(action.split('.')[1]) == chosen
            ):
                index += 2
                continue
            if action == 'parameters.category':
                context['category'] = chosen
            elif action == 'parameters.datablock':
                context['datablock'] = chosen
            elif action.startswith('atomSiteAdp.type.'):
                # Every site switched together (a tutorial's adp_type loop): their names follow.
                context['adp'] = chosen
            add(
                f'Choose **{chosen}** as {control_words(action, case)}.',
                action,
                f'pick:{action}={chosen}',
            )
            index += 2
        elif action.startswith('choose-token:'):
            control, token = action.removeprefix('choose-token:').split('=', 1)
            add(
                f'Choose **{option_words(control, token)}** as {control_words(control, case)}.',
                control,
                f'token:{control}={token}',
            )
            index += 1
        elif action.startswith(('tick:', 'untick:')):
            kind, path = action.split(':', 1)
            dotted = re.sub(r'\[([^\]]*)\]', r'.\1', path)
            words = parameter_words(path, site_variant(case, path, context))
            add(
                f'Tick **Free** for **{words}**.'
                if kind == 'tick'
                else f'Clear **Free** for **{words}**.',
                f'parameters.free@{dotted}',
                f'{kind}:{dotted}',
            )
            index += 1
        elif action.startswith(('share:', 'unshare:')):
            kind, path = action.split(':', 1)
            dotted = re.sub(r'\[([^\]]*)\]', r'.\1', path)
            words = parameter_words(path, site_variant(case, path, context))
            add(
                f'Tick **Shared** for **{words}**.'
                if kind == 'share'
                else f'Clear **Shared** for **{words}**.',
                f'parameters.shared@{dotted}',
                f'{kind}:{dotted}',
            )
            index += 1
        elif action == 'parameters.freeHeader':
            add(
                'Click the **Free** column header of the **Parameters** table.',
                action,
                'free-menu',
            )
            index += 1
        elif action in {'parameters.freeHeader.free', 'parameters.freeHeader.fixed'}:
            state = action.rsplit('.', 1)[1]
            # A stage sets a whole category in one action, never a part a typed word picks out
            # (the owner, 2026-11-11): a part is its rows, ticked one by one.
            if context.get('word') and item['id'].startswith('stage-'):
                raise SystemExit(f'{where}: {state} · all on a typed name filter; tick the rows')
            spec = ':'.join([
                state,
                context.get('category') or 'All categories',
                context.get('datablock', ''),
                context.get('word', ''),
            ]).rstrip(':')
            add(f'Choose **{state.capitalize()} · all**.', action, 'free-choice:' + spec)
            index += 1
        elif action == 'parameters.clearFilters':
            # Only a name or datablock filter needs clearing: the next pick replaces a category, so
            # a step clearing one would only navigate (the owner, 2026-11-11).
            if context.get('datablock') or context.get('word'):
                add("Click the filters' **Clear** button.", action, 'filters-clear')
                context.update(category='', datablock='', word='')
            index += 1
        elif action == 'background.estimate':
            add('Press **Estimate** in the **Background** group.', action, 'background-estimated:')
            # The estimate's outcome, before the tutorial moves on: the points it placed.
            points = fills(actions).get('background_estimate.n_points')
            count = f', {points} of them, as many as **Anchor points** asks' if points else ''
            out.append(
                step(
                    'The estimated points',
                    f'The **Background** table now lists the points the estimate placed under the '
                    f'peaks{count}. More anchor points follow the background more closely; fewer '
                    'give a smoother line.',
                    context['page'],
                    'background.list',
                    '',
                    **({'tab': context['tab']} if context.get('tab') else {}),
                )
            )
            index += 1
        elif re.fullmatch(
            r'(background_estimate\.use_model|atomSiteAdp\.type\.\d+|alias\.parameter\.\d+|atomSite\.(typeSymbol|wyckoffLetter)\.\d+|spaceGroup\.nameHM|parameters\.(category|datablock)|experimentType\.\w+|minimizer\.\w+|fittingMode\.type)',
            action,
        ):
            index += 1  # the selector clicked open; its choice is the next action's step
        else:
            raise SystemExit(f'{where}: no tutorial step performs {action!r}')
    # Several constraints entered together are checked together, in the table that lists them.
    entered = [
        m[1]
        for s in out
        if (m := re.fullmatch(r'field:constraint\.expression\.\d+=(.+)', s.get('check', '')))
    ]
    if len(entered) > 1:
        listed = '; '.join(f'**{expression}**' for expression in entered)
        out.append(
            step(
                'Check the constraints',
                f'The **Constraints** table now holds '
                f'{"both" if len(entered) == 2 else f"all {len(entered)}"} of them: {listed}.',
                'analysis',
                'constraints.list',
                '',
                tab='extras',
            )
        )
    return out


def relation_title(title: str, target: str, check: str) -> str:
    """An alias or constraint step's title: the row it adds or edits, so the cards differ."""
    if match := re.fullmatch(r'(alias|constraint)\.\w+\.(\d+)', target):
        return f'{match[1].capitalize()} {int(match[2]) + 1}'
    if match := re.fullmatch(r'rows:(alias|constraint)e?s\.append=(\d+)', check):
        return f'{match[1].capitalize()} {match[2]}'
    return title


def data_range(case: str) -> tuple[float, float, str] | None:
    """The first and last x of the case's one measured pattern, and its unit."""
    files = sorted((CLI / case / 'project/experiments').glob('*.edi'))
    if len(files) != 1:
        return None
    text = files[0].read_text(encoding='utf-8')
    block = text.rsplit('_data.', 1)[-1]
    xs = [float(m[1]) for m in re.finditer(r'(?m)^(-?\d+(?:\.\d+)?)\s+\S+\s+\S+', block)]
    unit = '°' if block.startswith('two_theta') else ''
    return (xs[0], xs[-1], unit) if xs else None


def exclusion_words(case: str, actions: list[str], control: str, value: str) -> str:
    """What an excluded region's bound does to the pattern as it is entered.

    A new region starts at the previous one's end, so a start above it runs backwards until the end
    is entered; the last bound says which measured points the regions leave out.
    """
    match = re.fullmatch(r'excludedRegion\.(start|end)\.(\d+)', control)
    if not match:
        return ''
    bounds = fills(actions)
    row = int(match[2])
    previous = bounds.get(f'excludedRegion.end.{row - 1}') if row else None
    if match[1] == 'start' and previous is not None and float(value) > float(previous):
        return (
            f' Until its end is entered too, the region runs backwards, from {value} to '
            f'{previous}, so the calculated curve and the residual disappear for a moment.'
        )
    last = max(
        (
            int(m[1])
            for a in actions
            if (m := re.fullmatch(r'fill:excludedRegion\.end\.(\d+)=.*', a))
        ),
        default=-1,
    )
    measured = data_range(case)
    if match[1] != 'end' or row != last or measured is None:
        return ''
    regions = [
        (
            float(bounds.get(f'excludedRegion.start.{n}', 0)),
            float(bounds[f'excludedRegion.end.{n}']),
        )
        for n in range(last + 1)
        if f'excludedRegion.end.{n}' in bounds
    ]
    low, high, unit = measured
    if any(start < high and end > low for start, end in regions):
        return ' The shaded regions on the chart are left out of the fit.'
    return (
        f' Once it is in, the pattern comes back. The data run from {low:g}{unit} to '
        f'{high:g}{unit}, so no measured point falls '
        'in either region: they only fence off the ends of the range.'
    )


def stage_texts(case: str, source: str) -> dict[int, tuple[str, str]]:
    """Each stage's title and the app page's sentence, with the page's groups."""
    if '## Perform the analysis' not in source:
        return {}
    declared = re.findall(
        r"^(\w+) = project\.(structures|experiments)\['([^']+)'\]$", source, flags=re.MULTILINE
    )
    kinds = [kind for _name, kind, _block in declared]
    several = kinds.count('structures') > 1 or kinds.count('experiments') > 1
    datablocks = {name: block for name, _kind, block in declared} if several else None
    tracker = Tracker(load_case(case), {name: block for name, _kind, block in declared})
    return {
        number: (
            stage['title'],
            stage_sentence(stage['edits'], tracker.stage(stage['edits']), datablocks),
        )
        for number, stage in enumerate(stages(source), start=1)
    }


def case_sites(case: str) -> list[str]:
    """The case project's atom sites, "label type x y z" each, as a built structure must end."""
    project = load_case(case)
    if len(project.structures) != 1:
        count = len(project.structures)
        raise SystemExit(f'{case}: a built structure needs one structure, not {count}')
    return [
        ' '.join([
            str(getattr(site.id, 'value', site.id)),
            str(getattr(site.type_symbol, 'value', site.type_symbol)),
            *(f'{getattr(site, axis).value:.4f}' for axis in ('fract_x', 'fract_y', 'fract_z')),
        ])
        for site in project.structures[0].atom_sites
    ]


def plan_step(  # noqa: PLR0911, PLR0912, PLR0914, PLR0915 - one branch per docs-plan step id
    case: str, item: dict, texts: dict, pending: list, context: dict
) -> list[dict]:
    """One docs-plan step as tutorial steps; a web search waits in `pending` for its load."""
    ident, actions = item['id'], item['actions']
    if WALKED.fullmatch(ident):
        if re.fullmatch(r'stage-\d+-free', ident):
            title, text = texts.get(int(ident.split('-')[1]), (item['description'], ''))
        elif ident == 'nothing-free':
            # Every fitting tutorial fixes everything on its first Analysis step: entries loaded
            # from the database can carry free marks, and each stage below frees its own group.
            title, text = 'Start with nothing free', ''
        else:
            title, text = item['description'], ''
        del text
        full = title
        if len(title) > TITLE_LIMIT and re.fullmatch(r'stage-\d+-free', ident):
            title = f'Stage {ident.split("-")[1]}'
        steps = action_steps(case, item, title, context)
        if context.get('fitted') and any(a == 'aliases.append' for a in actions):
            # A tie added after a fit shows first the correlations that call for it.
            context['tied'] = True
            steps.insert(
                0,
                step(
                    'Correlations first',
                    'Before the constraint is added, the tutorial opens **Correlations** above '
                    'the chart: it shows how strongly the fitted parameters move together. Note '
                    'the cells of the parameters the next steps tie, to compare after the fit.',
                    'analysis',
                    'correlations.grid',
                    '',
                    mainTab='mainArea.tab.correlations',
                ),
            )
        if title != full and steps:
            steps[0]['text'] = f'**{full}.** ' + steps[0]['text']
        if ident == 'nothing-free' and steps:
            steps[0]['text'] = (
                'Entries loaded from the database can come with parameters already free, and the '
                'stages below free each group themselves. ' + steps[0]['text']
            )
        if ident == 'structure-adp' and steps:
            # The sites as the case's own project has them, checked when the displacements start.
            steps[0]['expectSites'] = case_sites(case)
        return steps
    untranslated(case, item)
    if ident == 'home':
        return [
            step(
                'Open Project',
                'Click **Start** to begin on the Project page.',
                'home',
                'home.start',
                'page:project',
            )
        ]
    if ident == 'example-open' and case == SIMULATION_CASE:
        return json.loads(BY_HAND_SIMULATION.read_text(encoding='utf-8'))['steps']
    if ident == 'example-open':
        return [
            step(
                'Find the example',
                'In **Examples** on the Project page, replace any text in the search with '
                f'**{case}**.',
                'project',
                'examples.search',
                f'examples-search:{case}',
            ),
            step(
                'Open the example',
                f'Click **{case}** to open it.',
                'project',
                f'examples.open.{case}',
                f'example:{case}',
            ),
            *example_relations(case),
        ]
    if ident == 'project-details':
        name = case if len(case) <= 31 else case.split('_', 1)[1]
        return [
            step(
                'New project',
                'Create a new project with **Create a new project**.',
                'project',
                'project.create',
                'creating',
            ),
            step(
                'Name the project',
                f'Give the project a name, for example **{name}**.',
                'project',
                'createProject.name',
                f'text:createProject.name={name}',
            ),
        ]
    if ident == 'project-created':
        return [
            step(
                'Create it',
                'Click **OK** to create the project.',
                'project',
                'createProject.accept',
                'project',
            )
        ]
    if re.fullmatch(r'(structure|experiment)-web-\d+', ident) or ident == 'data-web':
        # One visible action a step (owner record 59bd5f473): the Load menu, From web…, the search;
        # the row's click is the loaded step's.
        kind = 'data' if ident == 'data-web' else ident.split('-')[0]
        where = f'{case}: plan step {ident!r}'
        entry = need(where, actions, 'fill:onlineLoad.field.id=')[0].split('=', 1)[1]
        # The source the plan picks (structures), else the collection the dialog opens on.
        picked = [
            b for a, b in zip(actions, actions[1:], strict=False) if a == 'onlineLoad.source'
        ]
        if kind == 'structure' and not picked:
            raise SystemExit(f'{where}: no {"choose:"!r} action after onlineLoad.source')
        # The dialog's own label for the edi database (OnlineLoadDialog, online_sources.cpp).
        source = picked[0].removeprefix('choose:') if picked else 'EasyDiffraction Database'
        if source == 'EasyDiffraction':
            source = 'EasyDiffraction Database'
        pending.append((kind, entry, item['description']))
        page = 'structure' if kind == 'structure' else 'experiment'
        # Measured data opens from the experiment's own Data file cell (Load data… ▾).
        button = {'structure': 'structures.load', 'data': DATA_OPENER}.get(
            kind, 'experiments.load'
        )
        menu_entry = WEB_ENTRIES[kind]
        # The whole button opens the menu: no separate arrow to aim at.
        opener = (
            'Click the **Load data…** button in its **Data file** cell to open its menu.'
            if kind == 'data'
            else 'Click the **Load** button to open its menu.'
        )
        label = 'From the web…' if kind == 'data' else 'From web…'
        return [
            step('Open the Load menu', opener, page, button, f'menu:{menu_entry}'),
            step('From web', f'Choose **{label}**.', page, menu_entry, f'web-dialog:{kind}'),
            step(
                item['description'],
                f'With **{source}** as the **Source**, enter '
                f'**{entry}** as the **ID** and press **Search**.',
                page,
                'onlineLoad.search',
                f'web-search:{kind}:{entry}',
            ),
        ]
    if re.fullmatch(r'(structure|experiment)-loaded-\d+', ident) or ident == 'data-loaded':
        kind, entry, _description = pending.pop()
        name = entry.removeprefix(case + '-').removesuffix('-data')
        page = 'structure' if kind == 'structure' else 'experiment'
        text = f'Click the row of **{entry}** to load it.'
        return [
            step(
                item['description'],
                text,
                page,
                'onlineLoad.row.0',
                f'web-row:{kind}:{entry}={name}',
            )
        ]
    if ident.startswith('fitting-mode-') or ident == 'scan-mode':
        mode = 'sequential' if ident == 'scan-mode' else ident.removeprefix('fitting-mode-')
        context['mode'] = mode
        text = f'On **Analysis → Extra**, choose the **{mode}** fitting mode.'
        return [
            step(
                'Fitting mode',
                text,
                'analysis',
                'fittingMode.type',
                f'fitting-mode:{mode}',
                tab='extras',
            )
        ]
    if ident == 'minimizer':
        return minimizer_steps(case, actions)
    if ident == 'data-from-file':
        need(f'{case}: plan step {ident!r}', actions, DATA_REPLACER)
        # Told, not walked: opening the menu only to close it again was a detour.
        text = (
            "Measured data can also come from a file on your own disk: **⋯** in the experiment's "
            '**Data file** cell offers **From file…**, which reads it into the selected '
            'experiment. This tutorial keeps the data it loaded.'
        )
        return [step('Measured data from a file', text, 'experiment', DATA_REPLACER, '')]
    if ident == 'data-from-file-closed':
        need(f'{case}: plan step {ident!r}', actions, 'key:Escape')
        return []
    if re.fullmatch(r'stage-\d+-fit', ident) or ident == 'scan-fit':
        need(f'{case}: plan step {ident!r}', actions, 'statusBar.fit.button')
        context['fitted'] = True
        number = re.fullmatch(r'stage-(\d+)-fit', ident)
        title, text = item['description'], 'Press **Fit** in the status bar.'
        if len(title) > TITLE_LIMIT:
            stage = title.removeprefix('Fit: ')
            title = f'Fit stage {number.group(1)}' if number else 'Fit the scan'
            text = f'Press **Fit** in the status bar to fit **{stage}**.'
        # A scan the Python tutorial stops after a few patterns and resumes is stopped and resumed
        # here too: Stop keeps the rows already fitted, and Continue goes on from the first pattern
        # without one.
        stopped = (
            []
            if number
            or 'should_cancel=' not in (TUTORIALS / f'{case}.py').read_text(encoding='utf-8')
            else [
                step(title, text, 'analysis', 'statusBar.fit.button', 'fit-running'),
                step(
                    'Stop the scan',
                    'After a few patterns, press **Stop** in the status bar. The rows already '
                    'fitted stay.',
                    'analysis',
                    'statusBar.fit.button',
                    'fit-stopped',
                ),
                # The stopped run's results open over the status bar: read and closed before
                # Continue, which they would hide.
                step(
                    'The stopped scan',
                    'In the results, **Overall status** reads **Stopped**, and **Files fitted** '
                    'gives how many patterns have a row so far.',
                    'analysis',
                    'fit.results.list',
                    '',
                ),
                close_results(),
            ]
        )
        if stopped:
            title, text = (
                'Resume the scan',
                (
                    'Press **Continue** in the status bar: the scan goes on with the first '
                    'pattern that has no row yet, from the last fitted values.'
                ),
            )
        expected = stage_expectation(case, int(number.group(1))) if number else {}
        # The results card names what to find: the status, and the stage's reduced χ² from the
        # case's page (a scan's: its files and the range of reduced χ² over them).
        scan = {} if number else scan_expectation(case)
        if 'expectChi2' in expected:
            read = (
                'In the results, **Overall status** reads **Success** and **Goodness-of-fit '
                f'(reduced χ²)** is about {shown_number(f"{expected['expectChi2']:.3g}")}.'
            )
        elif scan:
            read = (
                f'In the results, **Overall status** reads **Success**, **Files fitted** reads '
                f'**{scan["files"]}** with **{scan["failed"]}** failed, and **Goodness-of-fit '
                f'range (reduced χ²)** is about {scan["range"]}: the best and the worst pattern.'
            )
        else:
            read = 'In the results, find **Overall status**, **Success**, and the reduced χ².'
        datasets = dataset_words(case, expected, context)
        note = NOTES.get(case, {}).get(int(number.group(1)) if number else 0, '')
        evolution = (
            []
            if number
            else [
                step(
                    'Evolution',
                    'Open **Evolution** above the chart: it plots each fitted parameter against '
                    'the patterns of the scan.',
                    'analysis',
                    'mainArea.tab.evolution',
                    'open:mainArea.tab.evolution',
                ),
                # The parameter is chosen on a card of its own, shown once Evolution is open with
                # its selector in view; the case's note names the parameter.
                step(
                    'Choose the parameter',
                    'The selector above the chart names the parameter drawn.',
                    'analysis',
                    'evolution.parameters',
                    '',
                    mainTab='mainArea.tab.evolution',
                ),
            ]
        )
        return [
            *stopped,
            step(
                title,
                text,
                'analysis',
                'statusBar.fit.button',
                'fit-done',
                **expected,
            ),
            # Read with the dialog open, then closed by its OK: two cards (a card reading the
            # results keeps the dialog open).
            step(
                'Fit results',
                ' '.join(part for part in (read, note) if part),
                'analysis',
                'fit.results.list',
                '',
            ),
            # The datasets' rows on a card of their own, beside the table it explains.
            *(
                [step('Each dataset', datasets, 'analysis', 'fit.results.agreement', '')]
                if datasets
                else []
            ),
            close_results(),
            # A fitted value the stage is about, read in the table once the results are closed
            # (`after fit <n>`: its parameter's path and the sentence).
            *(
                [
                    step(
                        f'Show only {after["category"]}',
                        f'Choose **{after["category"]}** as the category filter above the '
                        '**Parameters** table.',
                        'analysis',
                        'parameters.category',
                        f'pick:parameters.category={after["category"]}',
                        tab='basic',
                    )
                ]
                if number
                and (after := NOTES.get(case, {}).get(f'after fit {number.group(1)}'))
                and 'category' in after
                else []
            ),
            *(
                [
                    step(
                        'After the fit',
                        after['text'],
                        'analysis',
                        f'parameters.value@{after["read"]}',
                        '',
                        tab='basic',
                    )
                ]
                if number and (after := NOTES.get(case, {}).get(f'after fit {number.group(1)}'))
                else []
            ),
            *evolution,
        ]
    if ident == 'correlations':
        text = (
            'The **Correlations** view, opened above the chart, shows which fitted parameters '
            'move together. Each cell pairs two parameters: blue is a positive correlation, red a '
            'negative one, and the stronger the colour, the stronger the link.'
        )
        if context.get('tied'):
            text += (
                ' Compare it with the matrix before the constraint: the tied parameter now '
                'follows its alias, so it has no row or column of its own.'
            )
        # A single crystal's fit is read on both charts, each for what it shows best (ADR-0120).
        judged = (
            [
                step(
                    'Read the Pattern chart',
                    'On the **Pattern** chart each reflection is a stick, its measured and '
                    'calculated F² side by side, with their difference below. It shows which '
                    'reflections the model misses and where on the axis they lie.',
                    'analysis',
                    'chart.view.main',
                    '',
                    mainTab='mainArea.tab.pattern',
                ),
                step(
                    'Open Meas vs calc',
                    'Open **Meas vs calc**: each point is a reflection, its measured F² against '
                    'the calculated one. It shows the agreement of every reflection at a glance: '
                    'a good fit lies on the diagonal, '
                    + (
                        'and strong reflections measured well below it are what extinction '
                        'corrects.'
                        if fits_extinction(case)
                        else 'and a point far from it is a reflection the model misses.'
                    ),
                    'analysis',
                    'mainArea.tab.measCalc',
                    'open:mainArea.tab.measCalc',
                ),
            ]
            if case.startswith('sc-')
            else []
        )
        # The tab opened for the card, which points at the matrix it explains, as the tour does.
        return [
            *judged,
            step(
                'Correlations',
                text,
                'analysis',
                'correlations.grid',
                '',
                mainTab='mainArea.tab.correlations',
            ),
        ]
    if ident == 'calculated':
        if case.startswith('sc-'):
            # A single crystal's chart sets measured against calculated F²: with nothing measured
            # it has nothing to draw, so the calculated reflections are shown in their table.
            text = (
                'On **Experiment → Extra**, **Reflections** lists every reflection with the F² '
                'calculated from the model.'
            )
            return [
                step(
                    'The calculated reflections',
                    text,
                    'experiment',
                    'group.refln',
                    'open:group.refln',
                    tab='extras',
                ),
                step(
                    'Read a reflection',
                    'Each row of the table is one reflection: its Miller indices under **h**, '
                    '**k** and **l**, and under **F² calc** the F² calculated for it. **F² meas** '
                    'stays empty: nothing is measured.',
                    'experiment',
                    'group.refln',
                    '',
                    tab='extras',
                ),
            ]
        # What a simulation shows: the empty data slot, then the pattern the model gives.
        return [
            step(
                'No measured data',
                'The experiment has no measured data: its **Data file** cell still offers the '
                '**Load data…** button. A simulation needs none.',
                'experiment',
                DATA_OPENER,
                '',
            ),
            step(
                'The calculated pattern',
                'The chart draws the pattern calculated from the structure and the instrument, '
                'with no measured curve to compare it with.',
                'experiment',
                'chart.view.main',
                '',
            ),
        ]
    if ident == 'report':
        # A simulation has no fit to report.
        fitted = 'simulation' not in case
        text = (
            'The **Report** page collects the structure, the experiment and the fit.'
            if fitted
            else 'The **Report** page collects the structure and the experiment.'
        )
        return [step('Open Report', text, 'report', 'appBar.tab.report', 'page:report')]
    raise SystemExit(f'{case}: plan step {ident!r} has no translation into tutorial steps')


def fits_extinction(case: str) -> bool:
    """Whether the case's Python tutorial fits an extinction term (not only sets its model)."""
    source = (TUTORIALS / f'{case}.py').read_text(encoding='utf-8')
    fitted = re.search(r'^[^#\n]*\.extinction\.(?!type\b)\w+', source, flags=re.MULTILINE)
    return fitted is not None


def tutorial_steps(case: str) -> list[dict]:
    """The case's docs plan as tutorial steps."""
    source = unrolled((TUTORIALS / f'{case}.py').read_text(encoding='utf-8'))
    texts = stage_texts(case, source)
    pending: list = []
    context = {'page': 'project', 'tab': '', 'category': '', 'datablock': '', 'word': ''}
    steps: list[dict] = []
    for item in plan(case)['steps']:
        steps += plan_step(case, item, texts, pending, context)
    notes = NOTES.get(case, {})
    for item in steps:
        # Keyed by the step's check, or by its title for a card without one.
        if isinstance(note := notes.get(item.get('check') or item['title']), str):
            item['text'] += f' {note}'
    # Cards that show a setting the case depends on (its profile, background, k...), placed
    # before or after the first step with that check: `before <check>` or `after <check>`.
    for key, cards in notes.items():
        place, _, check = str(key).partition(' ')
        if place not in {'before', 'after'} or check.startswith('fit '):
            continue
        at = next((i for i, s in enumerate(steps) if s.get('check') == check), None)
        if at is None:
            raise SystemExit(f'{case}: app_tutorial_notes.yml {key!r} names no step')
        at += place == 'after'
        steps[at:at] = [
            step(
                c['title'],
                c['text'],
                c['page'],
                c['target'],
                '',
                **({'tab': c['tab']} if 'tab' in c else {}),
            )
            for c in cards
        ]
    for item in steps:
        item['title'] = action_title(item)
    explain_terms(steps)
    for item in steps:
        if len(item['title']) > TITLE_LIMIT:
            # A title is a few words on one line of the popup (owner record, 2026-11-11, item 10).
            raise SystemExit(f'{case}: step title {item["title"]!r} is longer than {TITLE_LIMIT}')
    return with_reasons(case, steps)


# Field terms a newcomer may not know, each explained once, on the first card that uses it
# (edi ADR-0120): a pattern searched in the card's text, and the sentence added to that card.
TERMS = [
    (
        r'Wyckoff position',
        (
            'A Wyckoff position is a set of points the space group treats alike, named by a '
            'letter; choosing it fixes the coordinates the symmetry allows.'
        ),
    ),
    (
        r'\bFCJ\b',
        (
            'The Finger-Cox-Jephcoat (FCJ) terms describe the asymmetry of low-angle peaks that '
            'comes from the heights of the sample and the detector (axial divergence).'
        ),
    ),
    (
        r'B iso\b',
        (
            'B iso is the isotropic displacement in Å²: how far an atom vibrates around its '
            'position, the same in every direction.'
        ),
    ),
    (r'\bs\.u\.', 'The s.u. is the standard uncertainty, the ± error of a value.'),
    (
        r'\bextinction\b',
        (
            'Extinction weakens the strongest reflections: in a near-perfect crystal the beam is '
            'used up by diffraction itself as it goes through.'
        ),
    ),
    (
        r'reduced χ²\)?\*\* is about',
        (
            'Reduced χ² compares the misfit with the measurement errors: about 1 is as close as '
            'the data allow.'
        ),
    ),
]


def explain_terms(steps: list[dict]) -> None:
    """Each field term explained once, on the first card whose text uses it."""
    for pattern, sentence in TERMS:
        first = next((s for s in steps if re.search(pattern, s['text'])), None)
        if first is not None and sentence not in first['text']:
            first['text'] += f' {sentence}'


# A card's title says what its step does (edi ADR-0120), never only the section it is in: the
# section's name, where it matters, opens the first card's text. By the step's check, the control
# and its row number filling `{n}`.
TITLE_WORDS = {
    'atomSite.label': 'Label site {n}',
    'atomSite.typeSymbol': 'Set the element of site {n}',
    'atomSite.wyckoffLetter': 'Set the Wyckoff letter of site {n}',
    'atomSite.occupancy': 'Set the occupancy of site {n}',
    'atomSiteAdp.iso': 'Set the displacement of site {n}',
    'atomSiteAdp.type': "Set site {n}'s displacement type",
    'alias.id': 'Name alias {n}',
    'alias.parameter': 'Pick the parameter of alias {n}',
    'constraint.id': 'Set the id of constraint {n}',
    'constraint.expression': 'Write constraint {n}',
    'background.position': 'Place background point {n}',
    'background.intensity': 'Set the intensity of point {n}',
    'excludedRegion.start': 'Start excluded region {n}',
    'excludedRegion.end': 'End excluded region {n}',
    'structures.name': 'Name the structure',
    'experiments.name': 'Name the experiment',
    'linkedStructure.scale': 'Set the scale',
    'parameters.nameFilter': 'Filter the table by name',
    'parameters.value': 'Type the start value',
    'spaceGroup.nameHM': 'Choose the space group',
    'cell.length_a': 'Set the cell length a',
    'background_estimate.n_points': 'Set the anchor points',
    'background_estimate.use_model': 'Subtract the calculated peaks',
    'refine_ls.thresholdSigma': 'Set the reflection cutoff',
    'peak.cutoff_fwhm': 'Set the peak cutoff',
    'jointFit.weight': 'Weigh experiment {n}',
}
APPEND_TITLES = {
    'aliases.append': 'Add alias {n}',
    'constraints.append': 'Add constraint {n}',
    'atomSites.append': 'Add site {n}',
    'background.append': 'Add background point {n}',
    'excludedRegions.append': 'Add excluded region {n}',
    'structures.create': 'Create the structure',
    'experiments.create': 'Create the experiment',
}
# Checks whose step always does the same thing.
CHECK_TITLES = {
    'free-menu': 'Open the Free column menu',
    'filters-clear': 'Clear the filters',
    'creating': 'Start a new project',
    'project': 'Create the project',
    'page:project': 'Open the Project page',
    'page:report': 'Open the Report page',
    'page:structure': 'Open the Structure page',
    'results-closed': 'Close the results',
    'background-estimated:': 'Estimate the background',
    'descent': 'Choose the descent',
    'stop-rule': 'Choose the stop rule',
    'chi-tolerance': 'Set the χ² tolerance',
    'max-iterations': 'Set the iteration limit',
    'fitting-mode': 'Choose the fitting mode',
    'web-dialog': 'Choose From web',
    'structures': 'Create a structure',
    'structure': 'Name the structure',
    'space-group': 'Choose the space group',
    'cell-a': 'Set the cell length a',
}
# Cards that only read: what the learner reads on them.
READ_TITLES = {
    'Fit results': 'Read the fit results',
    'After the fit': 'Read the fitted value',
    'Each dataset': 'Compare the datasets',
    'The estimated points': 'Read the estimated points',
    'Correlations': 'Read the correlations',
    'Correlations first': 'Read the correlations first',
}


def action_title(item: dict) -> str:  # noqa: PLR0911, PLR0912, PLR0914 - one branch per check kind
    """The step's title as the action it asks for; the given one where it names none."""
    title, check = item['title'], item.get('check', '')
    kind = check.split(':', 1)[0]
    bold = re.findall(r'\*\*(.+?)\*\*', item['text'])

    def fits(text: str) -> str:
        return text if len(text) <= TITLE_LIMIT else title

    if not check:
        if match := re.fullmatch(r'constraint\.expression\.(\d+)', item['target']):
            return f'Check constraint {int(match[1]) + 1}'
        return READ_TITLES.get(title, title)
    if check in CHECK_TITLES:
        return CHECK_TITLES[check]
    if kind in {'web-dialog', 'fitting-mode', 'descent', 'stop-rule', 'chi-tolerance'}:
        return CHECK_TITLES[kind]
    if kind in {'max-iterations', 'structures', 'structure', 'space-group', 'cell-a'}:
        return CHECK_TITLES[kind]
    if match := re.fullmatch(r'rows:([\w.]+)=(\d+)', check):
        words = APPEND_TITLES.get(match[1])
        return words.format(n=match[2]) if words else title
    if kind in {'field', 'pick', 'token'}:
        control, _, value = check.split(':', 1)[1].partition('=')
        if control in {'parameters.category', 'parameters.datablock'}:
            return fits(f'Show only {value}')
        match = re.fullmatch(r'(.+)\.(\d+)', control)
        base, row = (match[1], int(match[2]) + 1) if match else (control, 1)
        if base in TITLE_WORDS:
            return fits(TITLE_WORDS[base].format(n=row))
        item_ = dictionary_item(base)
        if item_ is not None:
            return fits(f'Set {item_["display_name"]}')
        return title
    if kind in {'tick', 'untick', 'share', 'unshare'} and len(bold) > 1:
        verb = {'tick': 'Free', 'untick': 'Fix', 'share': 'Share', 'unshare': 'Unshare'}[kind]
        words = bold[1]
        # A background row is named by its number: say what the number counts.
        if match := re.fullmatch(r'(\d+) (Intensity|Coefficient)', words):
            noun = 'point' if match[2] == 'Intensity' else 'term'
            words = f'background {noun} {match[1]}'
        return fits(f'{verb} {words}')
    if kind == 'free-choice':
        state, *shown = check.split(':')[1:]
        if shown == ['All categories']:
            return 'Free every parameter' if state == 'free' else 'Fix every parameter'
        return 'Free every row shown' if state == 'free' else 'Fix every row shown'
    named = [b for b in bold if '→' not in b]
    if kind == 'open' and named:
        return fits(f'Open {named[0]}')
    return title


WHY = yaml.safe_load((ROOT / 'tools/docs/app_tutorial_why.yml').read_text(encoding='utf-8'))
# Checks of Extra-tab steps that only choose where (a row's parameter, the table's filters).
WHERE = (
    'pick:parameters.',
    'free',
    'tick:',
    'untick:',
    'share:',
    'unshare:',
    'filters-clear',
    'max-iterations:',
    'open:',
)


def with_reasons(case: str, steps: list[dict]) -> list[dict]:
    """Each Extra-tab step with the short sentence saying why it is taken; one without is refused.

    The owner's rule (2026-11-11): an alias, a constraint, a minimizer setting, a fitting mode or
    an exclusion is never taken without its reason (tools/docs/app_tutorial_why.yml).
    """
    reasons = WHY.get(case, {})
    # Each constraint's id and expression, by its row, and the aliases it names.
    ids = {
        m[1]: m[2]
        for s in steps
        if (m := re.fullmatch(r'field:constraint\.id\.(\d+)=(.+)', s.get('check', '')))
    }
    expressions = {
        ids.get(m[1], m[1]): m[2]
        for s in steps
        if (
            m := re.fullmatch(
                r'field:constraint\.expression\.(\d+)=(.+)', s.get('check') or s.get('whyKey', '')
            )
        )
    }
    aliases = {
        m[1]: m[2]
        for s in steps
        if (m := re.fullmatch(r'field:alias\.id\.(\d+)=(.+)', s.get('check', '')))
    }

    def constraint_reason(constraint: str) -> str | None:
        return reasons.get(f'constraint:{constraint}') or reasons.get('constraints')

    def reason(check: str) -> str | None:
        if m := re.fullmatch(
            r'(?:rows:constraints\.append=|field:constraint\.(?:id|expression)\.)(\d+).*', check
        ):
            row = str(int(m[1]) - 1) if check.startswith('rows:') else m[1]
            # An opened example's constraint has no id step: its left-hand alias names it.
            lhs = re.fullmatch(r'field:constraint\.expression\.\d+=(\w+)\s*=.*', check)
            return constraint_reason(ids.get(row) or (lhs[1] if lhs else row))
        if m := re.fullmatch(
            r'(?:rows:aliases\.append=|field:alias\.id\.|pick:alias\.parameter\.)(\d+).*', check
        ):
            row = str(int(m[1]) - 1) if check.startswith('rows:') else m[1]
            alias = aliases.get(row, '')
            for constraint, expression in expressions.items():
                if re.search(rf'\b{re.escape(alias)}\b', expression):
                    return constraint_reason(constraint)
            return None
        for prefix, key in (
            ('descent:', 'descent'),
            ('stop-rule:', 'stop-rule'),
            ('chi-tolerance:', 'chi-tolerance'),
            ('field:background_estimate.', 'background-estimate'),
            ('field:jointFit.weight.', 'joint-weights'),
            ('field:refine_ls.thresholdSigma', 'reflection-cutoff'),
            ('field:peak.cutoff_fwhm', 'peak-cutoff'),
            ('token:background_estimate.', 'background-estimate'),
        ):
            if check.startswith(prefix):
                return reasons.get(key)
        if check.startswith('fitting-mode:'):
            return reasons.get('fitting-mode:' + check.split(':', 1)[1])
        return None

    for s in steps:
        # A card that only reads (an example's own constraint) is explained as the step it
        # stands for.
        check = s.get('whyKey') or s.get('check', '')
        # A shared parameter says why, on whichever tab it is ticked.
        if check.startswith('share:') and reasons.get('shared'):
            s['why'] = reasons['shared']
        if s.get('tab') != 'extras' or not check or check.startswith(WHERE):
            continue
        why = reason(check)
        if not why:
            raise SystemExit(
                f'{case}: the Extra-tab step {check!r} gives no reason (app_tutorial_why.yml)'
            )
        s['why'] = why
    # A step the app did before the tutorial reached it asks for nothing (app_tutorial_noops.tsv);
    # dropped once every reason is known: a dropped expression can explain the steps around it.
    # A constraint's expression the app suggests stays a step: the tutorial still teaches it, as
    # the Python one does, and asks the user to check it rather than type it.
    for s in steps:
        check = s.get('check', '')
        if (case, check) in NOOPS and (
            m := re.fullmatch(r'field:constraint\.expression\.(\d+)=(.+)', check)
        ):
            # Already as the step asks when it comes: a card to read, with nothing to do.
            s['text'] = (
                f'The app suggests the expression of constraint {int(m[1]) + 1}: check that it '
                f'reads **{m[2]}**.'
            )
            s.pop('check')
        # The first background point's position stays a step too: the app starts it with the data's
        # first position, which the tutorial's numbers are for.
        elif (case, check) in NOOPS and (
            m := re.fullmatch(r'field:background\.position\.(\d+)=(.+)', check)
        ):
            s['text'] = (
                f'Background point {int(m[1]) + 1} starts at the first measured position, '
                f'**{m[2]}**, the position this tutorial needs.'
            )
            s.pop('check')
    steps = [
        s
        for s in steps
        if (case, s.get('check', '')) not in NOOPS
        or s.get('check', '').startswith((
            'field:constraint.expression.',
            'field:background.position.',
        ))
    ]
    # A background with a point cleared on its own is compared point by point.
    cleared = set()
    for s in steps:
        check = s.get('check', '')
        if check.startswith('untick:'):
            cleared.add(check.removeprefix('untick:'))
        if 'expectWholeBackground' in s:
            s['expectWholeBackground'] = [
                prefix
                for prefix in s['expectWholeBackground']
                if not any(
                    path.startswith(prefix.replace('[', '.').replace(']', '')) for path in cleared
                )
            ]
    said = set()
    for s in steps:
        why = s.get('why', '')
        # Each relationship explained once in the tutorial, on the first step it explains; later
        # steps for it (its alias, its constraint) keep only their action.
        if why and why not in said:
            s['text'] = f'{s["text"]} {why}'
            said.add(why)
        s.pop('whyKey', None)
    return steps


def example_relations(case: str) -> list[dict]:
    """The constraints an opened example comes with that the Python tutorial creates in its setup.

    The example already holds them, so each is a card pointing at its expression on Analysis >
    Extra rather than a step that types it, as the Python tutorial teaches every one of them.
    """
    source = (TUTORIALS / f'{case}.py').read_text(encoding='utf-8')
    setup = source[: source.find('## Perform the analysis')]
    created = set(re.findall(r"\.constraints\.create\(id='([^']+)'", setup))
    return [
        # The example holds it already: a card to read, explained as the step that would type it.
        # The first opens the group, folded when the example opens, so its rows can be seen.
        step(
            "The example's constraints",
            ('Open **Constraints**. ' if row == 0 else '')
            + f'The example comes with constraint {row + 1}: its expression reads '
            f'**{expression}**.',
            'analysis',
            'group.constraint' if row == 0 else f'constraint.expression.{row}',
            'open:group.constraint' if row == 0 else '',
            tab='extras',
            whyKey=f'field:constraint.expression.{row}={expression}',
        )
        for row, (ident, expression) in enumerate(relations(case)[1])
        if ident in created
    ]


def label_case(name: str) -> str:
    """A dictionary name as an app label (app/src/label_case.hpp): its first word capitalised.

    A first word whose case is part of its meaning (a symbol, anything but plain letters) stays.
    """
    word = re.match(r'[^ (]*', name)[0]
    if word == 'id':
        return 'ID' + name[2:]
    if len(word) < 2 or word == 'sin' or not re.fullmatch(r'[a-z/-]+', word):
        return name
    return name[0].upper() + name[1:]


def parameter_words(path: str, variant: str = '') -> str:
    """A parameter as its table row names it: its row label, if any, and its short name.

    The short name is the variant's where the dictionary has one (an atom site's `adp_iso` is
    "B iso" on a Biso site, "U iso" on a Uiso one), as the app's ParameterItem shows it.
    """
    match = re.fullmatch(r'(?:\w+(?:\[[^\]]*\])?\.)*?(\w+)(?:\[([^\]]*)\])?\.(\w+)', path)
    if not match:
        return path
    owner, row, name = match.groups()
    wanted = owner.rstrip('s')
    items = [item for item in DICTIONARY['parameters'] if item['name'] == name]
    owned = [i for i in items if i['category'].rstrip('s') == wanted]
    item = (owned or items or [None])[0]
    if item is None:
        return f'{row} {name}' if row else name
    variants = item.get('variants') or {}
    display = label_case((variants.get(variant) or {}).get('display_name') or item['display_name'])
    return f'{row} {display}' if row else display


def site_variant(case: str, path: str, context: dict) -> str:
    """The displacement type of the atom site a path names, as the tutorial has left it."""
    site = re.search(r'atom_site(?:s|_aniso)\[([^\]]+)\]', path)
    if site is None:
        return ''
    if context.get('adp'):
        return context['adp']
    block = re.match(r'structures\[([^\]]+)\]', path)
    for structure in load_case(case).structures:
        if block and structure.name != block[1]:
            continue
        for item in structure.atom_sites:
            if str(getattr(item.id, 'value', item.id)) == site[1]:
                return str(getattr(item.adp_type, 'value', item.adp_type))
    return ''


def close_results() -> dict:
    """The step closing the fit results with their OK, after the card that reads them."""
    return step(
        'Close the results',
        'Close the results with **OK** in the dialog.',
        'analysis',
        'fit.results.ok',
        'results-closed',
    )


def scan_expectation(case: str) -> dict:
    """A scan's last progress line on its Command line page: files fitted, failed, χ² range."""
    page = CLI_PAGES / f'{case}.md'
    text = page.read_text(encoding='utf-8') if page.is_file() else ''
    rows = re.findall(r'(\d+/\d+) │\s+\d+\s+(\d+) │[^│]*│\s+\S+\s+(\S+?)-(\d\S*) │', text)
    if not rows:
        return {}
    files, failed, low, high = rows[-1]
    return {
        'files': files,
        'failed': failed,
        'range': f'{shown_number(low)}\N{EN DASH}{shown_number(high)}',
    }


def shown_number(value: str) -> str:
    """A number from a command-line table as the app shows it, 1.50e8 with a power of ten."""
    mantissa, _, power = value.partition('e')
    if not power:
        return value
    if '.' not in mantissa and len(mantissa.lstrip('-')) == 1:
        mantissa += '.00'
    mantissa = mantissa.ljust(4, '0') if '.' in mantissa else mantissa
    digits = str(int(power)).translate(str.maketrans('-0123456789', '⁻⁰¹²³⁴⁵⁶⁷⁸⁹'))
    return f'{mantissa}\N{MULTIPLICATION SIGN}10{digits}'


def experiment_names(case: str) -> list[str]:
    """The case project's experiments, in the project's order."""
    return [str(item.name) for item in load_case(case).experiments]


def dataset_words(case: str, expected: dict, context: dict) -> str:
    """What the results' dataset table shows when the project has several experiments."""
    names = experiment_names(case)
    if len(names) < 2 or 'scan' in case:
        return ''
    if context.get('mode') == 'independent':
        # Every experiment with free parameters is fitted, each on its own against its structure.
        named = {
            m[1]
            for path in expected.get('expectFree', [])
            if (m := re.match(r'experiments\[([^\]]+)\]', path))
        }
        # In the order the tutorial first frees them, as the table lists them.
        order = context.setdefault('experiments', [])
        new = sorted(name for name in named if name not in order)
        order += new
        fitted = [f'**{name}**' for name in order]
        earlier = [f'**{name}**' for name in order if name not in new]
        idle = [f'**{name}**' for name in names if name not in named]
        if not fitted:
            return ''
        if len(fitted) == 1:
            text = (
                f'Only {fitted[0]} has free parameters, so it alone is fitted: its row in this '
                'table has its R factors.'
            )
        else:
            again = ' and '.join(earlier)
            text = (
                'Each experiment with free parameters is fitted on its own: '
                + (
                    f'{again} again from where {"it" if len(earlier) == 1 else "they"} ended, and '
                    f'{" and ".join(f"**{name}**" for name in new)} for the first time.'
                    if new
                    else f'{again}, each again from where it ended.'
                )
                + " The reduced χ² above covers them together; this table gives each one's R "
                'factors.'
            )
        if idle:
            text += (
                f' {" and ".join(idle)} {"has" if len(idle) == 1 else "have"} nothing free yet, '
            )
            text += 'so its R factors stay empty.' if len(idle) == 1 else 'so theirs stay empty.'
        return text
    return (
        f'The reduced χ² above is for {"both" if len(names) == 2 else f"all {len(names)}"} '
        'datasets together, as is the **All datasets** row of this table. The rows below it give '
        "each dataset's R factors, so you can see whether one fits worse than the others."
    )


def stage_expectation(case: str, number: int) -> dict:
    """What a replay checks at a stage's fit: its free paths and the CLI fit's reduced chi2.

    The page prints chi2 to two decimals, so the replay allows 0.01.
    """
    title, paths = free_lists(case)[number - 1]
    text = (CLI_PAGES / f'{case}.md').read_text(encoding='utf-8')
    section = re.split(r'^## ', text, flags=re.MULTILINE)[1:]
    body = next(part for part in section if part.split('\n', 1)[0].strip() == title)
    done = re.findall(r'done · \w+ · \d+ iters · reduced χ² ([\d.]+)', body)
    if not done:
        raise SystemExit(f'{case}: stage {number} ({title}) has no fit result on its page')
    # A stage freeing a background's points frees them all, as the Python tutorial's loop does; the
    # page lists only the points the fit uses, inside the measured range.
    pattern = r'(.*\.background\[)[^\]]+\]\.intensity$'
    whole = sorted({m[1] for path in paths if (m := re.match(pattern, path))})
    return {
        'expectFree': sorted(paths),
        'expectWholeBackground': whole,
        'expectChi2': float(done[-1]),
        # Two decimals, or ten parts in a million for a fit that ends far from 1: the LATP scan
        # ends at 1.4e8 in both, up to 2.3 parts in a million apart.
        'expectChi2Tolerance': max(0.01, 1e-5 * float(done[-1])),
    }


def tags(case: str, metadata: dict) -> list[str]:
    """The case's tags, every facet of tags.json in order, as Examples shows them."""
    values = metadata['examples'][case]['values']
    facets = json.loads(TAGS.read_text(encoding='utf-8'))['tags']
    return [f'{facet}:{value}' for facet in facets for value in values.get(facet, []) if value]


def build() -> dict:
    """The manifest: the hand-written built-ins, then every case's tutorial, LBCO first."""
    current = json.loads(MANIFEST.read_text(encoding='utf-8'))
    # The three tours are written by tools/docs/interface_tours.py and stay.
    kept = [entry for entry in current['tutorials'] if entry['id'] in BUILT_INS]
    metadata = json.loads(METADATA.read_text(encoding='utf-8'))
    # An app-only example (ADR-0048) has no tutorial yet; the catalogue's cases do.
    registry = yaml.safe_load((ROOT / 'docs/user/cli/projects.yml').read_text(encoding='utf-8'))
    app_only = {row['id'] for row in registry['projects'] if row.get('app-only')}
    examples = [case for case in metadata['examples'] if case not in app_only]
    cases = sorted(examples, key=lambda case: case != GETTING_STARTED)
    tutorials = sorted(kept, key=lambda entry: BUILT_INS.index(entry['id']))
    # Each tour's estimated time beside its Tour tag (docs/user/lessons/timing.tsv).
    minutes = lesson_pages.minutes_by_id()
    for entry in tutorials:
        kept_tags = [t for t in entry.get('tags', []) if not t.startswith('time:')]
        entry['tags'] = (
            kept_tags[:1] + lesson_pages.time_tag(minutes.get(entry['id'])) + kept_tags[1:]
        )
    tutorials += lesson_pages.builtin_entries()
    titles = {case: case_title(metadata['examples'][case]) for case in cases}
    for case in cases:
        entry = metadata['examples'][case]
        title = titles[case]
        if list(titles.values()).count(title) > 1:
            # Two cases of one sample on one instrument: the calculation and the scan say
            # what they are.
            values = entry.get('values', {})
            if 'simulation' in values.get('purpose', []):
                title += ', calculated'
            elif 'sequential' in values.get('fittingMode', []):
                title += ', scan'
        tutorials.append({
            'id': case,
            'title': title,
            'description': entry.get('detail', ''),
            'project': 'temporary',
            'start': 'aside',
            'completion': ['keep', 'discard'],
            'stop': 'restore-user-project',
            'tags': tags(case, metadata),
            'steps': tutorial_steps(case),
        })
    return {'schema': current['schema'], 'tutorials': tutorials}


def case_title(entry: dict) -> str:
    """A case tutorial's title: its samples, then where it was measured."""
    origin = f' · {entry["origin"]}' if entry.get('origin') else ''
    return ' / '.join(entry['samples']) + origin


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    text = json.dumps(build(), indent=2, ensure_ascii=False) + '\n'
    if args.check:
        if MANIFEST.read_text(encoding='utf-8') != text:
            print('app/tutorials/manifest.json differs from the docs plans; run this script')
            return 1
        print('built-in tutorials match the docs plans')
        return 0
    MANIFEST.write_text(text, encoding='utf-8')
    print(f'wrote {MANIFEST.relative_to(ROOT)}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
