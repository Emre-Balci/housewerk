# Unit tests use taktwerk's test framework, taken unchanged from the submodule: its header and its main().
# Test sources mirror src/ (tests/unit/<group>/), and taktwerk's main() selects a group by that directory name.
set(HOUSE_TAKT_TESTS_DIR "${HOUSE_TAKT_DIR}/tests")

# taktwerk's main() is compiled apart so that clang-tidy skips it: it is not ours to fix.
add_library(house_test_main STATIC "${HOUSE_TAKT_TESTS_DIR}/test_main.cpp")
target_include_directories(house_test_main SYSTEM PUBLIC "${HOUSE_TAKT_TESTS_DIR}")
target_link_libraries(house_test_main PRIVATE ${HOUSE_TEST_OPTIONS})
set_target_properties(house_test_main PROPERTIES CXX_CLANG_TIDY "")

# taktwerk's framework holds at most 512 cases a program, so the platform layer's tests are a program of their own.
add_executable(house_platform_tests
    unit/platform/test_child_process.cpp
    unit/platform/test_environment.cpp
    unit/platform/test_fs_compare.cpp
    unit/platform/test_fs_delete.cpp
    unit/platform/test_fs_birth.cpp
    unit/platform/test_fs_head.cpp
    unit/platform/test_fs_list.cpp
    unit/platform/test_fs_tree.cpp
    unit/platform/test_fs_walk.cpp
    unit/platform/test_glob.cpp
    unit/platform/test_interactive.cpp
    unit/platform/test_mounts.cpp
    unit/platform/test_net_files.cpp
    unit/platform/test_output.cpp
    unit/platform/test_paths.cpp
    unit/platform/test_proc.cpp
    unit/platform/test_spawn.cpp
    unit/platform/test_text_file.cpp
    unit/platform/test_trash.cpp
    unit/platform/test_trusted_file.cpp
    unit/platform/test_users.cpp)
