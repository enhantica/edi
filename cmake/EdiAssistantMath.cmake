# SPDX-License-Identifier: BSD-3-Clause
# ADR-0057: the assistant's formula renderer, JKQtMathText 5.0.0 (upstream 9e9f0af8), vendored under
# third_party/jkqtmathtext and built here as one static target with edi's own compiler and Qt. Only the native
# desktop build carries the assistant, so the web build never reaches this file.
if(EMSCRIPTEN)
    return()
endif()
set(EDI_ASSISTANT_MATH_SOURCE "${PROJECT_SOURCE_DIR}/third_party/jkqtmathtext")
foreach(_required "lib/jkqtcommon/jkqtpstringtools.cpp" "lib/jkqtmathtext/jkqtmathtext.cpp"
                  "lib/jkqtmathtext/resources/xits/OFL.txt" "LICENSE")
    if(NOT EXISTS "${EDI_ASSISTANT_MATH_SOURCE}/${_required}")
        message(FATAL_ERROR "third_party/jkqtmathtext is incomplete: ${_required} is missing")
    endif()
endforeach()
# Formulas are drawn with Qt Gui alone. Upstream's own CMake files also build a label widget, icons and image tools,
# which would put Qt Widgets and Qt Xml into the installers, so the sources are listed here instead. The renderer's
# files still include three Qt Widgets headers; cmake/assistant_math_qt stands in for them.
function(edi_assistant_math_target)
    set(CMAKE_AUTOMOC ON)
    set(_common "${EDI_ASSISTANT_MATH_SOURCE}/lib/jkqtcommon")
    set(_math "${EDI_ASSISTANT_MATH_SOURCE}/lib/jkqtmathtext")
    set(lib_name JKQTMathTextEdi)
    add_library(${lib_name} STATIC
        "${_common}/jkqtpcsstools.cpp"
        "${_common}/jkqtpdrawingtools.cpp"
        "${_common}/jkqtpenhancedpainter.cpp"
        "${_common}/jkqtpstringtools.cpp"
        "${_math}/jkqtmathtext.cpp"
        "${_math}/jkqtmathtexttools.cpp")
    add_library(EdiMath::${lib_name} ALIAS ${lib_name})
    target_sources(${lib_name} PUBLIC FILE_SET HEADERS TYPE HEADERS BASE_DIRS "${EDI_ASSISTANT_MATH_SOURCE}/lib")
    # Upstream lists the files of these two folders, and adds them to `lib_name`.
    add_subdirectory("${_math}/nodes" "${CMAKE_CURRENT_BINARY_DIR}/assistant-math/nodes")
    add_subdirectory("${_math}/parsers" "${CMAKE_CURRENT_BINARY_DIR}/assistant-math/parsers")
    qt_add_resources(_fonts "${_math}/resources/xits.qrc")
    target_sources(${lib_name} PRIVATE ${_fonts})
    target_compile_features(${lib_name} PUBLIC cxx_std_20)
    target_compile_definitions(${lib_name} PUBLIC JKQTMATHTEXT_COMPILED_WITH_XITS $<$<CXX_COMPILER_ID:MSVC>:NOMINMAX>)
    target_include_directories(${lib_name} PUBLIC "${EDI_ASSISTANT_MATH_SOURCE}/lib"
                                                  "${PROJECT_SOURCE_DIR}/cmake/assistant_math_qt")
    target_link_libraries(${lib_name} PUBLIC Qt6::Core Qt6::Gui)
endfunction()
edi_assistant_math_target()
