"""Named replacements for witnesses expanded since the shipped policy snapshot."""

BUILD = 'tests/integration/py/test_e04_t2_build_contract.py::'
SCAN = 'tests/integration/py/test_parameter_correlations.py::'
APP = 'tests/integration/py/test_correlation_app_contract.py::'
ROUTES = 'tests/system/py/test_c13_t14_fast_ci_routes.py::'

MIGRATIONS = {
    **{
        BUILD + f'test_desktop_ci_sequence_builds_once_before_checks[{platform}]': [
            BUILD + f'test_desktop_ci_sequence_builds_once_before_checks[{route}-{platform}]'
            for route in (
                'main-push',
                'scheduled-dev',
                'manual-dev',
                'release-pr',
                'release-dispatch',
                'task-pr',
                'dev-push',
            )
            if platform == 'Linux' or route in {'scheduled-dev', 'manual-dev', 'release-dispatch'}
        ]
        for platform in ('Linux', 'macOS')
    },
    **{
        SCAN
        + 'test_scan_persists_only_declared_templates_external_pairs_on_save_and_reload'
        + f'[{mode}]': [
            SCAN
            + 'test_scan_persists_effective_templates_external_pairs_on_save_and_reload'
            + f'[{template}-{mode}]'
            for template in ('first-by-default', 'declared-first', 'declared-later')
        ]
        for mode in ('sequential', 'independent')
    },
    APP + 'test_diagnostics_uses_a_button_with_a_declared_combobox_width': [
        APP + 'test_diagnostics_uses_the_preferences_shared_control_width'
    ],
    **{
        ROUTES
        + 'test_nightly_only_observers_are_absent_from_actual_pr_shards_and_retained_nightly'
        + f'[{platform}-{event}]': [
            ROUTES
            + 'test_nightly_only_observers_are_absent_from_actual_pr_shards_and_retained_nightly'
            + f'[{platform}-{event}-False]'
        ]
        for platform in ('Linux', 'macOS')
        for event in ('pull_request', 'push', 'schedule')
    },
    **{
        'tests/system/py/test_e09_t58_cli_persistence.py::' + previous: [
            'tests/system/py/test_e09_t58_cli_persistence.py::'
            'test_edi_all_accepted_axis_prior_arrangements_survive_saved_undo[' + kinds + ']'
        ]
        for previous, kinds in (
            ('test_edi_nonfirst_free_axis_prior_survives_saved_undo', 'fixed-positive-fixed'),
            (
                'test_edi_mixed_optional_axis_priors_survive_saved_undo[absent-zero-fixed]',
                'absent-zero-fixed',
            ),
            (
                'test_edi_mixed_optional_axis_priors_survive_saved_undo[zero-absent-fixed]',
                'zero-absent-fixed',
            ),
        )
    },
}