target_include_directories(house_platform_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(house_platform_tests PRIVATE house_test_main house_platform ${HOUSE_TEST_OPTIONS})
add_test(NAME house_tests.platform COMMAND house_platform_tests --group platform)
set_tests_properties(house_tests.platform PROPERTIES TIMEOUT 120)

if(HOUSE_HEMMWERK)
    # The merge gate builds only the engine (CMakeLists.txt), so its tests are there without those of the rest.
    file(GLOB house_core_test_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/unit/core/*.cpp")
    add_executable(house_tests ${house_core_test_sources})
    target_include_directories(house_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
    target_link_libraries(house_tests PRIVATE house_test_main house_core ${HOUSE_TEST_OPTIONS})
    add_test(NAME house_tests.core COMMAND house_tests --group core)
    set_tests_properties(house_tests.core PROPERTIES TIMEOUT 120)
    # MemorySanitizer gives false alarms in both, because std::map uses code of the C++ library, which is built without it.
    # The other builds of the gate run them. The parsers without a std::map are tested apart, so that it can check them.
    set_tests_properties(house_tests.platform house_tests.core PROPERTIES LABELS no-gate-msan)
    add_executable(house_parser_tests
        unit/core/test_jsonc.cpp
        unit/core/test_text.cpp
        unit/platform/test_glob.cpp
        unit/platform/test_mounts.cpp
        unit/platform/test_net_files.cpp
        unit/platform/test_paths.cpp)
    target_include_directories(house_parser_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
    target_link_libraries(house_parser_tests PRIVATE house_test_main house_core ${HOUSE_TEST_OPTIONS})
    add_test(NAME house_tests.parsers COMMAND house_parser_tests)
    set_tests_properties(house_tests.parsers PROPERTIES TIMEOUT 120)
    return()
endif()

# The command line's files belong to the programs, not to a library, so the test program compiles the ones it tests.
add_executable(house_tests
    unit/catalog/test_containers.cpp
    unit/catalog/test_editors.cpp
    unit/catalog/test_embedded_catalog.cpp
    unit/catalog/test_hidden.cpp
    unit/catalog/test_packages.cpp
    unit/catalog/test_personal.cpp
    unit/catalog/test_projects.cpp
    unit/catalog/test_system_packages.cpp
    unit/catalog/test_tagged_caches.cpp
    unit/features/test_check_space.cpp
    unit/features/test_metrics.cpp
    unit/features/test_explorer.cpp
    unit/features/test_explorer_job.cpp
    unit/features/test_list_all.cpp
    unit/features/test_history.cpp
    unit/features/test_memory.cpp
    unit/features/test_finder.cpp
    unit/features/test_log_growth.cpp
    unit/features/test_fleet.cpp
    unit/features/test_processes.cpp
    unit/features/test_processes_watch.cpp
    unit/features/test_network.cpp
    unit/features/test_close_connection.cpp
    unit/features/test_restart.cpp
    unit/features/test_end_process.cpp
    unit/features/test_editor.cpp
    unit/features/test_schedule.cpp
    unit/features/test_update.cpp
    unit/cli/test_doc_render.cpp
    unit/cli/test_elevate.cpp
    unit/cli/test_exit_codes.cpp
    unit/cli/test_file_edit.cpp
    unit/cli/test_format.cpp
    unit/cli/test_history_render.cpp
    unit/cli/test_interactive_state.cpp
    unit/cli/test_render.cpp
    unit/cli/test_selection.cpp
    unit/cli/test_usage_options.cpp
    unit/core/test_app_info.cpp
    unit/core/test_atomic_file.cpp
    unit/core/test_catalog.cpp
    unit/core/test_clock.cpp
    unit/core/test_exclusions.cpp
    unit/core/test_guards.cpp
    unit/core/test_handlers.cpp
    unit/core/test_history.cpp
    unit/core/test_item.cpp
    unit/core/test_text.cpp
    unit/core/test_jsonc.cpp
    unit/core/test_locations.cpp
    unit/core/test_log.cpp
    unit/core/test_plan_clean.cpp
    unit/core/test_policy.cpp
    unit/core/test_registry.cpp
    unit/core/test_scan.cpp
    unit/core/test_session.cpp
    unit/core/test_summary.cpp
    unit/core/test_settings.cpp
    unit/core/test_snapshot.cpp
    unit/gui/test_app_state.cpp
    unit/gui/test_clean_view.cpp
    unit/gui/test_cleaner_view.cpp
    unit/gui/test_in_process_backend.cpp
    unit/gui/test_process_backend.cpp
    unit/gui/test_remote_hosts.cpp
    unit/gui/test_settings_store.cpp
    unit/gui/test_settings_view.cpp
    unit/server/test_serve.cpp
    unit/server/test_worker.cpp
    "${CMAKE_SOURCE_DIR}/src/gui/app_state.cpp"
    "${CMAKE_SOURCE_DIR}/src/gui/clean_view.cpp"
    "${CMAKE_SOURCE_DIR}/src/gui/cleaner_view.cpp"
    "${CMAKE_SOURCE_DIR}/src/gui/in_process_backend.cpp"
    "${CMAKE_SOURCE_DIR}/src/gui/process_backend.cpp"
    "${CMAKE_SOURCE_DIR}/src/gui/remote_hosts.cpp"
    "${CMAKE_SOURCE_DIR}/src/gui/settings_store.cpp"
    "${CMAKE_SOURCE_DIR}/src/gui/settings_view.cpp"
    "${CMAKE_SOURCE_DIR}/src/gui/switching_backend.cpp"
    "${CMAKE_SOURCE_DIR}/src/cli/doc_render.cpp"
    "${CMAKE_SOURCE_DIR}/src/cli/exit_codes.cpp"
    "${CMAKE_SOURCE_DIR}/src/cli/file_edit.cpp"
    "${CMAKE_SOURCE_DIR}/src/cli/format.cpp"
    "${CMAKE_SOURCE_DIR}/src/cli/history_render.cpp"
    "${CMAKE_SOURCE_DIR}/src/cli/interactive_state.cpp"
    "${CMAKE_SOURCE_DIR}/src/cli/live_screen.cpp"
    "${CMAKE_SOURCE_DIR}/src/cli/cancel.cpp"
    "${CMAKE_SOURCE_DIR}/src/cli/elevate.cpp"
    "${CMAKE_SOURCE_DIR}/src/cli/prompt.cpp"
    "${CMAKE_SOURCE_DIR}/src/cli/render.cpp"
    "${CMAKE_SOURCE_DIR}/src/cli/selection.cpp"
    "${CMAKE_SOURCE_DIR}/src/cli/store_support.cpp"
    "${CMAKE_SOURCE_DIR}/src/cli/usage_options.cpp")
if(HOUSE_BUILD_TUI)
    # The terminal UI's files, and the command line's, which its runner calls (main.cpp is not one of them).
    set(HOUSE_TUI_TEST_SOURCES ${HOUSE_CLI_SOURCES} ${HOUSE_TUI_SOURCES})
    list(REMOVE_ITEM HOUSE_TUI_TEST_SOURCES src/cli/main.cpp)
    list(REMOVE_DUPLICATES HOUSE_TUI_TEST_SOURCES)
    list(TRANSFORM HOUSE_TUI_TEST_SOURCES PREPEND "${CMAKE_SOURCE_DIR}/")
    target_sources(house_tests PRIVATE unit/cli/test_tui.cpp)
    get_target_property(house_test_sources house_tests SOURCES)
    foreach(source IN LISTS HOUSE_TUI_TEST_SOURCES)
        list(FIND house_test_sources "${source}" already)
        if(already EQUAL -1)
            target_sources(house_tests PRIVATE "${source}")
        endif()
    endforeach()
    target_compile_definitions(house_tests PRIVATE HOUSE_PROGRAM_NAME="housewerk" HOUSE_LIGHT=0 HOUSE_TUI=1)
    target_link_libraries(house_tests PRIVATE bord::bord)
    house_link_features(house_tests cli ALL)
    house_link_features(house_tests engine ALL)
endif()
if(HOUSE_UPDATE_CHECK_BUILT)
    # Needs takt::net's headers, which only a build with the update check has.
    target_sources(house_tests PRIVATE unit/features/test_update_online.cpp)
endif()
target_include_directories(house_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(house_tests PRIVATE house_test_main house_feature_explorer house_feature_list_all house_feature_finder house_feature_schedule house_feature_check_space house_feature_metrics house_feature_history house_feature_memory house_feature_processes house_feature_network house_feature_editor house_feature_restart house_feature_update house_server house_catalog house_core house_options)

foreach(group IN ITEMS core catalog features server cli gui)
    add_test(NAME house_tests.${group} COMMAND house_tests --group ${group})
    set_tests_properties(house_tests.${group} PROPERTIES TIMEOUT 120)
endforeach()
# The terminal UI's tests run commands of the command line, which write the history and the log (and read the
# settings), and bordwerk's file manager, whose trash is under XDG_DATA_HOME: into the build folder, never the
# developer's own.
set(HOUSE_UNIT_ENV
    "XDG_STATE_HOME=${CMAKE_CURRENT_BINARY_DIR}/unit-state"
    "XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/unit-config"
    "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/unit-data")
set_tests_properties(house_tests.cli PROPERTIES ENVIRONMENT "${HOUSE_UNIT_ENV}")

# The built programs, from the outside.
set(HOUSE_EXPECT_EXIT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/expect_exit.cmake")

add_test(NAME cli.version COMMAND housewerk version)
set_tests_properties(cli.version PROPERTIES PASS_REGULAR_EXPRESSION "^housewerk [0-9]+\\.[0-9]+\\.[0-9]+")

add_test(NAME cli.unknown_command
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;nope" -DEXPECTED=2 -P "${HOUSE_EXPECT_EXIT}")
add_test(NAME cli.no_command
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>" -DEXPECTED=2 -P "${HOUSE_EXPECT_EXIT}")
add_test(NAME cli.version_extra_argument
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;version;extra" -DEXPECTED=2 -P "${HOUSE_EXPECT_EXIT}")

# explore only reads: here, the source folder.
add_test(NAME cli.explore COMMAND housewerk explore "${CMAKE_SOURCE_DIR}/src" --depth=1 --top=3)
set_tests_properties(cli.explore PROPERTIES PASS_REGULAR_EXPRESSION "100.0%.*/src")
add_test(NAME cli.explore_not_a_folder
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;explore;${CMAKE_SOURCE_DIR}/CMakeLists.txt" -DEXPECTED=2
            -P "${HOUSE_EXPECT_EXIT}")
add_test(NAME cli.explore_bad_option
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;explore;--top=0" -DEXPECTED=2 -P "${HOUSE_EXPECT_EXIT}")

# list-all only reads too.
add_test(NAME cli.list_all COMMAND housewerk list-all "${CMAKE_SOURCE_DIR}/src" --totals-only)
set_tests_properties(cli.list_all PROPERTIES PASS_REGULAR_EXPRESSION "Totals for .*/src.*By category.*By kind.*Code")
add_test(NAME cli.list_all_json COMMAND housewerk list-all "${CMAKE_SOURCE_DIR}/src/core/model" --json)
set_tests_properties(cli.list_all_json PROPERTIES PASS_REGULAR_EXPRESSION "\"type\":\"entry\".*item.hpp.*\"type\":\"totals\"")
add_test(NAME cli.list_all_not_a_folder
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;list-all;${CMAKE_SOURCE_DIR}/CMakeLists.txt" -DEXPECTED=2
            -P "${HOUSE_EXPECT_EXIT}")
add_test(NAME cli.list_all_bad_option
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;list-all;--depth=1" -DEXPECTED=2 -P "${HOUSE_EXPECT_EXIT}")

add_test(NAME cli.serve_needs_stdio
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;serve" -DEXPECTED=2 -P "${HOUSE_EXPECT_EXIT}")

add_test(NAME cli.worker_needs_stdio
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;worker" -DEXPECTED=2 -P "${HOUSE_EXPECT_EXIT}")
# scan, plan and clean on the real machine, safely: scan and plan only read, and clean is only ever run as a dry run or
# where it must stop before changing anything (no terminal and no --yes, which expect_exit.cmake guarantees by giving
# the program /dev/null as its input). No test here passes --yes without --dry-run.
# A dry run still writes the history and the log: they go to the build folder, not to the developer's own.
set(HOUSE_TEST_ENV "XDG_STATE_HOME=${CMAKE_CURRENT_BINARY_DIR}/cli-state" "XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/cli-config")
add_test(NAME cli.serve_roundtrip
    COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:housewerk>" "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/serve"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/serve_roundtrip.cmake")
set_tests_properties(cli.serve_roundtrip PROPERTIES ENVIRONMENT "${HOUSE_TEST_ENV}" TIMEOUT 180)

function(house_cli_test name program expected)
    add_test(NAME ${name}
        COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:${program}>;${ARGN}" "-DEXPECTED=${expected}"
                -P "${HOUSE_EXPECT_EXIT}")
    set_tests_properties(${name} PROPERTIES TIMEOUT 300 ENVIRONMENT "${HOUSE_TEST_ENV}")
endfunction()

# A dry run over this computer's real folders. Between planning and running, programs replace their own caches, and a
# root whose identity changed is skipped (a safety rule), which makes the exit code 1 (kPartial) instead of 0. So both
# are accepted, and the summary line on standard output tells such a run apart from an error, which prints none.
function(house_live_dry_run_test name)
    add_test(NAME ${name}
        COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;${ARGN}" "-DEXPECTED=0|1"
                "-DOUTPUT_MATCHES=Dry run: nothing was changed|Nothing to clean" -P "${HOUSE_EXPECT_EXIT}")
    set_tests_properties(${name} PROPERTIES TIMEOUT 300 ENVIRONMENT "${HOUSE_TEST_ENV}")
endfunction()

# update-check: the build decides. With the check built in, only a bad option is tried here (a real request is for a
# person to make by hand, never a test); without it (the light preset configures this), the answer is the sentence that
# the package manager updates Housewerk, and exit code 0.
house_cli_test(cli.update_check_bad_option housewerk 2 update-check "--bogus")
house_cli_test(cli.update_check_extra_argument housewerk 2 update-check "extra")
if(NOT HOUSE_UPDATE_CHECK_BUILT)
    add_test(NAME cli.update_check_not_built
        COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;update-check" -DEXPECTED=0
                "-DOUTPUT_MATCHES=built without the update check: your package manager updates it"
                -P "${HOUSE_EXPECT_EXIT}")
    set_tests_properties(cli.update_check_not_built PROPERTIES TIMEOUT 60)
    add_test(NAME cli.update_check_not_built_json
        COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;update-check;--json" -DEXPECTED=0
                "-DOUTPUT_MATCHES=\"newer\": false.*package manager" -P "${HOUSE_EXPECT_EXIT}")
    set_tests_properties(cli.update_check_not_built_json PROPERTIES TIMEOUT 60)
endif()

house_cli_test(cli.scan_nonsense_group housewerk 2 scan "--group=nonsense")
house_cli_test(cli.scan_user_and_all_users housewerk 2 scan "--user=root" "--all-users")
house_cli_test(cli.scan_unknown_option housewerk 2 scan "--bogus")
house_cli_test(cli.scan_unknown_tag housewerk 2 scan "--tag=no-such-tag-anywhere")
house_cli_test(cli.scan_unknown_mount housewerk 2 scan "--mount=relative/path")
house_cli_test(cli.clean_no_selection housewerk 2 clean)
house_cli_test(cli.plan_no_selection housewerk 2 plan)
house_cli_test(cli.clean_two_selections housewerk 2 clean "--group=safe" "--ticked")
house_cli_test(cli.clean_json_needs_yes housewerk 2 clean "--group=safe" "--json")
house_cli_test(cli.plan_with_trash housewerk 0 plan "--group=safe" "--trash")
house_cli_test(cli.plan_trash_and_no_trash housewerk 2 plan "--group=safe" "--trash" "--no-trash")
house_cli_test(cli.plan_with_no_trash housewerk 0 plan "--group=safe" "--no-trash")
house_cli_test(cli.clean_snapshot_not_needed housewerk 0 clean "--group=safe" "--dry-run" "--snapshot")
house_cli_test(cli.plan_has_no_snapshot housewerk 2 plan "--group=safe" "--snapshot")
house_cli_test(cli.clean_unknown_item housewerk 2 plan "--item=no.such.item")
# 3 when there is something to clean and nobody to ask; 0 ("Nothing to clean.") where nothing is there, as for root
# logged in directly in a container. Either way nothing is deleted.
house_cli_test(cli.clean_without_terminal_or_yes_aborts housewerk "3|0" clean "--group=safe")
house_cli_test(cli.plan_safe housewerk 0 plan "--group=safe")
house_live_dry_run_test(cli.clean_dry_run_safe clean "--group=safe" "--dry-run")
# What a timer runs, as a dry run: --scheduled implies --yes, and --dry-run keeps it from changing anything.
house_live_dry_run_test(cli.clean_scheduled_dry_run clean "--scheduled" "--ticked" "--group=safe" "--dry-run")
house_cli_test(cli.clean_scheduled_needs_ticked housewerk 2 clean "--scheduled" "--group=safe" "--dry-run")

# schedule: show only reads; set and remove are tested with a fake systemctl in tests/unit/features, never here.
house_cli_test(cli.schedule_show housewerk 0 schedule show)
house_cli_test(cli.schedule_bad_time housewerk 2 schedule set "--at=25:00")
house_cli_test(cli.schedule_unknown housewerk 2 schedule enable)

# check-space: a real run on "/" with no notification (0 when there is space, 1 when it is low: either is correct),
# and the bad options. Nothing is notified, logged or run: --notify=none and no hook.
house_cli_test(cli.check_space_root housewerk "0|1" check-space "--notify=none")
house_cli_test(cli.check_space_json housewerk "0|1" check-space "--notify=none" "--json")
house_cli_test(cli.check_space_impossible_limit housewerk 1 check-space "--notify=none" "--threshold-gb=1048576")
house_cli_test(cli.check_space_bad_percent housewerk 2 check-space "--threshold-percent=0")
house_cli_test(cli.check_space_both_thresholds housewerk 2 check-space "--threshold-percent=5" "--threshold-gb=5")
house_cli_test(cli.check_space_bad_notify housewerk 2 check-space "--notify=sms")
house_cli_test(cli.check_space_bad_option housewerk 2 check-space "--bogus")
# check-space --nagios: a real run on "/" is OK, WARNING or CRITICAL (0, 1 or 2) with a status line; a bad option is
# UNKNOWN (3), not 2; --warning without --nagios is a bad option of plain check-space (2).
add_test(NAME cli.check_space_nagios
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;check-space;--nagios" "-DEXPECTED=0|1|2"
            "-DOUTPUT_MATCHES=^SPACE (OK|WARNING|CRITICAL) - /: .*free=.*B;.*free_percent=" -P "${HOUSE_EXPECT_EXIT}")
set_tests_properties(cli.check_space_nagios PROPERTIES TIMEOUT 60)
house_cli_test(cli.check_space_nagios_impossible_critical housewerk 2 check-space "--nagios" "--warning-gb=1048576"
                 "--critical-gb=1048576")
house_cli_test(cli.check_space_nagios_bad_option housewerk 3 check-space "--nagios" "--json")
house_cli_test(cli.check_space_nagios_bad_order housewerk 3 check-space "--nagios" "--warning=10" "--critical=20")
house_cli_test(cli.check_space_nagios_bad_mount housewerk 3 check-space "--nagios" "--mount=/no/such/folder/here")
house_cli_test(cli.check_space_warning_without_nagios housewerk 2 check-space "--warning=10")
house_cli_test(cli.check_space_relative_mount housewerk 2 check-space "--mount=relative")
house_cli_test(cli.check_space_relative_exec housewerk 2 check-space "--exec=true")
# metrics: a real, read-only scan of the safe group in the Prometheus text format, to stdout and to a file in the build
# folder (0, or 1 when the scan hits its time limit); --json, a relative --output and scan's own errors are refused.
add_test(NAME cli.metrics_stdout
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;metrics;--group=safe" "-DEXPECTED=0|1"
            "-DOUTPUT_MATCHES=housewerk_scan_complete [01]\n.*housewerk_info{version=" -P "${HOUSE_EXPECT_EXIT}")
set_tests_properties(cli.metrics_stdout PROPERTIES TIMEOUT 300 ENVIRONMENT "${HOUSE_TEST_ENV}")
add_test(NAME cli.metrics_file
    COMMAND ${CMAKE_COMMAND} "-DHOUSEWERK=$<TARGET_FILE:housewerk>"
            "-DFILE=${CMAKE_CURRENT_BINARY_DIR}/metrics/housewerk.prom"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/metrics_file.cmake")
set_tests_properties(cli.metrics_file PROPERTIES TIMEOUT 300 ENVIRONMENT "${HOUSE_TEST_ENV}")
house_cli_test(cli.metrics_json housewerk 2 metrics "--json")
house_cli_test(cli.metrics_relative_output housewerk 2 metrics "--output=relative.prom")
house_cli_test(cli.metrics_output_twice housewerk 2 metrics "--output=/tmp/a.prom" "--output=/tmp/b.prom")
house_cli_test(cli.metrics_bad_group housewerk 2 metrics "--group=nonsense")
# memory only reads; free-memory is tested against a fixture tree in tests/unit/features, never run here.
house_cli_test(cli.memory housewerk 0 memory)
house_cli_test(cli.memory_json housewerk 0 memory "--json" "--top=3")
house_cli_test(cli.memory_bad_option housewerk 2 memory "--top=9999")
house_cli_test(cli.free_memory_bad_option housewerk 2 free-memory "--everything")

# check-processes only looks (and never ends anything): 0 when nothing above a note was found, 1 when something was.
house_cli_test(cli.check_processes housewerk "0|1" check-processes "--seconds=1")
house_cli_test(cli.check_processes_json housewerk "0|1" check-processes "--seconds=1" "--json")
house_cli_test(cli.check_processes_bad_seconds housewerk 2 check-processes "--seconds=0")
house_cli_test(cli.check_processes_bad_option housewerk 2 check-processes "--kill")
# processes only reads: once, live without a terminal (one line per sample, JSON Lines with --json), and refusals.
house_cli_test(cli.processes housewerk 0 processes "--top=3")
add_test(NAME cli.processes_watch_lines
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;processes;--watch;--count=2" -DEXPECTED=0
            "-DOUTPUT_MATCHES=Z  cpu .*  memory .*\n.*Z  cpu " -P "${HOUSE_EXPECT_EXIT}")
set_tests_properties(cli.processes_watch_lines PROPERTIES TIMEOUT 60)
add_test(NAME cli.processes_watch_json
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;processes;--watch;--count=1;--json;--sort=memory"
            -DEXPECTED=0 "-DOUTPUT_MATCHES=^\\{\"schema\":1,\"time\":.*\"sort\":\"memory\"" -P "${HOUSE_EXPECT_EXIT}")
set_tests_properties(cli.processes_watch_json PROPERTIES TIMEOUT 60)
house_cli_test(cli.processes_bad_sort housewerk 2 processes "--sort=name")
house_cli_test(cli.processes_count_without_watch housewerk 2 processes "--count=2")
house_cli_test(cli.processes_bad_seconds housewerk 2 processes "--watch" "--seconds=0")
# edit needs a terminal: given /dev/null as its input it stops at once and changes nothing; bad arguments too.
house_cli_test(cli.edit_needs_terminal housewerk 2 edit "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt")
house_cli_test(cli.edit_no_file housewerk 2 edit)
house_cli_test(cli.edit_two_files housewerk 2 edit "/tmp/a" "/tmp/b")
house_cli_test(cli.edit_bad_option housewerk 2 edit "/tmp/a" "--force")
# send-signal: only refusals, never a signal (pid 1 is refused before anything is sent; 4194303 is beyond any
# real pid on a test machine).
house_cli_test(cli.send_signal_no_pid housewerk 2 send-signal "--signal=term")
house_cli_test(cli.send_signal_bad_signal housewerk 2 send-signal "1" "--signal=segv")
house_cli_test(cli.send_signal_no_terminal_to_ask housewerk 2 send-signal "1")
house_cli_test(cli.send_signal_refuses_init housewerk 2 send-signal "1" "--signal=stop" "--yes")
house_cli_test(cli.send_signal_no_such_process housewerk 2 send-signal "4194303" "--signal=term" "--yes")
# network only reads: every section at once without waiting, each section alone, JSON, and the bad options.
house_cli_test(cli.network housewerk 0 network "--seconds=0")
house_cli_test(cli.network_usage_measured housewerk 0 network "--usage" "--seconds=1" "--top=3")
house_cli_test(cli.network_ports housewerk 0 network "--ports")
house_cli_test(cli.network_connections_all housewerk 0 network "--connections" "--all" "--seconds=0")
house_cli_test(cli.network_who housewerk 0 network "--who")
add_test(NAME cli.network_json
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;network;--json;--seconds=0" -DEXPECTED=0
            "-DOUTPUT_MATCHES=\"schema\": 1.*\"interfaces\".*\"ports\".*\"connections\".*\"peers\".*\"notes\""
            -P "${HOUSE_EXPECT_EXIT}")
set_tests_properties(cli.network_json PROPERTIES TIMEOUT 60)
house_cli_test(cli.network_bad_seconds housewerk 2 network "--seconds=61")
house_cli_test(cli.network_bad_top housewerk 2 network "--top=0")
house_cli_test(cli.network_bad_option housewerk 2 network "--kill")
# network --watch: without a terminal, one line per sample (JSON Lines with --json); --count ends it.
add_test(NAME cli.network_watch_lines
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;network;--watch;--seconds=1;--count=2" -DEXPECTED=0
            "-DOUTPUT_MATCHES=Z  in .*/s  out .*\n.*Z  in " -P "${HOUSE_EXPECT_EXIT}")
set_tests_properties(cli.network_watch_lines PROPERTIES TIMEOUT 60)
add_test(NAME cli.network_watch_json
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;network;--watch;--count=1;--json" -DEXPECTED=0
            "-DOUTPUT_MATCHES=^\\{\"schema\":1,\"time\":.*\"received_per_second\":" -P "${HOUSE_EXPECT_EXIT}")
set_tests_properties(cli.network_watch_json PROPERTIES TIMEOUT 60)
house_cli_test(cli.network_watch_with_section housewerk 2 network "--watch" "--ports")
house_cli_test(cli.network_watch_no_interval housewerk 2 network "--watch" "--seconds=0")
house_cli_test(cli.network_count_without_watch housewerk 2 network "--count=3")
# close-connection: only refusals here, never a real connection (the one named does not exist: documentation
# addresses of RFC 5737, nothing listens on them).
house_cli_test(cli.close_connection_no_ends housewerk 2 close-connection)
house_cli_test(cli.close_connection_one_end housewerk 2 close-connection "--local=192.0.2.1:1")
house_cli_test(cli.close_connection_bad_end housewerk 2 close-connection "--local=example.com:80"
                 "--remote=192.0.2.2:2")
house_cli_test(cli.close_connection_any_address housewerk 2 close-connection "--local=*:22" "--remote=192.0.2.2:2")
house_cli_test(cli.close_connection_not_found housewerk 2 close-connection "--local=192.0.2.1:1"
                 "--remote=192.0.2.2:2" "--yes")
# check-restart only looks: 0 when nothing needs a restart or reboot, 1 when something does. --nagios: 0, 1, or 3
# without root (other users' processes cannot be read); a bad option is UNKNOWN (3) on stdout with --nagios.
house_cli_test(cli.check_restart housewerk "0|1" check-restart)
house_cli_test(cli.check_restart_json housewerk "0|1" check-restart "--json")
house_cli_test(cli.check_restart_nagios housewerk "0|1|3" check-restart "--nagios")
house_cli_test(cli.check_restart_bad_option housewerk 2 check-restart "--restart")
house_cli_test(cli.check_restart_nagios_bad_option housewerk 3 check-restart "--nagios" "--json")
house_cli_test(cli.find_files housewerk "0|1" find-files "${CMAKE_CURRENT_SOURCE_DIR}/unit")
house_cli_test(cli.find_files_json housewerk "0|1" find-files "${CMAKE_CURRENT_SOURCE_DIR}/unit" "--duplicates" "--json")
house_cli_test(cli.find_files_missing housewerk 1 find-files "/nonexistent-housewerk-folder")
house_cli_test(cli.find_files_bad_value housewerk 2 find-files "--large-mb=0")
house_cli_test(cli.find_files_top_zero housewerk 2 find-files "--top=0")
# log-growth only looks, and keeps its samples in the test's XDG state folder.
house_cli_test(cli.log_growth housewerk 0 log-growth)
house_cli_test(cli.log_growth_top housewerk 0 log-growth "--top=3")
house_cli_test(cli.log_growth_top_zero housewerk 2 log-growth "--top=0")
house_cli_test(cli.log_growth_bad_option housewerk 2 log-growth "--json")
# summary scans and reads; fleet needs servers (none named, a bad one, a bad option: 2) and never connects here.
house_cli_test(cli.summary housewerk 0 summary)
house_cli_test(cli.summary_json housewerk 0 summary "--json")
house_cli_test(cli.summary_bad_option housewerk 2 summary "--yes")
house_cli_test(cli.fleet_no_servers housewerk 2 fleet)
house_cli_test(cli.fleet_bad_server housewerk 2 fleet "-oProxyCommand=x")
house_cli_test(cli.fleet_bad_parallel housewerk 2 fleet "web1" "--parallel=0")
house_cli_test(cli.fleet_missing_hosts_file housewerk 2 fleet "--hosts=/nonexistent-housewerk-hosts")

# exclusions, custom-items, history and version: only files under the build tree (HOUSE_TEST_ENV's XDG folders).
# The add-then-list round trip has its own script and its own folders, emptied first.
house_cli_test(cli.exclusions_add_relative housewerk 2 exclusions add "relative/path")
house_cli_test(cli.exclusions_add_bad_item housewerk 2 exclusions add "item:Not A Valid Id")
house_cli_test(cli.exclusions_add_nothing housewerk 2 exclusions add)
house_cli_test(cli.exclusions_unknown_action housewerk 2 exclusions frobnicate)
house_cli_test(cli.exclusions_no_action housewerk 2 exclusions)
house_cli_test(cli.exclusions_edit_without_terminal housewerk 2 exclusions edit)
house_cli_test(cli.custom_items_edit_without_terminal housewerk 2 custom-items edit)
house_cli_test(cli.custom_items_check_without_file housewerk 0 custom-items check)
house_cli_test(cli.custom_items_unknown_action housewerk 2 custom-items frobnicate)
house_cli_test(cli.history housewerk 0 history)
house_cli_test(cli.history_last housewerk 0 history "--last=3")
house_cli_test(cli.history_bad_last housewerk 2 history "--last=0")
house_cli_test(cli.history_unknown_option housewerk 2 history "--bogus")
house_cli_test(cli.version_unknown_option housewerk 2 version "--bogus")
add_test(NAME cli.version_json
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;version;--json" -DEXPECTED=0
            "-DOUTPUT_MATCHES=\"schema\": 1.*\"program\": \"housewerk\".*\"light\": false" -P "${HOUSE_EXPECT_EXIT}")
add_test(NAME cli.exclusions_add_then_list
    COMMAND ${CMAKE_COMMAND} "-DHOUSEWERK=$<TARGET_FILE:housewerk>" "-DCONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/cli-config-exclusions"
            "-DSTATE_HOME=${CMAKE_CURRENT_BINARY_DIR}/cli-state-exclusions"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/exclusions_roundtrip.cmake")

# interactive needs a terminal: with /dev/null as its input it stops at once (nothing is scanned, nothing is cleaned).
house_cli_test(cli.interactive_needs_terminal housewerk 2 interactive)
add_test(NAME cli.scan_json
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;scan;--json" -DEXPECTED=0
            "-DOUTPUT_MATCHES=\"schema\": 1.*\"items\".*\"total_bytes\"" -P "${HOUSE_EXPECT_EXIT}")
set_tests_properties(cli.scan_json PROPERTIES TIMEOUT 300 ENVIRONMENT "${HOUSE_TEST_ENV}")
add_test(NAME cli.plan_json
    COMMAND ${CMAKE_COMMAND} "-DCOMMAND=$<TARGET_FILE:housewerk>;plan;--group=safe;--json" -DEXPECTED=0
            "-DOUTPUT_MATCHES=\"schema\": 1.*\"plan\"" -P "${HOUSE_EXPECT_EXIT}")
set_tests_properties(cli.plan_json PROPERTIES TIMEOUT 300 ENVIRONMENT "${HOUSE_TEST_ENV}")

if(TARGET housewerk-light)
    add_test(NAME cli_light.version COMMAND housewerk-light version)
    set_tests_properties(cli_light.version PROPERTIES PASS_REGULAR_EXPRESSION "housewerk-light")
    house_cli_test(cli_light.scan_nonsense_group housewerk-light 2 scan "--group=nonsense")
    house_cli_test(cli_light.clean_no_selection housewerk-light 2 clean)
    house_cli_test(cli_light.clean_without_terminal_or_yes_aborts housewerk-light "3|0" clean "--group=safe")
    house_cli_test(cli_light.plan_safe housewerk-light 0 plan "--group=safe")
    house_cli_test(cli_light.scan housewerk-light 0 scan "--group=safe")
    house_cli_test(cli_light.history housewerk-light 0 history)
    house_cli_test(cli_light.check_space housewerk-light "0|1" check-space "--notify=none")
    house_cli_test(cli_light.check_space_no_desktop housewerk-light 2 check-space "--notify=desktop")
    house_cli_test(cli_light.check_restart housewerk-light "0|1" check-restart)
    house_cli_test(cli_light.summary_json housewerk-light 0 summary "--json")
    house_cli_test(cli_light.find_files housewerk-light "0|1" find-files "${CMAKE_CURRENT_SOURCE_DIR}/unit" "--duplicates")
    house_cli_test(cli_light.custom_items_check housewerk-light 0 custom-items check)
    house_cli_test(cli_light.interactive_needs_terminal housewerk-light 2 interactive)
    house_cli_test(cli_light.edit_needs_terminal housewerk-light 2 edit "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt")
endif()

if(TARGET housewerk-gui)
    add_test(NAME gui.smoke COMMAND housewerk-gui --frames=3)
    # 77: no display here (the program says so itself), not a failure.
    set_tests_properties(gui.smoke PROPERTIES
        SKIP_RETURN_CODE 77
        TIMEOUT 60
        # Mesa's threads are not instrumented (see tsan.supp); harmless without TSan. GPU drivers also keep memory
        # until exit, which LeakSanitizer would report as ours, so leak detection is off for this test only.
        ENVIRONMENT "TSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tsan.supp;ASAN_OPTIONS=detect_leaks=0")
endif()

# The rules of AGENTS.md that the compiler cannot see.
# Which part of src/ includes which, and GUI headers only in the GUI.
add_test(NAME rules.layering
    COMMAND ${CMAKE_COMMAND} "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/check_layering.cmake")
# The command lines load no GUI library (cmake/CheckLinks.cmake checks the targets when configuring).
foreach(program IN ITEMS housewerk housewerk-light)
    if(TARGET ${program})
        add_test(NAME rules.no_gui_libraries.${program}
            COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:${program}>"
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/expect_no_gui_libraries.cmake")
    endif()
endforeach()
# cmake/Features.cmake on a fixture project: registration order, the light selection, its errors.
add_test(NAME rules.features
    COMMAND ${CMAKE_COMMAND} "-DHOUSE_SOURCE_DIR=${CMAKE_SOURCE_DIR}"
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/features_fixture" "-DGENERATOR=${CMAKE_GENERATOR}"
            "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/check_features.cmake")
set_tests_properties(rules.features PROPERTIES TIMEOUT 300)

# The man page and the completions: generated into a fresh folder and compared with the commands `housewerk help` lists.
if((NOT CMAKE_CROSSCOMPILING) AND TARGET housewerk-docgen)
    add_test(NAME rules.docs
        COMMAND ${CMAKE_COMMAND} "-DDOCGEN=$<TARGET_FILE:housewerk-docgen>" "-DPROGRAM=$<TARGET_FILE:housewerk>"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/docs-check" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_docs.cmake")
    set_tests_properties(rules.docs PROPERTIES TIMEOUT 60)
endif()

# The strings table (core/text.hpp): data/text/housewerk.pot lists every tr("...") text of src/. The test regenerates it
# into the build folder and fails when it differs; `update-texts` rewrites the committed file.
add_test(NAME rules.texts
    COMMAND ${CMAKE_COMMAND} "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
            "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/texts/housewerk.pot"
            "-DCOMPARE_WITH=${CMAKE_SOURCE_DIR}/data/text/housewerk.pot"
            -P "${CMAKE_SOURCE_DIR}/cmake/ExtractTexts.cmake")
set_tests_properties(rules.texts PROPERTIES TIMEOUT 120)
add_custom_target(update-texts
    COMMAND ${CMAKE_COMMAND} "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
            "-DOUTPUT=${CMAKE_SOURCE_DIR}/data/text/housewerk.pot"
            -P "${CMAKE_SOURCE_DIR}/cmake/ExtractTexts.cmake"
    COMMENT "Regenerating data/text/housewerk.pot"
    VERBATIM)
