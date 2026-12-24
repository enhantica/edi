"""A row of a shared app host that hangs or ends the host costs that row and no other."""

import os
import sys
from pathlib import Path

import pytest

from tests.integration.app.native_actor import NativeActor

ROOT = Path(__file__).resolve().parents[3]
HOST = ROOT / 'tests/fixtures/native_actor/host.py'
pytestmark = pytest.mark.skipif(
    os.name == 'nt', reason='The stand-in host is started by a shell script'
)


@pytest.fixture
def actor(tmp_path, monkeypatch):
    """Start the stand-in host for rows of the given kinds; it is closed by each test."""
    runner = tmp_path / 'runner'
    # The real runner is recognised by the pointer driver's name in it.
    runner.write_bytes(
        f'#!/bin/sh\nexec "{sys.executable}" -S "{HOST}" "$@"\n'.encode() + b'\0movePointer\0'
    )
    runner.chmod(0o755)
    monkeypatch.setenv('EDI_APP_TEST_RUNNER', str(runner))

    def start(*kinds):
        rows = [f'Rows::test_row:{kind}_{index}' for index, kind in enumerate(kinds)]
        return NativeActor(tmp_path, 'tst_rows.qml', rows, timeout=10)

    return start


def outcomes(actor):
    """For each row: what went wrong, or None."""
    found = []
    for row in actor.selections:
        # Only a row that is meant to hang gets a short time.
        actor.timeout = 0.3 if ':late' in row or ':mute' in row else 10
        try:
            actor.run(row)
        except AssertionError as error:
            found.append(str(error))
        else:
            found.append(None)
    return found


@pytest.mark.parametrize(
    ('lost', 'said'),
    [
        ('late', 'must finish within its bounded protocol deadline'),
        ('gone', 'cannot exit before completing its selected row'),
        ('mute', 'must finish within its bounded protocol deadline'),
    ],
)
def test_a_row_that_ends_its_host_costs_one_row(actor, lost, said):
    host = actor('good', lost, 'good', 'bad', 'good')
    first = host.process
    found = outcomes(host)
    assert said in found[1], 'The row that ended the host fails for its own reason'
    assert [row is None for row in found] == [True, False, True, False, True], (
        'Every later row runs in a new host and keeps its own result'
    )
    assert 'passes its approved ownership assertions' in found[3], (
        'A later row that is wrong still fails by its own assertion'
    )
    assert first.poll() is not None, 'The host of the lost row is ended'
    assert host.process is not first, 'The later rows have a host of their own'
    host.close()
    assert host.process.returncode == 1, 'The new host ends by itself and counts its failed row'


@pytest.mark.parametrize('lost', ['late', 'gone'])
def test_a_lost_last_row_leaves_no_host(actor, lost):
    host = actor('good', lost)
    assert [row is None for row in outcomes(host)] == [True, False], 'Only the lost row fails'
    assert host.process.poll() is not None, 'No host is left behind'
    host.close()


def test_a_later_host_has_the_environment_of_the_first(actor, monkeypatch):
    with monkeypatch.context() as setting:
        setting.setenv('NATIVE_ACTOR_SETTING', 'on')
        host = actor('needs-setting', 'gone', 'needs-setting')
    assert [row is None for row in outcomes(host)] == [True, False, True], (
        'A setting made for the start of the first host holds for every later one'
    )
    host.close()


def test_rows_lost_one_after_another_stop_the_new_hosts(actor):
    limit = NativeActor.LOST_IN_SUCCESSION
    host = actor(*['gone'] * limit, 'good', 'good')
    found = outcomes(host)
    assert all('cannot exit before' in row for row in found[:limit]), (
        'Each of these rows had a host and ended it'
    )
    assert all('this row was not run' in row for row in found[limit:]), (
        'Then no host is started any more, and each row left says that it was not run'
    )
    host.close()


def test_a_row_in_between_starts_the_count_again(actor):
    limit = NativeActor.LOST_IN_SUCCESSION
    kinds = ['gone'] * (limit - 1) + ['good'] + ['gone'] * (limit - 1) + ['good']
    host = actor(*kinds)
    assert [row is None for row in outcomes(host)] == [kind == 'good' for kind in kinds], (
        'Lost rows that do not follow each other never stop the others'
    )
    host.close()


def test_a_wrong_order_is_still_refused(actor):
    host = actor('good', 'good')
    with pytest.raises(AssertionError, match='once in collection order'):
        host.run(host.selections[1])
    assert outcomes(host) == [None, None], 'A refused request uses up no row'
    host.close()