# ADR-0048 consolidates the old starts and short scans into one published case.
PROJECT = 'tests/integration/app/test_e04_t1_projects.py::'
REGISTERED = 'test_each_registered_example_executes_in_the_production_host'
REPLACED_EXAMPLES = {
    'pd-neut-cwl_cosio-d20_scan-162f': 'pd-neut-cwl_cosio-d20_scan-213f',
    'pd-neut-cwl_cosio-d20_scan-324f': 'pd-neut-cwl_cosio-d20_scan-213f',
    'pd-neut-cwl_cosio-d20_scan-3f': 'pd-neut-cwl_cosio-d20_scan-213f',
    'pd-neut-cwl_cosio-d20_start-1': 'pd-neut-cwl_cosio-d20',
    'pd-neut-cwl_cosio-d20_start-4': 'pd-neut-cwl_cosio-d20',
    'pd-neut-cwl_lbco-hrpt_start-2': 'pd-neut-cwl_lbco-hrpt',
    'pd-neut-cwl_lbco-hrpt_start-4': 'pd-neut-cwl_lbco-hrpt',
    'pd-neut-cwl_pbso4_beba-asymmetry': 'pd-neut-xray-cwl_pbso4-d1a-lab',
    'pd-neut-cwl_yap-spodi_3k': 'pd-neut-cwl_yalo3-al2o3-spodi',
    'pd-neut-tof_cecoal-polaris_chebyshev': 'pd-neut-tof_cecoal-polaris',
    'pd-neut-tof_ceo2-pearl_polynomial': 'pd-neut-tof_ceo2-pearl',
    'pd-neut-tof_ferrite-austenite-beer_joint': 'pd-neut-tof_ferrite-austenite-beer',
    'pd-neut-tof_ncaf-wish-2bank_start-3': 'pd-neut-tof_ncaf-wish',
    'pd-neut-tof_ncaf-wish-3bank_start-5': 'pd-neut-tof_ncaf-wish',
    'pd-neut-tof_ncaf-wish-5bank_start-5': 'pd-neut-tof_ncaf-wish',
    'pd-neut-tof_ncaf-wish-5bank_start-fullprof': 'pd-neut-tof_ncaf-wish',
    'pd-neut-tof_si-sepd_start-2': 'pd-neut-tof_si-sepd',
    'pd-neut-tof_si-sepd_start-5': 'pd-neut-tof_si-sepd',
    'pd-xray-cwl_latp_scan-4f': 'pd-xray-cwl_latp-bm01_scan',
}
MIGRATIONS.update({
    PROJECT + REGISTERED + f'[{old}]': [PROJECT + REGISTERED + f'[{new}]']
    for old, new in REPLACED_EXAMPLES.items()
})
# LaB6's verification actor remains independently exercised outside the catalogue.
MIGRATIONS[PROJECT + REGISTERED + '[pd-neut-cwl_lab6-11b-echidna_tch-fcj]'] = [
    PROJECT + 'test_verification_directory_executes_in_the_production_host'
    '[pd-neut-cwl_lab6-echidna_fcj-asymmetry]'
]
MIGRATIONS[
    'tests/integration/py/test_c34_t23_cli_projects.py::'
    'test_executing_registry_refuses_obsolete_and_malformed_ids[pd-neut-cwl_lif]'
] = [
    (
        'tests/integration/py/test_c34_t23_cli_projects.py::'
        'test_executing_registry_accepts_lowercase_page_stems_and_seed_variants[pd-neut-cwl_lif]'
    )
]

# The status-bar warning moved into the result banner; the real Qt actor exercises both scan modes.
MIGRATIONS[
    'tests/system/py/test_scan_projection_wiring_escapes.py::'
    'test_actual_stale_markers_reject_constant_or_other_result_state[status]'
] = [
    'tests/system/py/test_status_fit_controls.py::'
    f'test_status_fit_contract[test_outdated_results_banner:{mode}]'
    for mode in ('sequential', 'independent')
]


# The combined native forwarding witness exceeded the integration bound.
MIGRATIONS[
    'tests/integration/py/test_scan_app_contract.py::'
    'test_forwarding_controls_reject_wrong_selected_index_token_range_and_visibility'
] = [
    (
        'tests/system/py/test_scan_forwarding_controls.py::'
        'test_forwarding_controls_reject_wrong_selected_index_token_range_and_visibility'
    )
]


# Archive and resource controls retain their identities in the system tier.
SCAN_DELIVERY_NODES = (
    'test_bundled_project_load_and_save_as_use_the_writable_copy_routes',
    'test_effective_bundle_contains_selected_scan_payloads[desktop]',
    'test_effective_bundle_contains_selected_scan_payloads[web]',
    'test_resource_observer_rejects_comment_only_and_inactive_bundle_calls',
    'test_resource_observer_rejects_wrong_prefix_target_metadata_index_and_hidden_web_payload[prefix]',
    'test_resource_observer_rejects_wrong_prefix_target_metadata_index_and_hidden_web_payload[target]',
    'test_resource_observer_rejects_wrong_prefix_target_metadata_index_and_hidden_web_payload[metadata]',
    'test_resource_observer_rejects_wrong_prefix_target_metadata_index_and_hidden_web_payload[alias]',
    'test_resource_observer_rejects_wrong_prefix_target_metadata_index_and_hidden_web_payload[index]',
    'test_resource_observer_rejects_wrong_prefix_target_metadata_index_and_hidden_web_payload[hidden]',
    'test_resource_observer_refuses_non_compilation_target_sources[resource.dat]',
    'test_resource_observer_refuses_non_compilation_target_sources[resource.qrc]',
    'test_resource_observer_refuses_non_compilation_target_sources["$<IF:$<BOOL:1>,resource.dat,source.cpp>"]',
    'test_working_copy_observer_rejects_copy_to_an_unrelated_destination',
    'test_resource_observer_accepts_a_separately_linked_example_library',
    'test_resource_observer_rejects_excluded_payload_in_the_live_qml_module[default]',
    'test_resource_observer_rejects_excluded_payload_in_the_live_qml_module[prefix]',
    'test_resource_observer_rejects_excluded_payload_in_the_live_qml_module[alias]',
    'test_resource_observer_distinguishes_executable_and_library_interfaces[PRIVATE]',
    'test_resource_observer_distinguishes_executable_and_library_interfaces[PUBLIC]',
    'test_resource_observer_distinguishes_executable_and_library_interfaces[INTERFACE]',
    'test_resource_observer_distinguishes_executable_and_library_interfaces[library-interface]',
    'test_resource_observer_rejects_a_second_payload_at_the_index_address',
)
MIGRATIONS.update({
    'tests/integration/py/test_scan_extended_contract.py::' + node: [
        'tests/system/py/test_scan_collection_delivery.py::' + node
    ]
    for node in SCAN_DELIVERY_NODES
})


