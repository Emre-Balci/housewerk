# Memory (docs/FEATURES.md, 6): the status and freeing up. Not in housewerk-light (cgroup v2, PSI).
house_feature(NAME memory
    SOURCES       memory.cpp memory_format.cpp memory_job.cpp
    CLI_SOURCES   memory_cli.cpp
    PANEL_SOURCES memory_panel.cpp)
