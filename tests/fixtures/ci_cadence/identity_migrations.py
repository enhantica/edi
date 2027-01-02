"""Named replacements for witnesses expanded since the shipped policy snapshot."""

from tests.fixtures.ci_cadence.inventory import identity

BUILD = 'tests/integration/py/test_e04_t2_build_contract.py::'
SCAN = 'tests/integration/py/test_parameter_correlations.py::'
APP = 'tests/integration/py/test_correlation_app_contract.py::'
ROUTES = 'tests/system/py/test_c13_t14_fast_ci_routes.py::'
SCAN_ACCIDENTS = 'tests/system/py/test_scan_accident_paths.py::'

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
    SCAN_ACCIDENTS
    + 'test_damaged_retained_results_are_visible_and_cannot_be_replaced_by_start[foreign-path]': [
        SCAN_ACCIDENTS + 'test_foreign_folder_results_survive_open_and_unanswered_start',
        SCAN_ACCIDENTS + 'test_results_with_a_later_row_from_another_folder_are_refused',
    ],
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

# The workflow that moved the pin is retired (ADR-0083). One test proves that it is gone and
# that a pull request qualifies the pin in its place.
UPDATER = 'tests/system/py/test_e09_t75_'
QUALIFIED = (
    'round2_updater.py::'
    'test_pin_qualification_builds_only_when_needed_and_hands_on_the_same_commit'
)
UPDATER_CASES = {
    'test_d3_incomplete_pr_inventory_deletes_no_superseded_branch': (
        'missing-page',
        'total-mismatch',
    ),
    'test_sdk_update_dispatch_fixture_preserves_repository_and_ref': (
        'ref-CLI',
        'ref-REST',
        'repo-CLI',
        'repo-REST',
    ),
    'test_sdk_update_pair_listing_fixture_preserves_selection': [
        f'{coordinate}-{route}'
        for coordinate in ('base', 'head', 'repo', 'state')
        for route in ('CLI', 'REST')
    ],
    'test_sdk_update_push_fixture_preserves_remote_destination_and_content': (
        'refspec',
        'remote',
        'source',
    ),
    'test_update_dispatch_without_a_pushed_committed_pin_refuses': ('CLI', 'REST'),
    'test_update_every_observation_and_mutation_route_rejects_wrong_resource_and_operation': (
        'branch-rest',
        'commit-rest',
        'compare-rest',
        'dispatch-cli',
        'dispatch-rest',
        'pull-list-cli',
        'pull-list-rest',
        'ref-delete-rest',
        'ref-list-rest',
        'ref-rest',
        'release-list-cli',
        'release-list-rest',
        'release-tag-rest',
        'release-view-cli',
        'search-rest',
    ),
    'test_update_git_mutation_observes_actual_checkout_and_remote': [
        f'{coordinate}-{route}'
        for coordinate in ('checkout', 'origin-url')
        for route in ('fetch', 'push')
    ],
    'test_update_ref_lookup_does_not_alias_host_or_requested_ref': (
        'consumer-host',
        'consumer-ref',
        'producer-host',
        'producer-ref',
    ),
    'test_update_replay_cannot_execute_work_the_workflow_skips': ('job', 'step'),
    'test_updater_read_resource_rejects_mutation_methods': ('DELETE', 'POST', 'PUT'),
    'test_updater_unsupported_operation_forms_refuse_before_credited_effect': (
        'clone-filter',
        'delete-dry-run',
        'fetch-dry-run',
        'lookup-tags',
        'lookup-url',
        'page',
        'push-dry-run',
        'release-filter',
        'release-limit',
    ),
}
moved(
    UPDATER,
    {
        **{
            f'sdk_update.py::{name}[{case}]': QUALIFIED
            for name, cases in UPDATER_CASES.items()
            for case in cases
        },
        **{
            'form_semantics.py::'
            f'test_f1_updater_selection_and_representation_are_observed[{form}]': QUALIFIED
            for form in ('page-size', 'projection', 'search-extra', 'slurp')
        },
        'round2_pins.py::'
        'test_semantic_pin_readers_share_source_boundary_admission[updater]': QUALIFIED,
    },
)
MIGRATIONS.update(AFTER_26_20)

