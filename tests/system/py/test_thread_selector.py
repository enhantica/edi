"""Real app choices must govern worker fills and survive machine-setting reloads."""

import copy

import pytest

from tests.fixtures.app_environment.observations import Observations
from tests.fixtures.thread_selector.build import ESCAPES
from tests.fixtures.thread_selector.harness import CALLER, COUNTS, observation


@pytest.fixture(scope='module')
def selectors(tmp_path_factory):
    root = tmp_path_factory.mktemp('thread-selector')

    def observe(key):
        backend, control = key
        return observation(backend, root / backend / (control or 'normal'), control)

    return Observations(observe)


def complete(item):
    assert not item.get('error'), (
        'ADR-0084: selector observations must complete a real calculation and complete fit'
    )
    assert item['calculated'] and item['scientific']['values'], (
        'ADR-0084: real numeric work must accompany every worker-participation observation'
    )
    assert item['scientific']['converged'], (
        'ADR-0084: byte comparisons must follow a complete converged scientific fit'
    )


def core_counts(processors):
    """ADR-0017: Auto, the powers of two below the machine's cores, and all of them."""
    powers = [2**n for n in range(processors.bit_length()) if 2**n < processors]
    return [0, *powers, processors]


def team(selected, count):
    """The threads a choice stands for: the number itself, or each physical core for Auto."""
    if count == '0':
        return selected['cores']
    return selected['processors'] if count == 'all' else int(count)


def participates(item, count, backend):
    """Whether the chosen number of threads did the work of both kinds of fill, and never more.

    On the desktop a fill cut into one part per thread gives each thread its part, so all of them
    take part in every such fill. A fill of more parts hands them to the threads that come free,
    as every fill does in the browser: there a thread may find none left on a busy machine, and
    one fill with all of them is what can be asked.
    """
    assert count > 0, 'I17: exact team participation applies only to an explicit positive count'
    groups = [item['calculationFills'], item['fitFills']]
    assert all(groups), 'ADR-0084: both real calculation and Jacobian fills must be observed'
    if any(fill['workers'] > count for group in groups for fill in group):
        return False
    if backend == 'browser':
        return all(max(fill['workers'] for fill in group) == count for group in groups)
    # With no more items than threads, a fill of many parts is cut into as many parts too.
    shared = [
        [fill for fill in group if fill['chunks'] == count and fill['items'] > count]
        for group in groups
    ]
    return all(fills and all(fill['workers'] == count for fill in fills) for fills in shared)


def auto_policy(item, cores):
    # Before: Auto kept the caller's OMP_NUM_THREADS. After: every core (ADR-0116, 11).
    assert item['environment'] == CALLER and item['reportedWorkers'] == cores == item['setting'], (
        'I17: Auto takes every core, whatever number of threads the caller environment names'
    )
    groups = [item['calculationFills'], item['fitFills']]
    assert all(groups), 'I17: Auto must reach actual calculation and Jacobian fills'
    for group in groups:
        assert any(fill['items'] >= 2 and fill['chunks'] >= 2 for fill in group), (
            'I17: Auto admission is exercised on work with multiple available chunks'
        )
        assert all(1 <= fill['workers'] <= cores for fill in group if fill['items']), (
            'I17: dynamic Auto claiming retains a nonempty bounded team without requiring '
            'every admitted worker to claim each fill'
        )


