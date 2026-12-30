#include <unistd.h>

#include <string>
#include <vector>

#include "platform/interactive.hpp"
#include "platform/spawn.hpp"
#include "test_framework.hpp"

namespace {

using house::platform::file_owner;
using house::platform::run_interactive;

[[nodiscard]] std::string program(const std::string& name) {
    const house::Expected<std::string> found{house::platform::find_program(name)};
    return found.has_value() ? found.value() : std::string{};
}

}  // namespace

TEST_CASE(run_interactive_returns_the_exit_status) {
    const std::string yes{program("true")};
    const std::string no{program("false")};
    CHECK(!yes.empty());
    CHECK(!no.empty());
    const house::Expected<int> ok{run_interactive({yes})};
    CHECK(ok.has_value());
    CHECK(ok.value() == 0);
    const house::Expected<int> failed{run_interactive({no})};
    CHECK(failed.has_value());
    CHECK(failed.value() == 1);
}

TEST_CASE(run_interactive_refuses_a_relative_or_missing_program) {
    CHECK(run_interactive({}).status() == takt::Status::kInvalidArgument);
    CHECK(run_interactive({"true"}).status() == takt::Status::kInvalidArgument);
    CHECK(run_interactive({"/no/such/program"}).status() == takt::Status::kNotFound);
}

TEST_CASE(file_owner_of_a_regular_file_only) {
    const house::Expected<std::uint32_t> owner{file_owner("/proc/self/exe")};
    CHECK(!owner.has_value());  // a link
    CHECK(file_owner("/no/such/file").status() == takt::Status::kNotFound);
    CHECK(file_owner("/").status() == takt::Status::kInvalidArgument);
    const house::Expected<std::uint32_t> passwd{file_owner("/etc/passwd")};
    CHECK(passwd.has_value());
    CHECK(passwd.value() == 0U);
}
