cmake_minimum_required(VERSION 3.20)
project(loaded_correlation_cache LANGUAGES CXX)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Core Qml)
find_package(crysta CONFIG REQUIRED)
add_executable(cache_probe probe.cpp "${EDI_VIEW}/correlation_view_model.hpp")
target_compile_features(cache_probe PRIVATE cxx_std_20)
target_include_directories(cache_probe PRIVATE "${EDI_INCLUDE}" "${EDI_VIEW}")
target_link_libraries(cache_probe PRIVATE "${EDI_CORE}" crysta::crysta Qt6::Core Qt6::Qml)
# The archive is linked by path, so HDF5's own Windows dependency (StrStrIA) is named here.
if(WIN32)
    target_link_libraries(cache_probe PRIVATE shlwapi)
endif()

# Keep the launched observer on the same Qt runtime that this target links.
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/qt-runtime-dir.txt"
    CONTENT "$<TARGET_FILE_DIR:Qt6::Core>\n")
