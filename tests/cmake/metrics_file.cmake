# `housewerk metrics --output=FILE` writes the Prometheus text to FILE (atomically, mode 0644) and nothing to stdout.
#   cmake -DHOUSEWERK=<housewerk> -DFILE=<absolute path> -P metrics_file.cmake
# The scan is read-only; FILE is in the build folder.
cmake_minimum_required(VERSION 3.21)

if(NOT DEFINED HOUSEWERK OR NOT DEFINED FILE)
    message(FATAL_ERROR "metrics_file.cmake needs -DHOUSEWERK=<program> and -DFILE=<absolute path>")
endif()
get_filename_component(folder "${FILE}" DIRECTORY)
file(MAKE_DIRECTORY "${folder}")
file(REMOVE "${FILE}")

execute_process(COMMAND "${HOUSEWERK}" metrics --group=safe "--output=${FILE}" INPUT_FILE /dev/null
                RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT result MATCHES "^[01]$")
    message(FATAL_ERROR "expected exit code 0 or 1, got ${result}\nstdout: ${out}\nstderr: ${err}")
endif()
if(NOT out STREQUAL "")
    message(FATAL_ERROR "with --output nothing goes to stdout, got: ${out}")
endif()
if(NOT EXISTS "${FILE}")
    message(FATAL_ERROR "${FILE} was not written\nstderr: ${err}")
endif()
file(READ "${FILE}" text)
foreach(expected "# TYPE housewerk_reclaimable_bytes gauge" "\nhousewerk_scan_complete [01]\n"
                 "\nhousewerk_scan_duration_seconds [0-9]+\\.[0-9][0-9][0-9]\n" "\nhousewerk_info{version=\"[0-9.]+\"} 1\n")
    if(NOT text MATCHES "${expected}")
        message(FATAL_ERROR "${FILE} does not match ${expected}:\n${text}")
    endif()
endforeach()
file(REMOVE "${FILE}")
