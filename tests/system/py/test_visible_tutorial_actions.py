"""Each built-in step teaches one visible control operation, including web-load substeps."""

import json
import re
from operator import itemgetter
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
WEB_IMPORTS = {
    'lesson-2.1': ('experiment',),
    'lesson-2.2': ('experiment',),
    'lesson-3.1': ('data',),
    'lesson-3.2': ('structure', 'data'),
    'lesson-3.17': ('structure', 'data'),
    'lesson-4.1': ('data',),
    'lesson-5.2': ('structure', 'experiment'),
    'lesson-5.3': ('structure', 'experiment'),
}


def scripts():
    entries = json.loads((ROOT / 'app/tutorials/manifest.json').read_text())['tutorials']
    for entry in entries:
        if 'steps' not in entry:
            pages = json.loads((ROOT / 'app/tutorials' / entry['tour']).read_text())['pages']
            entry['steps'] = [step for page in pages for step in page['steps']]
    return entries


# Actions that one control takes: the control its card must name, from the action's argument. The
# walk of test_required_tutorial_replays finds each of them on screen in the running app.
CONTROLS = {
    'atom-type': lambda argument: 'atomSite.typeSymbol.' + argument.partition('=')[0],
    'current': lambda argument: argument.partition('=')[0],
    'load-options': lambda _: r'onlineLoad\.row\.\d+',
    'magnetic-group': lambda _: 'magnetic.add',
    'report-saved': lambda _: 'report.save',
    'shown-experiment': lambda _: r'experiments\.row\.\d+',
    'value': lambda argument: 'parameters.value@' + argument.partition('=')[0],
    'web-asked': lambda argument: (
        'experiments.load.dataAddress' if argument == 'address' else 'experiments.load.dataWeb'
    ),
    'zoomed': lambda argument: 'chart.view.main' if argument else 'chart.toolbar.reset',
}
ARGUMENTS = {
    'atom-type': r'\d+=[A-Z][a-z]?',
    'current': r'[\w.]+=\d+',
    'load-options': r'data:[\w-]+',
    'magnetic-group': r'\d+\.\d+',
    'report-saved': r'',
    'shown-experiment': r'\w+',
    'value': r'[\w.]+=-?\d+(\.\d+)?',
    'web-asked': r'address|data',
    'zoomed': r'(\d+(\.\d+)?,\d+(\.\d+)?)?',
}
# What the app does by itself on one click or in one file window, checked with that action: the
# card's control, the action and what follows from it.
FOLLOWS = [
    ('project.saveAs.folder', 'menu-closed:project.saveAs.folder', r'saved-as:[^;]*[^;\s][^;]*'),
    ('project.load.folder', 'menu-closed:project.load.folder', r'opened:[^;]*[^;\s][^;]*'),
    (
        'experiments.instrument.export',
        'menu-closed:experiments.instrument.export',
        r'instrument-exported:[\w.-]+',
    ),
    (
        'experiments.instrumentFile',
        'menu-closed:experiments.instrumentFile',
        r'instrument-file:[\w.-]+',
    ),
    (
        'experiments.createDialog.create',
        'rows:experiments.createDialog.create=1',
        r'current:experiments\.list=0',
    ),
    ('dataLoad.options.ok', r'web-row:data:[\w-]+=\w+', r'data-file:[\w.-]+'),
    # The scale box is ticked when the question opens: the card asks to leave it so.
    ('dataLoad.background', 'checked:dataLoad.background=false', r'checked:dataLoad\.scale=true'),
]


def one_action(target, check):
    """The check without what follows from its one action by itself."""
    action, separator, following = check.partition(';')
    known = separator and any(
        target == control and re.fullmatch(first, action) and re.fullmatch(second, following)
        for control, first, second in FOLLOWS
    )
    return action if known else check


def control_error(target, verb, argument):
    if not re.fullmatch(ARGUMENTS[verb], argument):
        return 'the action must name exactly one thing'
    if verb == 'zoomed' and argument:
        low, high = map(float, argument.split(','))
        if not low < high:
            return 'the action must name exactly one thing'
    wanted = CONTROLS[verb](argument)
    same = re.fullmatch(wanted, target) if '\\d' in wanted else target == wanted
    return '' if same else 'the action belongs to another control'


