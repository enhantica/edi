# SPDX-License-Identifier: BSD-3-Clause
# edi product core (ADR-0009): the C++ home for all product logic. Qt-free. From it holds the
# user-facing model + the crysta adapter (the only engine contact, public API only — ADR-0003). The
# adapter's edi-only logic — identity paths + label resolution, the canonical source encoding, the
# refinement boundary checks / bounds / write-back — lives in its own TUs on edi's side of the ADR-0003
# line (core/src-private headers, the adapter_test_access.hpp shape), so the unit tier can reach it
# without the engine; adapter.cpp keeps everything that holds a crysta type.

# HDF5 asks for -pthread and its check is cached. Asked here too, before crysta looks for Threads, so the first configure
# has the flags of the second and nothing is compiled twice. In WebAssembly the flag would mean a threaded build.
if(NOT EMSCRIPTEN)
    set(THREADS_PREFER_PTHREAD_FLAG ON)
endif()
find_package(crysta CONFIG REQUIRED GLOBAL)  # the engine, as a standalone C++ package (build-crysta.sh)

# The sources and the embedded data tables, shared with the ThreadSanitizer tree (tools/ci/tsan).
include(${CMAKE_SOURCE_DIR}/cmake/edi_core_sources.cmake)
edi_core_sources(${CMAKE_SOURCE_DIR} EDI_CORE_SOURCES)
add_library(edi_core STATIC ${EDI_CORE_SOURCES})
add_library(edi::core ALIAS edi_core)

target_include_directories(edi_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)
# miniz is vendored code: a system header, so edi's warning set does not reach it.
target_include_directories(edi_core SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz
                                                     ${CMAKE_CURRENT_SOURCE_DIR}/third_party/pugixml)
# miniz (core/third_party/miniz, edi ADR-0052) reads and writes project archives; without zlib's names it cannot
# clash with the zlib Qt links.
target_compile_definitions(edi_core PRIVATE MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
# pugixml (core/third_party/pugixml, ADR-0141) reads the XML inside Bruker .brml files; edi uses no XPath.
target_compile_definitions(edi_core PRIVATE PUGIXML_NO_XPATH)
# crysta's public headers use C++20 (e.g. <numbers>), so the core (which consumes them through the
# adapter) compiles as C++20; the edi model surface itself stays plain value types.
target_compile_features(edi_core PUBLIC cxx_std_20)
# ADR-0020: the calculation worker runs one std::thread.
find_package(Threads REQUIRED)
target_link_libraries(edi_core PUBLIC crysta::crysta Threads::Threads)
# ADR-0023: the single-thread WebAssembly build runs the worker's jobs on the owner thread instead
# (tools/ci/wasm-build.sh sets it there; worker.cpp refuses an unthreaded Emscripten build without it).
# NeXus and HDF5 reading (ADR-0130) through one pinned HDF5 built from source with HighFive's headers, on every
# platform (edi ADR-0131, cmake/EdiHdf5.cmake). EDI_HDF5=OFF builds a core that says it reads no HDF5 files.
option(EDI_HDF5 "Read NeXus and HDF5 files (builds HDF5 from source)" ON)
if(EDI_HDF5)
    include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/EdiHdf5.cmake)
    edi_hdf5_targets()
    target_link_libraries(edi_core PRIVATE edi_hdf5)
    target_compile_definitions(edi_core PRIVATE EDI_HAS_HDF5)
    # A static core holds HDF5 and its zlib inside it, so a consumer handed libedi_core.a and the crysta SDK links.
    get_target_property(edi_core_type edi_core TYPE)
    if(edi_core_type STREQUAL "STATIC_LIBRARY")
        target_sources(edi_core PRIVATE $<TARGET_OBJECTS:hdf5-static>)
        if(TARGET zlibstatic)
            target_sources(edi_core PRIVATE $<TARGET_OBJECTS:zlibstatic>)
        endif()
    endif()
endif()
option(EDI_WORKER_OWNER_THREAD "Run the calculation worker's jobs on the owner thread, with no thread" OFF)
target_compile_definitions(edi_core PUBLIC EDI_WORKER_OWNER_THREAD=$<BOOL:${EDI_WORKER_OWNER_THREAD}>)

