# Which logs grow fastest (docs/FEATURES.md, 9, item 7): `housewerk log-growth` and its terminal UI form. It reads
# /var/log, the journal's folders and the journald and logrotate settings, and keeps its own samples file; the
# limits it advises are for the administrator to set. Not in housewerk-light.
house_feature(NAME log_growth
    SOURCES     log_growth.cpp log_limits.cpp log_growth_format.cpp
    CLI_SOURCES log_growth_cli.cpp)
