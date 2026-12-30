# Talks to `housewerk serve --stdio` as a window would: scan, an unknown method, a dry-run plan, a clean of a plan the
# server never made, shutdown. Nothing is cleaned: the only clean request names a made-up plan.
#   cmake -DPROGRAM=<housewerk> -DWORK_DIR=<folder> -P serve_roundtrip.cmake

foreach(variable PROGRAM WORK_DIR)
    if(NOT DEFINED ${variable})
        message(FATAL_ERROR "serve_roundtrip.cmake needs -D${variable}=...")
    endif()
endforeach()
file(MAKE_DIRECTORY "${WORK_DIR}")
set(requests "${WORK_DIR}/requests.jsonl")
file(WRITE "${requests}"
    "{\"id\":1,\"method\":\"scan\",\"params\":{\"groups\":[\"safe\"]}}\n"
    "{\"id\":2,\"method\":\"format-disk\"}\n"
    "{\"id\":3,\"method\":\"clean\",\"params\":{\"plan_id\":\"00000000000000000000000000000000\"}}\n"
    "{\"id\":4,\"method\":\"shutdown\"}\n")
execute_process(COMMAND "${PROGRAM}" serve --stdio INPUT_FILE "${requests}" OUTPUT_VARIABLE output
                RESULT_VARIABLE code TIMEOUT 120)
if(NOT code EQUAL 0)
    message(FATAL_ERROR "serve exited ${code}:\n${output}")
endif()
foreach(expected
        "^{\"type\":\"hello\",\"protocol\":1"
        "\n{\"id\":1,\"result\":{\"schema\":1"
        "\n{\"id\":2,\"error\":{\"code\":\"unknown-method\""
        "\n{\"id\":3,\"error\":{\"code\":\"unknown-plan\""
        "\n{\"id\":4,\"result\":{}}")
    if(NOT output MATCHES "${expected}")
        message(FATAL_ERROR "serve's answer lacks ${expected}:\n${output}")
    endif()
endforeach()
message(STATUS "serve --stdio answered as the protocol says")
