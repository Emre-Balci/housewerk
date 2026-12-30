# Prometheus textfile exporter (docs/FEATURES.md, 9, item 4): `housewerk metrics` scans and writes what the cleaner could
# free, and what the history says was freed, in the Prometheus text format. Not in housewerk-light.
house_feature(NAME metrics
    SOURCES     metrics.cpp
    CLI_SOURCES metrics_cli.cpp)
