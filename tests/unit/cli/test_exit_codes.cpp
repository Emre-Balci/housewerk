#include <cstdint>

#include "cli/exit_codes.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

namespace {
using house::cli::exit_code_for;
using house::cli::ExitCode;
using house::cli::to_int;
}  // namespace

TEST_CASE(exit_code_for_ok_is_zero) {
    CHECK(exit_code_for(takt::Status::kOk) == ExitCode::kOk);
    CHECK(to_int(exit_code_for(takt::Status::kOk)) == 0);
}

TEST_CASE(exit_code_for_bad_arguments_is_two) {
    CHECK(to_int(exit_code_for(takt::Status::kInvalidArgument)) == 2);
    CHECK(to_int(exit_code_for(takt::Status::kNotFound)) == 2);
    CHECK(to_int(exit_code_for(takt::Status::kResourceLimit)) == 2);
}

TEST_CASE(exit_code_for_interrupted_is_four) {
    CHECK(to_int(exit_code_for(takt::Status::kInterrupted)) == 4);
}

TEST_CASE(exit_code_for_a_system_error_is_one) {
    CHECK(to_int(exit_code_for(takt::Status::kSystemError)) == 1);
}

TEST_CASE(to_int_gives_the_documented_values) {
    CHECK(to_int(ExitCode::kOk) == 0);
    CHECK(to_int(ExitCode::kPartial) == 1);
    CHECK(to_int(ExitCode::kBadArguments) == 2);
    CHECK(to_int(ExitCode::kAborted) == 3);
    CHECK(to_int(ExitCode::kCancelled) == 4);
}
