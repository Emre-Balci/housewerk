# `exclusions add` then `exclusions list --json` in a configuration folder of the build tree, never the developer's own.
# Usage: cmake -DHOUSEWERK=<program> -DCONFIG_HOME=<folder> -DSTATE_HOME=<folder> -P exclusions_roundtrip.cmake
foreach(variable IN ITEMS HOUSEWERK CONFIG_HOME STATE_HOME)
    if(NOT DEFINED ${variable})
        message(FATAL_ERROR "exclusions_roundtrip.cmake needs -D${variable}=...")
    endif()
endforeach()

# As root `exclusions add` writes the system's file under /etc: never in a test run on a real machine.
execute_process(COMMAND id -u OUTPUT_VARIABLE uid OUTPUT_STRIP_TRAILING_WHITESPACE)
if("${uid}" STREQUAL "0")
    message(STATUS "skipped: running as root would write /etc/housewerk")
    return()
endif()

file(REMOVE_RECURSE "${CONFIG_HOME}" "${STATE_HOME}")
set(ENV{XDG_CONFIG_HOME} "${CONFIG_HOME}")
set(ENV{XDG_STATE_HOME} "${STATE_HOME}")

function(run expected)
    execute_process(COMMAND "${HOUSEWERK}" ${ARGN} INPUT_FILE /dev/null RESULT_VARIABLE result
                    OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT "${result}" STREQUAL "${expected}")
        message(FATAL_ERROR "housewerk ${ARGN}: expected exit ${expected}, got ${result}\nstdout: ${out}\nstderr: ${err}")
    endif()
    set(last_output "${out}" PARENT_SCOPE)
endfunction()

run(0 exclusions list)
if(NOT "${last_output}" MATCHES "No exclusions")
    message(FATAL_ERROR "expected no exclusions at first: ${last_output}")
endif()

run(0 exclusions add /tmp/housewerk-test-excluded)
run(0 exclusions add item:user.cache.pip)
# Again: no second line.
run(0 exclusions add /tmp/housewerk-test-excluded)

run(0 exclusions list --json)
if(NOT "${last_output}" MATCHES "/tmp/housewerk-test-excluded")
    message(FATAL_ERROR "the path is not listed: ${last_output}")
endif()
if(NOT "${last_output}" MATCHES "user.cache.pip")
    message(FATAL_ERROR "the item is not listed: ${last_output}")
endif()

file(READ "${CONFIG_HOME}/housewerk/exclusions.txt" content)
if(NOT "${content}" STREQUAL "/tmp/housewerk-test-excluded\nitem:user.cache.pip\n")
    message(FATAL_ERROR "the file holds: ${content}")
endif()

# A file without a final newline gets one before the new line.
file(WRITE "${CONFIG_HOME}/housewerk/exclusions.txt" "# mine\n/tmp/a")
run(0 exclusions add /tmp/b)
file(READ "${CONFIG_HOME}/housewerk/exclusions.txt" content)
if(NOT "${content}" STREQUAL "# mine\n/tmp/a\n/tmp/b\n")
    message(FATAL_ERROR "the file holds: ${content}")
endif()
