# Checks cmake/Features.cmake with tests/features_fixture: registration order (commands and engine extensions), the
# light selection, and the errors for a listed folder without feature.cmake, for EXTENDS_ENGINE without SOURCES and
# for a light feature that links takt::net. CTest runs it as
#   cmake -DHOUSE_SOURCE_DIR=<repository> -DWORK_DIR=<empty folder> -DGENERATOR=<generator> -P check_features.cmake

foreach(variable HOUSE_SOURCE_DIR WORK_DIR GENERATOR)
    if(NOT DEFINED ${variable})
        message(FATAL_ERROR "check_features.cmake needs -D${variable}=...")
    endif()
endforeach()
set(fixture "${HOUSE_SOURCE_DIR}/tests/features_fixture")
file(REMOVE_RECURSE "${WORK_DIR}")

# Configures the fixture with `features`; sets `result` and `output` in the caller.
function(configure_fixture name features)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -S "${fixture}" -B "${WORK_DIR}/${name}" -G "${GENERATOR}"
                "-DHOUSE_SOURCE_DIR=${HOUSE_SOURCE_DIR}" "-DFIXTURE_FEATURES=${features}"
                "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}"
        RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
    # CMake wraps long messages over several lines: one space between words makes them matchable.
    string(REGEX REPLACE "[ \t\r\n]+" " " text "${out}${err}")
    set(result "${code}" PARENT_SCOPE)
    set(output "${text}" PARENT_SCOPE)
endfunction()

function(expect_run program expected)
    execute_process(COMMAND "${program}" RESULT_VARIABLE code OUTPUT_VARIABLE out)
    string(STRIP "${out}" out)
    if((NOT code EQUAL 0) OR (NOT out STREQUAL "${expected}"))
        message(FATAL_ERROR "${program}: expected '${expected}', got '${out}' (exit ${code})")
    endif()
endfunction()

# The working case: full has every feature with a command, in the listed order; light only the LIGHT ones.
configure_fixture(good "beta;alpha;gamma")
if(NOT result EQUAL 0)
    message(FATAL_ERROR "the fixture did not configure:\n${output}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}/good" RESULT_VARIABLE code OUTPUT_VARIABLE out
                ERROR_VARIABLE err)
if(NOT code EQUAL 0)
    message(FATAL_ERROR "the fixture did not build:\n${out}${err}")
endif()
expect_run("${WORK_DIR}/good/full" "beta alpha1 alpha-engine gamma-engine status=0,0")
expect_run("${WORK_DIR}/good/light" "alpha1 alpha-engine status=0,0")

# Errors that must stop the configuration, with a message that says why.
configure_fixture(missing "alpha;nothing_here")
if((result EQUAL 0) OR (NOT output MATCHES "lists 'nothing_here', which has no feature.cmake"))
    message(FATAL_ERROR "a listed folder without feature.cmake was not refused:\n${output}")
endif()
configure_fixture(engine "no_sources_engine")
if((result EQUAL 0) OR (NOT output MATCHES "EXTENDS_ENGINE needs SOURCES"))
    message(FATAL_ERROR "EXTENDS_ENGINE without SOURCES was not refused:\n${output}")
endif()
configure_fixture(net "net_light")
if((result EQUAL 0) OR (NOT output MATCHES "a LIGHT feature cannot link takt::net"))
    message(FATAL_ERROR "a light feature linking takt::net was not refused:\n${output}")
endif()

file(REMOVE_RECURSE "${WORK_DIR}")
message(STATUS "cmake/Features.cmake: registration, light selection and errors as expected")
