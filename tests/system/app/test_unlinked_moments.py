"""Check which magnetic moments and free parameters survive removing links."""

from tests.system.app.test_release_application_behavior import run_release_case


def test_unlinked_moments_and_fit_count(tmp_path):
    run_release_case(tmp_path, 'unlinked_moments', 'UnlinkedMoments', 'test_unlink_and_delete')