@pytest.mark.parametrize('backend', ['desktop', 'browser'])
@pytest.mark.parametrize('count', COUNTS)
@pytest.mark.parametrize('phase', ['selected', 'reopened'])
def test_real_selector_controls_worker_identities_after_restart(selectors, backend, count, phase):
    selected = selectors[backend, None]
    item = selected['results'][count][phase]
    expected = team(selected, count)
    complete(item)
    assert item['selectorUsable'], 'ADR-0084: the actual Develop selector must be usable'
    # Before: entry n of the list was n threads. After: the list offers chosen counts (ADR-0017).
    assert item['offered'] == core_counts(selected['processors']), (
        'ADR-0017: the list offers Auto, the powers of two below the cores, and all cores'
    )
    chosen = 0 if count == '0' else expected
    assert item['selectedCount'] == chosen and item['setting'] == expected, (
        'ADR-0084: the real selected machine preference must apply before each worker fill'
    )
    if phase == 'reopened':
        assert item['initialSetting'] == expected, (
            'ADR-0084: desktop restart and browser reload must restore the saved count at startup'
        )
    assert item['environment'] == CALLER, (
        'ADR-0084: explicit counts must be tested against a conflicting caller environment'
    )
    if count != '0':
        # Before: an explicit number in every large fill, and all cores in one of each kind.
        # After: each explicit number in every evenly shared fill of the desktop.
        participating = participates(item, expected, backend)
        assert participating, (
            'ADR-0084: the explicit chosen number must participate through actual '
            'thread identities inside fills'
        )
    else:
        auto_policy(item, expected)
    assert item['reportedWorkers'] == expected, (
        'I17: reported workers retain the explicit team or every core for Auto'
    )
    if backend == 'browser':
        assert selected['isolated'], (
            'ADR-0084: browser worker evidence must run in the actual isolated pthread host'
        )
        assert count != 'all' or expected > selected['preallocated'], (
            'ADR-0084: browser selection must grow beyond the preallocated worker pool'
        )


@pytest.mark.parametrize('backend', ['desktop', 'browser'])
def test_auto_restores_caller_policy_after_an_explicit_choice(selectors, backend):
    item = selectors[backend, None]['results']['restore']['selected']
    complete(item)
    assert item['beforeAuto'] == 4 and item['selectedCount'] == 0, (
        'ADR-0084: selecting Auto must reset a previously applied explicit count'
    )
    auto_policy(item, selectors[backend, None]['cores'])


@pytest.mark.parametrize('backend', ['desktop', 'browser'])
@pytest.mark.parametrize('defect', ['environment', 'reportedWorkers', 'overfull-fill'])
def test_auto_contract_refuses_wrong_admission_without_requiring_full_participation(
    selectors, backend, defect
):
    actual = selectors[backend, None]['results']['0']['selected']
    complete(actual)
    cores = selectors[backend, None]['cores']
    auto_policy(actual, cores)
    altered = copy.deepcopy(actual)
    if defect == 'overfull-fill':
        active = next(fill for fill in altered['calculationFills'] if fill['items'] >= 2)
        active['workers'] = cores + 1
    else:
        altered[defect] = '9' if defect == 'environment' else cores + 1
    with pytest.raises(AssertionError, match='I17:'):
        auto_policy(altered, cores)


@pytest.mark.parametrize('backend', ['desktop', 'browser'])
def test_calculation_and_complete_fit_are_byte_identical_across_choices(selectors, backend):
    results = selectors[backend, None]['results']
    expected = results['1']['selected']
    complete(expected)
    for case in results.values():
        for item in case.values():
            complete(item)
            assert item['calculated'] == expected['calculated'], (
                'ADR-0084: every selected and persisted team must retain exact calculation bytes'
            )
            assert item['scientific'] == expected['scientific'], (
                'ADR-0084: complete fitted values, uncertainties and status retain exact bytes'
            )


@pytest.mark.parametrize('backend', ['desktop', 'browser'])
@pytest.mark.parametrize('escape', ESCAPES)
def test_selector_contract_refuses_actual_engine_and_persistence_escapes(
    selectors, backend, escape
):
    baseline = selectors[backend, None]['results']['4']
    control = selectors[backend, escape]['results']['4']
    phase = 'reopened' if escape == 'ignored-persistence' else 'selected'
    complete(baseline[phase])
    complete(control[phase])
    baseline_participates = participates(baseline[phase], 4, backend)
    assert baseline_participates, (
        'ADR-0084: each escaped property must first pass through the real working selector'
    )
    assert control[phase]['scientific'] == baseline[phase]['scientific'], (
        'ADR-0084: escapes must reach valid numeric work rather than unrelated build errors'
    )
    # The kept choice itself: on a machine with four cores Auto runs four threads as well.
    valid = control[phase]['setting'] == control[phase]['selectedCount'] == 4
    valid = valid and participates(control[phase], 4, backend)
    if escape == 'ignored-persistence':
        valid = valid and control[phase]['initialSetting'] == 4
    assert not valid, (
        'ADR-0084: ignored setters, caller-local choices, lost settings and serial fills must fail'
    )
