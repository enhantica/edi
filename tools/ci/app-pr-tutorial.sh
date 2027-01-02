#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail
# The callout uses the same display backend as the rendered lesson checks.
export EDI_CAPTURE_WIDTH=1440 EDI_CAPTURE_HEIGHT=900 QSG_RENDER_LOOP=basic
source tools/ci/app-platform.sh
app_capture_platform tutorial-pr
runner=build/app/app/edi_app_tests
status=0
fixtures=tests/fixtures/app_cases
"$runner" -input "$fixtures/tst_tutorial_frame_caption.qml" || status=1
"$runner" -input "$fixtures/tst_tutorial_callout_interaction.qml" \
  TutorialCalloutInteraction::test_dialog_owner_preserves_implicit_content_size \
  TutorialCalloutInteraction::test_fallback_keeps_the_target_clear_in_a_crowded_window \
  TutorialCalloutInteraction::test_obstacle_inventory_uses_visible_geometry || status=1
"$runner" -input "$fixtures/tst_tutorial_wait_state.qml" \
  TutorialWaitState::test_the_card_stays_while_its_button_changes_its_text || status=1
"$runner" -input "$fixtures/tst_tutorial_tab_of_a_far_page.qml" \
  "TutorialStepOpens::test_opens_a_tab_of_a_far_page:its own tab" \
  "TutorialStepOpens::test_opens_a_tab_of_a_far_page:its own tab, small window" || status=1
# The search takes its entry from the examples of this tree, which app-test.sh serves.
bash tools/ci/app-test.sh -input "$fixtures/tst_tutorial_control_out_of_reach.qml" \
  "TutorialControlOutOfReach::test_the_tour_of_preferences_shows_its_tabs:from Updates" \
  "TutorialControlOutOfReach::test_next_opens_a_menu_in_a_folded_group:the online database" \
  TutorialControlOutOfReach::test_back_to_a_field_a_later_choice_took_away \
  TutorialControlOutOfReach::test_back_to_fields_an_earlier_choice_took_away \
  "TutorialControlOutOfReach::test_back_to_the_values_of_a_closed_dialog:done" \
  "TutorialControlOutOfReach::test_back_to_a_finished_online_search:loaded" || status=1
"$runner" -input tests/unit/app/tst_tutorial_navigation.qml \
  TutorialNavigation::test_each_step_fades_out_before_context_and_in_after_settling:25-fit.results.ok \
  TutorialNavigation::test_tour_context_survives_page_and_tab_changes:interface-tab-11 \
  TutorialNavigation::test_tour_context_survives_page_and_tab_changes:interface-jump-13 || status=1
exit "$status"