# Test-only C++ probe: inspects the edi -> crysta conversion through the private
# `edi::detail` seam (src/adapter_test_access.hpp) rather than a public API. Built as a default target so
# `pixi run core-build` emits build/ci/core/e02_adapter_probe for the hidden pytest to run; ONLY this
# target gets core/src on its include path, so the seam header stays out of core/include + installation.
add_executable(e02_adapter_probe ${CMAKE_SOURCE_DIR}/tests/unit/cpp/e02_adapter_probe.cpp)
target_link_libraries(e02_adapter_probe PRIVATE edi_core)
target_include_directories(e02_adapter_probe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

# Test-only C++ probe: proves the `.edi` numeric grammar is locale-INDEPENDENT by parsing the
# pinned token corpus under an injected comma-decimal locale, which needs no system locale data and
# therefore runs on every platform. Same shape as the probe above — a default target so
# `pixi run core-build` emits build/ci/core/c09_t8_locale_probe for the hidden pytest to run.
add_executable(c09_t8_locale_probe ${CMAKE_SOURCE_DIR}/tests/unit/cpp/c09_t8_locale_probe.cpp)
target_link_libraries(c09_t8_locale_probe PRIVATE edi_core)
target_include_directories(c09_t8_locale_probe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

# Test-only C++ probe: the V1/e.s.d. internal probe formerly cmake-compiled AD-HOC inside a
# session fixture (~18 s per suite run, and a second mutable build tree). Same shape as the
# probes above - a default target so `pixi run core-build` emits
# build/ci/core/c09_t7_internal_probe for the pytest to run.
add_executable(c09_t7_internal_probe ${CMAKE_SOURCE_DIR}/tests/unit/cpp/c09_t7_internal_probe.cpp)
target_link_libraries(c09_t7_internal_probe PRIVATE edi_core)
target_include_directories(c09_t7_internal_probe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
# It compiles adapter.cpp itself, so it needs the vendored headers as edi_core does.
target_include_directories(c09_t7_internal_probe SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz
                                                                  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/pugixml)
target_compile_definitions(c09_t7_internal_probe PRIVATE MINIZ_NO_ZLIB_COMPATIBLE_NAMES PUGIXML_NO_XPATH)

# Each latency probe carries the commit it was built from (`-dirty` when tracked files differed) as bytes
# tools/ci/latency_bank.py reads from the executable it is about to run, so a bank row names the revision the timed
# binary was built from; regenerated on every build, as lib's stamp.
if(EXISTS ${CMAKE_SOURCE_DIR}/tests/unit/cpp/e04_t9_latency_probe.cpp
   OR EXISTS ${CMAKE_SOURCE_DIR}/tests/unit/cpp/e04_t10_latency_probe.cpp)
    set(EDI_PROBE_BUILD_COMMIT_CPP "${CMAKE_BINARY_DIR}/edi_probe_build_commit.cpp")
    execute_process(COMMAND "${CMAKE_COMMAND}" -DSOURCE_DIR=${CMAKE_SOURCE_DIR} -DOUT=${EDI_PROBE_BUILD_COMMIT_CPP}
                            -DMARKER=ON -DMARK_DIRTY=ON -P "${CMAKE_SOURCE_DIR}/cmake/build_commit.cmake")
    add_custom_target(edi_probe_build_commit
        COMMAND "${CMAKE_COMMAND}" -DSOURCE_DIR=${CMAKE_SOURCE_DIR} -DOUT=${EDI_PROBE_BUILD_COMMIT_CPP}
                -DMARKER=ON -DMARK_DIRTY=ON -P "${CMAKE_SOURCE_DIR}/cmake/build_commit.cmake"
        BYPRODUCTS "${EDI_PROBE_BUILD_COMMIT_CPP}"
        COMMENT "Embedding the source commit in the latency probes")
endif()

# Test-only C++ probe (edi ADR-0020 §5): the latency measurement with its own oracle, the tests
# lane's, which the ratchet gate runs once and `pixi run latency-bank` runs ten times. Same shape as
# the probes above; guarded, so the instrument and the probe can land in either order.
if(EXISTS ${CMAKE_SOURCE_DIR}/tests/unit/cpp/e04_t9_latency_probe.cpp)
    add_executable(e04_t9_latency_probe ${CMAKE_SOURCE_DIR}/tests/unit/cpp/e04_t9_latency_probe.cpp
                   "${EDI_PROBE_BUILD_COMMIT_CPP}")
    add_dependencies(e04_t9_latency_probe edi_probe_build_commit)
    target_link_libraries(e04_t9_latency_probe PRIVATE edi_core)
    target_include_directories(e04_t9_latency_probe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
                                                            ${CMAKE_SOURCE_DIR}/tests/fixtures)
endif()

# Test-only C++ probe (ADR-0022): the structure scene's presentation and update latency (V1, V2), the
# tests lane's, which `pixi run latency-bank` runs beside probe. The same shape and the same guard as.
if(EXISTS ${CMAKE_SOURCE_DIR}/tests/unit/cpp/e04_t10_latency_probe.cpp)
    add_executable(e04_t10_latency_probe ${CMAKE_SOURCE_DIR}/tests/unit/cpp/e04_t10_latency_probe.cpp
                   "${EDI_PROBE_BUILD_COMMIT_CPP}")
    add_dependencies(e04_t10_latency_probe edi_probe_build_commit)
    target_link_libraries(e04_t10_latency_probe PRIVATE edi_core)
    target_include_directories(e04_t10_latency_probe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
                                                             ${CMAKE_SOURCE_DIR}/tests/fixtures)
endif()

# Direct, constructed-value coverage of the presentation contract. The percent-change rule has edge
# cases a live refinement will never produce — a zero start, a non-finite operand, either side of
# the 0.05 % blanking threshold — so they are exercised on constructed values instead. A default
# target, so `pixi run core-build` emits it next to the other probes. Non-hidden and
# implementation-lane-owned: it asserts the contract report.hpp documents.
add_executable(report_format_probe ${CMAKE_SOURCE_DIR}/tools/probes/report_format_probe.cpp)
target_link_libraries(report_format_probe PRIVATE edi_core)

# --- The C++ unit tier ---------------------------------------------- ONE doctest
# binary, EXCLUDE_FROM_ALL (crysta's crysta_tests precedent): it is built by
# `pixi run cpp-test` and by the coverage instrument, never by `core-build` — the probes
# above are default targets because pytest runs them, whereas this tier is its own gate and
# must not tax every core build.
#
# The cases come from tests/unit/cpp/test_*.cpp. The `test_` prefix is what separates them
# from the standalone probes beside them (`*_probe.cpp`, `*_reference.cpp`), each of which
# carries its own main and therefore cannot link into this binary. CONFIGURE_DEPENDS so a
# newly added case re-globs on the next build rather than needing an edit here — the cases
# are hidden-surface (tests/hidden-surface.txt denies tests/unit/cpp/**) and thus authored by
# the test lane, while this instrument is implementation-lane-owned; a glob keeps the two
# from having to touch one file.
find_package(doctest CONFIG QUIET)
set(EDI_TEST_SOURCES "")
if(doctest_FOUND)
    file(GLOB EDI_TEST_SOURCES CONFIGURE_DEPENDS
        ${CMAKE_SOURCE_DIR}/tests/unit/cpp/test_*.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.cpp)  # those written with the code
endif()
if(EDI_TEST_SOURCES)
    add_executable(edi_tests EXCLUDE_FROM_ALL
        ${CMAKE_SOURCE_DIR}/tools/probes/edi_tests_main.cpp
        ${EDI_TEST_SOURCES})
    target_link_libraries(edi_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,edi_core>" doctest::doctest)
    # Same private seam access the probes get, so a unit case can reach edi::detail; and the visible
    # fixtures (the stress dataset's generator is a header there).
    target_include_directories(edi_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
                                                 ${CMAKE_SOURCE_DIR}/tests/fixtures)
    enable_testing()
    add_test(NAME edi_unit COMMAND edi_tests)
endif()
# Whether the target exists is decided HERE and recorded for the scripts to read, so CMake
# stays the single derivation. The alternative — having cpp-test.sh re-glob, or parse the
# generator's target list — either duplicates this logic or hardcodes one generator's output
# format (the Makefile `... target` shape silently matches nothing under Ninja).
list(LENGTH EDI_TEST_SOURCES EDI_TEST_CASE_FILES)
file(WRITE ${CMAKE_BINARY_DIR}/edi_tests_case_files.txt "${EDI_TEST_CASE_FILES}\n")

# The integration tier's native cases (tests/integration/cpp), built the same way into their own binary
# so the Python consumer gates that drive it find edi_integration_tests beside edi_tests.
set(EDI_INTEGRATION_TEST_SOURCES "")
if(doctest_FOUND)
    file(GLOB EDI_INTEGRATION_TEST_SOURCES CONFIGURE_DEPENDS
        ${CMAKE_SOURCE_DIR}/tests/integration/cpp/test_*.cpp)
endif()
if(EDI_INTEGRATION_TEST_SOURCES)
    add_executable(edi_integration_tests EXCLUDE_FROM_ALL
        ${CMAKE_SOURCE_DIR}/tools/probes/edi_tests_main.cpp
        ${EDI_INTEGRATION_TEST_SOURCES})
    target_link_libraries(edi_integration_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,edi_core>"
                                                        doctest::doctest)
    target_include_directories(edi_integration_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
                                                             ${CMAKE_SOURCE_DIR}/tests/fixtures)
    enable_testing()
    add_test(NAME edi_integration COMMAND edi_integration_tests)
endif()
list(LENGTH EDI_INTEGRATION_TEST_SOURCES EDI_INTEGRATION_TEST_CASE_FILES)
file(WRITE ${CMAKE_BINARY_DIR}/edi_integration_tests_case_files.txt "${EDI_INTEGRATION_TEST_CASE_FILES}\n")

# Public-model acceptance observer, built once alongside the native artifacts.
if(NOT EMSCRIPTEN AND EXISTS "${CMAKE_SOURCE_DIR}/tests/fixtures/single_crystal_edges/CMakeLists.txt")
    add_subdirectory(${CMAKE_SOURCE_DIR}/tests/fixtures/single_crystal_edges
                     ${CMAKE_BINARY_DIR}/single_crystal_edges)
endif()

if(NOT EMSCRIPTEN AND EXISTS "${CMAKE_SOURCE_DIR}/tests/fixtures/cli_performance/CMakeLists.txt")
    add_subdirectory(${CMAKE_SOURCE_DIR}/tests/fixtures/cli_performance
                     ${CMAKE_BINARY_DIR}/cli_performance)
endif()