def visible_action_errors(steps):  # noqa: PLR0912, PLR0914 - independently classified card commands
    # These operations require multiple separately editable GUI controls under the
    # visible-step rule; their aggregated payload is not one group-header action.
    composite = {
        'download',
        'sites',
        'aliases',
        'group',
        'adp-type',
        'adp-iso',
        'background-points',
        'background-named',
        'constraint',
        'data',
    }
    primitive = {
        '',
        'fitted',
        'page',
        'open',
        'creating',
        'text',
        'project',
        'stop-rule',
        'max-iterations',
        'category',
        'filters-clear',
        'free',
        'param',
        'fitting-mode',
        'selected',
        'changed',
        'background-estimated',
        'example',
        'examples-search',
        'pick',
        'field',
        'token',
        'checked',
        'shown',
        'hidden',
        'undo',
        'menu',
        'menu-closed',
        'opened',
        'opened-local',
        'saved-as',
        'structure-file',
        'rows',
        'rows-at-most',
        'free-menu',
        'free-choice',
        'tick',
        'untick',
        'share',
        'unshare',
        'reflection-excluded',
        'web-dialog',
        'web-search',
        'web-row',
        'experiment',
        'structures',
        'structure',
        'space-group',
        'cell-a',
        'name-filter',
        'scale',
        'files-saved',
        'fit-done',
        'fit-running',
        'fit-stopped',
        'results-open',
        'results-closed',
        'descent',
        'chi-tolerance',
        *CONTROLS,
    }
    errors = []
    estimate_settings = {}
    for index, step in enumerate(steps):
        target = step['target']
        check = one_action(target, step.get('check', ''))
        verb, _, argument = check.partition(':')
        if verb not in primitive | composite:
            errors.append((
                index,
                'unclassified operation requires a visible-control contract',
                check,
            ))
        # On the confirmation card the constraint is the outcome of one real OK click.
        confirms_constraint = (
            verb == 'constraint'
            and target == 'entry.question.ok'
            and re.fullmatch(r'[\w.-]+:[^=;]+=[^=;]+', argument)
        )
        if ';' in check or (verb in composite and not confirms_constraint):
            errors.append((index, 'composite action', check))
        if verb == 'examples-search' and (
            step['target'] != 'examples.search' or not argument.strip()
        ):
            errors.append((index, 'example search must name one query on the search field', check))
        if verb == 'pick':
            control, _, option = argument.partition('=')
            if not control or control != step['target'] or not option.strip():
                errors.append((index, 'choice must name one option on the named control', check))
        if verb in {'tick', 'untick', 'share', 'unshare'}:
            column = 'free' if verb in {'tick', 'untick'} else 'shared'
            if not argument or ',' in argument or target != f'parameters.{column}@{argument}':
                errors.append((index, 'one action must name exactly one parameter cell', check))
        if verb in {'field', 'token', 'checked', 'rows'}:
            control, _, value = argument.partition('=')
            title_edit = control == 'project.title' and target in {
                'text.apply',
                'appBar.button.undo',
            }
            if not value or (target != control and not title_edit):
                errors.append((
                    index,
                    'the checked value must belong to the taught control',
                    check,
                ))
            if verb in {'field', 'token'} and target == control:
                estimate_settings[control] = value
        if verb == 'web-search' and target != 'onlineLoad.search':
            errors.append((
                index,
                'the web Search action must use the visible Search button',
                check,
            ))
        if verb in CONTROLS and (reason := control_error(target, verb, argument)):
            errors.append((index, reason, check))
        # A row of measured data opens a question first; its OK loads that row.
        asked = 'load-options:' + argument.partition('=')[0]
        answers = target == 'dataLoad.options.ok' and any(
            row.get('check') == asked for row in steps[:index]
        )
        if verb == 'web-row' and not (target.startswith('onlineLoad.row.') or answers):
            errors.append((index, 'a web result must be selected through a visible row', check))
        if verb in {'fit-running', 'fit-stopped'} and (
            step['target'] != 'statusBar.fit.button' or check != verb
        ):
            errors.append((index, 'fit start or stop must use the visible fit button', check))
        if verb == 'background-estimated' and '=' in check:
            expected = ','.join(
                f'{name}={estimate_settings.get(control, "")}'
                for name, control in (
                    ('points', 'background_estimate.n_points'),
                    ('model', 'background_estimate.use_model'),
                )
            )
            if (
                target != 'background.estimate'
                or argument != expected
                or any(not word.partition('=')[2] for word in expected.split(','))
            ):
                errors.append((index, 'estimate settings and Apply share a step', check))
        if verb == 'structures' and int(check.split(':', 1)[1]) > 1:
            errors.append((index, 'multiple Create actions', check))
        if verb == 'download':
            kind = check.split(':', 2)[1]
            expected = [
                'structures.load' if kind == 'structure' else 'experiments.load',
                'structures.load.web' if kind == 'structure' else 'experiments.load.experimentWeb',
                'onlineLoad.search',
                'onlineLoad.row.0',
            ]
            # This is the independently declared four-control workflow, not the
            # generated controller's claim that one download has completed.
            observed = [row['target'] for row in steps[max(0, index - 3) : index + 1]]
            if observed != expected:
                errors.append((index, 'web load lacks four visible steps', expected))
    return errors