# Names of October 2026 that release 26.20 has in another file, renamed or with other parameters.
BEFORE_26_20 = {}


def renamed(source, names, *, to=None):
    for old, new in names.items():
        successors = [new] if isinstance(new, str) else list(new)
        BEFORE_26_20[identity(source + old)] = [identity((to or source) + n) for n in successors]


def kept_name(source, to, names):
    renamed(source, {name: name for name in names}, to=to)


INTEGRATION = 'tests/integration/py/'
SYSTEM = 'tests/system/py/'
UNIT = 'tests/unit/py/'
MODES = ('independent', 'sequential')

# The same tests, moved to the tier or the file their time or their subject belongs to.
kept_name(
    INTEGRATION + 'test_e04_t12_public_content.py::',
    SYSTEM + 'test_public_content_workflows.py::',
    [
        f'test_e04_t12_credentials_are_refused_and_redacted_in_metadata[{place}-{secret}]'
        for place in ('body', 'commit-pr', 'commit-push', 'commit-root', 'title')
        for secret in (
            'aws-id',
            'aws-secret',
            'github-fine',
            'github',
            'google',
            'private-key',
            'slack',
        )
    ],
)
kept_name(
    UNIT + 'test_c34_t1a_tutorial_exclusions.py::test_c34_t1a_',
    INTEGRATION + 'test_tutorial_exclusion_workflows.py::test_c34_t1a_',
    [
        'exclusion_declaration_is_exact_and_each_notebook_names_its_unblocker',
        'exclusion_gate_rehearses_each_local_red_and_a_clean_checkout',
        'notebooks_are_stripped_and_execution_disabled',
        'ports_replace_deferred_switches_and_delete_only_max_workers',
    ],
)
kept_name(
    INTEGRATION + 'test_phase_scan.py::test_',
    SYSTEM + 'test_phase_scan_parity.py::test_',
    [f'negative_points_and_zero_files_preserve_successful_scan[{mode}]' for mode in MODES],
)
renamed(
    INTEGRATION + 'test_phase_scan.py::test_phase_scan_equals_single_fits_and_recovers_linear_',
    {f'coefficients[{mode}]': f'coefficients[default-{mode}]' for mode in MODES},
    to=SYSTEM + 'test_phase_scan_parity.py::'
    'test_phase_scan_equals_single_fits_and_recovers_linear_',
)
kept_name(
    INTEGRATION + 'test_correlation_app_contract.py::',
    'tests/integration/app/test_supported_selector_help.py::',
    ['test_supported_only_selectors_are_disabled_and_explain_the_reason'],
)

# Reset goes to Home, where it went to the Project page before.
renamed(
    INTEGRATION + 'test_reset_and_required.py::test_reset_',
    {
        'closes_the_project_and_lands_on_project': 'closes_the_project_and_returns_home',
        'observer_detects_wrong_destination_and_unclosed_project[home]': (
            'observer_detects_wrong_destination_and_unclosed_project[project-page]'
        ),
    },
)

# The classifications stay; the saved, quoted beam mode is part of the round trip of the widths.
BEFORE_26_20[
    UNIT + 'test_c11_t4_cw_selection.py::'
    'test_c11_t4_beam_mode_matrix_defaults_and_quoted_round_trip'
] = [
    UNIT + 'test_c11_t4_cw_selection.py::test_c11_t4_beam_mode_matrix_defaults',
    SYSTEM + 'test_profile_schema_history.py::'
    'test_legacy_cwl_round_trip_preserves_combined_and_separate_widths',
]

# Z joined the row of the widths, and the mixing got its own.
renamed(
    UNIT + 'test_constraint_app_structure.py::test_cwl_width_row_combines_uvw_',
    {
        'xy_and_keeps_tof_lorentzian_separate': 'xyz_and_keeps_mixing_and_tof_separate',
    },
)

