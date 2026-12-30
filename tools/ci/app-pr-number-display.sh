#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
runner=build/app/app/edi_app_tests
status=0
"$runner" -input tests/unit/app/tst_small_number_in_narrow_cell.qml || status=1
"$runner" -input tests/system/app/tst_parameter_field_precision.qml \
  ParameterFieldPrecision::test_idle_notation_follows_value \
  ParameterFieldPrecision::test_generated_parameter_cells_follow_value || status=1
EDI_CI_APP_TRANSFER=1 bash tools/ci/app-test-target.sh edi_scan_save_tests app/edi_scan_save_tests || exit 1
build/app/app/edi_scan_save_tests \
  aNumberAtRestIsWrittenFromItsValue aNumberIsEditedAndCopiedWhole \
  aRoundedNumberIsWholeOnHover aNumberFromAReportIsTyped numbersReadTheSameWithADecimalComma || status=1
exit "$status"
