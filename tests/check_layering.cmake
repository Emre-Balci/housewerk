# Checks the include rules of AGENTS.md ("Layout"): which part of src/ may include which. CTest runs it as
#   cmake -DSOURCE_DIR=<repository> -P check_layering.cmake
#
#   platform        includes nothing of Housewerk
#   core            platform
#   catalog         core, platform
#   features/<n>/   logic files: core, platform, catalog, its own folder;
#                   <n>_cli.cpp may also include cli/; <n>_panel.cpp may also include gui/ and ImGui
#   server          core, platform, catalog, features (their logic headers)
#   cli             everything but gui/ and ImGui
#   gui             everything but cli/
# ImGui, GLFW and OpenGL headers only in gui/ and *_panel.cpp, so nothing else can need the GUI libraries.
# bordwerk's headers (bord/) only in cli/tui_*: the terminal UI is one command of `housewerk`, never in housewerk-light.

if(NOT DEFINED SOURCE_DIR)
    message(FATAL_ERROR "usage: cmake -DSOURCE_DIR=<repository> -P check_layering.cmake")
endif()

set(kHouseParts "platform|core|catalog|features|server|cli|gui")
set(kGuiHeaders "imgui[a-z_]*\\.h|GLFW/|GL/|backends/")

file(GLOB_RECURSE candidates "${SOURCE_DIR}/src/*.hpp" "${SOURCE_DIR}/src/*.cpp" "${SOURCE_DIR}/src/*.h")

set(violations "")
set(checked 0)
foreach(file IN LISTS candidates)
    file(RELATIVE_PATH relative "${SOURCE_DIR}/src" "${file}")
    string(REGEX MATCH "^[^/]+" part "${relative}")
    get_filename_component(name "${file}" NAME)
    math(EXPR checked "${checked} + 1")

    # What this file may include from Housewerk (a regex of top-level folders), and whether GUI headers.
    set(allowed_gui FALSE)
    if(part STREQUAL "platform")
        set(allowed "^platform$")
    elseif(part STREQUAL "core")
        set(allowed "^(platform|core)$")
    elseif(part STREQUAL "catalog")
        set(allowed "^(platform|core|catalog)$")
    elseif(part STREQUAL "features")
        set(allowed "^(platform|core|catalog|features)$")
        if(name MATCHES "_cli\\.(cpp|hpp)$")
            set(allowed "^(platform|core|catalog|features|cli)$")
        elseif(name MATCHES "_panel\\.(cpp|hpp)$")
            set(allowed "^(platform|core|catalog|features|gui)$")
            set(allowed_gui TRUE)
        endif()
    elseif(part STREQUAL "server")
        set(allowed "^(platform|core|catalog|features|server)$")
    elseif(part STREQUAL "cli")
        set(allowed "^(platform|core|catalog|features|server|cli)$")
    elseif(part STREQUAL "gui")
        set(allowed "^(platform|core|catalog|features|server|gui)$")
        set(allowed_gui TRUE)
    else()
        string(APPEND violations "\n  src/${relative}: src/${part}/ is not a known part; add it to this check")
        continue()
    endif()

    file(STRINGS "${file}" includes REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<]")
    foreach(line IN LISTS includes)
        string(REGEX MATCH "[\"<]([^\">]+)[\">]" ignored "${line}")
        set(header "${CMAKE_MATCH_1}")
        if(header MATCHES "^(${kHouseParts})/")
            string(REGEX MATCH "^[^/]+" target_part "${header}")
            if(NOT target_part MATCHES "${allowed}")
                string(APPEND violations "\n  src/${relative}: ${line}")
            endif()
            # A feature's files may include only their own feature's headers, not another feature's.
            if((part STREQUAL "features") AND (target_part STREQUAL "features"))
                string(REGEX MATCH "^features/[^/]+/" own "${relative}")
                if(NOT header MATCHES "^${own}")
                    string(APPEND violations "\n  src/${relative}: ${line} (another feature)")
                endif()
            endif()
        elseif((header MATCHES "^(${kGuiHeaders})") AND (NOT allowed_gui))
            string(APPEND violations "\n  src/${relative}: ${line} (GUI header outside gui/ and *_panel.cpp)")
        elseif((header MATCHES "^bord/") AND (NOT relative MATCHES "^cli/tui_[a-z_]+\\.(cpp|hpp)$"))
            string(APPEND violations "\n  src/${relative}: ${line} (bordwerk header outside src/cli/tui_*)")
        endif()
    endforeach()
endforeach()

if(violations)
    message(FATAL_ERROR "include rules of AGENTS.md broken:${violations}")
endif()
message(STATUS "checked ${checked} files: the include rules of AGENTS.md hold")
