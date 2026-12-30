# Scheduled cleans (docs/FEATURES.md, 5): systemd timers, a crontab line without systemd; the Schedule panel.
# Not in housewerk-light.
house_feature(NAME schedule
    SOURCES       schedule.cpp schedule_job.cpp
    CLI_SOURCES   schedule_cli.cpp
    PANEL_SOURCES schedule_panel.cpp)
