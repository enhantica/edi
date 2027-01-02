# SPDX-License-Identifier: BSD-3-Clause
# The one edi QML app host (ADR-0009, ADR-0015): one QML module (`edi.app`) on one source tree, built
# for desktop now and WASM later (E07) from this host. The module is a static library so the host and
# the Qt Quick Test runner load exactly the same types, pages and engine setup.

set(QT_QML_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml)
include(${PROJECT_SOURCE_DIR}/cmake/EdiGuiBase.cmake)

# The scripted demo makes the UI test's images and the documentation's captures. It runs on the desktop only.
if(EMSCRIPTEN)
    set(EDI_APP_DEMO_SOURCES)
else()
    set(EDI_APP_DEMO_SOURCES src/demo_driver.hpp src/demo_driver.cpp src/demo_documentation.cpp src/demo_replay.cpp)
endif()

# The AI assistant is built into the desktop app and left out of the web kits (ADR-0023 §6): its C++, QML and
# resources are not compiled at all when the option is off, and nothing stands in for them.
if(EMSCRIPTEN)
    set(_edi_app_assistant_default OFF)
else()
    set(_edi_app_assistant_default ON)
endif()
option(EDI_APP_ASSISTANT "Build the AI assistant into the app (off for the web)" ${_edi_app_assistant_default})
if(EDI_APP_ASSISTANT)
    include(${PROJECT_SOURCE_DIR}/cmake/EdiAssistantMath.cmake)
    set(EDI_APP_ASSISTANT_SOURCES
        src/assistant_view_model.hpp src/assistant_view_model.cpp
        src/shown_clock.hpp src/assistant_widget_input.hpp src/assistant_widget_input.cpp
        src/assistant_result.hpp src/assistant_result.cpp
        src/assistant_file_primitives.hpp src/assistant_file_primitives.cpp
        src/assistant_work_report.hpp src/assistant_work_report.cpp
        src/assistant_history.hpp src/assistant_history.cpp
        src/assistant_markdown.hpp src/assistant_markdown.cpp
        src/assistant_skill_import.hpp src/assistant_skill_import.cpp
        src/assistant_thread_settings.hpp src/assistant_thread_settings.cpp)
    set(EDI_APP_ASSISTANT_QML
        qml/Components/AssistantPanel.qml
        qml/Components/AssistantSpin.qml
        qml/Components/AssistantWorking.qml
        qml/Components/AssistantWorkingClock.qml
        qml/Components/AssistantMessage.qml
        qml/Components/AssistantSteps.qml
        qml/Components/AssistantComposer.qml
        qml/Components/AssistantVoiceMeter.qml
        qml/Components/AssistantPlan.qml
        qml/Components/AssistantQuestion.qml
        qml/Components/AssistantTrial.qml
        qml/Components/AssistantFitReport.qml
        qml/Components/AssistantSkillsDialog.qml
        qml/Components/AssistantConnectionDialog.qml
        qml/Components/AssistantAccountList.qml)
    set(EDI_APP_ASSISTANT_RESOURCES resources/logo/AssistantWorking.svg resources/logo/AssistantSpinner.svg)
    set(EDI_APP_ASSISTANT_LICENCES ${PROJECT_SOURCE_DIR}/third_party/jkqtmathtext/LICENSE
                                   ${PROJECT_SOURCE_DIR}/third_party/jkqtmathtext/lib/jkqtmathtext/resources/xits/OFL.txt)
    # Their names beside the app, in the same order, as THIRD-PARTY-NOTICES gives them: LICENSE is edi's own text.
    set(EDI_APP_ASSISTANT_LICENCE_NAMES JKQtPlotter-LICENSE XITS-OFL.txt)
else()
    set(EDI_APP_ASSISTANT_SOURCES)
    set(EDI_APP_ASSISTANT_QML)
    set(EDI_APP_ASSISTANT_RESOURCES)
    set(EDI_APP_ASSISTANT_LICENCES)
    set(EDI_APP_ASSISTANT_LICENCE_NAMES)
endif()

# Voice input in the assistant's message box (ADR-0107): the speech recogniser and the microphone, built with the
# assistant. The model is an optional installer component; without it the button says how to add it.
set(EDI_APP_VOICE ${EDI_APP_ASSISTANT})
if(EDI_APP_VOICE)
    include(${PROJECT_SOURCE_DIR}/cmake/EdiWhisper.cmake)
    set(EDI_APP_VOICE_SOURCES
        src/speech_recogniser.hpp src/speech_recogniser.cpp
        src/audio_capture.hpp src/audio_capture.cpp
        src/voice_input.hpp src/voice_input.cpp)
    # Where the voice component puts the model, from the app's executable: beside the signed bundle on macOS, as the
    # assistant runtime (ADR-0071).
    if(EDI_DEPLOY_APP AND APPLE)
        set(EDI_VOICE_INSTALL_RELATIVE "../../../share/edi/voice")
    else()
        set(EDI_VOICE_INSTALL_RELATIVE "../share/edi/voice")
    endif()
else()
    set(EDI_APP_VOICE_SOURCES)
endif()

# What the app tells its user about itself (ApplicationInfo). Its version and date come from git at every build, as the
# commit does, so a reused build folder never shows an old one (cmake/build_version.cmake).
set(EDI_RELEASE_VERSION "" CACHE STRING "Calendar version selected by release preparation")
set(EDI_APP_BUILD_VERSION_CPP "${CMAKE_CURRENT_BINARY_DIR}/edi_app_build_version.cpp")
set(EDI_APP_BUILD_VERSION_COMMAND "${CMAKE_COMMAND}" -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DOUT=${EDI_APP_BUILD_VERSION_CPP} -DRELEASE_VERSION=${EDI_RELEASE_VERSION}
                                  -P "${PROJECT_SOURCE_DIR}/cmake/build_version.cmake")
execute_process(COMMAND ${EDI_APP_BUILD_VERSION_COMMAND} COMMAND_ERROR_IS_FATAL ANY)
add_custom_target(edi_app_build_version
    COMMAND ${EDI_APP_BUILD_VERSION_COMMAND}
    BYPRODUCTS "${EDI_APP_BUILD_VERSION_CPP}"
    COMMENT "Embedding the version and date in the app")
# The crysta the app links, for the diagnostics view: its package version, and the commit its SDK manifest
# records (a local crysta build has no manifest).
find_package(crysta CONFIG QUIET)
set(EDI_APP_CRYSTA_VERSION "${crysta_VERSION}")
set(EDI_APP_CRYSTA_COMMIT "a local build (no SDK manifest)")
set(_edi_crysta_manifest "${crysta_DIR}/../../../share/crysta-sdk/manifest.json")
if(EXISTS "${_edi_crysta_manifest}")
    file(READ "${_edi_crysta_manifest}" _edi_crysta_manifest_text)
    string(JSON EDI_APP_CRYSTA_COMMIT ERROR_VARIABLE _edi_crysta_manifest_error GET "${_edi_crysta_manifest_text}" source_sha)
    if(_edi_crysta_manifest_error)
        set(EDI_APP_CRYSTA_COMMIT "unreadable SDK manifest")
    endif()
endif()
set(EDI_APP_SDK_SOURCE_KIND "unknown")
string(LENGTH "${EDI_APP_CRYSTA_COMMIT}" _edi_sdk_source_length)
if(_edi_sdk_source_length EQUAL 40 AND EDI_APP_CRYSTA_COMMIT MATCHES "^[0-9a-f]+$")
    set(EDI_APP_SDK_SOURCE_KIND "manifest")
elseif(EDI_APP_CRYSTA_COMMIT STREQUAL "a local build (no SDK manifest)")
    set(EDI_APP_SDK_SOURCE_KIND "local_without_manifest")
endif()
configure_file(src/app_build_info.hpp.in ${CMAKE_CURRENT_BINARY_DIR}/app_build_info.hpp @ONLY)