def declared_web_kinds(entry):
    # The numbered lessons' authored procedures distinguish importing an empty
    # experiment setup from loading observed data into an existing experiment.
    return WEB_IMPORTS.get(entry['id'], ())


def web_workflow_errors(steps, kinds):
    targets = [row['target'] for row in steps]
    kinds_by_menu = {
        'structures.load.web': 'structure',
        'experiments.load.experimentWeb': 'experiment',
        'experiments.load.dataWeb': 'data',
    }
    starts = [i for i, target in enumerate(targets) if target in kinds_by_menu]
    observed, errors = [], []
    previous = -1
    for index, start in enumerate(starts):
        end = starts[index + 1] if index + 1 < len(starts) else len(steps)
        kind = kinds_by_menu[targets[start]]
        observed.append(kind)
        prior = targets[previous + 1 : start]
        if kind == 'structure':
            opened = 'structures.load' in prior
        elif kind == 'data':
            opened = any(target.startswith('experiments.loadData.') for target in prior)
        else:
            opened = 'experiments.load' in prior
        if not opened:
            errors.append('missing visible Load menu')
        remaining = targets[start + 1 : end]
        if 'onlineLoad.search' not in remaining or 'onlineLoad.row.0' not in remaining:
            errors.append('missing visible Search or row click')
        elif remaining.index('onlineLoad.search') > remaining.index('onlineLoad.row.0'):
            errors.append('row click precedes Search')
        previous = start
    if tuple(observed) != tuple(kinds):
        errors.append('web-load inventory differs from the independent numbered lesson procedure')
    return errors


@pytest.mark.parametrize('entry', scripts(), ids=itemgetter('id'))
def test_every_authored_step_is_one_visible_operation(entry):
    assert not web_workflow_errors(entry['steps'], declared_web_kinds(entry)), (
        'Each import has visible Load, From online database, Search and row steps in order: '
        + entry['id']
    )
    assert not visible_action_errors(entry['steps']), (
        'Every built-in operation uses separate Load, From online database, Search and row steps: '
        + entry['id']
        + ' / '
        + repr(visible_action_errors(entry['steps']))
    )


@pytest.mark.parametrize(
    'check',
    [
        'download:structure:sample=sample',
        'sites:A 0 0 0,B 1 1 1',
        'param:a=1;param:b=2',
        'aliases:a=site.x',
        'group:free:Cell',
        'background-estimated:points=21',
        'unrecognized:multiple-actions',
    ],
)
def test_hidden_multi_control_action_is_detected_even_when_its_target_exists(check):
    assert visible_action_errors([{'target': 'structures.load', 'check': check}]), (
        'A rendered target cannot make an aggregated action a visible single-control lesson'
    )


