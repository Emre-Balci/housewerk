# The opt-in update check (docs/FEATURES.md, 5): `housewerk update-check`, and in the window a setting and a weekly
# background check. Not in housewerk-light.
#
# HOUSE_UPDATE_CHECK decides whether any network code exists. ON and libcurl found (takt::net): update_online.cpp
# asks GitHub through takt::net and the window gets its panel. Otherwise (distribution packages, a machine without
# libcurl): update_offline.cpp, which only says that the package manager updates Housewerk, and no panel.
if(HOUSE_UPDATE_CHECK AND TARGET takt::net)
    set(HOUSE_UPDATE_CHECK_BUILT ON)
    house_feature(NAME update
        SOURCES       update.cpp update_job.cpp update_online.cpp
        CLI_SOURCES   update_cli.cpp
        PANEL_SOURCES update_panel.cpp
        LINKS         takt::net)
else()
    set(HOUSE_UPDATE_CHECK_BUILT OFF)
    if(HOUSE_UPDATE_CHECK)
        message(STATUS "update check: libcurl was not found (takt::net is off), so it is left out")
    endif()
    house_feature(NAME update
        SOURCES     update.cpp update_job.cpp update_offline.cpp
        CLI_SOURCES update_cli.cpp)
endif()
