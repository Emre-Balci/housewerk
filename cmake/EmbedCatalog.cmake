# The built-in items of data/catalog/*.json, embedded into the binary (docs/ARCHITECTURE.md, 4.4).
#
# house_embed_catalog(<target>) adds to <target> a generated source that defines
# house::catalog::embedded_catalog(), the files in name order. The source is made again at build time whenever a
# catalog file changes; adding or removing a file reconfigures (CONFIGURE_DEPENDS).

function(house_embed_catalog target)
    file(GLOB files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/catalog/*.json")
    list(SORT files)
    set(output "${CMAKE_CURRENT_BINARY_DIR}/generated/catalog/embedded_catalog.cpp")
    set(script "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_catalog.cmake")
    add_custom_command(
        OUTPUT "${output}"
        COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${output}" "-DFILES=${files}" -P "${script}"
        DEPENDS ${files} "${script}"
        COMMENT "Embedding data/catalog"
        VERBATIM)
    target_sources(${target} PRIVATE "${output}")
endfunction()
