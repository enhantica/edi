"""Owner 7101f0fd9: cumulative stages, collective actions and visible app names."""

import re
import shlex
import textwrap

import pytest
import yaml

from tests.fixtures.tutorial_cases.command_line import actions
from tests.fixtures.tutorial_cases.contract import CASES, ROOT, interfaces_for
from tests.fixtures.tutorial_cases.stages import AppPopulation, app_population, observe
from tests.fixtures.tutorial_cases.strategy import (
    app_labels,
    assert_app_group_actions,
    assert_app_names,
    assert_code_group_actions,
    assert_command_group_actions,
    assert_strategy,
)
from tests.integration.py.test_tutorial_docs_presentation import authored_lessons
from tests.integration.py.test_tutorial_fit_stages import lesson_cards, source
from tools.docs.lesson_pages import page

LABELS = app_labels(
    (ROOT / 'tests/fixtures/dictionary_display/metadata_reference.hpp').read_text()
)


@pytest.fixture(scope='module')
def lesson_sources():
    records = {
        record['id']: record for section in authored_lessons().values() for record in section
    }
    successors = yaml.safe_load((ROOT / 'docs/user/lessons/case-successors.yml').read_text())[
        'successors'
    ]
    return records, successors


def app_text(lesson):
    # Targets and check paths remain internal. This is the actual card prose.
    return '\n'.join(str(card.get('text', '')) for card in lesson_cards(lesson))


def shell_group_actions(written):
    for line in written.replace('\\\n', '').splitlines():
        if line.startswith(('python -m edi fit ', 'python -m edi calc ')):
            yield ('fit', '', '')
        if not line.startswith('perl -pi -e '):
            continue
        _, _, _, script, *files = shlex.split(line)
        for file in files:
            literal_row = re.fullmatch(r's/\^([\w. -]+)\$/[^/]*/', script)
            # A pattern or range applies to a whole category. A literal row
            # substitution is still an individual edit, even in a shell block.
            if file.endswith('.edi') and literal_row:
                yield ('edit', file, literal_row[1])


@pytest.mark.parametrize('case', [case for case in CASES if 'python' in interfaces_for(case)])
@pytest.mark.parametrize('surface', ['script', 'notebook'])
def test_python_tutorial_uses_one_action_for_large_parameter_groups(case, surface):
    assert_code_group_actions(observe(source(case, surface)))


@pytest.fixture(scope='module')
def app_populations(request, lesson_sources):
    records, successors = lesson_sources
    lesson_ids = {
        successors[item.callspec.params['case']]['lesson']
        for item in request.session.items
        if getattr(item, 'module', None) is request.module
        and getattr(item, 'originalname', '')
        == 'test_app_tutorial_uses_group_actions_and_actual_table_parameter_names'
    }
    starts = {
        row['case'] for ident in lesson_ids for row in records[ident]['start'].get('cases', [])
    }
    return {case: app_population(case) for case in sorted(starts)}


@pytest.mark.parametrize('case', [case for case in CASES if 'app' in interfaces_for(case)])
@pytest.mark.parametrize('surface', ['built-in', 'docs'])
def test_app_tutorial_uses_group_actions_and_actual_table_parameter_names(
    case, surface, app_populations, lesson_sources
):
    records, successors = lesson_sources
    lesson = successors[case]['lesson']
    record = records[lesson]
    assert 'app' in record['interfaces'], 'The replacement lesson keeps the App interface'
    populations = [app_populations[row['case']] for row in record['start'].get('cases', [])]
    population = populations[0] if len(populations) == 1 else None
    table_names = {name for item in populations for name in item.table_names}
    datablock_names = {name for item in populations for name in item.datablock_names}
    written = app_text(lesson) if surface == 'built-in' else page(record, 'app', records)
    assert written.strip(), 'The current App lesson has visible instructions'
    assert_app_group_actions(written, population)
    assert_app_names(written, LABELS, table_names, datablock_names)


