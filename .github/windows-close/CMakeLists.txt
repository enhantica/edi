# SPDX-License-Identifier: BSD-3-Clause
# A small window with edi's title bar on Windows, once with the title bar code before the repair and once with the one after.
cmake_minimum_required(VERSION 3.24)
project(windows_close LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
find_package(Qt6 6.11.2 EXACT REQUIRED COMPONENTS Gui Quick)
foreach(which before after)
    add_executable(${which} main.cpp ${EDI}/app/windows_title_bar_${which}.cpp)
    target_link_libraries(${which} PRIVATE Qt6::Gui Qt6::Quick user32)
endforeach()
