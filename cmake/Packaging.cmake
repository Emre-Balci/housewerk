# CPack: the .deb and .rpm packages of Housewerk (`cpack` in a build directory, after `cmake --build`).
#
# Two packages, from the install components of CMakeLists.txt: `housewerk` (component "cli": the command line, the polkit
# policy, the license, the man page and completions once they exist) and `housewerk-gui` (component "gui": the window,
# its .desktop file and icon), which depends on `housewerk`. A headless build (no GUI libraries) makes only `housewerk`.
# `housewerk-light` is not packaged: it is the static binary for old systems, shipped as a tarball (packaging/tarball).
#
# The release's packages carry the static musl `housewerk` (the `static` preset), not the one this build makes: configure
# with -DHOUSE_PACKAGE_PROGRAM=<that file> (cmake/PackageProgram.cmake checks it). Its package then needs no library,
# so it installs on any distribution of the supported generation; `housewerk-gui` stays dynamic.
#
# Library dependencies come from the generators (dpkg-shlibdeps for .deb, rpm's automatic requires for .rpm), not from
# a list kept by hand. Nothing here enables or starts a service: the package has no maintainer scripts.
#
# Distribution packages are built with -DHOUSE_UPDATE_CHECK=OFF: the package manager updates Housewerk (this option
# compiles out the opt-in update check). cpack does not rebuild, so this file only warns when the
# build directory was configured with the check on.

if(HOUSE_UPDATE_CHECK)
    message(STATUS "Packaging: HOUSE_UPDATE_CHECK is ON; configure with -DHOUSE_UPDATE_CHECK=OFF for "
                   "distribution packages")
endif()

set(CPACK_PACKAGE_NAME "housewerk")
set(CPACK_PACKAGE_VENDOR "Emre BALCI")
set(CPACK_PACKAGE_CONTACT "Emre BALCI <30375986+Emre-Balci@users.noreply.github.com>")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Finds what fills a Linux machine's disks and cleans what you tick")
set(CPACK_PACKAGE_DESCRIPTION
    "Housewerk finds what fills the local file systems of a Linux machine and cleans what you tick: caches, \
leftovers, logs, packages, container images and stale build output. It also explores disk space, frees memory, \
checks processes and schedules cleans.")
set(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/Emre-Balci/housewerk")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_STRIP_FILES ON)
set(CPACK_SOURCE_GENERATOR "")

set(CPACK_GENERATOR "DEB;RPM")
set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)

set(CPACK_COMPONENTS_ALL cli)
if(HOUSE_GUI_ENABLED)
    list(APPEND CPACK_COMPONENTS_ALL gui)
endif()

set(CPACK_COMPONENT_CLI_DISPLAY_NAME "Housewerk command line")
set(CPACK_COMPONENT_CLI_DESCRIPTION "The housewerk command: scan, plan and clean from a terminal, over ssh.")
set(CPACK_COMPONENT_GUI_DISPLAY_NAME "Housewerk window")
set(CPACK_COMPONENT_GUI_DESCRIPTION "The housewerk-gui window, with its menu entry and icon.")
set(CPACK_COMPONENT_GUI_DEPENDS cli)

# .deb
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_ENABLE_COMPONENT_DEPENDS ON)
set(CPACK_DEBIAN_CLI_PACKAGE_NAME "housewerk")
set(CPACK_DEBIAN_GUI_PACKAGE_NAME "housewerk-gui")
set(CPACK_DEBIAN_CLI_PACKAGE_SUGGESTS "policykit-1")
set(CPACK_DEBIAN_GUI_PACKAGE_RECOMMENDS "policykit-1")

# .rpm
set(CPACK_RPM_COMPONENT_INSTALL ON)
set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
set(CPACK_RPM_PACKAGE_LICENSE "MIT")
set(CPACK_RPM_PACKAGE_GROUP "Applications/System")
set(CPACK_RPM_PACKAGE_AUTOREQ ON)
set(CPACK_RPM_CLI_PACKAGE_NAME "housewerk")
set(CPACK_RPM_GUI_PACKAGE_REQUIRES "housewerk = ${PROJECT_VERSION}")
# No /usr/lib/.build-id links: they clutter the file list and the build ids are not needed here.
set(CPACK_RPM_SPEC_MORE_DEFINE "%define _build_id_links none")
set(CPACK_RPM_GUI_PACKAGE_NAME "housewerk-gui")
set(CPACK_RPM_PACKAGE_RELEASE_DIST ON)
# Directories the file system and other packages own: the package must not claim them.
set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
    "/usr/share/polkit-1" "/usr/share/polkit-1/actions" "/usr/share/applications" "/usr/share/icons"
    "/usr/share/icons/hicolor" "/usr/share/icons/hicolor/scalable" "/usr/share/icons/hicolor/scalable/apps"
    "/usr/share/bash-completion" "/usr/share/bash-completion/completions" "/usr/share/zsh"
    "/usr/share/zsh/vendor-completions" "/usr/share/fish" "/usr/share/fish/vendor_completions.d"
    "/usr/share/man" "/usr/share/man/man1" "/usr/share/doc")

include(CPack)