@pytest.mark.parametrize('case', [case for case in CASES if 'cli' in interfaces_for(case)])
def test_command_line_tutorial_edits_large_parameter_groups_together(case, lesson_sources):
    records, successors = lesson_sources
    record = records[successors[case]['lesson']]
    assert 'cli' in record['interfaces'], 'The replacement lesson keeps the CLI interface'
    written = page(record, 'cli', records)
    assert written.strip(), 'The current Command line lesson has visible instructions'
    delivered = [
        textwrap.dedent(block).rstrip()
        for block in re.findall(r'^ {4}```bash\n(.*?)^ {4}```$', written, re.MULTILINE | re.DOTALL)
    ]
    expected = [
        '\n'.join(line.rstrip() for line in step['cli'].splitlines()).rstrip()
        for step in record['steps']
        if step.get('cli')
    ]
    assert delivered == expected, 'The rendered CLI lesson retains each authored command in order'
    assert_command_group_actions(actions(written))
    assert_command_group_actions(shell_group_actions('\n'.join(delivered)))


GOOD = """project.display.pattern()
structure.cell.length_a.free = True
experiment.scale.free = True
project.analysis.fit()
for point in experiment.background:
    point.intensity.free = True
project.analysis.fit()
experiment.instrument_profile.broad_gauss_u.free = True
project.analysis.fit()
"""


@pytest.mark.parametrize(
    'escape',
    [
        'profile-first',
        'two-new-blocks',
        'coordinates-and-adps',
        'accepted-fixed',
        'reset-all',
        'fix-free-between-fits',
        'late-alignment',
        'upstream-excuse',
    ],
)
def test_strategy_observer_refuses_each_withdrawn_or_non_cumulative_route(escape):
    assert_strategy(observe(GOOD))
    if escape == 'profile-first':
        broken = GOOD.replace(
            'structure.cell.length_a', 'experiment.instrument_profile.broad_gauss_v'
        )
    elif escape in {'two-new-blocks', 'upstream-excuse'}:
        broken = GOOD.replace(
            'for point in experiment.background:',
            'experiment.instrument_profile.broad_gauss_v.free = True\n'
            'for point in experiment.background:',
        )
        if escape == 'upstream-excuse':
            broken = '# Follow diffraction-lib instead because its cycles merge blocks.\n' + broken
    elif escape == 'coordinates-and-adps':
        broken = GOOD + (
            'structure.atom_sites["A"].fract_x.free = True\n'
            'structure.atom_sites["A"].adp_iso.free = True\nproject.analysis.fit()\n'
        )
    elif escape == 'accepted-fixed':
        broken = GOOD.replace(
            'experiment.instrument_profile.broad_gauss_u.free',
            'experiment.scale.free = False\nexperiment.instrument_profile.broad_gauss_u.free',
        )
    elif escape == 'reset-all':
        broken = GOOD.replace(
            'experiment.instrument_profile.broad_gauss_u.free',
            'for parameter in project.free_parameters:\n    parameter.free = False\n'
            'experiment.instrument_profile.broad_gauss_u.free',
        )
    elif escape == 'fix-free-between-fits':
        broken = GOOD + (
            'experiment.scale.free = False\nexperiment.scale.free = True\nproject.analysis.fit()\n'
        )
    else:
        broken = GOOD + 'structure.cell.length_b.free = True\nproject.analysis.fit()\n'
    if escape == 'late-alignment':
        independent = "project.analysis.fitting_mode = 'independent'\n"
        assert_strategy(
            observe(
                independent
                + GOOD
                + 'another_experiment.scale.free = True\nproject.analysis.fit()\n'
            )
        )
        with pytest.raises(AssertionError, match='complete alignment'):
            assert_strategy(observe(independent + broken))
    with pytest.raises(AssertionError, match='Gate 3/4:'):
        assert_strategy(observe(broken))


