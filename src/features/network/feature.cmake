# The network at a glance (docs/FEATURES.md, 9, item 11): traffic per interface and program, ports in use,
# connections, who is connected and logged in. The command `housewerk network` and the Network panel; only reads.
# Not in housewerk-light (sock_diag, as check-processes).
house_feature(NAME network
    SOURCES       network.cpp network_watch.cpp network_format.cpp network_job.cpp close_connection.cpp
    CLI_SOURCES   network_cli.cpp
    PANEL_SOURCES network_panel.cpp)