# Edi Sans and Edi Mono took the place of the PT and Noto faces (ADR-0015).
renamed(
    INTEGRATION + 'test_bundled_display_fonts.py::'
    'test_each_recorded_display_site_has_a_real_glyph_in_its_rendering_face',
    {
        '[PT Sans]': '[Edi Sans]',
        '[Noto Sans]': '[Edi Sans]',
        '[Noto Sans Light]': ['[Edi Sans Light]', '[Edi Sans ExtraLight]'],
        '[PT Mono]': '[Edi Mono]',
        '[Noto Sans Mono]': '[Edi Mono]',
    },
)

# Schema 1 and 5 are read now, so the refused neighbours are 0 and 7.
EPOCH = INTEGRATION + 'test_c11_t40_epoch_and_substrate_integration.py::test_'
renamed(
    EPOCH,
    {
        'c11_t40_loader_refuses_unsupported_schema_epoch[1]': (
            'c11_t40_loader_refuses_unsupported_schema_epoch[0]'
        ),
        'c11_t40_loader_refuses_unsupported_schema_epoch[5]': [
            'c11_t40_loader_refuses_unsupported_schema_epoch[7]',
            'c34_t26_loader_accepts_computed_column_schema_epoch[5]',
        ],
        'c34_t26_loader_accepts_computed_column_schema_epoch': (
            'c34_t26_loader_accepts_computed_column_schema_epoch[4]'
        ),
    },
)

# One mark with its segments took the place of an icon and its colour.
renamed(
    INTEGRATION + 'test_scan_app_contract.py::'
    'test_explorer_observer_rejects_untaken_mapping_branches',
    {
        '[icon-"times-circle"]': '[checked-false]',
        '[iconColor-"red"]': '[color-"red"]',
        '[toolTip-"Failed"]': '[text-"Failed"]',
    },
)

# The documentation and the web app are published by a step each.
renamed(
    SYSTEM + 'test_e04_t12_public_release.py::'
    'test_pages_publication_rejects_missing_or_bypassed_real_app',
    {
        f'[{old}]': [f'[{new}-{part}]' for part in ('docs', 'wasm')]
        for old, new in (
            ('missing-build', 'missing-build'),
            ('disabled-placement', 'disabled-placement'),
            ('upload-first', 'publish-first'),
        )
    },
)

# One test became two, one for the reopened file and one for Undo.
renamed(
    SYSTEM + 'test_e05_t1_cli_fit_save.py::test_cli_fit_save_reopen_and_undo',
    {
        '[pd-neut-cwl_lbco-hrpt_start-2]': [
            '[pd-neut-cwl_lbco-hrpt_start-2-reopen]',
            '[pd-neut-cwl_lbco-hrpt_start-2-undo]',
        ]
    },
)
renamed(
    SYSTEM + 'test_e05_t1_cli_joint_fit_save.py::test_cli_joint_fit_save_reopen_and_undo',
    {'': ['[reopen]', '[undo]']},
)

# The checker is tried with both line ends.
renamed(
    UNIT + 'test_c11_t51_cli_vocabulary.py::'
    'test_descent_listing_checker_rejects_non_byte_equal_output',
    {'': ['[lf]', '[crlf]']},
)

# A last file that ends without success is one that uses up its steps, not a refused callback.
renamed(
    INTEGRATION + 'test_phase_scan_class_boundaries.py::test_',
    {
        f'refused_terminal_returns_same_state_as_completed_resume[{mode}]': (
            f'failed_terminal_returns_same_state_as_completed_resume[{mode}]'
        )
        for mode in MODES
    },
)

# A power of ten is written only where it is shorter than the decimals.
renamed(
    INTEGRATION + 'test_table_display.py::test_',
    {
        'scientific_thresholds_and_signed_four_digit_values': (
            'shorter_notation_preserves_signed_display_digits'
        )
    },
)

