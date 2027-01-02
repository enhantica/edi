# SPDX-License-Identifier: BSD-3-Clause
"""An edi run can use only a published qualification, never an earlier build's outcomes."""

import pytest

from tests.fixtures.ci import check_crysta_archives
from tests.fixtures.ci.check_crysta_archives import (
    ARCHIVE,
    HOME,
    PIN,
    crysta_archives,
)

public_release = check_crysta_archives.release


@pytest.mark.parametrize('state', ['failed', 'cancelled', 'timed_out', 'in_progress', 'completed'])
def test_a_previous_run_does_not_replace_a_missing_release(public_release, tmp_path, state):
    public_release.serve()
    del public_release.answers[f'releases/tags/build-{PIN}']
    public_release.answers['actions/runs'] = {
        'workflow_runs': [{'id': 42, 'head_sha': PIN, 'status': state, 'conclusion': 'failure'}]
    }
    with pytest.raises(crysta_archives.RefusedError, match=f'{PIN} has no release'):
        crysta_archives.take(PIN, tmp_path, ['linux-64'])
    assert [path for path, _ in public_release.asked] == [HOME + f'releases/tags/build-{PIN}'], (
        'Release lookup cannot substitute previous run or attempt state for a published archive'
    )
    assert not list(tmp_path.iterdir()), 'An earlier run cannot produce an edi handoff'


@pytest.mark.parametrize('set_name', ['linux', 'wheels'])
def test_another_qualification_set_cannot_supply_a_public_archive(
    public_release, tmp_path, set_name
):
    public_release.qualification['set'] = set_name
    public_release.serve()
    with pytest.raises(crysta_archives.RefusedError, match='qualification is not of this whole'):
        crysta_archives.take(PIN, tmp_path, ['linux-64'])
    assert not list(tmp_path.iterdir()), 'Partial qualification cannot stage SDK files'


@pytest.mark.parametrize('file', ['qualification.json', ARCHIVE, 'crysta-sdk-linux-64.json'])
def test_an_incomplete_attempt_cannot_supply_a_public_archive(public_release, tmp_path, file):
    public_release.left_out = file
    public_release.serve()
    with pytest.raises(crysta_archives.RefusedError, match=rf'other files.*{file}'):
        crysta_archives.take(PIN, tmp_path, ['linux-64'])
    assert not list(tmp_path.iterdir()), 'An incomplete attempt cannot leave a consumer artifact'