# Singletons are marked before the module is declared: qt_add_qml_module reads the property then.
set_source_files_properties(qml/Globals/AppState.qml qml/Globals/DialogFolders.qml qml/Globals/FactorText.qml qml/Globals/FieldTitles.qml qml/Globals/FitOutcomes.qml qml/Globals/IrrepLabels.qml qml/Globals/NumberText.qml qml/Globals/ParameterNames.qml
                            qml/Globals/Preferences.qml qml/Globals/RecentProjects.qml qml/Globals/SideBarGroups.qml qml/Globals/TypedInput.qml
                            qml/Style/AppColors.qml qml/Style/AppSizes.qml qml/Components/AssistantWorkingClock.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
# Keep the browser scripts as QML resources imported explicitly by path.
set_source_files_properties(qml/Components/HomeSeasons.js qml/Components/DecemberIntro.js
                            qml/Components/JanuarySnow.js qml/Components/JanuarySnowFrames.js
                            PROPERTIES QT_QML_SKIP_QMLDIR_ENTRY TRUE)
qt_add_library(edi_app_module STATIC)
qt_add_qml_module(edi_app_module
    URI edi.app
    VERSION 1.0
    ${EDI_QML_NO_CACHEGEN}
    ${EDI_QML_DISCARD_TEXT}
    # The chart controller's series properties are Qt Graphs types, and the structure view's instance
    # tables and mesh are Qt Quick 3D types: the module names both dependencies so that its type record
    # resolves them.
    DEPENDENCIES QtGraphs QtQuick3D
    SOURCES
        src/app_info.hpp src/app_info.cpp
        src/combo_box_metrics.hpp src/combo_box_metrics.cpp
        src/assistant_message_presentation.hpp
        src/assistant_step_folds.hpp
        src/assistant_values.hpp
        src/data_load_values.hpp
        src/instrument_load_values.hpp
        src/magnetic_values.hpp
        src/assistant_panel_presentation.hpp
        src/assistant_data.hpp
        src/assistant_data_summary.hpp
        ${EDI_APP_ASSISTANT_SOURCES}
        ${EDI_APP_VOICE_SOURCES}
        src/example_list_model.hpp src/example_list_model.cpp
        src/engine_setup.hpp src/engine_setup.cpp
        src/neutral_formats.hpp
        ${EDI_APP_DEMO_SOURCES}
        src/run_log.hpp src/run_log.cpp
        src/graphics_adapter.hpp src/graphics_adapter.cpp
        src/stall_probe.hpp src/stall_probe.cpp
        src/ui_probe.hpp src/ui_probe.cpp
        src/series_view_observer.hpp src/series_view_observer.cpp
        src/tab_content_observer.hpp src/tab_content_observer.cpp
        src/item_locator.hpp src/item_locator.cpp
        src/long_runs.hpp src/long_runs.cpp
        src/view_rows.hpp src/view_rows.cpp
        src/popup_retirement.hpp src/popup_retirement.cpp
        src/input_pause.hpp
        src/toolbar_row.hpp src/toolbar_row.cpp
        src/user_action_log.hpp src/user_action_log.cpp
        src/build_version.hpp
        src/desktop_updates.hpp src/desktop_updates.cpp
        src/test_observer.hpp src/test_observer.cpp
        src/web_page_hooks.hpp src/web_page_hooks.cpp
        src/project_editor.hpp
        src/row_table_model.hpp src/row_table_model.cpp
        src/entry_table_model.hpp src/entry_table_model.cpp
        src/label_case.hpp
        src/label_registry.hpp src/label_registry.cpp
        src/parameter_item.hpp src/parameter_item.cpp
        src/parameter_registry.hpp src/parameter_registry.cpp
        src/option_list_model.hpp src/option_list_model.cpp
        src/block_text.hpp src/block_text.cpp
        src/edi_text_highlighter.hpp src/edi_text_highlighter.cpp
        src/generated_category.hpp src/generated_category.cpp
        src/category_list_model.hpp src/category_list_model.cpp
        src/list_model_mirror.hpp src/list_model_mirror.cpp
        src/structure_view_model.hpp src/structure_view_model.cpp
        src/structure_view_options.hpp src/structure_view_options.cpp
        src/structure_instances.hpp src/structure_instances.cpp
        src/shared_site_geometry.hpp src/shared_site_geometry.cpp
        src/polyhedra_geometry.hpp src/polyhedra_geometry.cpp
        src/structure_label_layer.hpp src/structure_label_layer.cpp
        src/structure_view_controller.hpp src/structure_view_controller.cpp
        src/experiment_models.hpp src/experiment_models.cpp
        src/pattern_model.hpp src/pattern_model.cpp
        src/pattern_chart_controller.hpp src/pattern_chart_controller.cpp
        src/chart_models.hpp src/chart_models.cpp
        src/measured_layer.hpp src/measured_layer.cpp
        src/evolution_view_model.hpp src/evolution_view_model.cpp
        src/scan_view_model.hpp src/scan_view_model.cpp
        src/scan_downloader.hpp src/scan_downloader.cpp
        src/scan_draw_rows.hpp
        src/scan_layer.hpp src/scan_layer.cpp
        src/range_animation.hpp src/range_animation.cpp
        src/scan_lines.hpp src/scan_lines.cpp
        src/rendering_info.hpp src/rendering_info.cpp
        src/data_cache.hpp src/data_cache.cpp
        src/correlation_view_model.hpp src/correlation_view_model.cpp
        src/scan_session.hpp src/scan_session.cpp
        src/experiment_view_model.hpp src/experiment_view_model.cpp
        src/analysis_view_model.hpp src/analysis_view_model.cpp
        src/time_left.hpp
        src/fit_view_model.hpp src/fit_view_model.cpp
        src/parameter_table_model.hpp src/parameter_table_model.cpp
        src/report_view_model.hpp src/report_view_model.cpp
        src/pattern_export_view_model.hpp src/pattern_export_view_model.cpp
        src/report_pdf.hpp src/report_pdf.cpp
        src/project_view_model.hpp src/project_view_model.cpp src/new_experiment.cpp
        src/recovery_copy.hpp src/recovery_copy.cpp
        src/save_as_request.hpp src/session.hpp src/session.cpp
        src/untitled_operation.hpp src/untitled_operation.cpp
        src/load_attempt.hpp src/load_attempt.cpp
        src/online_sources.hpp src/online_sources.cpp
        src/collection_origin.hpp
        src/data_file_types.hpp
        src/file_families_list.hpp src/file_families_list.cpp
        src/file_places.hpp src/file_places.cpp
        src/file_state.hpp src/file_state.cpp
        src/scan_files.hpp
        src/online_search.hpp src/online_search.cpp
        src/online_values.hpp
        src/online_fetch.hpp src/online_fetch.cpp
        src/range_fetch.hpp src/range_fetch.cpp
        src/web_fetch.hpp src/web_fetch.cpp
        src/collection_examples.hpp src/collection_examples.cpp
        src/web_files.hpp src/web_files.cpp
        src/web_storage.hpp src/web_storage.cpp
        src/web_data_cache.hpp src/web_data_cache.cpp
    QML_FILES
        qml/Main.qml
        feedback/Payload.js
        feedback/Likes.js
        qml/Components/AppDialog.qml
        qml/Components/AtomTypeDialog.qml
        qml/Components/ErrorDialog.qml
        qml/Components/LikesBar.qml
        qml/Components/AttentionEntrance.qml
        qml/Components/RecoveryDialog.qml
        qml/Components/ReplaceProjectDialog.qml
        qml/Components/SurveyBar.qml
        qml/Components/BarButton.qml
        qml/Components/AppPreferencesDialog.qml
        qml/Components/LoadFileMenu.qml
        qml/Components/LoadMenuHeader.qml
        qml/Components/LoadMenuItem.qml
        qml/Components/TableFileSelector.qml
        qml/Components/OnlineLoadDialog.qml
        qml/Components/OnlineDelivery.qml
        qml/Components/WebAddressDialog.qml
        ${EDI_APP_ASSISTANT_QML}
        qml/Components/BlockSelector.qml
        qml/Components/ChoiceNote.qml
        qml/Components/ChoiceRadioButton.qml
        qml/Components/CategoryGroup.qml
        qml/Components/SideBarGroup.qml
        qml/Components/SideBarLine.qml
        qml/Components/SideBarWidthButton.qml
        qml/Components/PerformanceGroup.qml
        qml/Components/ComboCell.qml
        qml/Components/CrashDialog.qml
        qml/Components/DiagnosticsDialog.qml
        qml/Components/InfoDialog.qml
        qml/Components/TagChip.qml
        qml/Components/TypeTagsCell.qml
        qml/Components/ChipMenuCell.qml
        qml/Components/LoadCellButton.qml
        qml/Components/EnableToggle.qml
        qml/Components/EssentialFields.qml
        qml/Components/RowButtonCell.qml
        qml/Components/TagRowsWidth.qml
        qml/Components/DataLoadOptionsDialog.qml
        qml/Components/FeedbackDialog.qml
        qml/Components/EmptyStateLabel.qml
        qml/Components/DataTable.qml
        qml/Components/DialogScrollArea.qml
        qml/Components/DigitText.qml
        qml/Components/FitStatusItem.qml
        qml/Components/FitProgressBar.qml
        qml/Components/FitResultsDialog.qml
        qml/Components/EntryNotes.qml
        qml/Components/EntryRow.qml
        qml/Components/FitStepsDialog.qml
        qml/Components/ChartLegend.qml
        qml/Components/ChartTheme.qml
        qml/Components/FigureColors.qml
        qml/Components/AdaptiveLabel.qml
        qml/Components/HeaderLabel.qml
        qml/Components/ChartToolButton.qml
        qml/Components/CheckRowBox.qml
        qml/Components/SaveDataButton.qml
        qml/Components/SaveImageButton.qml
        qml/Components/CellLabel.qml
        qml/Components/ChartToolbar.qml
        qml/Components/ColourMapBar.qml
        qml/Components/ColourMapComboBox.qml
        qml/Components/IconCell.qml
        qml/Components/IconLine.qml
        qml/Components/IconTabButton.qml
        qml/Components/MainAreaBlockSelector.qml
        qml/Components/SeriesSelectors.qml
        qml/Components/MainView.qml
        qml/Components/MeasCalcChart.qml
        qml/Components/NumberLabel.qml
        qml/Components/NoUncertaintyMark.qml
        qml/Components/DerivedCell.qml
        qml/Components/ModeAmplitudeCell.qml
        qml/Components/ModeTable.qml
        qml/Components/ParameterCell.qml
        qml/Components/ParameterField.qml
        qml/Components/ValueBadge.qml
        qml/Components/ValueMark.qml
        qml/Components/ParameterGrid.qml
        qml/Components/PaletteStrip.qml
        qml/Components/KVectorPopup.qml
        qml/Components/MagneticAddedDialog.qml
        qml/Components/PatternChart.qml
        qml/Components/ProjectPatternChart.qml
        qml/Components/EvolutionChart.qml
        qml/Components/ScanViewChart.qml
        qml/Components/SingleCrystalChart.qml
        qml/Components/SingleCrystalTable.qml
        qml/Components/ChartView.qml
        qml/Components/CorrelationChart.qml
        qml/Components/SearchField.qml
        qml/Components/SearchableComboBox.qml
        qml/Components/SelectedPatternLine.qml
        qml/Components/SelectorField.qml
        qml/Components/FlagField.qml
        qml/Components/StatusBar.qml
        qml/Components/ExampleCell.qml
        qml/Components/ExampleFilters.qml
        qml/Components/HomeIntro.qml
        qml/Components/HomeSeasons.js
        qml/Components/DecemberIntro.js
        qml/Components/DecemberHat.qml
        qml/Components/DecemberIdleHat.qml
        qml/Components/JanuarySnow.js
        qml/Components/JanuarySnowFrames.js
        qml/Components/JanuarySnowLayer.qml
        qml/Components/IconLink.qml
        qml/Components/AssistantDownloadLink.qml
        qml/Components/MissingComponentDialog.qml
        qml/Components/StatusBarButton.qml
        qml/Components/StatusBarFitButton.qml
        qml/Components/StatusBarItem.qml
        qml/Components/StructureScene.qml
        qml/Components/StructureSelector.qml
        qml/Components/StructureToolbar.qml
        qml/Components/StructureView.qml
        qml/Components/TableRow.qml
        qml/Components/TextCell.qml
        qml/Components/GeneratedGroup.qml
        qml/Components/MultiLineField.qml
        qml/Components/TextTab.qml
        qml/Components/TutorialPanel.qml
        qml/Components/TutorialControls.qml
        qml/Components/WhatsNewDialog.qml
        qml/Components/UpdateButton.qml
        qml/Components/BoundedToolbarComboBox.qml
        qml/Components/ToolbarComboBox.qml
        qml/Components/ToolbarLines.qml
        qml/Components/ValueField.qml
        qml/Components/WarningToolTip.qml
        qml/Components/NoWayBackDialog.qml
        qml/Components/WarningsDialog.qml
        qml/Components/Wordmark.qml
        qml/Components/WordmarkWithVersion.qml
        qml/Components/WorkflowPage.qml
        qml/Components/WorkflowTabButton.qml
        qml/Globals/AppState.qml
        qml/Globals/FactorText.qml
        qml/Globals/FieldTitles.qml
        qml/Globals/FitOutcomes.qml
        qml/Globals/IrrepLabels.qml
        qml/Globals/DialogFolders.qml
        qml/Globals/NumberText.qml
        qml/Globals/ParameterNames.qml
        qml/Globals/Preferences.qml
        qml/Globals/RecentProjects.qml
        qml/Globals/SideBarGroups.qml
        qml/Globals/TypedInput.qml
        qml/Pages/Analysis/AliasesGroup.qml
        qml/Pages/Analysis/AnalysisPage.qml
        qml/Pages/Analysis/ConstraintsGroup.qml
        qml/Pages/Analysis/FitStartGroup.qml
        qml/Pages/Analysis/FittingModeGroup.qml
        qml/Pages/Analysis/FreeHeaderMenu.qml
        qml/Pages/Analysis/SharedHeaderMenu.qml
        qml/Pages/Analysis/JointFitGroup.qml
        qml/Pages/Analysis/MinimizerGroup.qml
        qml/Pages/Analysis/ParametersGroup.qml
        qml/Pages/Analysis/PatternUpdatesGroup.qml
        qml/Pages/Analysis/RefinementGroup.qml
        qml/Pages/Analysis/SequentialExtractGroup.qml
        qml/Pages/Analysis/SequentialFitGroup.qml
        qml/Pages/Analysis/ShownParametersGroup.qml
        qml/Pages/Experiment/AbsorptionGroup.qml
        qml/Pages/Experiment/ExtinctionGroup.qml
        qml/Pages/Experiment/ObservedThresholdRow.qml
        qml/Pages/Experiment/ReflectionAdmissionRow.qml
        qml/Pages/Experiment/BackgroundGroup.qml
        qml/Pages/Experiment/ExcludedRegionsGroup.qml
        qml/Pages/Experiment/KSearchGroup.qml
        qml/Pages/Structure/MagneticAnalysisGroup.qml
        qml/Pages/Structure/MagneticParentDialog.qml
        qml/Pages/Experiment/ExperimentPage.qml
        qml/Pages/Experiment/ExperimentTypeGroup.qml
        qml/Pages/Experiment/BanksGroup.qml
        qml/Pages/Experiment/DatasetsGroup.qml
        qml/Pages/Experiment/InstrumentBanksDialog.qml
        qml/Pages/Experiment/InstrumentFileCell.qml
        qml/Pages/Experiment/ExperimentsGroup.qml
        qml/Pages/Experiment/ExperimentTypeDialog.qml
        qml/Pages/Experiment/InstrumentGroup.qml
        qml/Pages/Experiment/LinkedStructureGroup.qml
        qml/Pages/Experiment/PhaseRatiosGroup.qml
        qml/Pages/Experiment/MagneticReflectionsGroup.qml
        qml/Pages/Experiment/DataStatusRows.qml
        qml/Pages/Experiment/MeasuredRangeGroup.qml
        qml/Pages/Experiment/PeakExtrasGroup.qml
        qml/Pages/Experiment/BackgroundExtrasGroup.qml
        qml/Pages/Experiment/PeakGroup.qml
        qml/Pages/Experiment/MicrostructureTable.qml
        qml/Pages/Experiment/PreferredOrientationGroup.qml
        qml/Pages/Experiment/ReflectionColumnsGroup.qml
        qml/Pages/Experiment/ReflectionsGroup.qml
        qml/Pages/Experiment/ScatteringSourceGroup.qml
        qml/Pages/Experiment/SurfaceRoughnessGroup.qml
        qml/Pages/Home/AboutDialog.qml
        qml/Pages/Home/CitationDialog.qml
        qml/Pages/Home/HomePage.qml
        qml/Pages/Home/HomeSnow.qml
        qml/Pages/Home/TutorialsDialog.qml
        qml/Pages/Project/BlockNames.qml
        qml/Pages/Project/DescriptionRow.qml
        qml/Pages/Project/DescriptionTab.qml
        qml/Pages/Project/ExamplesGroup.qml
        qml/Pages/Project/GetStartedGroup.qml
        qml/Pages/Project/ProjectPage.qml
        qml/Pages/Project/RecentProjectsGroup.qml
        qml/Pages/Project/SaveDataGroup.qml
        qml/Pages/Project/StandardUncertaintiesGroup.qml
        qml/Pages/Report/ContentsGroup.qml
        qml/Pages/Report/ExportGroup.qml
        qml/Pages/Report/ReportCorrelations.qml
        qml/Pages/Report/ReportPage.qml
        qml/Pages/Report/ReportPreview.qml
        qml/Pages/Report/ReportTable.qml
        qml/Pages/Structure/AppearanceGroup.qml
        qml/Pages/Structure/AtomSiteAdpGroup.qml
        qml/Pages/Structure/AtomSiteMomentGroup.qml
        qml/Pages/Structure/MagneticFormFactorsGroup.qml
        qml/Pages/Structure/MagneticPopup.qml
        qml/Pages/Structure/MagneticSitesBox.qml
        qml/Pages/Structure/MagneticSpaceGroupGroup.qml
        qml/Pages/Structure/MagneticSubgroupGraph.qml
        qml/Pages/Structure/MagneticSymbolsGroup.qml
        qml/Pages/Structure/ParentSpaceGroupGroup.qml
        qml/Pages/Structure/PolyhedraGroup.qml
        qml/Pages/Structure/PropagationVectorsGroup.qml
        qml/Pages/Structure/DistortionModesGroup.qml
        qml/Pages/Structure/RotationalModesGroup.qml
        qml/Pages/Structure/SymmetryModesGroup.qml
        qml/Pages/Structure/AtomSitesGroup.qml
        qml/Pages/Structure/CellGroup.qml
        qml/Pages/Structure/GeomGroup.qml
        qml/Pages/Structure/BondRulesGroup.qml
        qml/Pages/Structure/BondsGroup.qml
        qml/Pages/Structure/ScatteringLengthsGroup.qml
        qml/Pages/Structure/SpaceGroupGroup.qml
        qml/Pages/Structure/StructurePage.qml
        qml/Pages/Structure/StructuresGroup.qml
        qml/Pages/Structure/StructureTypeDialog.qml
        qml/Style/AppColors.qml
        qml/Style/AppSizes.qml
    RESOURCES
        resources/logo/App.svg
        ${EDI_APP_ASSISTANT_RESOURCES}
)
target_compile_definitions(edi_app_module PUBLIC EDI_APP_ASSISTANT=$<IF:$<BOOL:${EDI_APP_ASSISTANT}>,1,0>)
target_compile_definitions(edi_app_module PUBLIC EDI_APP_VOICE=$<IF:$<BOOL:${EDI_APP_VOICE}>,1,0>)
if(EDI_APP_VOICE)
    target_compile_definitions(edi_app_module PRIVATE EDI_VOICE_INSTALL_RELATIVE="${EDI_VOICE_INSTALL_RELATIVE}")
    target_link_libraries(edi_app_module PUBLIC Qt6::Multimedia PRIVATE whisper)
endif()
target_sources(edi_app_module PRIVATE "${EDI_APP_BUILD_VERSION_CPP}")
add_dependencies(edi_app_module edi_app_build_version)
# The Stacked view's line shader (edi ADR-0041), compiled for every graphics API Qt Quick runs on.
qt_add_shaders(edi_app_module "edi_scan_shaders" PREFIX "/edi" FILES shaders/scan_line.vert shaders/scan_line.frag)
target_include_directories(edi_app_module PUBLIC src ${CMAKE_CURRENT_BINARY_DIR})
target_compile_definitions(edi_app_module PUBLIC QT_MESSAGELOGCONTEXT)  # file and line in the run log (ADR-0062)
# The UI observation trace (ADR-0102, app/src/ui_probe.hpp): built into development, test, CI and demo builds, and
# compiled out of release builds, installed apps and the web app, so users carry none of it.
option(EDI_UI_INSTRUMENTATION "Build the UI observation trace the GUI watchdog reads" ON)
if(EDI_RELEASE_VERSION OR EDI_DEPLOY_APP OR EMSCRIPTEN)
    set(EDI_UI_INSTRUMENTATION OFF CACHE BOOL "Build the UI observation trace the GUI watchdog reads" FORCE)
endif()
target_compile_definitions(edi_app_module PUBLIC EDI_UI_INSTRUMENTATION=$<IF:$<BOOL:${EDI_UI_INSTRUMENTATION}>,1,0>)
target_link_libraries(edi_app_module
    PUBLIC Qt6::Quick Qt6::QuickControls2 Qt6::Graphs Qt6::Quick3D Qt6::Concurrent Qt6::Network edi::core
    PRIVATE ${EDI_GUI_BASE_TARGETS} Qt6::CorePrivate Qt6::QuickPrivate Qt6::QmlModelsPrivate)
if(WIN32)
    target_link_libraries(edi_app_module PRIVATE dxgi d3d11)  # the run log's adapter line
endif()
find_package(Qt6QmlPrivate REQUIRED)
target_link_libraries(edi_app_module PRIVATE Qt6::QmlPrivate)
# A replaced project's popup is closed for good through Qt's own popup state (app/src/popup_retirement.cpp).
find_package(Qt6QuickTemplates2Private REQUIRED)
target_link_libraries(edi_app_module PRIVATE Qt6::QuickTemplates2Private)
# The stall probe names the modules of its stack samples (dladdr).
target_link_libraries(edi_app_module PRIVATE ${CMAKE_DL_LIBS})
if(EDI_APP_ASSISTANT)
    # The assistant's math rendering; nothing else draws formulas, so a build without the assistant has no math library.
    target_link_libraries(edi_app_module PRIVATE EdiMath::JKQTMathTextEdi)
    target_compile_definitions(edi_app_module PRIVATE EDI_HAS_NATIVE_MATH=1)
endif()
if(EMSCRIPTEN)
    target_link_libraries(edi_app_module PRIVATE Qt6::GuiPrivate)
endif()

# The Examples: the user-facing projects of edi's CLI registry (`user-facing: true`) and its declared app-only
# ones (`app-only: <reason>`, ADR-0048), in registry order, each with its scan data (a scan's datasets are
# browsed in the app). Every other registered project is a test fixture, and verification projects stay CLI
# projects only (ADR-0031). Configuration fails when the registry and the project directories disagree.
set(_cli ${PROJECT_SOURCE_DIR}/docs/user/cli)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_cli}/projects.yml)
file(STRINGS ${_cli}/projects.yml _registry_lines
     REGEX "^  - id: |^    user-facing: |^    app-only: |^    verification: ")