# The default is fast descent; the ladder, the default before, keeps its record.
renamed(
    SYSTEM + 'test_c11_t35_descent_end_to_end.py::test_',
    {
        'omitted_descent_preserves_the_default_record_bytes_regression_pin': [
            'historical_ladder_preserves_the_default_record_bytes_regression_pin',
            'omitted_selector_matches_explicit_canonical_default_and_corpus_pin',
        ]
    },
)

# The background is one of the categories without a key, and each of them is tried. Here the names
# are written as the inventory holds them. In words: "duplicate background survivors remain stored
# after every replacement" and "every foreign background admission route observes its cells" now
# say "unkeyed" in place of "background".
FOREIGN_ROWS = 'tests/unit/cpp/test_c34_t28_foreign_rows.cpp::case_'
BEFORE_26_20.update({
    FOREIGN_ROWS + '1104295061e89257c3628063b1c7ef227c3ebabaf5c665f190314e332dea4f63': [
        FOREIGN_ROWS + '5f156b01c5d4e43e45e869be7f62dffc9940922f257a60ed2956c2bece84f27b'
    ],
    FOREIGN_ROWS + 'f1b2841af2393971513640800a76789aad73918d04283b9b46b2d6dd435e504d': [
        FOREIGN_ROWS + '881a98b43f4fb2ee36e2fe70f1810b8933c33b9c0229d153afb8b33ea02d1f87'
    ],
})

# A simulation may be added beside measured data now; type and range stay refused.
renamed(
    'tests/unit/cpp/test_simulation_edits.cpp::measured experiments ',
    {
        'refuse type range and simulation creation atomically': (
            'lock type and range while allowing simulation creation'
        )
    },
)
MIGRATIONS.update(BEFORE_26_20)

RETAINED = 'tests/integration/py/test_plain_data.py::test_nonpositive_retention_escape_is_rejected'
WARNING_CHANNEL = (
    'tests/integration/py/test_e04_t1_amendments.py::'
    'test_independent_project_inputs_observe_actual_library_warning_channel'
    '[{}/pd-neut-cwl_cosio-d20_scan-3f/project-crysta (lm)]'
)
# 32c618cc7 and befbcdd71: the library warning is read from the fixed copy of the same project, and
# the refused point of the plain-data import is tried at zero and below it, in both beam modes.
MIGRATIONS.update({
    WARNING_CHANNEL.format('docs/user/cli'): [WARNING_CHANNEL.format('tests/fixtures/projects')],
    RETAINED: [
        f'{RETAINED}[{case}]' for case in ('zero-cwl', 'zero-tof', 'negative-cwl', 'negative-tof')
    ],
})

# Both compared a scan with builds of commits this repository no longer has. The night compares it
# with the last published release instead, whose app records the fit's time alone.
SCAN_TIME = 'tests/system/py/test_sequential_scan_performance.py::'
SCAN_PAIR = (
    'tests/unit/py/test_scan_pair_oracle.py::'
    'test_paired_scan_oracle_refuses_each_ordinary_measurement_escape[{}]'
)
SCAN_RELEASE = SCAN_TIME + 'test_scan_fit_time_is_within_five_percent_of_the_last_release'
MIGRATIONS[
    'tests/system/py/test_scan_performance_work.py::'
    'test_scan_performance_proves_complete_work_controls_and_the_owner_bound'
] = [SCAN_RELEASE]
MIGRATIONS[
    SCAN_TIME + 'test_adaptive_162_file_end_to_end_time_is_within_five_percent_of_c22_t26'
] = [SCAN_RELEASE]
MIGRATIONS[SCAN_PAIR.format('no-reset')] = [SCAN_PAIR.format('second-interval')]

# crysta comes from its public releases (ADR-0148). Before: the workflow that built a new crysta
# commit read the pin. After: the installers, which ask for that commit's archives, read it.
PINS = (
    'tests/system/py/test_e09_t75_round3_pins.py::'
    'test_effective_pin_admission_agrees_through_each_public_consumer'
)
MIGRATIONS.update({
    f'{PINS}[{accident}-updater]': [f'{PINS}[{accident}-installer]']
    for accident in ('canonical', 'wrong-table', 'extra-table', 'invalid-toml')
})
