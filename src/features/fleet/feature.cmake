# Several servers at a glance (docs/FEATURES.md, 9, item 8): `housewerk fleet` runs `housewerk summary --json` on each
# over ssh (keys or the agent only; `sudo -n` with --sudo), several at once, and adds the answers up; a TUI form and
# the Fleet panel (its FleetJob thread loads the recent servers, reads hosts files and runs ssh). It only reads,
# there and here. Not in housewerk-light (which still answers as a server: `summary` is one of the command line's own
# commands).
house_feature(NAME fleet
    SOURCES       fleet.cpp fleet_format.cpp fleet_job.cpp
    CLI_SOURCES   fleet_cli.cpp
    PANEL_SOURCES fleet_panel.cpp)
