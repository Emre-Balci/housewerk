# Writes the built-in catalog files into a C++ source as string literals (cmake/EmbedCatalog.cmake runs it at build
# time). Every byte is written as a \x escape, so any content is safe in the literal.
#   cmake -DOUTPUT=<file.cpp> -DFILES=<a.json;b.json> -P embed_catalog.cmake

if(NOT DEFINED OUTPUT)
    message(FATAL_ERROR "embed_catalog.cmake needs -DOUTPUT=...")
endif()

set(entries "")
set(count 0)
foreach(file IN LISTS FILES)
    get_filename_component(area "${file}" NAME_WE)
    if(NOT area MATCHES "^[a-z][a-z0-9-]*$")
        message(FATAL_ERROR "data/catalog/${area}.json: a catalog file is named <area>.json, lower case and '-'")
    endif()
    file(READ "${file}" hex HEX)
    string(LENGTH "${hex}" digits)
    math(EXPR size "${digits} / 2")
    # Lines of 32 bytes, so the generated file stays readable in an editor.
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "\\\\x\\1" escaped "${hex}")
    string(REGEX REPLACE "((\\\\x[0-9a-f][0-9a-f]){32})" "\\1\"\n     \"" escaped "${escaped}")
    string(APPEND entries "    EmbeddedFile{\"${area}\", std::string_view{\n     \"${escaped}\",\n     ${size}U}},\n")
    math(EXPR count "${count} + 1")
endforeach()

file(WRITE "${OUTPUT}.tmp" "// Generated from data/catalog by cmake/embed_catalog.cmake: do not edit.
#include <array>
#include <string_view>
#include <vector>

#include \"catalog/embedded_catalog.hpp\"

namespace house::catalog {

namespace {

const std::array<EmbeddedFile, ${count}U> kFiles{{
${entries}}};

}  // namespace

std::vector<EmbeddedFile> embedded_catalog() {
    return std::vector<EmbeddedFile>{kFiles.begin(), kFiles.end()};
}

}  // namespace house::catalog
")
# Only a changed file is replaced, so an unchanged catalog does not rebuild the library.
file(COPY_FILE "${OUTPUT}.tmp" "${OUTPUT}" ONLY_IF_DIFFERENT)
file(REMOVE "${OUTPUT}.tmp")
