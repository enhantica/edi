"""Drive magnetic workflows in the shared production Qt host."""

import pytest

from tests.integration.app.native_actor import NativeActor

CASES = sorted([
    'f_cubic_presets',
    'fitted_parent_handoff:unchanged_native',
    'fitted_parent_handoff:fitted_native',
    'fitted_parent_handoff:fitted_magcif',
    'first_arm_draft:find_k',
    'first_arm_draft:structure_kind',
    'first_arm_draft:tools',
    'stored_parent_geometry:structure_kind_native',
    'stored_parent_geometry:tools_native',
    'stored_parent_geometry:structure_kind_magcif',
    'stored_parent_geometry:tools_magcif',
    'recorded_ionic_parent:tools_native',
    'recorded_ionic_parent:tools_magcif',
    'recorded_ionic_parent:structure_kind_native',
    'recorded_ionic_parent:structure_kind_magcif',
    'recorded_numeric_parent:tools_native',
    'recorded_numeric_parent:tools_magcif',
    'recorded_numeric_parent:structure_kind_native',
    'recorded_numeric_parent:structure_kind_magcif',
    'malformed_parent_load:native',
    'malformed_parent_load:magcif',
    'stored_parent_cif_precision:tools_native_fixed',
    'stored_parent_cif_precision:tools_native_uncertain',
    'stored_parent_cif_precision:tools_magcif_fixed',
    'stored_parent_cif_precision:tools_magcif_uncertain',
    'stored_parent_cif_precision:structure_kind_native_fixed',
    'stored_parent_cif_precision:structure_kind_native_uncertain',
    'stored_parent_cif_precision:structure_kind_magcif_fixed',
    'stored_parent_cif_precision:structure_kind_magcif_uncertain',
    'stored_parent_cif_precision:tools_standalone_fixed',
    'stored_parent_cif_precision:tools_standalone_uncertain',
    'stored_parent_cif_precision:structure_kind_standalone_fixed',
    'stored_parent_cif_precision:structure_kind_standalone_uncertain',
    'positional_parent_handoff:positional_start_edi_structure_kind',
    'positional_parent_handoff:positional_start_edi_tools',
    'positional_parent_handoff:positional_fitted_edi_structure_kind',
    'positional_parent_handoff:positional_fitted_edi_tools',
    'positional_parent_handoff:positional_fitted_mcif_structure_kind',
    'positional_parent_handoff:positional_fitted_mcif_tools',
    'custom_label_survives_graph:admitted',
    'custom_label_survives_graph:refused',
    'magcif_child_analysis:tools',
    'magcif_child_analysis:structure_kind',
    'magcif_child_analysis:honio3_tools',
    'magcif_child_analysis:honio3_structure_kind',
    'magnetic_parent_identity:false_only_tools',
    'magnetic_parent_identity:false_only_structure_kind',
    'magnetic_parent_identity:with_decoy_tools',
    'magnetic_parent_identity:with_decoy_structure_kind',
    'magnetic_parent_identity:different_orders_tools',
    'magnetic_parent_identity:different_orders_structure_kind',
    'rendered_bns_number_refusal',
    'rendered_bns_name_refusal',
    'equivalent_signed_rows_retain_derived_identity',
    'legacy_grey_fields_obey_current_cell_admission',
    'start_longitudinal_note',
    'start_uniform_dilution_has_no_note',
    'start_below_cancellation_cutoff',
    'start_above_cancellation_cutoff',
    'start_unlinked_has_no_note',
    'start_mn3o4_has_no_note',
    'start_batch_notes_are_per_candidate',
    'candidate_toggle_preserves_profile_and_free_set',
    'three_candidate_texture_failure_is_atomic',
    'type_iv_adp_cell_and_new_atom_edits_complete',
    'a_setting_presets',
    'recorded_origin_open:native',
    'recorded_origin_open:magcif',
    'a10_refusal_ignores_renamed_and_reused_parent_name',
    'half_graph',
    'third_graph',
    'add_links_and_undo',
    'add_unlinked',
    'texture_overflow_is_atomic',
    'type_iv_letters_and_coordinate_edit',
    'unverified_letter_is_retracted',
    'k_field_refusal_is_atomic',
    'bns_field_refusal_is_atomic',
    'single_crystal_enabled_refuses',
    'single_crystal_disabled_refuses',
    'added_children_reopen',
    'find_k_disabled_parent_refuses',
    'find_k_late_choice_after_calibration_edit_refuses',
    'structure_analysis_entry_keeps_k_in_popup',
    'find_k_marks_without_kept_fit',
    'find_k_multiple_crystal_links_refuse',
    'find_k_gamma_labels_forbidden_and_allowed_marks',
    'find_k_three_marks_keeps_ranked_candidates',
    'find_k_mask_excludes_observed_peak',
    'find_k_table_analyse_add_stays_on_pattern',
    'find_k_late_choice_after_link_edit_refuses',
    'find_k_late_choice_after_mask_edit_refuses',
])

NATIVE_FILE = 'tst_magnetic_operator_workflow.qml'
NATIVE_SELECTORS = {
    f'test_magnetic_workflow_in_the_real_qt_application[{case}]': 'MagneticOperatorWorkflow::test_'
    + case
    for case in CASES
}


@pytest.mark.parametrize('case', CASES)
def test_magnetic_workflow_in_the_real_qt_application(case, tmp_path):
    # A native hang must not prevent the remaining workflows from running.
    selected = 'MagneticOperatorWorkflow::test_' + case
    # Graph interactions and candidate edits with Save and reopen can exceed the default deadline.
    timeout = {
        'add_links_and_undo': 55,
        'added_children_reopen': 75,
        'candidate_toggle_preserves_profile_and_free_set': 75,
        'half_graph': 55,
        'texture_overflow_is_atomic': 55,
        'three_candidate_texture_failure_is_atomic': 55,
        'fitted_parent_handoff': 210,
        'first_arm_draft': 150,
        'positional_parent_handoff': 85,
        'stored_parent_geometry': 130,
        'stored_parent_cif_precision': 130,
        'recorded_ionic_parent': 130,
        'recorded_numeric_parent': 130,
        'malformed_parent_load': 130,
        'recorded_origin_open': 45,
        'find_k_table_analyse_add_stays_on_pattern': 75,
        'custom_label_survives_graph': 55,
        'magnetic_parent_identity': 55,
        'magcif_child_analysis': 30,
        # The Linux software replay took 51 s directly and 63 s through the native actor.
        'third_graph': 80,
        'start_mn3o4_has_no_note': 120,
    }.get(case.partition(':')[0], 20)
    actor = NativeActor(tmp_path, NATIVE_FILE, [selected], timeout=timeout)
    try:
        actor.run(selected)
    finally:
        actor.close()