def test_constraint_dependent_can_be_fixed_while_accepted_independent_parameters_stay_free():
    code = (
        GOOD
        + """structure.atom_sites['A'].adp_iso.free = True
structure.atom_sites['B'].adp_iso.free = True
project.analysis.fit()
structure.atom_sites['B'].adp_iso.free = False
project.analysis.aliases.create(id='a', param=structure.atom_sites['A'].adp_iso)
project.analysis.aliases.create(id='b', param=structure.atom_sites['B'].adp_iso)
project.analysis.constraints.create(id='b', expression='b = a')
project.analysis.fit()
"""
    )
    assert_strategy(observe(code))
    collective = code.replace(
        "structure.atom_sites['A'].adp_iso.free = True\n"
        "structure.atom_sites['B'].adp_iso.free = True",
        'for site in structure.atom_sites:\n    site.adp_iso.free = True',
    )
    assert_strategy(observe(collective))
    unrelated = code.replace("expression='b = a'", "expression='a = b'")
    with pytest.raises(AssertionError, match='accepted independent parameters stay free'):
        assert_strategy(observe(unrelated))
    with pytest.raises(AssertionError, match='never fix an accepted parameter and free it again'):
        assert_strategy(
            observe(
                code + "structure.atom_sites['B'].adp_iso.free = True\nproject.analysis.fit()\n"
            )
        )


@pytest.mark.parametrize('count', [3, 4, 14])
@pytest.mark.parametrize('action', ['free', 'fix'])
def test_group_action_observer_distinguishes_few_named_members_from_a_collection(count, action):
    named = '\n'.join(
        f'experiment.background[{index}].intensity.free = {action == "free"}'
        for index in range(count)
    )
    plan = observe(named)
    if count <= 3:
        assert_code_group_actions(plan)
    else:
        with pytest.raises(AssertionError, match='one collection action'):
            assert_code_group_actions(plan)
    assert_code_group_actions(
        observe('for point in experiment.background:\n    point.intensity.free = True')
    )
    prose = '## Background\n' + '\n'.join(
        f'- {action.title()} `Background {index} intensity`' for index in range(count)
    )
    cli = [
        (
            'free-rows' if action == 'free' else 'edit',
            'experiment.edi',
            f'{index} 20 100' + ('()' if action == 'free' else ''),
        )
        for index in range(count)
    ]
    if count <= 3:
        assert_app_group_actions(prose)
        assert_command_group_actions(cli)
    else:
        with pytest.raises(AssertionError, match='Free header'):
            assert_app_group_actions(prose)
        with pytest.raises(AssertionError, match='edited together'):
            assert_command_group_actions(cli)
    assert_command_group_actions([
        ('free-rows', 'experiment.edi', '\n'.join(row[2] for row in cli))
    ])


@pytest.mark.parametrize(
    'name',
    [
        'experiment.background[1].intensity',
        'cell.length_a',
        'calib_twotheta_offset',
        'nonexistent control',
    ],
)
@pytest.mark.parametrize('style', ['code', 'bold', 'plain', 'fenced'])
def test_app_name_observer_refuses_paths_and_invented_parameter_labels(name, style):
    assert_app_names('Free `U`, `V` and `W`.', LABELS)
    assert_app_names('Free `B iso`.', LABELS)
    assert_app_names(
        'Choose **spodi** in the datablock filter, then tick **Free** for **Peak mixing**.',
        LABELS,
        datablock_names={'spodi'},
    )
    with pytest.raises(AssertionError, match='actual project block'):
        assert_app_names(
            'Choose **invented** in the datablock filter, then tick **Free** for **Absorption**.',
            LABELS,
            datablock_names={'spodi'},
        )
    with pytest.raises(AssertionError, match='actual dictionary table label'):
        assert_app_names('Free **spodi**.', LABELS, datablock_names={'spodi'})
    assert_app_names('Free `Ba B iso`.', LABELS, {'Ba B iso'})
    with pytest.raises(AssertionError, match='Gate 3/4:'):
        assert_app_names('Free `Invented B iso`.', LABELS, {'Ba B iso'})
    subject = {
        'code': f'`{name}`',
        'bold': f'**{name}**',
        'plain': name,
        'fenced': f'\n```text\n{name}\n```',
    }[style]
    with pytest.raises(AssertionError, match='Gate 3/4:'):
        assert_app_names('Free ' + subject + '.', LABELS)


