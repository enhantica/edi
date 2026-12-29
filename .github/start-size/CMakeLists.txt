# SPDX-License-Identifier: BSD-3-Clause
# The probe start.py puts beside a released app: a generic Qt plugin, built against the Qt version the app ships.
cmake_minimum_required(VERSION 3.24)
project(start_size LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 6.11.2 EXACT REQUIRED COMPONENTS Gui GuiPrivate Quick)
add_library(startsize MODULE probe.cpp)
# Presses the app's own buttons, for closing.py.
add_library(hand MODULE hand.cpp)
target_link_libraries(hand PRIVATE Qt6::Gui Qt6::Quick)
target_link_libraries(startsize PRIVATE Qt6::Gui Qt6::GuiPrivate Qt6::Quick)
if(APPLE)
    enable_language(OBJCXX)
    target_sources(startsize PRIVATE native_mac.mm)
    target_link_libraries(startsize PRIVATE "-framework AppKit" "-framework QuartzCore")
endif()
# The app's own Qt is used, never a second one from the build's environment.
set_target_properties(startsize hand PROPERTIES SKIP_BUILD_RPATH ON)
if(APPLE)
    set_target_properties(startsize hand PROPERTIES SUFFIX .dylib)
    target_link_options(startsize PRIVATE "-Wl,-rpath,@executable_path/../Frameworks")
endif()
