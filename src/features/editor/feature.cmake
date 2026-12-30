# Housewerk's own text editor (docs/FEATURES.md, 9, item 13): the model (keys in, screen out), the command `housewerk edit`
# and the window's editor in the Explorer panel; the TUI opens it from its file manager (src/cli/tui_*). Plain
# terminal I/O and files only, so also in housewerk-light.
house_feature(NAME editor LIGHT
    SOURCES     editor.cpp
    CLI_SOURCES editor_cli.cpp)