set(_registered_ids)
set(EDI_APP_EXAMPLE_IDS)
set(_verification_ids)
foreach(line IN LISTS _registry_lines)
    if(line MATCHES "^  - id: *(.+)$")
        set(id ${CMAKE_MATCH_1})
        # A case keeps its project as a folder, or as one NeXus file (project.h5, ADR-0130).
        if(NOT IS_DIRECTORY ${_cli}/${id}/project AND NOT EXISTS ${_cli}/${id}/project.h5)
            message(FATAL_ERROR "docs/user/cli/projects.yml lists '${id}', which has no docs/user/cli/${id}/project/")
        endif()
        list(APPEND _registered_ids ${id})
    elseif(line MATCHES "^    user-facing: *true$" OR line MATCHES "^    app-only: ")
        list(APPEND EDI_APP_EXAMPLE_IDS ${id})
    elseif(line MATCHES "^    verification: *true$")
        list(APPEND _verification_ids ${id})
    endif()
endforeach()
# A verification project stays a CLI project (ADR-0031): the registry marks it.
if(_verification_ids)
    list(REMOVE_ITEM EDI_APP_EXAMPLE_IDS ${_verification_ids})
endif()
file(GLOB _cli_entries LIST_DIRECTORIES true RELATIVE ${_cli} CONFIGURE_DEPENDS ${_cli}/*)
foreach(entry IN LISTS _cli_entries)
    if(IS_DIRECTORY ${_cli}/${entry} AND NOT entry IN_LIST _registered_ids)
        # What a branch switch leaves of another branch's example: only files a run wrote, no project.edi. Named, not
        # fatal, so the build goes on.
        if(NOT EXISTS ${_cli}/${entry}/project/project.edi)
            message(WARNING "docs/user/cli/${entry}/ holds no project (another branch's example, or files a run "
                            "left behind): remove the folder")
            continue()
        endif()
        message(FATAL_ERROR "docs/user/cli/${entry}/ is not listed in docs/user/cli/projects.yml")
    endif()
endforeach()
# Metadata belongs to the app presentation; the CLI registry retains its execution contract.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/examples/metadata.json" _example_metadata)
string(JSON _metadata_schema GET "${_example_metadata}" schema)
if(NOT _metadata_schema EQUAL 1)
    message(FATAL_ERROR "Unsupported example metadata schema")
endif()
foreach(id IN LISTS EDI_APP_EXAMPLE_IDS)
    string(JSON _purpose ERROR_VARIABLE _metadata_error GET "${_example_metadata}" examples "${id}" values purpose 0)
    if(_metadata_error)
        message(FATAL_ERROR "Example '${id}' has no app metadata")
    endif()
    if(NOT _purpose STREQUAL "refinement" AND NOT _purpose STREQUAL "simulation")
        message(FATAL_ERROR "Example '${id}' has purpose '${_purpose}', not refinement or simulation")
    endif()
endforeach()
# Keep small lesson starts that require the current app's version of the project (ADR-0068).
set(_lesson_starts pd-neut-cwl_nio-d20_synthetic pd-neut-cwl_lamn-3t2 sc-neut-tof_taurine-senju
                   pd-neut-tof_ferrite-austenite-beer pd-xray-cwl_latp-bm01_scan)
set(_lesson_archives)
foreach(id IN LISTS _lesson_starts)
    set(_lesson_project "${_cli}/${id}/project")
    set(_lesson_archive "${CMAKE_CURRENT_BINARY_DIR}/examples/${id}.zip")
    file(GLOB_RECURSE _lesson_files RELATIVE "${_lesson_project}" CONFIGURE_DEPENDS "${_lesson_project}/*.edi")
    list(TRANSFORM _lesson_files PREPEND "${_lesson_project}/" OUTPUT_VARIABLE _lesson_inputs)
    add_custom_command(OUTPUT "${_lesson_archive}"
        COMMAND "${CMAKE_COMMAND}" -E tar cf "${_lesson_archive}" --format=zip -- ${_lesson_files}
        WORKING_DIRECTORY "${_lesson_project}"
        DEPENDS ${_lesson_inputs}
        VERBATIM)
    list(APPEND _lesson_archives "${_lesson_archive}")
endforeach()
qt_add_resources(edi_app_module "edi_lesson_start" PREFIX "/edi/examples/projects"
    BASE "${CMAKE_CURRENT_BINARY_DIR}/examples" FILES ${_lesson_archives})
# Every lesson that runs in the app has its steps file, written from its record (tools/docs/lesson_pages.py).
file(GLOB EDI_LESSON_STEPS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS tutorials/lessons/*.json)
qt_add_resources(edi_app_module "edi_tutorials" PREFIX "/edi/tutorials"
                 BASE ${CMAKE_CURRENT_SOURCE_DIR}/tutorials
                 FILES tutorials/manifest.json tutorials/tour.json tutorials/tour-sidebar.json tutorials/tour-preferences.json
                       tutorials/introduction.json ${EDI_LESSON_STEPS})
# The tutorials' input files (tutorials/files) are not bundled either: the session fetches them from the
# collection, which `build_collection.py populate` writes them into.
qt_add_resources(edi_app_module "edi_documentation_script" PREFIX "/edi/docs"
                 BASE ${CMAKE_CURRENT_SOURCE_DIR}/docs FILES docs/y2o3-spodi.js)
# The label registry: every label's long and short forms and icon (Session.labelForms), and the three names of each
# fittable parameter.
qt_add_resources(edi_app_module "edi_labels" PREFIX "/edi" BASE ${CMAKE_CURRENT_SOURCE_DIR}/data
                 FILES data/labels.tsv data/parameter_names.tsv)
# The Atom type dialog's periodic table and the isotopes' natural abundances (data/isotopes/PROVENANCE.md).
qt_add_resources(edi_app_module "edi_isotopes" PREFIX "/edi" BASE ${PROJECT_SOURCE_DIR}/data
                 FILES ${PROJECT_SOURCE_DIR}/data/isotopes/periodic_table.tsv
                 ${PROJECT_SOURCE_DIR}/data/isotopes/abundances.tsv)
qt_add_resources(edi_app_module "edi_example_metadata" PREFIX "/edi/examples"
                 BASE ${CMAKE_CURRENT_SOURCE_DIR}/examples FILES ${CMAKE_CURRENT_SOURCE_DIR}/examples/metadata.json
                 ${CMAKE_CURRENT_SOURCE_DIR}/examples/tags.json)
list(JOIN EDI_APP_EXAMPLE_IDS "\n" _index)
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/examples/index.txt CONTENT "${_index}\n")
qt_add_resources(edi_app_module "edi_example_index" PREFIX "/edi/examples"
                 BASE ${CMAKE_CURRENT_BINARY_DIR}/examples FILES ${CMAKE_CURRENT_BINARY_DIR}/examples/index.txt)

# The licences: the app's (COPYING, GPL-3.0, and its notice app/DISTRIBUTION-LICENSE.md), the source code's (LICENSE),
# the third-party notices and DEPENDENCIES.md, whose column for this build About's third-party table lists. They are in the app's
# resources at their repository paths for the About window (qrc:/COPYING, qrc:/app/DISTRIBUTION-LICENSE.md,
# ...), beside the built app, and installed with it.
set(EDI_APP_LICENCE_FILES
    ${PROJECT_SOURCE_DIR}/COPYING ${PROJECT_SOURCE_DIR}/LICENSE ${PROJECT_SOURCE_DIR}/THIRD-PARTY-NOTICES
    ${PROJECT_SOURCE_DIR}/DEPENDENCIES.md ${PROJECT_SOURCE_DIR}/app/DISTRIBUTION-LICENSE.md
    ${PROJECT_SOURCE_DIR}/app/resources/fonts/licenses/PT-Sans-OFL.txt
    ${PROJECT_SOURCE_DIR}/app/resources/fonts/licenses/PT-Mono-OFL.txt
    ${PROJECT_SOURCE_DIR}/app/resources/fonts/licenses/Noto-Sans-OFL.txt
    ${PROJECT_SOURCE_DIR}/app/resources/fonts/licenses/Noto-Sans-Mono-OFL.txt
    ${EDI_APP_ASSISTANT_LICENCES})
# How to cite (Home), read from the repository's one citation file.
qt_add_resources(edi_app_module "edi_citation" PREFIX "/" BASE ${PROJECT_SOURCE_DIR} FILES ${PROJECT_SOURCE_DIR}/CITATION.cff)
# What's new fallback for builds without a calendar release.
qt_add_resources(edi_app_module "edi_changelog" PREFIX "/edi" BASE ${PROJECT_SOURCE_DIR}/data
                 FILES ${PROJECT_SOURCE_DIR}/data/changelog.md)
# Stored uncompressed, so the texts stay readable in the binary itself as well.
qt_add_resources(edi_app_module "edi_licences" PREFIX "/" BASE ${PROJECT_SOURCE_DIR}
                 OPTIONS --no-compress FILES ${EDI_APP_LICENCE_FILES})
set(EDI_APP_LICENCE_COPIES)
foreach(file IN LISTS EDI_APP_LICENCE_FILES)
    get_filename_component(name ${file} NAME)
    list(FIND EDI_APP_ASSISTANT_LICENCES ${file} index)
    if(index GREATER -1)
        list(GET EDI_APP_ASSISTANT_LICENCE_NAMES ${index} name)
    endif()
    configure_file(${file} ${CMAKE_CURRENT_BINARY_DIR}/${name} COPYONLY)
    list(APPEND EDI_APP_LICENCE_COPIES ${CMAKE_CURRENT_BINARY_DIR}/${name})
endforeach()

# The HTML report's chart libraries (ADR-0036), which a saved report carries when asked: in the desktop app's resources
# at qrc:/edi/report/vendor/; the browser build fetches them from its site instead (wasm-pack.sh), so its download
# does not grow.
if(NOT EMSCRIPTEN)
    file(GLOB EDI_REPORT_VENDOR CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/data/report/vendor/*.js)
    qt_add_resources(edi_app_module "edi_report_vendor" PREFIX "/edi" BASE ${PROJECT_SOURCE_DIR}/data
                     FILES ${EDI_REPORT_VENDOR})
endif()

qt_add_executable(edi_app main.cpp)
if(APPLE)
    target_sources(edi_app_module PRIVATE mac_motion.mm)
    target_link_libraries(edi_app_module PRIVATE "-framework AppKit")
    target_sources(edi_app PRIVATE mac_titlebar.mm)
    target_link_libraries(edi_app PRIVATE "-framework AppKit")
endif()
target_link_libraries(edi_app PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS} Qt6::Svg)
set_target_properties(edi_app PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE TRUE)
# Qt links its macOS microphone permission plugin when the target is finalized, and only if this Info.plist already
# has the microphone's usage text (ADR-0107).
if(APPLE AND NOT EMSCRIPTEN AND EDI_APP_VOICE)
    set_target_properties(edi_app PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/resources/macos/Info.plist.in)
endif()
if(NOT EMSCRIPTEN)
    qt_add_executable(edi_scan_refresh_tests EXCLUDE_FROM_ALL tests/scan_refresh_tests.cpp
        src/scan_view_model.hpp src/scan_view_model.cpp src/scan_session.hpp src/scan_session.cpp)
    target_link_libraries(edi_scan_refresh_tests PRIVATE edi_core Qt6::Core Qt6::Gui Qt6::Qml Qt6::Concurrent Qt6::Test)
    target_include_directories(edi_scan_refresh_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(edi_scan_refresh_tests PRIVATE EDI_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    set_target_properties(edi_scan_refresh_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE
        QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
    qt_add_executable(edi_chart_hover_tests EXCLUDE_FROM_ALL tests/chart_hover_tests.cpp)
    target_link_libraries(edi_chart_hover_tests PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS} Qt6::Test)
    target_include_directories(edi_chart_hover_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(edi_chart_hover_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
    if(TARGET edi_assistant_native)
        target_link_libraries(edi_chart_hover_tests PRIVATE edi_assistant_native)
    endif()
    qt_add_executable(edi_chart_area_tests EXCLUDE_FROM_ALL tests/chart_area_tests.cpp)
    target_link_libraries(edi_chart_area_tests PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS} Qt6::Test Qt6::QuickPrivate)
    target_include_directories(edi_chart_area_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(edi_chart_area_tests PRIVATE EDI_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    set_target_properties(edi_chart_area_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
    if(TARGET edi_assistant_native)
        target_link_libraries(edi_chart_area_tests PRIVATE edi_assistant_native)
    endif()
    qt_add_executable(edi_linked_structure_calculation_tests EXCLUDE_FROM_ALL tests/linked_structure_calculation_tests.cpp)
    target_link_libraries(edi_linked_structure_calculation_tests PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS} Qt6::Test)
    target_include_directories(edi_linked_structure_calculation_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(edi_linked_structure_calculation_tests PRIVATE EDI_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    set_target_properties(edi_linked_structure_calculation_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
    if(TARGET edi_assistant_native)
        target_link_libraries(edi_linked_structure_calculation_tests PRIVATE edi_assistant_native)
    endif()
    if(UNIX)
        add_executable(edi_first_use_tests EXCLUDE_FROM_ALL tests/first_use_tests.cpp)
        target_link_libraries(edi_first_use_tests PRIVATE edi_core)
    endif()
    qt_add_executable(edi_time_left_tests EXCLUDE_FROM_ALL tests/time_left_tests.cpp)
    target_link_libraries(edi_time_left_tests PRIVATE Qt6::Core Qt6::Test)
    target_include_directories(edi_time_left_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(edi_time_left_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE
        QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
    qt_add_executable(edi_scan_save_tests EXCLUDE_FROM_ALL tests/scan_save_tests.cpp tests/set_aside_folder_tests.cpp tests/held_lock.cpp)
    target_link_libraries(edi_scan_save_tests PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS} Qt6::Test)
    target_include_directories(edi_scan_save_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(edi_scan_save_tests PRIVATE EDI_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    set_target_properties(edi_scan_save_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
    if(TARGET edi_assistant_native)
        target_link_libraries(edi_scan_save_tests PRIVATE edi_assistant_native)
    endif()
endif()
if(WIN32)
    enable_language(RC)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/edi-app-icon.rc"
        CONTENT "1 ICON \"${CMAKE_CURRENT_SOURCE_DIR}/resources/logo/App.ico\"\n")
    target_sources(edi_app PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/edi-app-icon.rc")
    target_sources(edi_app PRIVATE windows_title_bar.cpp)
endif()
# How a program of the browser build is linked: the app's, and the chart font check's page (tests/fixtures/chart_fonts).
# ADR-0023: its stacks. A fit runs crysta on the calculation worker's thread, which Emscripten sizes
# at 64 KiB by default, or, in the single-thread build, on the main thread, which Qt sizes at 5 MiB; both get 8 MiB.
# Qt's own STACK_SIZE is an interface link option, placed after the target's, and Emscripten takes the last value:
# so the main stack goes with the libraries, which the link line places after every option.
# ADR-0030: the page's files live in WasmFS, so a worker reads and writes them on its own thread instead of
# waiting for the page's. FORCE_FILESYSTEM keeps the JavaScript FS calls the folder upload uses (mkdirTree,
# writeFile); the stubs stand in for the socket library a WasmFS link leaves out.
function(edi_link_for_browser target)
    target_link_libraries(${target} PRIVATE "-sSTACK_SIZE=8MB")
    if(QT_FEATURE_thread)
        target_link_options(${target} PRIVATE -sDEFAULT_PTHREAD_STACK_SIZE=8MB)
    endif()
    target_sources(${target} PRIVATE ${PROJECT_SOURCE_DIR}/app/src/wasmfs_socket_stubs.cpp)
    target_link_options(${target} PRIVATE -sWASMFS -sFORCE_FILESYSTEM)
endfunction()
if(EMSCRIPTEN)
    edi_link_for_browser(edi_app)
    # The web app leaves out the parts of Qt it never uses. The QML debugger's plugins:
    qt_import_plugins(edi_app EXCLUDE_BY_TYPE qmltooling)
    # And the control styles that no page imports. The app uses Material and Basic.
    qt_import_qml_plugins(edi_app)
    get_target_property(_libraries edi_app LINK_LIBRARIES)
    list(FILTER _libraries EXCLUDE REGEX "quickcontrols2(fusion|imagine|universal|fluentwinui3)style")
    set_target_properties(edi_app PROPERTIES LINK_LIBRARIES "${_libraries}")
    # The compiled QML never asks for a type's name, and those names are a quarter of its data.
    if(EDI_QML_CACHEGEN)
        get_target_property(_sources edi_app_module SOURCES)
        list(FILTER _sources INCLUDE REGEX "/\\.rcc/qmlcache/.*\\.cpp$")
        if(NOT _sources)
            message(FATAL_ERROR "edi_app_module has no compiled QML")
        endif()
        set_source_files_properties(${_sources} PROPERTIES COMPILE_OPTIONS -fno-rtti)
    endif()
    # The start page passes the release version as environment variables, and qtloader needs ENV for that.
    set_target_properties(edi_app PROPERTIES QT_WASM_EXTRA_EXPORTED_METHODS "ENV")
endif()

# The measured-layer benchmark (edi ADR-0017 §15): test tooling, never part of the host. It reads the
# stress dataset's generator from the visible fixtures.
qt_add_executable(edi_app_chart_bench tools/chart_bench.cpp)
qt_add_resources(edi_app_chart_bench "edi_chart_bench" PREFIX "/edi/bench" BASE tools FILES tools/ChartBench.qml)
target_include_directories(edi_app_chart_bench PRIVATE ${PROJECT_SOURCE_DIR}/tests/fixtures)
target_link_libraries(edi_app_chart_bench PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS})
set_target_properties(edi_app_chart_bench PROPERTIES WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)

# The scan views' renderer benchmark (edi ADR-0041): test tooling, never part of the host.
qt_add_executable(edi_app_scan_bench tools/scan_bench.cpp)
qt_add_resources(edi_app_scan_bench "edi_scan_bench" PREFIX "/edi/bench" BASE tools FILES tools/ScanBench.qml)
target_link_libraries(edi_app_scan_bench PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS})
set_target_properties(edi_app_scan_bench PROPERTIES WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)

# The plotting benchmark (edi ADR-0041): every way of feeding Qt Graphs on the Stacked and Pattern charts' workloads.
# Test tooling, never part of the host.
qt_add_executable(edi_app_plot_bench tools/plot_bench.cpp)
qt_add_resources(edi_app_plot_bench "edi_plot_bench" PREFIX "/edi/bench" BASE tools FILES tools/PlotBench.qml)
target_link_libraries(edi_app_plot_bench PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS})
set_target_properties(edi_app_plot_bench PROPERTIES WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)

# The page-image comparator: test tooling, QtGui only, never part of the host.
qt_add_executable(edi_app_ui_compare tools/ui_compare.cpp)
target_link_libraries(edi_app_ui_compare PRIVATE Qt6::Gui)
set_target_properties(edi_app_ui_compare PROPERTIES WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)

# The Qt Quick Test runner: the hidden tier's tst_*.qml cases, with its test_*.cpp support sources
# compiled in, over the same edi.app module and engine setup the host uses. The cases are the tests
# lane's; a glob keeps the two lanes off one file. Never linked into edi_app.
file(GLOB EDI_APP_TEST_SUPPORT CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/tests/unit/app/test_*.cpp)
# The implementation's own support for its visible cases in tests/fixtures/app_cases (`edi_app_tests -input tests/fixtures/app_cases`).
list(APPEND EDI_APP_TEST_SUPPORT ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_drop_events.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_files.cpp ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_project.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_download_server.cpp ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_uploads.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_pen.cpp ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_animations.cpp)
# The runner prints the commit it was built from (`<sha>-dirty` when tracked files differed), so the latency
# bank attributes the frame times it prints to a revision; regenerated on every build, as lib's.
set(EDI_APP_BUILD_COMMIT_CPP "${CMAKE_BINARY_DIR}/edi_app_build_commit.cpp")
execute_process(COMMAND "${CMAKE_COMMAND}" -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DOUT=${EDI_APP_BUILD_COMMIT_CPP}
                        -DMARK_DIRTY=ON -P "${PROJECT_SOURCE_DIR}/cmake/build_commit.cmake")
add_custom_target(edi_app_build_commit
    COMMAND "${CMAKE_COMMAND}" -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DOUT=${EDI_APP_BUILD_COMMIT_CPP}
            -DMARK_DIRTY=ON -P "${PROJECT_SOURCE_DIR}/cmake/build_commit.cmake"
    BYPRODUCTS "${EDI_APP_BUILD_COMMIT_CPP}"
    COMMENT "Embedding the source commit in the app and its test runner")
qt_add_executable(edi_app_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/app_tests_main.cpp ${EDI_APP_TEST_SUPPORT}
                  "${EDI_APP_BUILD_COMMIT_CPP}")
add_dependencies(edi_app_tests edi_app_build_commit)
# The app names it too: its test observers report the build they observe.
target_sources(edi_app PRIVATE "${EDI_APP_BUILD_COMMIT_CPP}")
add_dependencies(edi_app edi_app_build_commit)
if(TARGET edi_linked_structure_calculation_tests)
    target_sources(edi_linked_structure_calculation_tests PRIVATE "${EDI_APP_BUILD_COMMIT_CPP}")
    add_dependencies(edi_linked_structure_calculation_tests edi_app_build_commit)
endif()
if(TARGET edi_chart_hover_tests)
    target_sources(edi_chart_hover_tests PRIVATE "${EDI_APP_BUILD_COMMIT_CPP}")
    add_dependencies(edi_chart_hover_tests edi_app_build_commit)
endif()
if(TARGET edi_chart_area_tests)
    target_sources(edi_chart_area_tests PRIVATE "${EDI_APP_BUILD_COMMIT_CPP}")
    add_dependencies(edi_chart_area_tests edi_app_build_commit)
endif()
if(TARGET edi_scan_save_tests)
    target_sources(edi_scan_save_tests PRIVATE "${EDI_APP_BUILD_COMMIT_CPP}")
    add_dependencies(edi_scan_save_tests edi_app_build_commit)
endif()
# The benchmarks link the app module, whose assistant code names the build as well.
foreach(bench edi_app_chart_bench edi_app_scan_bench)
    target_sources(${bench} PRIVATE "${EDI_APP_BUILD_COMMIT_CPP}")
    add_dependencies(${bench} edi_app_build_commit)
endforeach()
# And carries it as bytes (MARKER), which a receipt reads from the binary without running it, as the latency probes do.
set(EDI_APP_BUILD_MARKER_CPP "${CMAKE_BINARY_DIR}/edi_app_build_marker.cpp")
execute_process(COMMAND "${CMAKE_COMMAND}" -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DOUT=${EDI_APP_BUILD_MARKER_CPP}
                        -DMARKER=ON -DMARK_DIRTY=ON -P "${PROJECT_SOURCE_DIR}/cmake/build_commit.cmake")
add_custom_target(edi_app_build_marker
    COMMAND "${CMAKE_COMMAND}" -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DOUT=${EDI_APP_BUILD_MARKER_CPP}
            -DMARKER=ON -DMARK_DIRTY=ON -P "${PROJECT_SOURCE_DIR}/cmake/build_commit.cmake"
    BYPRODUCTS "${EDI_APP_BUILD_MARKER_CPP}"
    COMMENT "Embedding the source commit in the app as bytes")
target_sources(edi_app PRIVATE "${EDI_APP_BUILD_MARKER_CPP}")
add_dependencies(edi_app edi_app_build_marker)
target_link_libraries(edi_app_tests PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS}
                                            Qt6::QuickTest Qt6::QmlPrivate Qt6::GuiPrivate)
# The demo and the test observers open test projects the app does not bundle from the source tree (ADR-0048).
# The session opens a project in that folder as a copy, so a run never writes into a committed example.
set_source_files_properties(src/demo_driver.cpp src/demo_documentation.cpp src/session.cpp PROPERTIES
                            COMPILE_DEFINITIONS "EDI_CLI_PROJECTS_DIR=\"${PROJECT_SOURCE_DIR}/docs/user/cli\"")
target_compile_definitions(edi_app_tests PRIVATE
    QUICK_TEST_SOURCE_DIR="${PROJECT_SOURCE_DIR}/tests/unit/app")
set_target_properties(edi_app_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)

include(GNUInstallDirs)
option(EDI_DEPLOY_APP "Install a self-contained desktop application" OFF)
if(EDI_DEPLOY_APP AND APPLE)
    set(app_icon resources/logo/App.icns)
    target_sources(edi_app PRIVATE "${app_icon}")
    set_source_files_properties("${app_icon}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(edi_app PROPERTIES MACOSX_BUNDLE_ICON_FILE App.icns)
    set_target_properties(edi_app PROPERTIES MACOSX_BUNDLE TRUE OUTPUT_NAME EasyDiffraction
        MACOSX_BUNDLE_GUI_IDENTIFIER org.easydiffraction.app
        MACOSX_BUNDLE_BUNDLE_NAME EasyDiffraction)
    set(CMAKE_INSTALL_BINDIR EasyDiffraction.app/Contents/MacOS)
    set(CMAKE_INSTALL_LIBEXECDIR EasyDiffraction.app/Contents/libexec)
    set(CMAKE_INSTALL_DOCDIR EasyDiffraction.app/Contents/Resources/licenses)
endif()
if(EDI_DEPLOY_APP AND UNIX AND NOT APPLE)
    set_target_properties(edi_app PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
endif()
# The installed Windows and Linux program is EasyDiffraction, as the macOS bundle is; builds for development keep edi_app.
if(EDI_DEPLOY_APP AND NOT APPLE AND NOT EMSCRIPTEN)
    set_target_properties(edi_app PROPERTIES OUTPUT_NAME EasyDiffraction)
endif()
# The icon of the Linux menu and desktop entries the installer writes.
if(EDI_DEPLOY_APP AND UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    install(FILES resources/logo/App.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons RENAME EasyDiffraction.png
            COMPONENT desktop)
endif()
install(TARGETS edi_app BUNDLE DESTINATION . COMPONENT desktop RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT desktop)
if(NOT EMSCRIPTEN)
    option(EDI_INSTALLER_CALENDAR_PREVIEW "Build an installer preview without stable release history" OFF)
    target_compile_definitions(edi_app PRIVATE EDI_INSTALLER_CALENDAR_PREVIEW=$<BOOL:${EDI_INSTALLER_CALENDAR_PREVIEW}>)
    target_sources(edi_app PRIVATE src/installer_smoke.cpp)
    set(smoke_project "${PROJECT_SOURCE_DIR}/docs/user/cli/pd-neut-cwl_lab6-11b-echidna_basic/project")
    file(GLOB_RECURSE smoke_files CONFIGURE_DEPENDS "${smoke_project}/*")
    qt_add_resources(edi_app installer_smoke PREFIX /edi/installer-smoke
        BASE "${smoke_project}" FILES ${smoke_files})
endif()
install(FILES ${EDI_APP_LICENCE_COPIES} DESTINATION ${CMAKE_INSTALL_DOCDIR} COMPONENT desktop)

# The EasyDiffraction data collection (enhantica/edi-data), installed with the desktop app: examples open from it at
# once, and the online collection is asked in the background only for what is new or changed (edi ADR-0068). A file
# over EDI_BUNDLED_ITEM_LIMIT is left out, its index entry kept: the app downloads it the first time it is opened
# (two 30 MB WISH zips made the macOS update archive too large to publish). A linked scan's files, a folder of data/,
# are left out too: the app reads them one by one into its data cache. Empty installs none.
set(EDI_BUNDLED_COLLECTION "" CACHE PATH "A copy of the edi-data collection to install as the app's offline copy")
if(EDI_BUNDLED_COLLECTION AND NOT EMSCRIPTEN)
    if(NOT EXISTS "${EDI_BUNDLED_COLLECTION}/index.json")
        message(FATAL_ERROR "EDI_BUNDLED_COLLECTION ${EDI_BUNDLED_COLLECTION} has no index.json")
    endif()
    if(APPLE AND EDI_DEPLOY_APP)
        set(edi_collection_destination EasyDiffraction.app/Contents/Resources/collection)
        set(edi_collection_from_binary ../Resources/collection)
    else()
        set(edi_collection_destination ${CMAKE_INSTALL_DATADIR}/edi/collection)
        set(edi_collection_from_binary ../${CMAKE_INSTALL_DATADIR}/edi/collection)
    endif()
    set(EDI_BUNDLED_ITEM_LIMIT 5000000 CACHE STRING "Largest collection file, in bytes, installed with the app")
    file(GLOB_RECURSE edi_collection_files LIST_DIRECTORIES false RELATIVE "${EDI_BUNDLED_COLLECTION}"
         "${EDI_BUNDLED_COLLECTION}/*")
    foreach(relative IN LISTS edi_collection_files)
        if(relative MATCHES "^\\.git(hub)?(/|$)")
            continue()
        endif()
        # Only an item (a file in one of the item folders) can be left out; the index and the other files at the
        # collection's root are what finds them, and are always installed.
        file(SIZE "${EDI_BUNDLED_COLLECTION}/${relative}" edi_collection_bytes)
        if(relative MATCHES "^(structures|experiments|data|projects)/" AND edi_collection_bytes GREATER EDI_BUNDLED_ITEM_LIMIT)
            continue()
        endif()
        if(relative MATCHES "^data/[^/]+/")
            continue()
        endif()
        get_filename_component(edi_collection_subdirectory "${relative}" DIRECTORY)
        install(FILES "${EDI_BUNDLED_COLLECTION}/${relative}"
                DESTINATION "${edi_collection_destination}/${edi_collection_subdirectory}" COMPONENT desktop)
    endforeach()
    set_property(SOURCE src/online_sources.cpp APPEND PROPERTY COMPILE_DEFINITIONS
                 "EDI_APP_BUNDLED_COLLECTION=\"${edi_collection_from_binary}\"")
endif()
# A local build reads a copy of the collection where it is (tools/ci/app-build.sh sets it; the owner, 2026-11-17). With
# EDI_LOCAL_COLLECTION_ONLY, for the copy made from this checkout, no online copy replaces its files.
set(EDI_LOCAL_COLLECTION "" CACHE PATH "A copy of the edi-data collection the app in the build tree reads in place")
option(EDI_LOCAL_COLLECTION_ONLY "Read the EasyDiffraction collection from EDI_LOCAL_COLLECTION alone" OFF)
if(EDI_LOCAL_COLLECTION AND NOT EDI_BUNDLED_COLLECTION AND NOT EMSCRIPTEN)
    if(NOT EXISTS "${EDI_LOCAL_COLLECTION}/index.json")
        message(FATAL_ERROR "EDI_LOCAL_COLLECTION ${EDI_LOCAL_COLLECTION} has no index.json")
    endif()
    set_property(SOURCE src/online_sources.cpp APPEND PROPERTY COMPILE_DEFINITIONS
                 "EDI_APP_BUNDLED_COLLECTION=\"${EDI_LOCAL_COLLECTION}\"")
    if(EDI_LOCAL_COLLECTION_ONLY)
        set_property(SOURCE src/online_sources.cpp APPEND PROPERTY COMPILE_DEFINITIONS EDI_APP_LOCAL_COLLECTION_ONLY)
    endif()
endif()

if(TARGET edi_assistant_native AND EDI_APP_ASSISTANT)
    target_link_libraries(edi_app_module PRIVATE edi_assistant_native)
    # C++ observers include Session's native interface, as the real Main probe does.
    target_link_libraries(edi_app_tests PRIVATE edi_assistant_native)
endif()
if(NOT EMSCRIPTEN)
    target_sources(edi_app_module PRIVATE src/assistant_provider.hpp src/codex_agent.hpp src/codex_agent.cpp
        src/assistant_guard_launch.hpp src/assistant_guard_launch.cpp src/assistant_guard_exit_code.hpp
        src/assistant_process.hpp src/assistant_process.cpp
        src/assistant_json_rpc.hpp src/assistant_json_rpc.cpp
        src/assistant_providers.hpp src/assistant_providers.cpp
        src/assistant_accounts.hpp src/assistant_accounts.cpp
        src/assistant_runtime_translator.hpp src/assistant_runtime_translator.cpp
        src/native_chatgpt_provider.hpp src/native_chatgpt_provider.cpp
        src/assistant_runtime_session.hpp src/claude_session.hpp src/claude_session.cpp
        src/assistant_tool_server.hpp src/assistant_tool_server.cpp
        src/assistant_native_tools.hpp src/assistant_native_tools.cpp
        src/research_transport.hpp src/research_transport.cpp
        src/assistant_native_create.hpp src/assistant_native_create.cpp)
    target_sources(edi_app_module PRIVATE src/copilot_session.hpp src/copilot_session.cpp)
    file(GLOB_RECURSE EDI_RUNTIME_SKILL_FILES CONFIGURE_DEPENDS
         ${PROJECT_SOURCE_DIR}/data/assistant/skills/*)
    qt_add_resources(edi_app_module edi_runtime_skills PREFIX "/edi/assistant/skills"
        BASE ${PROJECT_SOURCE_DIR}/data/assistant/skills FILES ${EDI_RUNTIME_SKILL_FILES})
    include(${PROJECT_SOURCE_DIR}/cmake/assistant_runtime.cmake)
    edi_bundle_assistant_runtime()
    foreach(runtime claude copilot)
        edi_bundle_runtime(${runtime})
    endforeach()
endif()
# Read-only documentation export, using the same linked dictionary as the app (ADR-0061).
if(NOT EMSCRIPTEN)
    qt_add_executable(edi_doc_metadata ${PROJECT_SOURCE_DIR}/tools/docs/reference-metadata.cpp)
    target_link_libraries(edi_doc_metadata PRIVATE edi::core Qt6::Core)
    set_target_properties(edi_doc_metadata PROPERTIES EXCLUDE_FROM_ALL TRUE WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
endif()

qt_add_executable(edi_trial_lock_tests tests/trial_lock_tests.cpp)
target_link_libraries(edi_trial_lock_tests PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS} Qt6::QuickTest)
target_compile_definitions(edi_trial_lock_tests PRIVATE EDI_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_sources(edi_trial_lock_tests PRIVATE "${EDI_APP_BUILD_COMMIT_CPP}")
if(WIN32)
    target_sources(edi_trial_lock_tests PRIVATE tests/recovery_folder_acl_windows.cpp)
    target_link_libraries(edi_trial_lock_tests PRIVATE advapi32)
endif()
add_dependencies(edi_trial_lock_tests edi_app_build_commit)
set_target_properties(edi_trial_lock_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
if(TARGET edi_assistant_native)
    target_link_libraries(edi_trial_lock_tests PRIVATE edi_assistant_native)
endif()

# Which file an error report attaches, over every load route (ADR-0063).
qt_add_executable(edi_load_attempt_tests tests/load_attempt_tests.cpp)
target_link_libraries(edi_load_attempt_tests PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS} Qt6::QuickTest)
target_compile_definitions(edi_load_attempt_tests PRIVATE EDI_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_sources(edi_load_attempt_tests PRIVATE "${EDI_APP_BUILD_COMMIT_CPP}")
add_dependencies(edi_load_attempt_tests edi_app_build_commit)
set_target_properties(edi_load_attempt_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
if(TARGET edi_assistant_native)
    target_link_libraries(edi_load_attempt_tests PRIVATE edi_assistant_native)
endif()

# The search of an online database, in the search object and in its dialog, against a server on this machine (ADR-0068).
qt_add_executable(edi_online_search_tests EXCLUDE_FROM_ALL tests/online_search_paging_tests.cpp tests/online_search_more_tests.cpp)
target_link_libraries(edi_online_search_tests PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS} Qt6::Test)
target_include_directories(edi_online_search_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_sources(edi_online_search_tests PRIVATE "${EDI_APP_BUILD_COMMIT_CPP}")
add_dependencies(edi_online_search_tests edi_app_build_commit)
set_target_properties(edi_online_search_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
if(TARGET edi_assistant_native)
    target_link_libraries(edi_online_search_tests PRIVATE edi_assistant_native)
endif()

# Voice input from a recorded speech through the tiny model, with no microphone (ADR-0107).
if(EDI_APP_VOICE)
    qt_add_executable(edi_voice_input_tests EXCLUDE_FROM_ALL tests/voice_input_tests.cpp)
    target_link_libraries(edi_voice_input_tests PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS} Qt6::Test)
    target_compile_definitions(edi_voice_input_tests PRIVATE EDI_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    target_sources(edi_voice_input_tests PRIVATE "${EDI_APP_BUILD_COMMIT_CPP}")
    add_dependencies(edi_voice_input_tests edi_app_build_commit)
    set_target_properties(edi_voice_input_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
    if(TARGET edi_assistant_native)
        target_link_libraries(edi_voice_input_tests PRIVATE edi_assistant_native)
    endif()
endif()

# The microphone's conversion to 16 kHz mono, on computed sine waves (ADR-0107).
if(EDI_APP_VOICE)
    qt_add_executable(edi_audio_capture_tests EXCLUDE_FROM_ALL tests/audio_capture_tests.cpp)
    target_link_libraries(edi_audio_capture_tests PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS} Qt6::Test)
    target_sources(edi_audio_capture_tests PRIVATE "${EDI_APP_BUILD_COMMIT_CPP}")
    add_dependencies(edi_audio_capture_tests edi_app_build_commit)
    set_target_properties(edi_audio_capture_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
    if(TARGET edi_assistant_native)
        target_link_libraries(edi_audio_capture_tests PRIVATE edi_assistant_native)
    endif()
endif()

qt_add_executable(edi_assistant_ui_tests tests/assistant_ui_tests.cpp)
target_link_libraries(edi_assistant_ui_tests PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS} Qt6::QuickTest)
target_compile_definitions(edi_assistant_ui_tests PRIVATE EDI_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_sources(edi_assistant_ui_tests PRIVATE "${EDI_APP_BUILD_COMMIT_CPP}")
add_dependencies(edi_assistant_ui_tests edi_app_build_commit)
set_target_properties(edi_assistant_ui_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
if(TARGET edi_assistant_native)
    target_link_libraries(edi_assistant_ui_tests PRIVATE edi_assistant_native)
endif()

if(EDI_DEPLOY_APP)
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/edi-trial-lock-executable.txt"
        CONTENT "$<TARGET_FILE:edi_trial_lock_tests>\n")
endif()

# The assistant's tools called by a local peer (tools/dev/assistant-tools.sh): test tooling, never part of the host.
if(TARGET edi_assistant_native AND EDI_APP_ASSISTANT AND NOT EMSCRIPTEN)
    qt_add_executable(edi_app_assistant_demo EXCLUDE_FROM_ALL tools/assistant_demo.cpp "${EDI_APP_BUILD_COMMIT_CPP}")
    target_link_libraries(edi_app_assistant_demo PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS}
                                                         edi_assistant_native Qt6::Svg)
    add_dependencies(edi_app_assistant_demo edi_app_build_commit)
    set_target_properties(edi_app_assistant_demo PROPERTIES WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
    # One run of the assistant example matrix with a real, signed-in provider (tools/assistant_matrix.py).
    qt_add_executable(edi_app_assistant_matrix EXCLUDE_FROM_ALL tools/assistant_matrix.cpp "${EDI_APP_BUILD_COMMIT_CPP}")
    target_link_libraries(edi_app_assistant_matrix PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS}
                                                           edi_assistant_native Qt6::Svg)
    add_dependencies(edi_app_assistant_matrix edi_app_build_commit)
    set_target_properties(edi_app_assistant_matrix PROPERTIES WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
endif()

if(NOT EMSCRIPTEN)
    qt_add_executable(edi_assistant_guard tools/assistant_guard.cpp)
    target_link_libraries(edi_assistant_guard PRIVATE Qt6::Core Qt6::Network)
    set_target_properties(edi_assistant_guard PROPERTIES WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
    add_dependencies(edi_app_module edi_assistant_guard)
    add_dependencies(edi_app edi_assistant_guard)
    add_dependencies(edi_app_tests edi_assistant_guard)
    # The assistant UI tests run the offline provider probe cases themselves, through the real guard.
    add_dependencies(edi_assistant_ui_tests edi_assistant_guard)
    target_compile_definitions(edi_assistant_ui_tests PRIVATE EDI_ASSISTANT_GUARD_PATH="$<TARGET_FILE:edi_assistant_guard>")
    target_sources(edi_assistant_ui_tests PRIVATE tests/connection_services_tests.cpp tests/copilot_follow_up_tests.cpp)
    qt_add_executable(edi_assistant_lifetime_host tests/assistant_lifetime_host.cpp)
    target_link_libraries(edi_assistant_lifetime_host PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS})
    if(TARGET edi_assistant_native)
        target_link_libraries(edi_assistant_lifetime_host PRIVATE edi_assistant_native)
    endif()
    qt_add_executable(edi_assistant_lifetime_fixture tests/fixtures/assistant_lifetime_server.cpp)
    if(EDI_DEPLOY_APP)
        file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/edi-assistant-lifetime-directory.txt"
            CONTENT "$<TARGET_FILE_DIR:edi_assistant_lifetime_host>\n")
    endif()
    target_link_libraries(edi_assistant_lifetime_fixture PRIVATE Qt6::Core)
    target_sources(edi_assistant_lifetime_host PRIVATE "${EDI_APP_BUILD_COMMIT_CPP}")
    add_dependencies(edi_assistant_lifetime_host edi_app_build_commit)
    add_dependencies(edi_assistant_lifetime_host edi_assistant_guard edi_assistant_lifetime_fixture)
    if(EDI_DEPLOY_APP AND UNIX AND NOT APPLE)
        set_target_properties(edi_assistant_guard PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
    elseif(EDI_DEPLOY_APP AND APPLE)
        # Beside the app in Contents/MacOS: Qt and libc++ are in the bundle's Frameworks.
        set_target_properties(edi_assistant_guard PROPERTIES INSTALL_RPATH "@executable_path/../Frameworks")
    endif()
    install(TARGETS edi_assistant_guard RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT desktop)
endif()

if(EDI_DEPLOY_APP)
    if(EMSCRIPTEN)
        message(FATAL_ERROR "Desktop deployment cannot target WebAssembly")
    endif()
    set(edi_deploy_filters)
    if(UNIX AND NOT APPLE)
        list(APPEND edi_deploy_filters POST_EXCLUDE_REGEXES "^/lib/" "^/lib64/" "^/usr/lib/"
            INCLUDE_PLUGINS qoffscreen qwayland)
    endif()
    # Voice input records through Qt Multimedia's own audio input; its media plugins and their FFmpeg are not shipped
    # (ADR-0107). macdeployqt cannot skip a plugin type, so tools/installer/build.py removes them on macOS.
    if(NOT APPLE)
        list(APPEND edi_deploy_filters EXCLUDE_PLUGIN_TYPES multimedia)
    endif()
    qt_generate_deploy_qml_app_script(TARGET edi_app OUTPUT_SCRIPT edi_deploy_script ${edi_deploy_filters})
    install(SCRIPT ${edi_deploy_script} COMPONENT desktop)
    edi_install_assistant_runtime("${EDI_ASSISTANT_RUNTIME_INSTALL_CHECK}" "${EDI_ASSISTANT_RUNTIME_INSTALL_ROOT}")
    foreach(runtime claude copilot)
        edi_install_runtime(${runtime})
    endforeach()
endif()

set(EDI_RELEASE_HISTORY "${PROJECT_SOURCE_DIR}/data/releases.json" CACHE FILEPATH "Release history selected by release preparation")
set_source_files_properties("${EDI_RELEASE_HISTORY}" PROPERTIES QT_RESOURCE_ALIAS releases.json)
qt_add_resources(edi_app_module edi_release_history PREFIX "/edi"
    BASE "${PROJECT_SOURCE_DIR}/data"
    FILES "${PROJECT_SOURCE_DIR}/data/distribution.json" "${EDI_RELEASE_HISTORY}")

qt_add_executable(edi_desktop_update_tests EXCLUDE_FROM_ALL tests/desktop_update_tests.cpp)
target_link_libraries(edi_desktop_update_tests PRIVATE edi_app_module edi_app_moduleplugin ${EDI_GUI_BASE_TARGETS} Qt6::QuickTest)
target_sources(edi_desktop_update_tests PRIVATE "${EDI_APP_BUILD_COMMIT_CPP}")
add_dependencies(edi_desktop_update_tests edi_app_build_commit)
set_target_properties(edi_desktop_update_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE FALSE MACOSX_BUNDLE FALSE)
if(TARGET edi_assistant_native)
    target_link_libraries(edi_desktop_update_tests PRIVATE edi_assistant_native)
endif()

# The largest test files need several GB each to compile, more together than a hosted runner's 16 GB: one at a time, beside
# everything else (Ninja only; tools/ci/compile_large.py holds back the app's own large files).
set_property(GLOBAL APPEND PROPERTY JOB_POOLS edi_large_tests=1)
foreach(name edi_load_attempt_tests edi_assistant_ui_tests edi_scan_save_tests edi_trial_lock_tests)
    if(TARGET ${name})
        set_property(TARGET ${name} PROPERTY JOB_POOL_COMPILE edi_large_tests)
    endif()
endforeach()

# A test program that a signal ends says where it was (tests/crash_stack.cpp).
foreach(name edi_app_tests edi_assistant_lifetime_host edi_assistant_ui_tests edi_audio_capture_tests edi_chart_area_tests
        edi_chart_hover_tests edi_desktop_update_tests edi_linked_structure_calculation_tests edi_load_attempt_tests
        edi_online_search_tests edi_scan_refresh_tests edi_scan_save_tests edi_time_left_tests edi_trial_lock_tests
        edi_voice_input_tests)
    if(TARGET ${name} AND NOT EMSCRIPTEN)
        target_sources(${name} PRIVATE tests/crash_stack.cpp)
        target_link_libraries(${name} PRIVATE ${CMAKE_DL_LIBS})
    endif()
endforeach()
