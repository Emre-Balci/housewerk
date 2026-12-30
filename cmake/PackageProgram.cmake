# house_check_package_program(<file>): stops the configuration unless <file> can stand in for the `housewerk` built
# here in the packages (HOUSE_PACKAGE_PROGRAM, cmake/HouseOptions.cmake):
#   - it runs here and its `version` says exactly "housewerk <this version>" (not housewerk-light, not another release);
#   - it is static: it has no PT_INTERP program header, so it needs no dynamic loader and no shared library.
# A cross build cannot run it, so it is refused there too.

function(house_check_package_program program)
    if(CMAKE_CROSSCOMPILING)
        message(FATAL_ERROR "HOUSE_PACKAGE_PROGRAM cannot be checked in a cross build")
    endif()
    if(NOT IS_ABSOLUTE "${program}" OR NOT EXISTS "${program}" OR IS_DIRECTORY "${program}")
        message(FATAL_ERROR "HOUSE_PACKAGE_PROGRAM: ${program} is not an existing file (give its absolute path)")
    endif()
    execute_process(COMMAND "${program}" version
                    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors TIMEOUT 30)
    string(REGEX MATCH "^[^\n]*" first_line "${output}")
    if(NOT result EQUAL 0 OR NOT first_line STREQUAL "housewerk ${PROJECT_VERSION}")
        message(FATAL_ERROR "HOUSE_PACKAGE_PROGRAM: ${program} is not housewerk ${PROJECT_VERSION} "
                            "(it says \"${first_line}\", exit ${result}): build it from this commit with the `static` "
                            "preset")
    endif()
    find_program(HOUSE_READELF NAMES readelf)
    if(NOT HOUSE_READELF)
        message(FATAL_ERROR "HOUSE_PACKAGE_PROGRAM: readelf (binutils) is needed to check that ${program} is static")
    endif()
    execute_process(COMMAND "${HOUSE_READELF}" --program-headers --wide "${program}"
                    RESULT_VARIABLE result OUTPUT_VARIABLE headers ERROR_QUIET)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "HOUSE_PACKAGE_PROGRAM: ${program} is not an ELF program readelf can read")
    endif()
    if(headers MATCHES "INTERP")
        message(FATAL_ERROR "HOUSE_PACKAGE_PROGRAM: ${program} is dynamically linked (it names a loader): the packages "
                            "carry the static housewerk of the `static` preset")
    endif()
    message(STATUS "Packages carry the static ${program}")
endfunction()
