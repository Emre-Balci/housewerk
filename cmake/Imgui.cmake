# Dear ImGui (external/imgui, a -docking release tag) with its GLFW and OpenGL 3 backends, for housewerk-gui only.
#
# Sets HOUSE_GUI_ENABLED and, when it is on, defines the static library `imgui`. ImGui is third-party code: it is
# built without Housewerk's compiler policy (takt::options) and without clang-tidy, and its headers are SYSTEM
# headers, so Housewerk's warnings apply to Housewerk's code only. GLFW and OpenGL come from the system (GLFW 3.3 is in
# Ubuntu 20.04 and RHEL 8's EPEL).

set(HOUSE_GUI_ENABLED OFF)
if(NOT HOUSE_BUILD_GUI STREQUAL "OFF")
    if(HOUSE_BUILD_GUI STREQUAL "ON")
        find_package(glfw3 3.3 CONFIG REQUIRED)
        find_package(OpenGL REQUIRED)
    else()
        find_package(glfw3 3.3 CONFIG QUIET)
        find_package(OpenGL QUIET)
    endif()
    if(glfw3_FOUND AND TARGET OpenGL::GL)
        set(HOUSE_GUI_ENABLED ON)
    endif()
endif()
message(STATUS "housewerk-gui (GLFW ${glfw3_VERSION}, OpenGL): ${HOUSE_GUI_ENABLED}")

if(HOUSE_GUI_ENABLED)
    set(imgui_dir "${CMAKE_CURRENT_SOURCE_DIR}/external/imgui")
    if(NOT EXISTS "${imgui_dir}/imgui.h")
        message(FATAL_ERROR "external/imgui is empty: run `git submodule update --init`")
    endif()
    # imgui_demo.cpp is left out: the demo window is a developer's reference, not part of Housewerk.
    add_library(imgui STATIC
        "${imgui_dir}/imgui.cpp"
        "${imgui_dir}/imgui_draw.cpp"
        "${imgui_dir}/imgui_tables.cpp"
        "${imgui_dir}/imgui_widgets.cpp"
        "${imgui_dir}/backends/imgui_impl_glfw.cpp"
        "${imgui_dir}/backends/imgui_impl_opengl3.cpp")
    target_include_directories(imgui SYSTEM PUBLIC "${imgui_dir}" "${imgui_dir}/backends")
    # No functions ImGui has marked obsolete, so an ImGui update that removes them cannot break Housewerk silently.
    target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
    target_link_libraries(imgui PUBLIC glfw OpenGL::GL ${CMAKE_DL_LIBS})
    set_target_properties(imgui PROPERTIES CXX_CLANG_TIDY "" POSITION_INDEPENDENT_CODE ON)
endif()
