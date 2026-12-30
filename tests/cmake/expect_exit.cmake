# Runs COMMAND (a ;-list) and fails unless it exits with EXPECTED, or one of its codes separated by '|'. Usage:
#   cmake -DCOMMAND="prog;arg" -DEXPECTED=2 [-DOUTPUT_MATCHES=<regex>] -P expect_exit.cmake
# CTest's own pass conditions cannot require a specific non-zero exit code, hence this script. With OUTPUT_MATCHES the
# program's standard output must also match the regular expression.
# The program reads /dev/null as its standard input, never the developer's terminal: a command that asks a question
# must find nobody to answer, whatever the shell ctest runs in.
# IN_LIST needs the policies of a stated version: a script run with -P has none of its own.
cmake_minimum_required(VERSION 3.21)

if(NOT DEFINED COMMAND OR NOT DEFINED EXPECTED)
    message(FATAL_ERROR "expect_exit.cmake needs -DCOMMAND=<program;args...> and -DEXPECTED=<exit code>")
endif()

execute_process(COMMAND ${COMMAND} INPUT_FILE /dev/null RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
string(REPLACE "|" ";" accepted "${EXPECTED}")
if(NOT "${result}" IN_LIST accepted)
    message(FATAL_ERROR "expected exit code ${EXPECTED}, got ${result}\nstdout: ${out}\nstderr: ${err}")
endif()
if(DEFINED OUTPUT_MATCHES AND NOT "${out}" MATCHES "${OUTPUT_MATCHES}")
    message(FATAL_ERROR "the output does not match ${OUTPUT_MATCHES}\nstdout: ${out}\nstderr: ${err}")
endif()