# External scan sources supersede the former containment expectation.
LINKED_SCANS = 'tests/system/py/test_c11_t43_rejection_classes.py::'
MIGRATIONS.update({
    LINKED_SCANS + old + f'[{argument}]': [LINKED_SCANS + new + f'[{argument}]']
    for old, new, arguments in (
        (
            'test_edi_data_dir_lexical_escape_refuses_at_load',
            'test_edi_external_data_dir_loads_and_roundtrips',
            ('absolute', 'parent'),
        ),
        (
            'test_edi_data_dir_symlink_escape_refuses_before_conversion_or_save',
            'test_edi_external_symlink_data_dir_allows_fit_and_save',
            ('fit', 'save'),
        ),
    )
    for argument in arguments
})


# Retire the one-shot cut-over kit after public publication.
# The original API mutation, pagination, snapshot and owner-checklist cases now
# witness absence of the retired executables. Live content/SPDX/fork checks stay.
PUBLIC_BOOTSTRAP = 'tests/integration/py/test_retired_public_bootstrap.py::'
PUBLIC_BOOTSTRAP_REPLACEMENTS = [
    PUBLIC_BOOTSTRAP + f'test_one_time_public_bootstrap_entrypoints_are_retired[{tool}]'
    for tool in ('cutover.py', 'snapshot.py', 'spdx.py')
]
PUBLIC_BOOTSTRAP_INPUTS = (
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_check_only_cut_performs_no_mutation',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_cut_reads_every_configuration_page[labels]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_cut_reads_every_configuration_page[pulls]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_cut_reads_every_configuration_page[rulesets]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_cut_refuses_unreadable_or_incomplete_listing[labels-malformed]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_cut_refuses_unreadable_or_incomplete_listing[labels-unreadable]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_cut_refuses_unreadable_or_incomplete_listing[pulls-malformed]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_cut_refuses_unreadable_or_incomplete_listing[pulls-unreadable]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_cut_refuses_unreadable_or_incomplete_listing[rulesets-malformed]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_cut_refuses_unreadable_or_incomplete_listing[rulesets-unreadable]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_cut_refuses_unreadable_or_incomplete_listing[runner-groups-short]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_cut_refuses_unreadable_or_incomplete_listing[runner-groups-unreadable]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_cut_refuses_unreadable_or_incomplete_listing[runner-groups-untotalled]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_environment_policy_matches_workflow_events[pull_request-False-refs/pull/17/merge]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_environment_policy_matches_workflow_events[pull_request-True-refs/pull/23/merge]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_environment_policy_matches_workflow_events[push-False-refs/heads/main]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_recreation_reconciles_existing_labels_and_reaches_all_grants[encoded]',
    'tests/integration/py/test_e04_t12_cut_configuration.py::test_e04_t12_recreation_reconciles_existing_labels_and_reaches_all_grants[ordinary]',
    'tests/system/py/test_e04_t12_public_release.py::test_cutover_checklist_covers_settings_and_owner_boundary',
    'tests/system/py/test_e04_t12_public_release.py::test_cutover_resnapshots_newer_main_without_mutating_source',
)
MIGRATIONS.update(dict.fromkeys(PUBLIC_BOOTSTRAP_INPUTS, PUBLIC_BOOTSTRAP_REPLACEMENTS))

MIGRATIONS[
    'tests/integration/py/test_e04_t12_public_content.py::'
    'test_e04_t12_transformed_snapshot_keeps_the_content_workflow_observer'
] = [
    'tests/system/py/test_public_content_workflows.py::test_current_public_workflows_keep_the_content_observer'
]

