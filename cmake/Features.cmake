# Features: the tools beyond the cleaner list (docs/ARCHITECTURE.md, section 4.5).
#
# src/features/features.cmake lists the feature folders in order (HOUSE_FEATURES). Each folder has a feature.cmake
# that calls house_feature():
#
#   house_feature(NAME explorer LIGHT EXTENDS_ENGINE
#       SOURCES       explorer.cpp            # logic: becomes the static library house_feature_explorer
#       CLI_SOURCES   explorer_cli.cpp        # defines house::cli::register_explorer_commands(CliContext&)
#       PANEL_SOURCES explorer_panel.cpp      # defines house::gui::register_explorer_panels(GuiContext&)
#       LINKS         <more libraries the logic needs>)
#
# Paths are relative to the feature's folder. LIGHT puts the feature into housewerk-light too, which runs on Linux 3.10
# with a static musl libc: such a feature may not link takt::net. EXTENDS_ENGINE says that the logic defines
# house::core::register_<name>_extensions(Registries&), which adds the feature's actions, probes and providers.
#
# A front end then calls house_link_features(<target> cli|panel|engine ALL|LIGHT): it links the libraries, compiles
# the front-end files and a generated registration file whose function (register_feature_commands,
# register_feature_panels or register_feature_extensions) calls every feature's function in the listed order. A
# front end that runs the engine calls it with `engine` as well as with its own kind. Registration is explicit,
# never through static constructors.

