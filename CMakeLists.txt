cmake_minimum_required(VERSION 3.21)

# The version has one source, the VERSION file; the generated header and `housewerk version` take it from here.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" HOUSE_VERSION LIMIT_COUNT 1)

project(housewerk
    VERSION ${HOUSE_VERSION}
    DESCRIPTION "Finds what fills a Linux machine's disks and cleans what you tick"
    LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "Housewerk runs on Linux only")
endif()

# The merge gate in the submodule hemmwerk builds the engine with its own frozen flags. It turns this on itself
# (gate/gate.toml); no other build needs the submodule.
option(HOUSE_HEMMWERK "Build with the frozen flags of the merge gate, for its checks" OFF)

if(NOT HOUSE_HEMMWERK)  # the frozen flags contain -std=c++17
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT HOUSE_HEMMWERK AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(HouseOptions)

# The options that every target links: taktwerk's compiler policy, or the flags of the merge gate.
set(HOUSE_OPTIONS takt::options)
set(HOUSE_TEST_OPTIONS takt::options)
if(HOUSE_HEMMWERK)
    include(HouseHemmwerk)
endif()

if(HOUSE_STATIC OR HOUSE_LIGHT_STATIC)
    # A static program is only self-contained with musl: with glibc it still loads NSS modules (users, groups) at run
    # time. Refuse glibc here rather than produce a file that looks static and is not.
    include(CheckCXXSourceCompiles)
    check_cxx_source_compiles("#include <cstddef>\n#ifdef __GLIBC__\n#error glibc\n#endif\nint main() { return 0; }"
                              HOUSE_LIBC_NOT_GLIBC)
    if(NOT HOUSE_LIBC_NOT_GLIBC)
        message(FATAL_ERROR "HOUSE_STATIC and HOUSE_LIGHT_STATIC need a musl toolchain (Alpine): a static program "
                "linked against glibc still loads its NSS modules at run time. Build in an Alpine container.")
    endif()
endif()
if(HOUSE_STATIC AND HOUSE_UPDATE_CHECK)
    message(FATAL_ERROR "HOUSE_STATIC needs HOUSE_UPDATE_CHECK=OFF: the static housewerk has no network code (the "
            "`static` preset sets both)")
endif()

# --- taktwerk: the foundation library (git submodule) ------------------------------------------------
# Only its libraries. Its compiler policy (takt::options) applies to Housewerk's own targets, with warnings as errors when
# Housewerk asks for them. The HTTPS client is built where libcurl exists; only the update check uses it, and never the
# light build. A parent project that already added taktwerk shares it: adding it twice would define its targets twice.
if(TARGET takt::base)
    message(STATUS "housewerk: using the taktwerk that ${CMAKE_PROJECT_NAME} already added")
else()
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/taktwerk/CMakeLists.txt")
        message(FATAL_ERROR "external/taktwerk is empty: run `git submodule update --init`")
    endif()
    # Normal variables: they configure taktwerk without being written to the cache (CMP0077, CMP0126).
    set(TAKT_BUILD_TESTS OFF)
    set(TAKT_BUILD_EXAMPLES OFF)
    set(TAKT_BUILD_FUZZERS OFF)
    set(TAKT_INSTALL OFF)
    set(TAKT_WARNINGS_AS_ERRORS ${HOUSE_WARNINGS_AS_ERRORS})
    if(HOUSE_UPDATE_CHECK)
        set(TAKT_BUILD_NET AUTO)
    else()
        set(TAKT_BUILD_NET OFF)
    endif()
    if(HOUSE_HEMMWERK)
        house_add_taktwerk_for_gate()
    else()
        add_subdirectory(external/taktwerk EXCLUDE_FROM_ALL)
    endif()
endif()
# Where that taktwerk is: the tests use its harness.
get_target_property(HOUSE_TAKT_DIR takt::base SOURCE_DIR)

