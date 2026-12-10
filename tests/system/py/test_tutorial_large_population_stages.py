"""Full native relation-graph eligibility for the large single-crystal tutorial."""

import pytest

from tests.integration.py import test_tutorial_fit_stages as stages

tutorial_models = stages.tutorial_models
tutorial_model = stages.tutorial_model


@pytest.fixture(scope='module')
def joint_fit_lesson():
    _, records = stages.lesson_pages.load(stages.ROOT / 'docs/user/lessons')
    record = records['6.4']
    population = stages.app_population('sc-neut-tof_taurine-senju')
    assert [experiment.name for experiment in population.project.experiments] == ['senju'], (
        'The taurine witness opens as one named experiment'
    )
    assert [bank.name for bank in population.patterns] == [f'senju_{i}' for i in range(1, 7)], (
        'The independent taurine witness retains each of the six measured banks in order'
    )
    # The App demonstrates the shared relation graph. The subsequent manual-tie
    # comparison is explicitly a Python/CLI exercise, on a separate project.
    [fit] = [step for step in record['steps'] if step['action'] == 'Run the joint fit.']
    expected = stages.observe(fit['python'], {'project': population.project})['cycles']
    assert len(expected) == 1, 'The shared joint-fit stage has exactly one Python fitting cycle'
    return records, population, expected


def test_app_tutorial_teaches_the_same_fitting_groups_cycles_and_constraints(joint_fit_lesson):
    _, population, expected = joint_fit_lesson
    cards = stages.lesson_cards('6.4')
    assert stages.app_cycles(cards, population) == expected, (
        'The numbered App lesson frees and fits the same groups as its independent Python witness'
    )
    operations = [card.get('check', '') for card in cards]
    identity = 'experiments.senju_1.extinction.coefficient_11'
    assert [op for op in operations if op in {f'unshare:{identity}', f'share:{identity}'}] == [
        f'unshare:{identity}',
        f'share:{identity}',
    ], 'The App first removes and then restores the same shared extinction coefficient'
    assert operations.index(f'share:{identity}') < operations.index('fit-done'), (
        'The original sharing relation is restored before the joint fit'
    )
    assert len(population.project.analysis.constraints) == 0, (
        'The shared example uses no manual algebraic constraints'
    )


def test_app_docs_teach_the_same_fit_stages_as_the_executable_tutorial(joint_fit_lesson):
    records, population, expected = joint_fit_lesson
    record = records['6.4']
    rendered = stages.lesson_pages.page(record, 'app', records)
    assert stages.prose_cycles(rendered, population) == expected, (
        'The rendered App instructions describe the same stages as the executable lesson'
    )


@pytest.mark.parametrize('case', sorted(stages.LARGE_SOURCE_CASES))
def test_notebook_and_script_teach_the_same_exact_stage_sequence(case, tutorial_model):
    stages.test_notebook_and_script_teach_the_same_exact_stage_sequence(case, tutorial_model)
