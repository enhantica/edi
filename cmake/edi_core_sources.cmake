# SPDX-License-Identifier: BSD-3-Clause
# The core's sources, for the product build (core/CMakeLists.txt) and the ThreadSanitizer tree (tools/ci/tsan), so
# both compile the same files: the ones in core/src and the data tables embedded in it, generated into the calling
# directory's build tree. `root` is edi's source root; the list is returned in `out`.
function(edi_core_sources root out)
    include(${root}/cmake/embed_text.cmake)
    # Core consumers need the revision even when they link no application or Python module.
    set(build_commit_cpp "${CMAKE_CURRENT_BINARY_DIR}/edi_core_build_commit.cpp")
    add_custom_target(edi_core_build_commit
        COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${root}" "-DOUT=${build_commit_cpp}"
                -P "${root}/cmake/build_commit.cmake"
        BYPRODUCTS "${build_commit_cpp}"
        COMMENT "Embedding the source commit in the core"
        VERBATIM)
    set(sources
        ${build_commit_cpp}
        ${root}/core/src/version.cpp
        ${root}/core/src/adapter.cpp
        ${root}/core/src/canonical_encoding.cpp
        ${root}/core/src/parameter_paths.cpp
        ${root}/core/src/fit_policy.cpp
        ${root}/core/src/io.cpp
        ${root}/core/src/data_load.cpp
        ${root}/core/src/file_families.cpp
        ${root}/core/src/fullprof_import.cpp
        ${root}/core/src/fullprof_data.cpp
        ${root}/core/src/fullprof_broadening.cpp
        ${root}/core/src/fullprof_export.cpp
        ${root}/core/src/gpx_records.cpp
        ${root}/core/src/gpx_project.cpp
        ${root}/core/src/cryspy_export.cpp
        ${root}/core/src/program_export.cpp
        ${root}/core/src/gpx_writer.cpp
        ${root}/core/src/gsas_export.cpp
        ${root}/core/src/jana_export.cpp
        ${root}/core/src/maud_export.cpp
        ${root}/core/src/topas_export.cpp
        ${root}/core/src/cryspy_project.cpp
        ${root}/core/src/gsas_project.cpp
        ${root}/core/src/project_import.cpp
        ${root}/core/src/sharing.cpp
        ${root}/core/src/series_files.cpp
        ${root}/core/src/pattern_export.cpp
        ${root}/core/src/fit_reading.cpp
        ${root}/core/src/row_entry.cpp
        ${root}/core/src/fit_notes.cpp
        ${root}/core/src/validation.cpp
        ${root}/core/src/report.cpp
        ${root}/core/src/json.cpp
        ${root}/core/src/online_fetch.cpp
        ${root}/core/src/online_index.cpp
        ${root}/core/src/online_link.cpp
        ${root}/core/src/nexus_read.cpp
        ${root}/core/src/hdf5_blocks.cpp
        ${root}/core/src/data_source.cpp
        ${root}/core/src/history.cpp
        ${root}/core/src/project_h5.cpp
        ${root}/core/src/online_location.cpp
        ${root}/core/src/linked_data.cpp
        ${root}/core/src/scan_demand.cpp
        ${root}/core/src/safe_names.cpp
        ${root}/core/src/fit_sequence.cpp
        ${root}/core/src/research.cpp
        ${root}/core/src/assistant.cpp
        ${root}/core/src/assistant_skills.cpp
        ${root}/core/src/assistant_stream.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/assistant_skills_data.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/openai_capabilities_data.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/gsas_ii_tables_data.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/assistant_instructions_data.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/assistant_model_defaults_data.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/research_data.cpp
        ${root}/core/src/report_model.cpp
        ${root}/core/src/report_json.cpp
        ${root}/core/src/report_html.cpp
        ${root}/core/src/report_save.cpp
        ${root}/core/src/palette.cpp
        ${root}/core/src/display.cpp
        ${root}/core/src/duration_text.cpp
        ${root}/core/src/correlation_matrix.cpp
        ${root}/core/src/su_text.cpp
        ${root}/core/src/selectors.cpp
        ${root}/core/src/instrument_file.cpp
        ${root}/core/src/fullprof_irf.cpp
        ${root}/core/src/gsas_data.cpp
        ${root}/core/src/bruker_data.cpp
        ${root}/core/src/instrument_data.cpp
        ${root}/core/src/panalytical_data.cpp
        ${root}/core/src/rigaku_data.cpp
        ${root}/core/src/stoe_data.cpp
        ${root}/core/src/cif_data.cpp
        ${root}/core/src/gsas_exp_project.cpp
        ${root}/core/src/gsas_instrument.cpp
        ${root}/core/src/jana_project.cpp
        ${root}/core/src/maud_instrument.cpp
        ${root}/core/src/maud_project.cpp
        ${root}/core/src/topas_project.cpp
        ${root}/core/src/unicode_text.cpp
        ${root}/core/src/unicode_data.cpp
        ${root}/core/src/worker.cpp
        ${root}/core/src/live_preview.cpp
        ${root}/core/src/fit_job.cpp
        ${root}/core/src/presentation.cpp
        ${root}/core/src/structure_scene.cpp
        ${root}/core/src/scan_views.cpp
        ${root}/core/src/project_archive.cpp
        ${root}/core/src/project_files.cpp
        ${root}/core/third_party/miniz/miniz.c
        ${root}/core/third_party/pugixml/pugixml.cpp
    )

    # ADR-0022: the element table (data/elements/element-styles.tsv, PROVENANCE.md beside it) is embedded in the core
    # as a string, so no runtime file lookup exists; element_style_table() parses it once. A change to the file
    # reconfigures.
    set(EDI_ELEMENT_STYLES_TSV ${root}/data/elements/element-styles.tsv)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${EDI_ELEMENT_STYLES_TSV})
    edi_embed_text(edi_element_styles FILE "${EDI_ELEMENT_STYLES_TSV}")
    configure_file(${root}/core/src/element_styles_data.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/element_styles_data.cpp
                   @ONLY)

    # The figure palettes (data/palettes, PROVENANCE.md beside them) are embedded the same way, one per
    # edi::ColourScheme in its order; a change reconfigures.
    set(EDI_PALETTES main colour-blind-safe)
    set(EDI_PALETTE_TABLES "")
    set(EDI_PALETTE_DECLARATIONS "")
    set(EDI_PALETTE_N 0)
    foreach(scheme IN LISTS EDI_PALETTES)
        set(palette_tsv ${root}/data/palettes/${scheme}.tsv)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${palette_tsv})
        edi_embed_text(edi_palette_${EDI_PALETTE_N} FILE "${palette_tsv}")
        string(APPEND EDI_PALETTE_DECLARATIONS "${edi_palette_${EDI_PALETTE_N}_declaration}")
        string(APPEND EDI_PALETTE_TABLES "    edi_palette_${EDI_PALETTE_N},\n")
        math(EXPR EDI_PALETTE_N "${EDI_PALETTE_N} + 1")
    endforeach()
    configure_file(${root}/core/src/palette_data.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/palette_data.cpp @ONLY)

    # ADR-0041: the scan views' colour maps (data/colormaps, PROVENANCE.md beside them), embedded the same way, in
    # edi::ScanColourMap's order after Blue-Red, which the core mixes itself.
    set(EDI_COLOUR_MAPS viridis batlow inferno lapaz greys)
    set(EDI_COLOUR_MAP_TABLES "")
    set(EDI_COLOUR_MAP_NAMES "")
    set(EDI_COLOUR_MAP_DECLARATIONS "")
    set(EDI_COLOUR_MAP_N 0)
    list(LENGTH EDI_COLOUR_MAPS EDI_COLOUR_MAP_COUNT)
    foreach(map IN LISTS EDI_COLOUR_MAPS)
        set(map_tsv ${root}/data/colormaps/${map}.tsv)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${map_tsv})
        edi_embed_text(edi_colour_map_${EDI_COLOUR_MAP_N} FILE "${map_tsv}")
        string(APPEND EDI_COLOUR_MAP_DECLARATIONS "${edi_colour_map_${EDI_COLOUR_MAP_N}_declaration}")
        string(APPEND EDI_COLOUR_MAP_TABLES "    edi_colour_map_${EDI_COLOUR_MAP_N},\n")
        math(EXPR EDI_COLOUR_MAP_N "${EDI_COLOUR_MAP_N} + 1")
        string(APPEND EDI_COLOUR_MAP_NAMES "    \"${map}\",\n")
    endforeach()
    configure_file(${root}/core/src/colour_map_data.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/colour_map_data.cpp @ONLY)

    # ADR-0036: the HTML report's script (data/report/report.js) is embedded the same way, so every surface writes
    # the same file with no lookup; a change to the script reconfigures.
    set(EDI_REPORT_JS_FILE ${root}/data/report/report.js)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${EDI_REPORT_JS_FILE})
    edi_embed_text(edi_report_js FILE "${EDI_REPORT_JS_FILE}")
    configure_file(${root}/core/src/report_js_data.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/report_js_data.cpp @ONLY)

    # GSAS-II's own records for the .gpx export (data/gsas-ii, LICENSE beside the table), embedded compressed; the
    # exporter inflates and reads it once.
    set(EDI_GSAS_II_TABLES_FILE ${root}/data/gsas-ii/tables.json.gz)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${EDI_GSAS_II_TABLES_FILE})
    edi_embed_text(edi_gsas_ii_tables FILE "${EDI_GSAS_II_TABLES_FILE}")
    configure_file(${root}/core/src/gsas_ii_tables_data.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/gsas_ii_tables_data.cpp @ONLY)

    set(EDI_OPENAI_CAPABILITIES_FILE ${root}/data/assistant/openai-capabilities.json)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${EDI_OPENAI_CAPABILITIES_FILE})
    edi_embed_text(edi_openai_capabilities FILE "${EDI_OPENAI_CAPABILITIES_FILE}")
    configure_file(${root}/core/src/openai_capabilities_data.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/openai_capabilities_data.cpp @ONLY)

    # The assistant's instructions: one text every provider receives (ADR-0118).
    set(EDI_ASSISTANT_INSTRUCTIONS_FILE ${root}/data/assistant/instructions.md)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${EDI_ASSISTANT_INSTRUCTIONS_FILE})
    edi_embed_text(edi_assistant_instructions FILE "${EDI_ASSISTANT_INSTRUCTIONS_FILE}")
    configure_file(${root}/core/src/assistant_instructions_data.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/assistant_instructions_data.cpp
                   @ONLY)
    # The model and effort each provider's composer opens on when nothing is saved (ADR-0118).
    set(EDI_ASSISTANT_MODEL_DEFAULTS_FILE ${root}/data/assistant/model-defaults.json)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${EDI_ASSISTANT_MODEL_DEFAULTS_FILE})
    edi_embed_text(edi_assistant_model_defaults FILE "${EDI_ASSISTANT_MODEL_DEFAULTS_FILE}")
    configure_file(${root}/core/src/assistant_model_defaults_data.cpp.in
                   ${CMAKE_CURRENT_BINARY_DIR}/assistant_model_defaults_data.cpp @ONLY)

    # The research tool's catalogue and the pages it serves from this build (ADR-0118 §2): every Markdown page under
    # each bundled root, so a fetch of edi's own docs or the physics reference needs no network.
    set(EDI_RESEARCH_CATALOG_FILE ${root}/data/assistant/research/catalog.json)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${EDI_RESEARCH_CATALOG_FILE})
    file(READ ${EDI_RESEARCH_CATALOG_FILE} EDI_RESEARCH_CATALOG)
    edi_embed_text(edi_research_catalog FILE "${EDI_RESEARCH_CATALOG_FILE}")
    string(JSON EDI_RESEARCH_ROOTS LENGTH "${EDI_RESEARCH_CATALOG}" bundled)
    math(EXPR EDI_RESEARCH_LAST_ROOT "${EDI_RESEARCH_ROOTS} - 1")
    set(EDI_RESEARCH_PAGES "")
    set(EDI_RESEARCH_DECLARATIONS "")
    set(EDI_RESEARCH_N 0)
    foreach(EDI_RESEARCH_R RANGE ${EDI_RESEARCH_LAST_ROOT})
        string(JSON EDI_RESEARCH_GROUP GET "${EDI_RESEARCH_CATALOG}" bundled ${EDI_RESEARCH_R} group)
        string(JSON EDI_RESEARCH_ROOT GET "${EDI_RESEARCH_CATALOG}" bundled ${EDI_RESEARCH_R} root)
        file(GLOB_RECURSE EDI_RESEARCH_FILES CONFIGURE_DEPENDS RELATIVE ${root}/${EDI_RESEARCH_ROOT}
             ${root}/${EDI_RESEARCH_ROOT}/*.md)
        list(SORT EDI_RESEARCH_FILES)
        if(NOT EDI_RESEARCH_FILES)
            message(FATAL_ERROR "The research root ${EDI_RESEARCH_ROOT} holds no pages")
        endif()
        foreach(EDI_RESEARCH_FILE IN LISTS EDI_RESEARCH_FILES)
            set(name edi_research_page_${EDI_RESEARCH_N})
            edi_embed_text(${name} FILE "${root}/${EDI_RESEARCH_ROOT}/${EDI_RESEARCH_FILE}")
            string(APPEND EDI_RESEARCH_DECLARATIONS "${${name}_declaration}")
            string(APPEND EDI_RESEARCH_PAGES
                   "        {\"${EDI_RESEARCH_GROUP}\", \"${EDI_RESEARCH_FILE}\", std::string_view{${name}, ${${name}_size}}},\n")
            math(EXPR EDI_RESEARCH_N "${EDI_RESEARCH_N} + 1")
        endforeach()
    endforeach()
    configure_file(${root}/core/src/research_data.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/research_data.cpp @ONLY)

    # ADR0058: package-relative skills are immutable product resources, not runtime paths.
    set(EDI_SKILL_ROOT ${root}/data/assistant/skills)
    set(EDI_SKILL_INDEX_FILE ${EDI_SKILL_ROOT}/index.json)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${EDI_SKILL_INDEX_FILE})
    file(READ ${EDI_SKILL_INDEX_FILE} EDI_SKILL_INDEX)
    edi_embed_text(edi_skill_index FILE "${EDI_SKILL_INDEX_FILE}")
    string(JSON EDI_SKILL_COUNT LENGTH "${EDI_SKILL_INDEX}" skills)
    if(EDI_SKILL_COUNT LESS 1)
        message(FATAL_ERROR "The bundled skill catalog must not be empty")
    endif()
    set(EDI_SKILL_RESOURCES "")
    set(EDI_SKILL_DECLARATIONS "")
    math(EXPR EDI_SKILL_LAST "${EDI_SKILL_COUNT} - 1")
    foreach(EDI_SKILL_N RANGE ${EDI_SKILL_LAST})
        string(JSON EDI_SKILL_ID GET "${EDI_SKILL_INDEX}" skills ${EDI_SKILL_N} id)
        string(JSON EDI_SKILL_PATH GET "${EDI_SKILL_INDEX}" skills ${EDI_SKILL_N} path)
        string(JSON EDI_SKILL_HASH GET "${EDI_SKILL_INDEX}" skills ${EDI_SKILL_N} sha256)
        if(NOT EDI_SKILL_ID MATCHES "^[a-z][a-z0-9-]*$" OR NOT EDI_SKILL_PATH STREQUAL "${EDI_SKILL_ID}/SKILL.md")
            message(FATAL_ERROR "Invalid package-relative bundled skill identity/path")
        endif()
        set(EDI_SKILL_FILE ${EDI_SKILL_ROOT}/${EDI_SKILL_PATH})
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${EDI_SKILL_FILE})
        file(SHA256 ${EDI_SKILL_FILE} EDI_SKILL_ACTUAL_HASH)
        if(NOT EDI_SKILL_HASH STREQUAL EDI_SKILL_ACTUAL_HASH)
            message(FATAL_ERROR "Bundled skill content differs from its declared SHA256")
        endif()
        set(EDI_SKILL_VIEWS)
        foreach(field IN ITEMS ID ACTUAL_HASH CONTENT)
            set(name edi_skill_${EDI_SKILL_N}_${field})
            if(field STREQUAL "CONTENT")
                edi_embed_text(${name} FILE "${EDI_SKILL_FILE}")
            else()
                edi_embed_text(${name} TEXT "${EDI_SKILL_${field}}")
            endif()
            string(APPEND EDI_SKILL_DECLARATIONS "${${name}_declaration}")
            list(APPEND EDI_SKILL_VIEWS "std::string_view{${name}, ${${name}_size}}")
        endforeach()
        string(JOIN ", " EDI_SKILL_VALUES ${EDI_SKILL_VIEWS})
        string(APPEND EDI_SKILL_RESOURCES "        {${EDI_SKILL_VALUES}},\n")
    endforeach()
    configure_file(${root}/core/src/assistant_skills_data.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/assistant_skills_data.cpp @ONLY)

    list(APPEND sources
        ${CMAKE_CURRENT_BINARY_DIR}/element_styles_data.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/report_js_data.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/palette_data.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/colour_map_data.cpp
    )
    # A release build names its version in every report (ADR-0072); any other build keeps the development name.
    if(EDI_RELEASE_VERSION)
        set_property(SOURCE ${root}/core/src/version.cpp APPEND PROPERTY
            COMPILE_DEFINITIONS "EDI_RELEASE_VERSION=\"${EDI_RELEASE_VERSION}\"")
    endif()
    set(${out} ${sources} PARENT_SCOPE)
endfunction()
