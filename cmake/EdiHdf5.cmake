# HDF5, the library edi reads NeXus and HDF5 files through, built from one pinned source on every platform, the browser
# included, with the HighFive C++ headers beside it and zlib for compressed datasets (edi ADR-0131). Each archive is
# checked against its SHA-256.
include(FetchContent)

set(EDI_HDF5_VERSION 2.2.0)
set(EDI_HDF5_ARCHIVE_SHA256 1a1ab8209b35586fbc1aa279ba76d102130b95badcb20ca329587219112d8c16)
set(EDI_HIGHFIVE_VERSION 3.3.0)
set(EDI_HIGHFIVE_ARCHIVE_SHA256 325cfbcf0c0296a6dd26f3b088801b7ebb8d6f109c0565c11d2d8c4af3253bff)
set(EDI_ZLIB_VERSION 1.3.2)
set(EDI_ZLIB_ARCHIVE_SHA256 bb329a0a2cd0274d05519d61c667c062e06990d72e125ee2dfa8de64f0119d16)

# HDF5 fetches its zlib under this name with no checksum; the first declaration wins, so this one, pinned, is used.
FetchContent_Declare(HDF5_ZLIB
    URL https://github.com/madler/zlib/releases/download/v${EDI_ZLIB_VERSION}/zlib-${EDI_ZLIB_VERSION}.tar.gz
    URL_HASH SHA256=${EDI_ZLIB_ARCHIVE_SHA256}
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    INACTIVITY_TIMEOUT 60
    TIMEOUT 600)
FetchContent_Declare(edi_hdf5
    URL https://github.com/HDFGroup/hdf5/releases/download/${EDI_HDF5_VERSION}/hdf5-${EDI_HDF5_VERSION}.tar.gz
    URL_HASH SHA256=${EDI_HDF5_ARCHIVE_SHA256}
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    INACTIVITY_TIMEOUT 60
    TIMEOUT 1200)
# Header only: its CMake is not run (a SOURCE_SUBDIR that does not exist), its include folder is used directly.
FetchContent_Declare(edi_highfive
    URL https://github.com/highfive-devs/highfive/archive/refs/tags/v${EDI_HIGHFIVE_VERSION}.tar.gz
        https://codeload.github.com/highfive-devs/highfive/tar.gz/refs/tags/v${EDI_HIGHFIVE_VERSION}
    URL_HASH SHA256=${EDI_HIGHFIVE_ARCHIVE_SHA256}
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    INACTIVITY_TIMEOUT 60
    TIMEOUT 600
    SOURCE_SUBDIR edi-headers-only)

# Defines edi_hdf5: the static C library with zlib, and HighFive's headers, for edi_core to link privately.
function(edi_hdf5_targets)
    if(TARGET edi_hdf5)
        return()
    endif()
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(BUILD_SHARED_LIBS OFF)
    set(BUILD_STATIC_LIBS ON)
    set(BUILD_TESTING OFF)
    set(HDF5_EXTERNALLY_CONFIGURED ON)
    set(HDF5_NO_PACKAGES ON)
    set(HDF5_BUILD_TOOLS OFF)
    set(HDF5_BUILD_UTILS OFF)
    set(HDF5_BUILD_EXAMPLES OFF)
    set(HDF5_BUILD_HL_LIB OFF)
    set(HDF5_BUILD_CPP_LIB OFF)
    set(HDF5_BUILD_FORTRAN OFF)
    set(HDF5_BUILD_JAVA OFF)
    set(HDF5_BUILD_DOC OFF)
    set(HDF5_ENABLE_PARALLEL OFF)
    # Every libhdf5 call runs on edi's one HDF5 worker thread (ADR-0130 I6).
    set(HDF5_ENABLE_THREADSAFE OFF)
    set(HDF5_ENABLE_CONCURRENCY OFF)
    set(HDF5_ENABLE_SZIP_SUPPORT OFF)
    set(HDF5_ENABLE_PLUGIN_SUPPORT OFF)
    set(HDF5_ENABLE_ZLIB_SUPPORT ON)
    set(ZLIB_USE_EXTERNAL ON)
    set(HDF5_USE_ZLIB_STATIC ON)
    set(HDF5_ALLOW_EXTERNAL_SUPPORT TGZ)
    if(EMSCRIPTEN)
        # The browser's file system has no file locks.
        set(HDF5_USE_FILE_LOCKING OFF)
    endif()
    # Vendored code: none of edi's warnings or -Werror, and no install rules of its own in edi's packages. HDF5 sets
    # no warning level of its own (on MSVC its /W3 would clash with the /w below).
    set(HDF5_ENABLE_ALL_WARNINGS OFF)
    set(CMAKE_COMPILE_WARNING_AS_ERROR OFF)
    set(CMAKE_SKIP_INSTALL_RULES ON)
    FetchContent_MakeAvailable(edi_hdf5 edi_highfive)
    # With install rules skipped HDF5's build folder has no install script, which edi's own install would still
    # include and fail on; outside "all", CMake leaves the folder out of the install.
    set_property(DIRECTORY ${edi_hdf5_SOURCE_DIR} PROPERTY EXCLUDE_FROM_ALL TRUE)
    # edi cannot fix HDF5's or zlib's source, so a build shows none of their warnings either: every target they
    # compile, in every folder they add, builds with warnings off.
    set(folders ${edi_hdf5_SOURCE_DIR})
    FetchContent_GetProperties(HDF5_ZLIB)
    if(hdf5_zlib_POPULATED)
        list(APPEND folders ${hdf5_zlib_SOURCE_DIR})
    endif()
    set(seen)
    while(folders)
        list(POP_FRONT folders folder)
        if(folder IN_LIST seen)
            continue()
        endif()
        list(APPEND seen ${folder})
        get_property(below DIRECTORY ${folder} PROPERTY SUBDIRECTORIES)
        list(APPEND folders ${below})
        get_property(targets DIRECTORY ${folder} PROPERTY BUILDSYSTEM_TARGETS)
        foreach(target IN LISTS targets)
            get_target_property(type ${target} TYPE)
            if(type MATCHES "^(STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY|EXECUTABLE)$")
                target_compile_options(${target} PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/w,-w>)
            endif()
        endforeach()
    endwhile()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # No plugins, so HDF5's dl calls go to stubs that fail and a consumer of the static core needs no libdl.
        target_compile_definitions(hdf5-static PRIVATE
            dlopen=edi_hdf5_dlopen dlsym=edi_hdf5_dlsym dlclose=edi_hdf5_dlclose dlerror=edi_hdf5_dlerror)
        target_sources(hdf5-static PRIVATE ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/hdf5_no_plugins.c)
    endif()
    add_library(edi_hdf5 INTERFACE)
    target_link_libraries(edi_hdf5 INTERFACE hdf5-static)
    target_include_directories(edi_hdf5 SYSTEM INTERFACE ${edi_highfive_SOURCE_DIR}/include)
endfunction()
