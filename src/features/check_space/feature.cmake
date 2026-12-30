# Free-space check (docs/FEATURES.md, 5 and 8): `housewerk check-space` with a threshold, a notification and an --exec
# hook, and exit codes for monitoring. Also in housewerk-light, where desktop notifications are not offered.
house_feature(NAME check_space LIGHT
    SOURCES     check_space.cpp
    CLI_SOURCES check_space_cli.cpp)