@pytest.mark.parametrize('stage', ['first', 'later'])
def test_combined_blocks_require_a_reason_in_their_own_stage(stage):
    first = """# ### Alignment and magnetic moments
# Free the scale, cell and magnetic moments together because their intensities are coupled.
experiment.scale.free = True
structure.cell.length_a.free = True
structure.atom_site_moment['Co'].crystalaxis_y.free = True
project.analysis.fit()
"""
    later = (
        GOOD
        + """# ### Atomic positions and displacements
# Free coordinates and displacement together because separating them leaves a worse fit.
structure.atom_sites['A'].fract_x.free = True
structure.atom_sites['A'].adp_iso.free = True
project.analysis.fit()
"""
    )
    code = first if stage == 'first' else later
    assert_strategy(observe(code))
    missing = '\n'.join(line for line in code.splitlines() if 'because' not in line)
    for mutation in [
        missing,
        missing.replace('# ###', '# Together because the earlier blocks need coupling.\n# ###'),
        '# ### Earlier stage\n# Because coordinates and displacement couple in this earlier fit.\n'
        + missing,
        code + '# ### New stage without a new block\nproject.analysis.fit()\n',
    ]:
        with pytest.raises(AssertionError, match='Gate 3/4:'):
            assert_strategy(observe(mutation))


def test_group_action_observer_keeps_actual_partial_groups_distinct_from_whole_groups():
    population = AppPopulation(type('Project', (), {'structures': [], 'experiments': []})())
    for label in ['U', 'V', 'W', 'X', 'Y']:
        path = 'experiment.instrument_profile.' + label
        population[path] = ('peak widths', 'bank')
        population.table_members[label] = {path}
    subset = '\n'.join('Tick **Free** for **' + label + '**.' for label in ['U', 'V', 'W', 'Y'])
    assert_app_group_actions(subset, population)
    for damage in [subset + '\nTick **Free** for **X**.', subset.replace('**Y**', '**Invented**')]:
        with pytest.raises(AssertionError, match='Free header'):
            assert_app_group_actions(damage, population)
    assert_app_group_actions('Choose **Peak widths**, then **Free All**.', population)


def test_group_action_observer_does_not_count_datablock_names_or_explanatory_sentences_as_members():  # noqa: E501 - stable full requirement identity
    population = AppPopulation(type('Project', (), {'structures': [], 'experiments': []})())
    population.datablock_names = {'bank1', 'bank2', 'bank3', 'bank4'}
    assert_app_group_actions(
        'Tick **Free** for **Peak broadening** rows of '
        '**bank1**, **bank2**, **bank3** and **bank4**, then press **Fit**.',
        population,
    )
    assert_app_group_actions(
        'Free the moment components the magnetic space group allows. They start at zero, '
        'where the intensity has no slope, so the fit starts them at 1 and says so.'
    )
    with pytest.raises(AssertionError, match='Free header'):
        assert_app_group_actions('Free A, B, C and D. The following sentence explains why.')


def test_actual_datablock_selector_lists_accept_commas_but_refuse_unknown_or_empty_names():
    text = (
        'Tick **Free** for **Instrument** rows the stage names of '
        '**bank1**, **bank2**, **bank3** and **bank4**, choosing each in the datablock filter.'
    )
    blocks = {'bank1', 'bank2', 'bank3', 'bank4'}
    assert_app_names(text, LABELS, datablock_names=blocks)
    for damage in [text.replace('bank4', 'invented'), text.replace('**bank4**', '****')]:
        with pytest.raises(AssertionError, match='actual project block'):
            assert_app_names(damage, LABELS, datablock_names=blocks)
