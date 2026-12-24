"""Exercise the actual painted controls on the native Qt host."""

import os
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
CASES = (
    (
        'tst_e04_t4.qml',
        'E04T4FinalIdeas::test_measured_cwl_points_keep_the_authored_digits',
    ),
    (
        'tst_e04_t4.qml',
        'E04T4FinalIdeas::test_measured_tof_points_keep_the_authored_digits',
    ),
    (
        'tst_adp_site_symmetry.qml',
        'AdpSiteSymmetry::test_read_only_tensor_marks_explain_their_different_origins',
    ),
    (
        'tst_atom_type_popup_filter.qml',
        'AtomTypePopupFilter::test_atom_type_dialog_searches_isotopes',
    ),
    (
        'tst_atom_type_popup_filter.qml',
        'AtomTypePopupFilter::test_keyboard_selects_isotope_of_another_element',
    ),
    (
        'tst_atom_type_popup_filter.qml',
        'AtomTypePopupFilter::test_picker_displays_only_published_neutron_lengths',
    ),
    (
        'tst_empty_project_sidebar.qml',
        'EmptyProjectSidebar::test_assistant_account_connect_is_rightmost',
    ),
    (
        'tst_empty_project_sidebar.qml',
        'EmptyProjectSidebar::test_account_removal_actions_use_the_motif_font',
    ),
    (
        'tst_empty_project_sidebar.qml',
        'EmptyProjectSidebar::test_project_and_assistant_share_empty_colour_and_use_the_robot_title',
    ),
    (
        'tst_hexaferrite_views.qml',
        'HexaferriteViews::test_unchanged_report_survives_switching_pages',
    ),
    (
        'tst_hexaferrite_views.qml',
        'HexaferriteViews::test_wide_stack_keeps_clearance_at_both_extremes',
    ),
    ('tst_parametric_sharing.qml', 'ParametricSharing::test_group_edits_and_undo'),
    ('tst_parametric_sharing.qml', 'ParametricSharing::test_shared_value_mark_surfaces_light'),
    ('tst_parametric_sharing.qml', 'ParametricSharing::test_shared_value_mark_surfaces_dark'),
    ('tst_parametric_sharing.qml', 'ParametricSharing::test_unshareable_rows_explain_why'),
    (
        'tst_powder_calculation.qml',
        'PowderCalculation::test_plain_fit_reports_a_nonphysical_total_width',
    ),
    (
        'tst_powder_calculation.qml',
        'PowderCalculation::test_fit_refused_for_width_marks_its_cause',
    ),
    (
        'tst_project_edit_commit.qml',
        'ProjectEditCommit::test_app_bar_save_applies_text_and_refuses_a_bad_edit',
    ),
)


@pytest.mark.parametrize(
    ('file', 'selector'), CASES, ids=[case.split('::')[1] for _, case in CASES]
)
def test_native_workflow(file, selector):
    executable = 'edi_app_tests.exe' if os.name == 'nt' else 'edi_app_tests'
    runner = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app' / executable))
    assert runner.is_file(), 'The changed workflow requires the same-head native Qt test host'
    result = subprocess.run(
        [
            str(runner),
            '-input',
            str(ROOT / 'tests/unit/app' / file),
            selector,
            '-o',
            '-,txt',
        ],
        cwd=ROOT,
        env={**os.environ, 'QT_QPA_PLATFORM': 'offscreen', 'QT_QUICK_BACKEND': 'software'},
        capture_output=True,
        text=True,
        check=False,
        timeout=120,
    )
    output = result.stdout + result.stderr
    print(output)
    if os.environ.get('GITHUB_ACTIONS') == 'true':
        sha = os.environ.get('GITHUB_SHA')
        assert sha and f'edi_app_tests: built at {sha}\n' in output, (
            'CI must execute the Qt test host built at its exact checked-out commit'
        )
    assert result.returncode == 0 and f'PASS   : edi_app::{selector}()' in output, (
        f'The native workflow must execute the selected case and pass its assertions: {output}'
    )
