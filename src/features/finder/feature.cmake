# Large, old and duplicate files in chosen folders (docs/FEATURES.md, 9, item 6): `housewerk find-files`, which only
# reads, and its finds as opt-in cleaner items (finder_items.cpp: a provider and the action "remove-copies").
# Also in housewerk-light (a file walk and reads).
house_feature(NAME finder LIGHT EXTENDS_ENGINE
    SOURCES     finder.cpp finder_format.cpp finder_items.cpp
    CLI_SOURCES finder_cli.cpp)