SAVE_AS = 'tests/integration/py/test_e02_t2_io_parity_integration.py::'
MIGRATIONS[
    SAVE_AS + 'test_e02_t2_save_as_replaces_the_complete_destination_without_stale_files'
] = [SAVE_AS + 'test_e02_t2_save_as_preserves_an_occupied_project_and_writes_a_complete_copy']

# SDK source and binary transports keep the same scratch-lifetime checks.
# The table stores no count now, so no edited one can be refused; the audit counts the rows itself.
TABLE_HEADERS = 'tests/unit/py/test_e09_t74_runtime_headers.py::'
MIGRATIONS[
    TABLE_HEADERS + 'test_inventory_writer_keeps_unmeasured_rows_and_rejects_a_hand_edited_header'
] = [TABLE_HEADERS + 'test_inventory_writer_keeps_unmeasured_rows_and_counts_them']

SDK_SCRATCH = 'tests/system/py/test_e09_t75_ci_scratch.py::'
SDK_SCRATCH_MIGRATIONS = {
    SDK_SCRATCH + f'{old}[{ending}]': [SDK_SCRATCH + f'{new}[{ending}]']
    for old, new in (
        (
            'test_currency_clone_lifetime_crosses_the_public_check',
            'test_source_fetch_scratch_is_contained_in_runner_temp',
        ),
        (
            'test_download_staging_lifetime_crosses_the_public_sdk_entry',
            'test_archive_download_scratch_is_contained_in_runner_temp',
        ),
    )
    for ending in ('fail', 'finish', 'kill', 'term')
}
MIGRATIONS.update(SDK_SCRATCH_MIGRATIONS)

# Tests renamed or replaced after release 26.20. The rule each one held is named where it changed.
AFTER_26_20 = {}


def moved(source, names, *, to=None):
    for old, new in names.items():
        successors = [new] if isinstance(new, str) else list(new)
        AFTER_26_20[source + old] = [(to or source) + name for name in successors]


# Only the spelling of a generated id changed.
moved(
    'tests/integration/py/test_c13_t12_persistence.py::test_identity_spelling_and_exact_roundtrip',
    {"[''-'''']": "[''-\"''\"]", "['X'-''X'']": "['X'-\"'X'\"]"},
)

# One script reads the example tables afresh, so no chain of adapted files is left to check.
TABLES = 'tests/integration/py/test_e04_t1_app_contract.py::test_example_table'
FRESH = [
    f'_is_a_fresh_reading_of_the_project_files[{name}.js]' for name in ('oracle', 'display_oracle')
]
moved(
    'tests/integration/py/test_descriptive_oracle_adaptation.py::test_descriptive_adaptation_',
    {
        'retains_every_scientific_display_and_inventory_witness': [*FRESH, '_covers_the_registry'],
        **{
            f'refuses_nonpresentation_and_wrong_old_witnesses[{case}]': FRESH
            for case in (
                'duplicate',
                'old-extra',
                'old-hash',
                'old-value',
                'science',
                'unexpected-field',
            )
        },
    },
    to=TABLES,
)
moved(
    'tests/integration/py/test_e04_t1_app_contract.py::test_',
    {
        'existing_projects_oracle_covers_the_registry_without_filters': '_covers_the_registry',
        'frozen_oracle_inputs_are_the_committed_fixture_bytes': FRESH,
    },
    to=TABLES,
)

# Before: a file refused before its fit stopped the scan. After: the scan skips it with its cause.
moved(
    'tests/integration/py/test_phase_scan.py::test_',
    {
        f'refusal_before_solver_stops_scan[{mode}]': (
            f'file_refused_before_solver_is_skipped_with_its_cause[{mode}]'
        )
        for mode in ('independent', 'sequential')
    },
)

# Before: a dependent parameter's bracket was ignored with a warning. After: it is its uncertainty.
moved(
    'tests/system/py/test_constraint_surfaces.py::test_cli_',
    {
        'warns_and_ignores_a_loaded_dependent_free_flag': (
            'reads_a_dependents_bracket_as_its_uncertainty'
        )
    },
)

