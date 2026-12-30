# Fails when PROGRAM loads a GUI library at run time (GLFW, OpenGL, X11, Wayland). The configure-time check
# (cmake/CheckLinks.cmake) follows CMake's targets; this one sees what the dynamic loader really loads. Usage:
#   cmake -DPROGRAM=<path> -P expect_no_gui_libraries.cmake
if(NOT DEFINED PROGRAM)
    message(FATAL_ERROR "expect_no_gui_libraries.cmake needs -DPROGRAM=<path>")
endif()
find_program(LDD ldd)
if(NOT LDD)
    message(STATUS "no ldd here: nothing to check")
    return()
endif()
execute_process(COMMAND "${LDD}" "${PROGRAM}" RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
# A static program has no dependencies for ldd to list (it says so on stderr and may exit non-zero).
if(out MATCHES "lib(glfw|GL|GLX|EGL|OpenGL|X11|xcb|wayland-)[^ ]*\\.so")
    message(FATAL_ERROR "${PROGRAM} loads a GUI library:\n${out}")
endif()
message(STATUS "${PROGRAM} loads no GUI library")
