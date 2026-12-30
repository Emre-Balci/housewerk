# The features, in the order their commands and panels are registered (see cmake/Features.cmake). Each name is a
# folder of src/features with a feature.cmake. Roadmap phases 7 to 11 add explorer, list_all, schedule, check_space,
# history, memory, processes and update (the last is always listed; its feature.cmake leaves the network out).
set(HOUSE_FEATURES
    explorer
    list_all
    editor
    finder
    check_space
    schedule
    history
    memory
    processes
    network
    restart
    log_growth
    fleet
    update
    metrics
)
