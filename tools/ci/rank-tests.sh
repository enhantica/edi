#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# The system tests of undetermined uncertainties that a pull request runs on Linux, where the system tier does not
# run. With $EDI_TEST_LIST they are only listed, for the build job's list. The tests of the parameter notation are
# not named here: core-tests runs them.
set -euo pipefail
command=(python -m pytest -q -p tools.ci.outcomes
  tests/system/py/test_rank_deficiency_result.py
  tests/system/py/test_rank_result_identity.py
  tests/system/py/test_rank_selected_report.py
  tests/system/py/test_rank_fit_legend.py
  tests/system/py/test_rank_uncertainty_lifecycle.py::test_live_near_fit_labels_absent_named_uncertainties
  tests/system/py/test_rank_uncertainty_lifecycle.py::test_only_fitted_endpoint_is_marked_after_release
  tests/system/py/test_rank_uncertainty_lifecycle.py::test_reopened_undo_restores_the_held_endpoints_earlier_uncertainty)
export EDI_OUTCOME_PART='rank report'
if [ -n "${EDI_TEST_LIST:-}" ]; then exec "${command[@]}" --collect-only; fi
exec "${command[@]}"
