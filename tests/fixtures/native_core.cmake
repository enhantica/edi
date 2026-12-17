# Test probes link the prepared core archive by its path, which leaves out the system libraries its own targets
# would bring. On Windows, HDF5 inside the archive needs shlwapi (StrStrIA).
function(link_edi_core target archive)
    target_link_libraries(${target} PRIVATE "${archive}")
    if(WIN32)
        target_link_libraries(${target} PRIVATE shlwapi)
    endif()
endfunction()