# --- letterwerk and bordwerk: the terminal UI (git submodules) ----------------------------------------
# bordwerk is the library of `housewerk tui`; it draws its banners with letterwerk. Both use the taktwerk above, so the
# submodules inside them stay empty, except letterwerk's external/stb. Only `housewerk` (and the generator of its man
# page) link them. A parent project that already added one of them shares it.
if(HOUSE_BUILD_TUI AND NOT TARGET letter::core)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/letterwerk/external/stb/stb_image.h")
        message(FATAL_ERROR "external/letterwerk or its external/stb is empty: run `git submodule update --init` and "
                "`git -C external/letterwerk submodule update --init external/stb`, or configure with "
                "-DHOUSE_BUILD_TUI=OFF")
    endif()
    set(LETTER_BUILD_CLI OFF)
    set(LETTER_BUILD_TESTS OFF)
    set(LETTER_BUILD_GUI OFF)
    set(LETTER_ENABLE_CLANG_TIDY OFF)
    set(LETTER_WARNINGS_AS_ERRORS OFF)
    add_subdirectory(external/letterwerk EXCLUDE_FROM_ALL)
    # takt::options may make warnings errors for the code here; a newer compiler's warning in letterwerk must not stop it.
    get_target_property(house_letter_core letter::core ALIASED_TARGET)
    target_compile_options(${house_letter_core} PRIVATE -Wno-error)
endif()
if(HOUSE_BUILD_TUI AND NOT TARGET bord::bord)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/bordwerk/CMakeLists.txt")
        message(FATAL_ERROR "external/bordwerk is empty: run `git submodule update --init`, or configure with "
                "-DHOUSE_BUILD_TUI=OFF")
    endif()
    set(BORD_BUILD_DEMO OFF)
    set(BORD_BUILD_TESTS OFF)
    set(BORD_ENABLE_CLANG_TIDY OFF)
    set(BORD_WARNINGS_AS_ERRORS OFF)
    add_subdirectory(external/bordwerk EXCLUDE_FROM_ALL)
endif()

# clang-tidy for Housewerk's own code only: taktwerk is checked in its own repository, and third-party code is not ours
# to fix. Set after taktwerk is added, so it does not reach taktwerk's targets.
if(HOUSE_ENABLE_CLANG_TIDY)
    find_program(HOUSE_CLANG_TIDY_EXE NAMES clang-tidy clang-tidy-18 REQUIRED)
    set(CMAKE_CXX_CLANG_TIDY ${HOUSE_CLANG_TIDY_EXE})
endif()

# Housewerk's compiler policy: taktwerk's, plus what every Housewerk target shares.
add_library(house_options INTERFACE)
target_link_libraries(house_options INTERFACE ${HOUSE_OPTIONS})

