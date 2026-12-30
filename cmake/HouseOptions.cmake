# Build options of Housewerk. Presets (CMakePresets.json) set them; the defaults build what a developer needs.

# The window needs GLFW and OpenGL: AUTO builds it where they are found, ON insists, OFF leaves it out (servers).
set(HOUSE_BUILD_GUI AUTO CACHE STRING "Build housewerk-gui: AUTO, ON or OFF")
set_property(CACHE HOUSE_BUILD_GUI PROPERTY STRINGS AUTO ON OFF)

option(HOUSE_BUILD_LIGHT "Build housewerk-light, the CLI with the core features for old systems" ON)
option(HOUSE_LIGHT_STATIC "Link housewerk-light statically (for musl; see CMakeLists.txt)" OFF)
# One `housewerk` file that needs no shared library (the `static` preset, built against musl): without the window and
# without the update check, which would bring libcurl and a TLS library.
option(HOUSE_STATIC "Link housewerk statically (for musl; see CMakeLists.txt)" OFF)
# The `housewerk` that `cmake --install` (and so cpack) puts in bin/: empty for the one built here, or a prebuilt one,
# the static musl `housewerk` of the `static` preset, which the release's .deb, .rpm and tarball carry (docs/ARCHITECTURE.md,
# "Making a release"). It must be this version's `housewerk` and static; configuring checks both. The man page, the
# completions and everything else still come from this build.
set(HOUSE_PACKAGE_PROGRAM "" CACHE FILEPATH "A prebuilt static housewerk to install instead of the one built here")
option(HOUSE_BUILD_TESTS "Build the tests" ${PROJECT_IS_TOP_LEVEL})
# Distribution packages turn the update check off: their package manager updates Housewerk.
option(HOUSE_UPDATE_CHECK "Build the opt-in update check (needs libcurl through takt::net)" ON)
option(HOUSE_WARNINGS_AS_ERRORS "Treat warnings as errors" ${PROJECT_IS_TOP_LEVEL})
# `housewerk tui`, bordwerk's terminal UI (external/bordwerk). Never in housewerk-light, whatever this says.
option(HOUSE_BUILD_TUI "Build the terminal UI (housewerk tui) into housewerk" ON)
option(HOUSE_ENABLE_CLANG_TIDY "Run clang-tidy on Housewerk's own sources during the build" OFF)
