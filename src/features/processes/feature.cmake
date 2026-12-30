# The process check (docs/FEATURES.md, 7): two snapshots of /proc and the TCP table, the rules over them, the command
# `housewerk check-processes` and the Processes panel with End process. Not in housewerk-light.
house_feature(NAME processes
    SOURCES       sample.cpp packages.cpp rules.cpp processes_format.cpp end_process.cpp processes_job.cpp
                  processes_watch.cpp processes_watch_job.cpp
    CLI_SOURCES   processes_cli.cpp
    PANEL_SOURCES processes_panel.cpp)