set(HOUSE_FEATURES_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/features")

function(house_feature)
    cmake_parse_arguments(ARG "LIGHT;EXTENDS_ENGINE" "NAME" "SOURCES;CLI_SOURCES;PANEL_SOURCES;LINKS" ${ARGN})
    if(NOT ARG_NAME MATCHES "^[a-z][a-z0-9_]*$")
        message(FATAL_ERROR "house_feature: NAME '${ARG_NAME}' must be lower_case letters, digits and '_'")
    endif()
    if(ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "house_feature(${ARG_NAME}): unknown arguments ${ARG_UNPARSED_ARGUMENTS}")
    endif()
    get_property(known GLOBAL PROPERTY HOUSE_FEATURE_NAMES)
    if(ARG_NAME IN_LIST known)
        message(FATAL_ERROR "house_feature: '${ARG_NAME}' is declared twice")
    endif()
    if(ARG_EXTENDS_ENGINE AND (NOT ARG_SOURCES))
        message(FATAL_ERROR "house_feature(${ARG_NAME}): EXTENDS_ENGINE needs SOURCES that define the extensions")
    endif()
    if(ARG_LIGHT AND ("takt::net" IN_LIST ARG_LINKS))
        message(FATAL_ERROR "house_feature(${ARG_NAME}): a LIGHT feature cannot link takt::net")
    endif()

    set(dir "${HOUSE_FEATURES_DIR}/${ARG_NAME}")
    list(TRANSFORM ARG_SOURCES PREPEND "${dir}/")
    list(TRANSFORM ARG_CLI_SOURCES PREPEND "${dir}/")
    list(TRANSFORM ARG_PANEL_SOURCES PREPEND "${dir}/")

    set(library "")
    if(ARG_SOURCES)
        set(library house_feature_${ARG_NAME})
        add_library(${library} STATIC ${ARG_SOURCES})
        target_link_libraries(${library} PUBLIC house_core ${ARG_LINKS} PRIVATE house_options)
    endif()

    set_property(GLOBAL APPEND PROPERTY HOUSE_FEATURE_NAMES ${ARG_NAME})
    set_property(GLOBAL PROPERTY HOUSE_FEATURE_${ARG_NAME}_LIGHT ${ARG_LIGHT})
    set_property(GLOBAL PROPERTY HOUSE_FEATURE_${ARG_NAME}_LIBRARY "${library}")
    set_property(GLOBAL PROPERTY HOUSE_FEATURE_${ARG_NAME}_cli "${ARG_CLI_SOURCES}")
    set_property(GLOBAL PROPERTY HOUSE_FEATURE_${ARG_NAME}_panel "${ARG_PANEL_SOURCES}")
    set_property(GLOBAL PROPERTY HOUSE_FEATURE_${ARG_NAME}_engine ${ARG_EXTENDS_ENGINE})
endfunction()

# Reads the list of features and their feature.cmake files.
macro(house_add_features)
    set(HOUSE_FEATURES "")
    include("${HOUSE_FEATURES_DIR}/features.cmake")
    foreach(feature IN LISTS HOUSE_FEATURES)
        if(NOT EXISTS "${HOUSE_FEATURES_DIR}/${feature}/feature.cmake")
            message(FATAL_ERROR "src/features/features.cmake lists '${feature}', which has no feature.cmake")
        endif()
        include("${HOUSE_FEATURES_DIR}/${feature}/feature.cmake")
    endforeach()
    get_property(declared GLOBAL PROPERTY HOUSE_FEATURE_NAMES)
    if(NOT "${declared}" STREQUAL "${HOUSE_FEATURES}")
        message(FATAL_ERROR "each listed feature must declare itself once with its folder's name: "
                            "listed '${HOUSE_FEATURES}', declared '${declared}'")
    endif()
endmacro()

# house_link_features(<target> cli|panel|engine ALL|LIGHT)
function(house_link_features target kind selection)
    if(kind STREQUAL "cli")
        set(function_name register_feature_commands)
        set(suffix commands)
        set(context_type "CliContext")
        set(context_header "cli/cli_context.hpp")
        set(name_space "house::cli")
    elseif(kind STREQUAL "panel")
        set(function_name register_feature_panels)
        set(suffix panels)
        set(context_type "GuiContext")
        set(context_header "gui/gui_context.hpp")
        set(name_space "house::gui")
    elseif(kind STREQUAL "engine")
        set(function_name register_feature_extensions)
        set(suffix extensions)
        set(context_type "Registries")
        set(context_header "core/registry/registry.hpp")
        set(name_space "house::core")
    else()
        message(FATAL_ERROR "house_link_features: kind must be cli, panel or engine, not '${kind}'")
    endif()
    if(NOT selection MATCHES "^(ALL|LIGHT)$")
        message(FATAL_ERROR "house_link_features: selection must be ALL or LIGHT, not '${selection}'")
    endif()

    get_property(features GLOBAL PROPERTY HOUSE_FEATURE_NAMES)
    set(declarations "")
    set(calls "")
    set(chosen "")
    foreach(feature IN LISTS features)
        get_property(light GLOBAL PROPERTY HOUSE_FEATURE_${feature}_LIGHT)
        if((selection STREQUAL "LIGHT") AND (NOT light))
            continue()
        endif()
        list(APPEND chosen ${feature})
        get_property(library GLOBAL PROPERTY HOUSE_FEATURE_${feature}_LIBRARY)
        if(library)
            target_link_libraries(${target} PRIVATE ${library})
        endif()
        get_property(sources GLOBAL PROPERTY HOUSE_FEATURE_${feature}_${kind})
        if(sources)
            # For `engine` the property is only a flag: the function is in the feature's library.
            if(NOT kind STREQUAL "engine")
                target_sources(${target} PRIVATE ${sources})
            endif()
            string(APPEND declarations
                "[[nodiscard]] takt::Status register_${feature}_${suffix}(${context_type}& context) noexcept;\n")
            string(APPEND calls
                "    if (takt::is_ok(status)) {\n        status = register_${feature}_${suffix}(context);\n    }\n")
        endif()
    endforeach()

    if(calls)
        set(body "    takt::Status status{takt::Status::kOk};\n${calls}    return status;\n")
    else()
        set(body "    static_cast<void>(context);\n    return takt::Status::kOk;\n")
    endif()
    set(output "${CMAKE_CURRENT_BINARY_DIR}/generated/${target}/feature_${suffix}.cpp")
    file(CONFIGURE OUTPUT "${output}" CONTENT [=[
// Generated by cmake/Features.cmake for @target@ (@kind@, @selection@): do not edit.
#include "@context_header@"

namespace @name_space@ {

@declarations@
takt::Status @function_name@(@context_type@& context) noexcept {
@body@}

}  // namespace @name_space@
]=] @ONLY)
    target_sources(${target} PRIVATE "${output}")
    if(NOT kind STREQUAL "engine")
        set_property(TARGET ${target} PROPERTY HOUSE_FEATURES "${chosen}")
    endif()
endfunction()
