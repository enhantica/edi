"""Save and reopen the complete WISH mode-based model (ADR-0052)."""

from operator import itemgetter

import pytest

from tests.integration.py.test_e05_t1_fit_result import WISH_LEGACY_CASES, check_legacy_save


@pytest.mark.parametrize('case', WISH_LEGACY_CASES, ids=itemgetter('id'))
def test_legacy_project_without_fit_result_keeps_model_state(case, tmp_path):
    check_legacy_save(case, tmp_path)