def test_search_choices_and_fit_actions_stay_on_their_own_controls():
    cards = [
        {'target': 'examples.search', 'check': 'examples-search:LBCO'},
        {'target': 'parameters.category', 'check': 'pick:parameters.category=Magnetic moments'},
        {'target': 'statusBar.fit.button', 'check': 'fit-running'},
        {'target': 'statusBar.fit.button', 'check': 'fit-stopped'},
        {'target': 'entry.question.ok', 'check': 'constraint:biso_Ba:biso_Ba = biso_La'},
    ]
    assert not visible_action_errors(cards), (
        'Search, one choice, fit start, fit stop and constraint confirmation are separate visible actions'
    )
    for card in cards:
        assert visible_action_errors([{**card, 'target': 'project.title'}]), (
            'An action on the wrong visible control cannot satisfy the lesson contract'
        )
        assert visible_action_errors([{**card, 'check': card['check'] + ';fit-done'}]), (
            'Each of the new action forms still rejects a second operation on the same card'
        )


@pytest.mark.parametrize('missing', range(4))
def test_deleting_any_visible_web_action_keeps_the_independent_recipe(missing):
    steps = [
        {'target': target}
        for target in [
            'structures.load',
            'structures.load.web',
            'onlineLoad.search',
            'onlineLoad.row.0',
        ]
    ]
    assert not web_workflow_errors(steps, ['structure']), (
        'The independent four-control web recipe has a positive control'
    )
    del steps[missing]
    assert web_workflow_errors(steps, ['structure']), (
        'Deleting any visible control cannot delete the independent web-load obligation'
    )


ACTIONS = [
    ('atomSite.typeSymbol.2', 'atom-type:2=Co'),
    ('background.list', 'current:background.list=3'),
    ('onlineLoad.row.0', 'load-options:data:some-data'),
    ('magnetic.add', 'magnetic-group:62.441'),
    ('report.save', 'report-saved'),
    ('experiments.row.1', 'shown-experiment:lab'),
    ('parameters.value@iso_magneticmode.1.value', 'value:iso_magneticmode.1.value=0'),
    ('experiments.load.dataAddress', 'web-asked:address'),
    ('chart.view.main', 'zoomed:10,40'),
    ('chart.toolbar.reset', 'zoomed'),
]


@pytest.mark.parametrize(('target', 'check'), ACTIONS, ids=[check for _, check in ACTIONS])
def test_each_single_action_belongs_to_its_own_control(target, check):
    assert not visible_action_errors([{'target': target, 'check': check}]), (
        'One action on the control it names is one visible operation'
    )
    for wrong in ('', 'project.title', target + '.other'):
        assert visible_action_errors([{'target': wrong, 'check': check}]), (
            'The same action on another control, or on none, is refused'
        )
    assert visible_action_errors([{'target': target, 'check': check + ';fit-done'}]), (
        'A second operation on the same card is refused'
    )


def test_every_bound_action_has_a_control():
    assert {check.partition(':')[0] for _, check in ACTIONS} == set(CONTROLS) == set(ARGUMENTS), (
        'Each action tied to a control has an example, a form and a refusal here'
    )


@pytest.mark.parametrize(
    ('target', 'check'),
    [
        ('experiments.instrumentFile', 'menu-closed:experiments.instrumentFile;fit-done'),
        ('project.title', 'menu-closed:experiments.instrumentFile;instrument-file:lemans.irf'),
        ('dataLoad.background', 'checked:dataLoad.background=false;checked:dataLoad.scale=false'),
        (
            'experiments.createDialog.create',
            'rows:experiments.createDialog.create=1;current:experiments.list=0;fit-done',
        ),
        ('dataLoad.options.ok', 'web-row:data:some-data=sample;data-file:some.xye'),
        ('project.saveAs.folder', 'menu-closed:project.saveAs.folder;saved-as:x;fit-done'),
        ('project.load.folder', 'menu-closed:project.load.folder;opened:x;structures:2'),
    ],
)
def test_a_second_operation_cannot_pass_as_what_follows(target, check):
    assert visible_action_errors([{'target': target, 'check': check}]), (
        "Only what the app does by itself after the card's one action may stand beside it"
    )


def test_the_load_question_answers_the_row_chosen_before_it():
    row = {'target': 'onlineLoad.row.0', 'check': 'load-options:data:some-data'}
    accept = {'target': 'dataLoad.options.ok', 'check': 'web-row:data:some-data=sample'}
    assert not visible_action_errors([row, accept]), 'The row and the OK are two visible steps'
    other = {**accept, 'check': 'web-row:data:other-data=sample'}
    assert visible_action_errors([row, other]), 'An OK cannot load a row nobody chose'
