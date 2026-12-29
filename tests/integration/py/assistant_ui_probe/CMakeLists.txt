cmake_minimum_required(VERSION 3.24)
if(EMSCRIPTEN)
    return()
endif()
if(NOT TARGET edi_app_module)
    message(FATAL_ERROR "Add the acceptance directory after the real app in its ordinary root configure")
endif()
get_filename_component(EDI_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)
find_package(Qt6 REQUIRED COMPONENTS QuickTest Test Network)
get_directory_property(_edi_test_gui_targets DIRECTORY "${EDI_SOURCE}/app"
                       DEFINITION EDI_GUI_BASE_TARGETS)
if(NOT _edi_test_gui_targets)
    message(FATAL_ERROR "The real app must provide its current GUI targets to its acceptance host")
endif()
get_directory_property(_edi_test_build_commit_cpp DIRECTORY "${EDI_SOURCE}/app"
                       DEFINITION EDI_APP_BUILD_COMMIT_CPP)
if(NOT _edi_test_build_commit_cpp OR NOT TARGET edi_app_build_commit)
    message(FATAL_ERROR "The real app must provide its current executable build-commit source and owner")
endif()
qt_add_executable(assistant_real_owner_probe probe.cpp "${_edi_test_build_commit_cpp}")
add_dependencies(assistant_real_owner_probe edi_app_build_commit)
set_target_properties(assistant_real_owner_probe PROPERTIES AUTOMOC ON)
target_include_directories(assistant_real_owner_probe PRIVATE
    "${EDI_SOURCE}/tests/integration/py/assistant_native_probe")
target_link_libraries(assistant_real_owner_probe PRIVATE edi_app_module edi_app_moduleplugin
    edi_assistant_native ${_edi_test_gui_targets} Qt6::QuickTest Qt6::Test Qt6::Network)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Capture the project supplied to the actual solver, after Auto fit preparation.
    foreach(_entry IN ITEMS 3fit 9fit_joint)
        target_link_options(assistant_real_owner_probe PRIVATE
            "LINKER:--wrap=_ZN3edi7Project${_entry}ERKSt8functionIFvRKNS_15IterationRecordEEERKS1_IFvRKNS_11FitPreambleEEERKS1_IFbvEE")
    endforeach()
    target_link_options(assistant_real_owner_probe PRIVATE
        "LINKER:--wrap=_ZN3edi6detail29fit_experiments_independentlyERNS_7ProjectERKSt8functionIFvRKNS_15IterationRecordEEERKS3_IFvRKNS_11FitPreambleEEERKS3_IFbvEESt8optionalImENS0_19IndependentProgressE")
endif()

add_executable(assistant_research_probe research.cpp "${_edi_test_build_commit_cpp}"
    "${EDI_SOURCE}/tools/probes/edi_tests_main.cpp")
add_dependencies(assistant_research_probe edi_app_build_commit)
target_include_directories(assistant_research_probe PRIVATE "${EDI_SOURCE}/app/src")
target_link_libraries(assistant_research_probe PRIVATE edi_app_module edi::core doctest::doctest
    Qt6::Core Qt6::Network)
add_dependencies(edi_app_tests assistant_research_probe)

# Same kit, same core adapter and doctest main; only the existing owner-thread
# worker/preview translation units differ. Do not whole-archive edi_core here:
# its ordinary worker objects must not replace these actual mode-1 objects.
find_package(doctest CONFIG REQUIRED)
add_library(assistant_owner_preview_objects OBJECT
    "${EDI_SOURCE}/core/src/worker.cpp"
    "${EDI_SOURCE}/core/src/live_preview.cpp"
    "${EDI_SOURCE}/tests/unit/cpp/test_e11_t5_preview_admission.cpp")
target_compile_features(assistant_owner_preview_objects PRIVATE cxx_std_20)
target_compile_definitions(assistant_owner_preview_objects PRIVATE EDI_WORKER_OWNER_THREAD=1)
target_include_directories(assistant_owner_preview_objects PRIVATE
    "${EDI_SOURCE}/core/include" "${EDI_SOURCE}/core/src")
target_link_libraries(assistant_owner_preview_objects PRIVATE
    crysta::crysta Threads::Threads doctest::doctest)
add_executable(assistant_owner_preview_probe EXCLUDE_FROM_ALL
    "${EDI_SOURCE}/tools/probes/edi_tests_main.cpp"
    $<TARGET_OBJECTS:assistant_owner_preview_objects>)
target_link_libraries(assistant_owner_preview_probe PRIVATE edi::core doctest::doctest)

add_executable(assistant_misfit_probe misfit.cpp "${_edi_test_build_commit_cpp}")
add_dependencies(assistant_misfit_probe edi_app_build_commit)
target_include_directories(assistant_misfit_probe PRIVATE "${EDI_SOURCE}/app/src")
target_link_libraries(assistant_misfit_probe PRIVATE edi_app_module edi::core Qt6::Quick Qt6::Qml Qt6::Gui Qt6::Core)
add_dependencies(edi_app_tests assistant_real_owner_probe assistant_misfit_probe)

qt_add_executable(assistant_independent_lock independent_lock.cpp "${_edi_test_build_commit_cpp}")
add_dependencies(assistant_independent_lock edi_app_build_commit)
set_target_properties(assistant_independent_lock PROPERTIES AUTOMOC ON)
target_include_directories(assistant_independent_lock PRIVATE "${EDI_SOURCE}/app/src")
target_link_libraries(assistant_independent_lock PRIVATE edi_app_module edi_app_moduleplugin
    edi_assistant_native ${_edi_test_gui_targets} Qt6::QuickTest Qt6::Test Qt6::Network)

add_dependencies(edi_app_tests assistant_independent_lock)

qt_add_executable(assistant_collection_probe collection_probe.cpp "${_edi_test_build_commit_cpp}")
add_dependencies(assistant_collection_probe edi_app_build_commit)
target_include_directories(assistant_collection_probe PRIVATE "${EDI_SOURCE}/app/src")
target_link_libraries(assistant_collection_probe PRIVATE edi_app_module edi_app_moduleplugin
    edi_assistant_native ${_edi_test_gui_targets} Qt6::Test Qt6::Network)
add_dependencies(edi_app_tests assistant_collection_probe)
