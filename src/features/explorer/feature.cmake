# The space explorer (docs/FEATURES.md, 4): `housewerk explore` and the Explorer panel (not built into housewerk-light).
house_feature(NAME explorer LIGHT
    SOURCES       explorer.cpp explorer_format.cpp explorer_job.cpp
    CLI_SOURCES   explorer_cli.cpp
    PANEL_SOURCES explorer_panel.cpp)
