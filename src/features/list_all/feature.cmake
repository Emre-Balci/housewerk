# List-all (docs/FEATURES.md, 4): `housewerk list-all` and, later, a panel: every file and folder with its category
# (the catalog item that covers it) and its kind, and the totals.
house_feature(NAME list_all LIGHT
    SOURCES     list_all.cpp list_all_format.cpp
    CLI_SOURCES list_all_cli.cpp)
