# SPDX-License-Identifier: BSD-3-Clause
# edi Python bindings (ADR-0009): the thin nanobind module `_edi` over edi_core, emitted into the
# lib/edi package so the editable `import edi` resolves it. Build-time deps: Python + nanobind.
option(EDI_RELEASE_WHEEL "Require the CPython stable ABI for release wheels" OFF)
if(EDI_RELEASE_WHEEL)
    find_package(Python 3.12 COMPONENTS Interpreter Development.Module Development.SABIModule REQUIRED)
else()
    find_package(Python 3.10 COMPONENTS Interpreter Development.Module REQUIRED)
endif()
execute_process(
    COMMAND "${Python_EXECUTABLE}" -m nanobind --cmake_dir
    OUTPUT_VARIABLE NB_CMAKE_DIR OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
list(APPEND CMAKE_PREFIX_PATH "${NB_CMAKE_DIR}")
find_package(nanobind CONFIG REQUIRED)

nanobind_add_module(_edi STABLE_ABI src/bindings.cpp)
target_link_libraries(_edi PRIVATE edi::core)
# nanobind's and Python's headers come in as system headers, like Qt's and crysta's: the checks run on the
# bindings' own code, not inside the libraries they include (ADR-0093).
target_include_directories(_edi SYSTEM PRIVATE "${NB_DIR}/include" ${Python_INCLUDE_DIRS})
# Emit the module PER CONFIGURATION into the build tree — six configurations sharing the one
# source-tree lib/edi artifact relinked stale objects over one another, so runtime evidence
# could not name the configuration it came from. lib/edi/__init__.py resolves the
# configuration (EDI_EXTENSION_DIR, else the core-build.sh selection) and refuses a stray
# source-tree artifact.
set_target_properties(_edi PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/python/edi")

# Private human progress projection shared by the command-line hosts.
target_include_directories(_edi PRIVATE ${PROJECT_SOURCE_DIR}/core/src)
