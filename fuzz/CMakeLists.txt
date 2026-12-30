# One program per group of parsers: libFuzzer supplies main() and the input loop. The merge gate builds them (gate/gate.toml).
# Without this, libFuzzer does not see which code of the parsers an input reaches, and only guesses.
foreach(library IN ITEMS house_platform house_core takt takt-base)
    target_compile_options(${library} PRIVATE -fsanitize=fuzzer-no-link)
    target_link_options(${library} INTERFACE -fsanitize=fuzzer-no-link)  # for the tests, which link without a fuzzer
endforeach()

function(house_add_fuzzer name)
    add_executable(fuzz_${name} fuzz_${name}.cpp)
    target_link_libraries(fuzz_${name} PRIVATE house_core ${HOUSE_TEST_OPTIONS})
    target_compile_options(fuzz_${name} PRIVATE -fsanitize=fuzzer)
    target_link_options(fuzz_${name} PRIVATE -fsanitize=fuzzer)
endfunction()

house_add_fuzzer(jsonc)
house_add_fuzzer(stores)
house_add_fuzzer(proc)
house_add_fuzzer(paths)
