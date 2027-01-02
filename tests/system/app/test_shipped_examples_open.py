"""The examples open in the app as it ships them: no unexpected message, no empty table.

The other cases open fixed copies, whose values they compare. This one follows the present files
and compares no value.
"""

import subprocess
import sys

import pytest

from tests.fixtures.e04_t1.project_actor import assert_case_passed
from tests.fixtures.shipped_examples.actor import SHIPPED, run_shipped_examples
from tests.integration.app.test_e04_t1_projects import runner


@pytest.fixture(scope='module')
def shipped_examples_run(request):
    return run_shipped_examples(request.session, str(runner()))


@pytest.mark.skipif(sys.platform != 'linux', reason='One platform a night opens every example')
@pytest.mark.live_examples('The app opens every example as it ships, with its present values.')
def test_every_shipped_example_opens_with_filled_tables(shipped_examples_run):
    whole = shipped_examples_run
    assert not isinstance(whole, subprocess.TimeoutExpired), (
        f'Every example opens in time: {whole}'
    )
    refused = []
    for case in whole.cases:
        try:
            assert_case_passed(whole, case, SHIPPED[1])
        except AssertionError as error:
            refused.append(str(error))
    assert not refused, 'Every shipped example opens: ' + '\n\n'.join(refused)
