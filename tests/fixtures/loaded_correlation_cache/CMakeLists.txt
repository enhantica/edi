cmake_minimum_required(VERSION 3.20)
project(loaded_correlation_cache LANGUAGES CXX)
include("${CMAKE_CURRENT_LIST_DIR}/../native_core.cmake")
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Core Qml)
find_package(crysta CONFIG REQUIRED)
add_executable(cache_probe probe.cpp "${EDI_VIEW}/correlation_view_model.hpp")
target_compile_features(cache_probe PRIVATE cxx_std_20)
target_include_directories(cache_probe PRIVATE "${EDI_INCLUDE}" "${EDI_VIEW}")
link_edi_core(cache_probe "${EDI_CORE}")
target_link_libraries(cache_probe PRIVATE crysta::crysta Qt6::Core Qt6::Qml)

# Keep the launched observer on the same Qt runtime that this target links.
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/qt-runtime-dir.txt"
    CONTENT "$<TARGET_FILE_DIR:Qt6::Core>\n")
