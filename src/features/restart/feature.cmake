# What needs a restart after upgrades (docs/FEATURES.md, 9, item 5): `housewerk check-restart` (with --json and
# --nagios) and the Restarts panel. It only reads /proc, the kernel module folders and /run; also in housewerk-light,
# where old systems (cgroup v1, no systemd) get the programs and the reboot check.
house_feature(NAME restart LIGHT
    SOURCES       restart.cpp restart_format.cpp restart_job.cpp
    CLI_SOURCES   restart_cli.cpp
    PANEL_SOURCES restart_panel.cpp)