# Before: edi downloaded a built crysta and moved its pin by a workflow.
# After: it builds the pinned source.
moved(
    'tests/system/py/test_e09_t58_float_build_protocol.py::test_',
    {
        'ci_token_authenticates_both_remote_operations_and_clears_checkout_header': (
            'worker_uses_the_producer_archive_and_exports_the_pinned_local_tree'
        )
    },
)
moved(
    'tests/system/py/test_e09_t75_code_update.py::test_',
    {
        f'f17_retained_squash_pin_and_partial_dispatch_remain_updatable[{case}]': (
            'archive_take_retries_an_interrupted_download'
        )
        for case in ('lost-dispatch', 'squashed-pin')
    },
)
moved(
    'tests/system/py/test_e09_t75_currency_unknown.py::test_',
    {
        f'required_currency_refuses_unknown_before_main_pin_fallback[{old}]': (
            f'archive_take_refuses_an_unproven_index[{new}]'
        )
        for old, new in (('history', 'unreadable'), ('tree', 'wrong-index'))
    },
)
moved(
    'tests/system/py/test_e09_t75_public_pin.py::test_',
    {
        f'pin_tag_accepts_effective_results_and_refuses_caller_selected_raw_tables[{old}]': (
            f'public_pin_command_uses_only_the_repository_activation_pin[{new}]'
        )
        for old, new in (('copied-table', 'platform-only'), ('parsed-table', 'root-and-platform'))
    },
)
moved(
    'tests/system/py/test_e09_t75_round2_updater.py::test_',
    {
        'failed_push_retry_publishes_local_proposal_without_deleting_local_work': (
            'pin_qualification_builds_only_when_needed_and_hands_on_the_same_commit'
        )
    },
)
moved(
    'tests/system/py/test_e09_t75_update_refusal.py::test_',
    {
        'admitted_field_pagination_changes_the_requested_page': (
            'archive_take_checks_downloaded_bytes_before_reporting_success'
        ),
        'successful_updater_retry_cannot_erase_a_transport_refusal': (
            'archive_take_refuses_an_exhausted_transport_with_existing_bytes'
        ),
    },
)

# Before: a joint fit of neutron and X-ray data, or of both beam modes, was refused.
# After: it fits.
moved(
    'tests/system/py/test_fit_participants.py::test_',
    {
        'mixed_beam_families_remain_refused_for_joint_fit': (
            'joint_fit_uses_mixed_beam_modes_and_radiation_probes'
        )
    },
)

# A name is undone with the first data, not with the second.
moved(
    'tests/system/py/test_plain_data_app.py::'
    'test_lifecycle_observer_consumes_configuration_metadata_and_actual_edits',
    {'[undoSecond-name]': ['[secondData-name]', '[undoFirst-name]']},
)

# Before: Undo brought back results that Reset had cleared. After: they stay cleared (ADR-0149).
RELISTED = 'relisted_scan_rows_remain_readable_during_notifications'
CLEARED = 'undo_after_reset_leaves_the_cleared_results_cleared'
moved(
    'tests/system/py/test_scan_accident_paths.py::test_',
    {
        **{
            f'continue_keeps_old_generation_marks_through_save_reopen_and_reset_undo[{edit}]': (
                f'an_edited_scan_is_fitted_again_through_save_reopen_and_reset[{edit}]'
            )
            for edit in ('free', 'setting', 'value')
        },
        'one_reset_undo_restores_the_whole_prior_fit_state': CLEARED,
        **{
            f'{RELISTED}[{route}-{change}-reset-undo]': (f'{RELISTED}[{route}-{change}-rule-undo]')
            for route in ('data', 'get')
            for change in ('empty', 'grow', 'same', 'shrink')
        },
        **{
            f'storage_failure_and_failed_rollback_cannot_lose_a_prior_output[{output}-undo]': [
                CLEARED,
                'storage_failure_and_failed_rollback_cannot_lose_a_prior_output[run-summary-undo]',
            ]
            for output in ('csv', 'provenance')
        },
    },
)

# Before: a dataset's own fit made it the template of the scan. After: the scan keeps its start.
moved(
    'tests/system/py/test_scan_app_execution.py::test_',
    {
        'single_fit_persists_template_tag_and_selection': (
            'single_fit_keeps_the_scan_start_and_its_own_result'
        ),
        'template_tag_is_blue_in_the_actual_table_and_selector': (
            'the_scan_start_is_marked_in_the_actual_table_and_selector'
        ),
    },
)

# The selector offers four cores and all, in place of three and nine.
moved(
    'tests/system/py/test_thread_selector.py::'
    'test_real_selector_controls_worker_identities_after_restart',
    {
        f'[{state}-{old}-{place}]': f'[{state}-{new}-{place}]'
        for state in ('reopened', 'selected')
        for old, new in (('3', '4'), ('9', 'all'))
        for place in ('browser', 'desktop')
    },
)
MIGRATIONS.update(AFTER_26_20)
