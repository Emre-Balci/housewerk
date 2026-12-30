# house_check_no_gui_links(<target>...)
#
# Fails the configuration when a target depends, directly or through the libraries it links, on ImGui, GLFW or OpenGL.
# The command lines must run on servers without a display or GUI libraries (AGENTS.md, "Layout"); a feature library that
# links the GUI by mistake would break that silently, because the build machine has the libraries.

set(kHouseGuiLibraries "^(imgui|glfw|glfw3|OpenGL::.*|GL|GLU|X11|Xrandr|Xi|Xcursor|Xinerama|wayland-.*)$")

# Appends to the variable named by `out` the libraries `target` links, followed through targets, at most `depth` deep.
function(house_collect_links target depth out)
    set(found ${${out}})
    if(depth GREATER 0)
        get_target_property(direct ${target} LINK_LIBRARIES)
        get_target_property(interface ${target} INTERFACE_LINK_LIBRARIES)
        foreach(library IN LISTS direct interface)
            # Generator expressions such as $<LINK_ONLY:x> wrap a library: unwrap the simple ones.
            string(REGEX REPLACE "^\\$<LINK_ONLY:(.+)>$" "\\1" library "${library}")
            if((NOT library) OR (library MATCHES "NOTFOUND$") OR (library IN_LIST found))
                continue()
            endif()
            list(APPEND found "${library}")
            if(TARGET "${library}")
                math(EXPR next "${depth} - 1")
                house_collect_links("${library}" ${next} found)
            endif()
        endforeach()
    endif()
    set(${out} ${found} PARENT_SCOPE)
endfunction()

function(house_check_no_gui_links)
    foreach(target IN LISTS ARGN)
        if(NOT TARGET ${target})
            continue()
        endif()
        set(links "")
        # Deep enough for every chain Housewerk builds (front end, feature, core, platform, taktwerk, system).
        house_collect_links(${target} 16 links)
        foreach(library IN LISTS links)
            get_filename_component(name "${library}" NAME_WE)
            string(REGEX REPLACE "^lib" "" name "${name}")
            if((library MATCHES "${kHouseGuiLibraries}") OR (name MATCHES "${kHouseGuiLibraries}"))
                message(FATAL_ERROR "${target} links ${library}: only housewerk-gui may depend on ImGui, GLFW or OpenGL")
            endif()
        endforeach()
    endforeach()
endfunction()
