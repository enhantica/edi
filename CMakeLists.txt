# SPDX-License-Identifier: BSD-3-Clause
cmake_minimum_required(VERSION 3.24)

# edi — one C++/CMake project builds the product core, the CLI, and (option-gated) the one
# QML app host (ADR-0002/0009). `core` + `cli` are Qt-free and build in the default pixi env
# (`pixi run core-build`); the app host is built only when EDI_BUILD_APP=ON and Qt6 is
# present. The app surface waits on gui-components G01–G04 (ADR-0005 / D4), so E01 does not
# build it — this is reviewable scaffolding that activates at E04 (desktop) / E07 (WASM).
# Resolve the default cache launcher before compiler probes (ADR-0083).
if(CMAKE_HOST_WIN32)
    foreach(_cache_language C CXX)
        if(DEFINED CMAKE_${_cache_language}_COMPILER_LAUNCHER)
            set(_cache_launcher "${CMAKE_${_cache_language}_COMPILER_LAUNCHER}")
        else()
            set(_cache_launcher "$ENV{CMAKE_${_cache_language}_COMPILER_LAUNCHER}")
        endif()
        if(_cache_launcher STREQUAL "ccache")
            find_program(_cache_executable NAMES ccache REQUIRED NO_CACHE
                HINTS "$ENV{CONDA_PREFIX}/Library/bin")
            set(CMAKE_${_cache_language}_COMPILER_LAUNCHER "${_cache_executable}")
        endif()
        list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES
            CMAKE_${_cache_language}_COMPILER_LAUNCHER)
    endforeach()
    unset(_cache_language)
    unset(_cache_launcher)
    unset(_cache_executable)
endif()

project(edi LANGUAGES C CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# clang-tidy reads the compile commands (tools/ci/cpp-tidy.sh).
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(cmake/edi_build_options.cmake)
include(cmake/edi_warnings.cmake)
include(cmake/edi_windows_manifest.cmake)

add_subdirectory(core)
add_subdirectory(cli)

# The thin nanobind Python bindings over the core (ADR-0009). Build-time deps: Python + nanobind.
option(EDI_BUILD_BINDINGS "Build the nanobind Python bindings (_edi, emitted per configuration)" ON)
if(EDI_BUILD_BINDINGS)
    add_subdirectory(lib)
endif()

# The one QML app host — desktop + WASM targets from one source tree (ADR-0006/0009/0015).
# Off by default: the default pixi environment is Qt-free; the `app` environment builds it
# (`pixi run -e app app-build`, tools/ci/app-build.sh). A C++ host only.
option(EDI_BUILD_APP "Build the Qt/QML app host; needs Qt6" OFF)
# A pull request's build leaves QML to be compiled when it loads, which saves the ahead-of-time compile; the nightly
# and release builds keep it (ADR-0147).
option(EDI_QML_CACHEGEN "Compile the app's QML ahead of time" ON)
set(EDI_QML_NO_CACHEGEN "")
# The browser runs the compiled form of the app's own QML, so the web app leaves out those files' text. The base's
# modules (cmake/EdiGuiBase.cmake) keep theirs: their compiled form is not linked, and Qt compiles them at start.
set(EDI_QML_DISCARD_TEXT "")
if(EMSCRIPTEN AND EDI_QML_CACHEGEN)
    set(EDI_QML_DISCARD_TEXT DISCARD_QML_CONTENTS)
endif()
if(NOT EDI_QML_CACHEGEN)
    set(EDI_QML_NO_CACHEGEN NO_CACHEGEN)
endif()
if(EMSCRIPTEN)
    set(EDI_ASSISTANT_NATIVE_DEFAULT OFF)
else()
    set(EDI_ASSISTANT_NATIVE_DEFAULT ${EDI_BUILD_APP})
endif()
option(EDI_BUILD_ASSISTANT_NATIVE "Build the native subscription adapter" ${EDI_ASSISTANT_NATIVE_DEFAULT})
if(EDI_BUILD_ASSISTANT_NATIVE AND NOT EMSCRIPTEN)
    find_package(Qt6 REQUIRED COMPONENTS Core Network GLOBAL)
    add_subdirectory(assistant/native)
endif()
if(EDI_BUILD_APP)
    # CorePrivate: the project archive (app/src/web_files.cpp). GuiPrivate: browser file access and the offscreen
    # test screen. QuickPrivate and QmlModelsPrivate: a table rebuilds a list view that stopped filling
    # (app/src/view_rows.cpp). Qt warns that a private module ties the build to its Qt version: edi pins that
    # version exactly (ADR-0023 §5), so the warning is off.
    set(QT_NO_PRIVATE_MODULE_WARNING ON)
    find_package(Qt6 REQUIRED COMPONENTS Gui Qml Quick QuickControls2 QuickTest Graphs Quick3D ShaderTools CorePrivate
                 GuiPrivate QuickPrivate QmlModelsPrivate Concurrent Network Svg)
    # Voice input records with Qt Multimedia (ADR-0107), in the desktop app with the assistant (app/CMakeLists.txt).
    # Found here rather than in app/, so every directory linking the app's module sees the imported target.
    if(NOT EMSCRIPTEN AND (NOT DEFINED EDI_APP_ASSISTANT OR EDI_APP_ASSISTANT))
        find_package(Qt6 REQUIRED COMPONENTS Multimedia)
    endif()
    qt_standard_project_setup(REQUIRES 6.8)
    qt_policy(SET QTP0004 NEW)  # a qmldir per QML subdirectory, so tooling resolves pages in subfolders
    add_subdirectory(app)
    if(EXISTS "${PROJECT_SOURCE_DIR}/tests/integration/py/assistant_ui_probe/CMakeLists.txt")
        add_subdirectory(tests/integration/py/assistant_ui_probe assistant-ui-probe)
    endif()
endif()

# Every target of edi's own directories, its hand-written sources only (cmake/edi_warnings.cmake).
set(EDI_OWN_DIRECTORIES core cli)
if(EDI_BUILD_BINDINGS)
    list(APPEND EDI_OWN_DIRECTORIES lib)
endif()
if(EDI_BUILD_ASSISTANT_NATIVE AND NOT EMSCRIPTEN)
    list(APPEND EDI_OWN_DIRECTORIES assistant/native)
endif()
if(EDI_BUILD_APP)
    list(APPEND EDI_OWN_DIRECTORIES app)
endif()
foreach(directory IN LISTS EDI_OWN_DIRECTORIES)
    get_property(targets DIRECTORY ${directory} PROPERTY BUILDSYSTEM_TARGETS)
    if(directory MATCHES "^(app|assistant/native)$")
        edi_apply_warnings(QT TARGETS ${targets})
    elseif(directory STREQUAL "lib")
        edi_apply_warnings(BASE TARGETS ${targets})
    else()
        edi_apply_warnings(TARGETS ${targets})
    endif()
endforeach()

# Every Windows executable reads and writes UTF-8 paths (ADR-0113); after everything above, so no directory is missed.
if(WIN32 AND MSVC)
    cmake_language(DEFER DIRECTORY "${PROJECT_SOURCE_DIR}" CALL edi_apply_utf8_manifest)
endif()
