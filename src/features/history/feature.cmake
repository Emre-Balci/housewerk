# The History panel (docs/FEATURES.md, 5): past cleans with totals. `housewerk history` stays in src/cli, because
# housewerk-light has it too and this feature is for the window only. Not in housewerk-light.
house_feature(NAME history
    SOURCES       history_rows.cpp history_job.cpp
    PANEL_SOURCES history_panel.cpp)
