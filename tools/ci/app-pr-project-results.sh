#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
runner=build/app/app/edi_app_tests
status=0
"$runner" -input tests/unit/app/tst_project_text.qml \
  ProjectText::test_program_records_stay_read_only_across_Text_apply \
  ProjectText::test_edit_keeps_both_propagation_vectors || status=1
"$runner" -input tests/unit/app/tst_magnetic_preview.qml \
  MagneticPreview::test_stored_magnetic_setting_transforms_are_on_info || status=1
EDI_CI_APP_TRANSFER=1 bash tools/ci/app-test-target.sh edi_scan_save_tests app/edi_scan_save_tests || exit 1
build/app/app/edi_scan_save_tests \
  extractedIntensitiesAreResultsInTheText aRecordIsFoundInACif2Text \
  rowsOfAHigherSymmetryAreJoined || status=1
exit "$status"