configure_file(cmake/version.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/generated/include/house/version.hpp" @ONLY)

include(Features)

# platform: Linux facts and system calls. Includes nothing of Housewerk (AGENTS.md, "Layout").
add_library(house_platform STATIC
    src/platform/child_process.cpp
    src/platform/environment.cpp
    src/platform/fs_delete.cpp
    src/platform/fs_birth.cpp
    src/platform/fs_compare.cpp
    src/platform/fs_head.cpp
    src/platform/fs_list.cpp
    src/platform/fs_tree.cpp
    src/platform/fs_walk.cpp
    src/platform/glob.cpp
    src/platform/interactive.cpp
    src/platform/kernel_files.cpp
    src/platform/mounts.cpp
    src/platform/net_files.cpp
    src/platform/output.cpp
    src/platform/paths.cpp
    src/platform/proc.cpp
    src/platform/process_files.cpp
    src/platform/process_handle.cpp
    src/platform/random.cpp
    src/platform/raw_terminal.cpp
    src/platform/sock_diag.cpp
    src/platform/spawn.cpp
    src/platform/text_file.cpp
    src/platform/trash.cpp
    src/platform/trusted_file.cpp
    src/platform/users.cpp)
target_include_directories(house_platform PUBLIC src)
target_link_libraries(house_platform PUBLIC takt::base PRIVATE house_options)

# core: the model, the registries and the engine.
add_library(house_core STATIC
    src/core/app_info.cpp
    src/core/catalog/catalog.cpp
    src/core/catalog/item_json.cpp
    src/core/clock.cpp
    src/core/columns.cpp
    src/core/engine/cleaner.cpp
    src/core/engine/planner.cpp
    src/core/engine/running.cpp
    src/core/engine/scan.cpp
    src/core/engine/session.cpp
    src/core/engine/snapshot.cpp
    src/core/format.cpp
    src/core/text.cpp
    src/core/guards/exclusions.cpp
    src/core/guards/guards.cpp
    src/core/guards/path_match.cpp
    src/core/guards/policy.cpp
    src/core/handlers/builtin.cpp
    src/core/handlers/command_json_probe.cpp
    src/core/handlers/config_edit_action.cpp
    src/core/handlers/delete_action.cpp
    src/core/handlers/resolve.cpp
    src/core/handlers/run_action.cpp
    src/core/handlers/size_probe.cpp
    src/core/handlers/trash_handlers.cpp
    src/core/json_text.cpp
    src/core/summary.cpp
    src/core/model/item.cpp
    src/core/model/item_builder.cpp
    src/core/model/item_paths.cpp
    src/core/model/names.cpp
    src/core/registry/handlers.cpp
    src/core/store/atomic_file.cpp
    src/core/store/history.cpp
    src/core/store/jsonc.cpp
    src/core/store/locations.cpp
    src/core/store/log.cpp
    src/core/store/servers.cpp
    src/core/store/settings.cpp)
target_include_directories(house_core PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/generated/include")
target_link_libraries(house_core PUBLIC house_platform takt::takt PRIVATE house_options)

if(HOUSE_HEMMWERK)
    # The gate checks the engine: the code that decides what is deleted, and deletes it. The catalog, the features and the
    # front ends are built and tested by the CI workflow only.
    add_custom_target(product DEPENDS house_platform house_core)
    enable_testing()
    add_subdirectory(tests)
    if(RT_BUILD_FUZZERS)
        add_subdirectory(fuzz)
    endif()
    return()
endif()

# catalog: the item providers, and the built-in items of data/catalog embedded into the binary.
include(EmbedCatalog)
add_library(house_catalog STATIC
    src/catalog/catalog_providers.cpp
    src/catalog/conda.cpp
    src/catalog/containers.cpp
    src/catalog/data_providers.cpp
    src/catalog/editors.cpp
    src/catalog/hidden.cpp
    src/catalog/packages.cpp
    src/catalog/personal.cpp
    src/catalog/projects.cpp
    src/catalog/system_packages.cpp
    src/catalog/tagged_caches.cpp
    src/catalog/versions.cpp)
house_embed_catalog(house_catalog)
target_link_libraries(house_catalog PUBLIC house_core PRIVATE house_options)

# Features: one static library each, declared in src/features/<name>/feature.cmake (docs/ARCHITECTURE.md, 4.5).
house_add_features()

# server: the JSON protocol, its codecs, and the per-user worker (ARCHITECTURE.md 4.7, 6.3).
add_library(house_server STATIC
    src/server/codec.cpp
    src/server/client.cpp
    src/server/engine_setup.cpp
    src/server/json_parts.cpp
    src/server/serve.cpp
    src/server/shapes.cpp
    src/server/worker.cpp)
target_link_libraries(house_server PUBLIC house_catalog house_core PRIVATE house_options)

# The command line, in two builds of the same sources: `housewerk` with every feature, and `housewerk-light` with the
# features marked LIGHT, for old systems (AGENTS.md, "Supported systems").
set(HOUSE_CLI_SOURCES
    src/cli/all_commands.cpp
    src/cli/cancel.cpp
    src/cli/clean_command.cpp
    src/cli/custom_items_command.cpp
    src/cli/elevate.cpp
    src/cli/engine_run.cpp
    src/cli/engine_setup.cpp
    src/cli/exclusions_command.cpp
    src/cli/exit_codes.cpp
    src/cli/file_edit.cpp
    src/cli/format.cpp
    src/cli/history_command.cpp
    src/cli/history_render.cpp
    src/cli/interactive_command.cpp
    src/cli/interactive_state.cpp
    src/cli/live_screen.cpp
    src/cli/main.cpp
    src/cli/path_argument.cpp
    src/cli/prompt.cpp
    src/cli/render.cpp
    src/cli/scan_command.cpp
    src/cli/selection.cpp
    src/cli/serve_command.cpp
    src/cli/store_commands.cpp
    src/cli/store_support.cpp
    src/cli/summary_command.cpp
    src/cli/worker_command.cpp)

# The terminal UI's files: only in `housewerk` and its man page generator, never in housewerk-light.
set(HOUSE_TUI_SOURCES src/cli/tui_command.cpp src/cli/tui_host.cpp src/cli/tui_run.cpp)
function(house_add_tui target)
    if(HOUSE_BUILD_TUI)
        target_sources(${target} PRIVATE ${HOUSE_TUI_SOURCES})
        target_compile_definitions(${target} PRIVATE HOUSE_TUI=1)
        target_link_libraries(${target} PRIVATE bord::bord)
    else()
        target_compile_definitions(${target} PRIVATE HOUSE_TUI=0)
    endif()
endfunction()

add_executable(housewerk ${HOUSE_CLI_SOURCES})
house_link_features(housewerk cli ALL)
house_link_features(housewerk engine ALL)
target_compile_definitions(housewerk PRIVATE HOUSE_PROGRAM_NAME="housewerk" HOUSE_LIGHT=0)
target_link_libraries(housewerk PRIVATE house_server house_catalog house_core house_options)
house_add_tui(housewerk)
if(HOUSE_STATIC)
    # One file with the C and C++ runtimes inside: it runs on any Linux 4.18+ whatever its libc (checked musl above).
    target_link_options(housewerk PRIVATE -static)
endif()

if(HOUSE_BUILD_LIGHT)
    add_executable(housewerk-light ${HOUSE_CLI_SOURCES})
    house_link_features(housewerk-light cli LIGHT)
    house_link_features(housewerk-light engine LIGHT)
    target_compile_definitions(housewerk-light PRIVATE HOUSE_PROGRAM_NAME="housewerk-light" HOUSE_LIGHT=1 HOUSE_TUI=0)
    target_link_libraries(housewerk-light PRIVATE house_server house_catalog house_core house_options)
    if(HOUSE_LIGHT_STATIC)
        # One file that runs on any Linux 3.10+ whatever its libc: meant for musl (the CI's Alpine job). With glibc,
        # a static program still loads NSS modules at run time, so the result would not be self-contained.
        target_link_options(housewerk-light PRIVATE -static)
    endif()
endif()

# housewerk-docgen: writes the man page and the shell completions from the command registry (the commands of `housewerk`
# itself, registered by the same function). It is a build tool: built with everything else, run by the build, never
# installed. It runs no command and touches nothing but its output folder.
set(HOUSE_DOC_SOURCES src/cli/doc_render.cpp src/cli/usage_options.cpp)
set(HOUSE_DOCGEN_SOURCES ${HOUSE_CLI_SOURCES})
list(REMOVE_ITEM HOUSE_DOCGEN_SOURCES src/cli/main.cpp)
add_executable(housewerk-docgen ${HOUSE_DOCGEN_SOURCES} ${HOUSE_DOC_SOURCES} src/cli/docgen.cpp)
house_link_features(housewerk-docgen cli ALL)
house_link_features(housewerk-docgen engine ALL)
target_link_libraries(housewerk-docgen PRIVATE house_server house_catalog house_core house_options)
house_add_tui(housewerk-docgen)

# The generated files, in the build tree (the install rules below take them from there). A cross build cannot run the
# generator, so it ships none.
set(HOUSE_DOC_DIR "${CMAKE_CURRENT_BINARY_DIR}/docs")
set(HOUSE_DOC_FILES
    "${HOUSE_DOC_DIR}/housewerk.1" "${HOUSE_DOC_DIR}/housewerk.bash" "${HOUSE_DOC_DIR}/_housewerk"
    "${HOUSE_DOC_DIR}/housewerk.fish")
if(CMAKE_CROSSCOMPILING)
    message(STATUS "Cross build: the man page and the completions are not generated")
else()
    add_custom_command(
        OUTPUT ${HOUSE_DOC_FILES}
        COMMAND ${CMAKE_COMMAND} -E make_directory "${HOUSE_DOC_DIR}"
        COMMAND housewerk-docgen "${HOUSE_DOC_DIR}"
        DEPENDS housewerk-docgen
        COMMENT "Generating the man page and the shell completions"
        VERBATIM)
    add_custom_target(housewerk-docs ALL DEPENDS ${HOUSE_DOC_FILES})
endif()

# The window: only where GLFW and OpenGL are found (HOUSE_BUILD_GUI). Nothing else links ImGui, GLFW or OpenGL.
include(Imgui)
if(HOUSE_GUI_ENABLED)
    add_executable(housewerk-gui
        src/gui/app_state.cpp
        src/gui/clean_view.cpp
        src/gui/cleaner_panel.cpp
        src/gui/cleaner_view.cpp
        src/gui/engine_menu.cpp
        src/gui/in_process_backend.cpp
        src/gui/main.cpp
        src/gui/plan_panel.cpp
        src/gui/process_backend.cpp
        src/gui/remote_hosts.cpp
        src/gui/settings_panel.cpp
        src/gui/settings_store.cpp
        src/gui/settings_view.cpp
        src/gui/switching_backend.cpp
        src/gui/text_editor_window.cpp)
    house_link_features(housewerk-gui panel ALL)
    house_link_features(housewerk-gui engine ALL)
    target_link_libraries(housewerk-gui PRIVATE house_server house_catalog house_core imgui house_options)
endif()

# Only the window may depend on ImGui, GLFW or OpenGL, even through a feature's library (AGENTS.md, "Layout").
include(CheckLinks)
house_check_no_gui_links(housewerk housewerk-light)

if(HOUSE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# Install paths follow GNUInstallDirs. Components: "cli" (the engine and everything a server needs) and "gui" (the
# window); cmake/Packaging.cmake turns them into the .deb/.rpm packages.
include(GNUInstallDirs)
include(PackageProgram)
if(HOUSE_PACKAGE_PROGRAM)
    house_check_package_program("${HOUSE_PACKAGE_PROGRAM}")
    install(PROGRAMS "${HOUSE_PACKAGE_PROGRAM}" DESTINATION ${CMAKE_INSTALL_BINDIR} RENAME housewerk COMPONENT cli)
else()
    install(TARGETS housewerk RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT cli)
endif()
if(HOUSE_BUILD_LIGHT)
    install(TARGETS housewerk-light RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT light EXCLUDE_FROM_ALL)
endif()
# The man page and the completions are generated into the build tree (housewerk-docgen above).
if(NOT CMAKE_CROSSCOMPILING)
    install(FILES "${HOUSE_DOC_DIR}/housewerk.1" DESTINATION ${CMAKE_INSTALL_MANDIR}/man1 COMPONENT cli)
    install(FILES "${HOUSE_DOC_DIR}/housewerk.bash" DESTINATION ${CMAKE_INSTALL_DATADIR}/bash-completion/completions
            RENAME housewerk COMPONENT cli)
    install(FILES "${HOUSE_DOC_DIR}/_housewerk" DESTINATION ${CMAKE_INSTALL_DATADIR}/zsh/vendor-completions
            COMPONENT cli)
    install(FILES "${HOUSE_DOC_DIR}/housewerk.fish" DESTINATION ${CMAKE_INSTALL_DATADIR}/fish/vendor_completions.d
            COMPONENT cli)
endif()
# No systemd unit is installed: `housewerk schedule` writes its own timer and service for the schedule the user picks
# (to /etc/systemd/system as root), and a packaged unit of the same name would clash with it.
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR} COMPONENT cli)
if(HOUSE_GUI_ENABLED)
    install(TARGETS housewerk-gui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT gui)
    install(FILES data/packaging/housewerk.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications COMPONENT gui)
    install(FILES data/packaging/housewerk.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
            COMPONENT gui)
    # pkexec's description of the window's root engine (Engine > Run as administrator): it names the installed
    # `housewerk`, so it is written at install time, when the real prefix is known (a package installs under /usr).
    install(CODE "
        file(READ \"${CMAKE_CURRENT_SOURCE_DIR}/data/packaging/org.housewerk.serve.policy.in\" policy)
        string(REPLACE \"@HOUSE_INSTALLED_PROGRAM@\" \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/housewerk\"
               policy \"\${policy}\")
        set(policy_dir \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/polkit-1/actions\")
        file(MAKE_DIRECTORY \"\${policy_dir}\")
        file(WRITE \"\${policy_dir}/org.housewerk.serve.policy\" \"\${policy}\")
        file(CHMOD \"\${policy_dir}/org.housewerk.serve.policy\" PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ
             WORLD_READ)
    " COMPONENT cli)
endif()

include(Packaging)
