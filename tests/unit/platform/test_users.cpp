#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "platform/environment.hpp"
#include "platform/expected.hpp"
#include "platform/system_roots.hpp"
#include "platform/users.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

using house::platform::Account;
using house::platform::Identity;
using house::platform::UidRange;
using house::platform::Variables;

constexpr const char* kPasswd{
    "root:x:0:0:root:/root:/bin/bash\n"
    "# a comment\n"
    "daemon:x:1:1:daemon:/usr/sbin:/usr/sbin/nologin\n"
    "nobody:x:65534:65534:nobody:/nonexistent:/usr/sbin/nologin\n"
    "ana:x:1000:1000:Ana,,,:/home/ana/:/bin/bash\n"
    "bob:x:1001:1001::/home/bob:/bin/false\n"
    "svc:x:1002:1002::/:/bin/sh\n"
    "bad:x:notanumber:1:::/bin/sh\n"
    "short:x:5\n"
    "+nisuser::::::\n"
    "dots:x:1003:1003::/home/../etc:/bin/sh\n"};

[[nodiscard]] bool write_file(const std::string& path, const char* const text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    return (stream != nullptr) && (std::fputs(text, stream) >= 0) && (std::fclose(stream) == 0);
}

}  // namespace

TEST_CASE(passwd_lines_are_parsed_and_bad_ones_skipped) {
    const std::vector<Account> accounts{house::platform::parse_passwd(kPasswd)};
    REQUIRE(accounts.size() == 7U);
    CHECK(accounts[0U].name == "root");
    CHECK(accounts[3U].name == "ana");
    CHECK(accounts[3U].uid == 1000U);
    CHECK(accounts[3U].home == "/home/ana");
    CHECK(accounts[3U].shell == "/bin/bash");
    // A home with ".." is not trusted: the account stays, with no home.
    CHECK(accounts[6U].name == "dots");
    CHECK(accounts[6U].home.empty());
}

TEST_CASE(people_are_told_from_system_accounts) {
    const std::vector<Account> accounts{house::platform::parse_passwd(kPasswd)};
    const UidRange range{};
    std::vector<std::string> people{};
    for (const Account& account : accounts) {
        if (house::platform::is_person(account, range)) {
            people.push_back(account.name);
        }
    }
    // root (uid 0), daemon, nobody, bob (/bin/false), svc (home "/") and dots (no home) are not people.
    CHECK(people == std::vector<std::string>{"ana"});
}

TEST_CASE(login_defs_set_the_uid_range) {
    const UidRange range{house::platform::parse_login_defs("# x\nUID_MIN\t\t 500\nUID_MAX 2000\nUID_MINX 7\n")};
    CHECK(range.min == 500U);
    CHECK(range.max == 2000U);
    const UidRange broken{house::platform::parse_login_defs("UID_MIN 3000\nUID_MAX 2000\n")};
    CHECK(broken.min == 1000U);
    CHECK(broken.max == 60000U);
}

TEST_CASE(accounts_are_read_from_a_fixture_tree) {
    const test::TempDirectory folder{};
    REQUIRE(::mkdir(folder.entry("etc").c_str(), 0700) == 0);
    REQUIRE(write_file(folder.entry("etc/passwd"), kPasswd));
    REQUIRE(write_file(folder.entry("etc/login.defs"), "UID_MIN 1001\n"));
    const house::platform::SystemRoots roots{folder.path()};
    const house::Expected<std::vector<Account>> accounts{house::platform::read_accounts(roots)};
    REQUIRE(accounts.has_value());
    CHECK(accounts.value().size() == 7U);
    CHECK(house::platform::read_uid_range(roots).min == 1001U);
    const Account* const ana{house::platform::find_account(accounts.value(), "ana")};
    REQUIRE(ana != nullptr);
    CHECK(house::platform::find_account(accounts.value(), 1000U) == ana);
    CHECK(house::platform::find_account(accounts.value(), 4242U) == nullptr);
}

TEST_CASE(an_empty_fixture_has_no_accounts) {
    const test::TempDirectory folder{};
    const house::platform::SystemRoots roots{folder.path()};
    CHECK(house::platform::read_accounts(roots).status() == takt::Status::kNotFound);
    CHECK(house::platform::read_uid_range(roots).min == 1000U);
}

TEST_CASE(the_real_system_lists_this_process_account) {
    const house::Expected<std::vector<Account>> accounts{
        house::platform::read_accounts(house::platform::SystemRoots{})};
    REQUIRE(accounts.has_value());
    CHECK(house::platform::find_account(accounts.value(), ::getuid()) != nullptr);
}

TEST_CASE(accounts_listed_by_several_threads_are_not_mixed_up) {
    // The window's jobs do this. Without a lock the entries of one listing end up in another.
    const auto listing = []() {
        std::string text{};
        const house::Expected<std::vector<Account>> accounts{
            house::platform::read_accounts(house::platform::SystemRoots{})};
        for (const Account& account : accounts.has_value() ? accounts.value() : std::vector<Account>{}) {
            text += account.name + ':' + std::to_string(account.uid) + ':' + account.home + '\n';
        }
        return text;
    };
    const std::string expected{listing()};
    std::atomic<std::uint32_t> wrong{0U};
    std::vector<std::thread> threads{};
    for (std::uint32_t thread{0U}; thread < 4U; ++thread) {
        threads.emplace_back([&]() {
            for (std::uint32_t round{0U}; round < 25U; ++round) {
                wrong += (listing() == expected) ? 0U : 1U;
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    CHECK(!expected.empty());
    CHECK(wrong.load() == 0U);
}

TEST_CASE(identity_of_a_normal_user_targets_itself) {
    const Identity identity{house::platform::make_identity(1000U, 1000U, Variables{{"SUDO_UID", "1001"}})};
    CHECK(!identity.is_root());
    CHECK(!identity.has_invoker);  // SUDO_UID is not trusted without root
    CHECK(identity.has_target());
    CHECK(identity.target_uid() == 1000U);
}

TEST_CASE(identity_under_sudo_or_pkexec_targets_the_invoker) {
    const Identity sudo{house::platform::make_identity(0U, 0U, Variables{{"SUDO_UID", "1000"}})};
    CHECK(sudo.is_root());
    CHECK(sudo.has_target());
    CHECK(sudo.target_uid() == 1000U);
    const Identity both{
        house::platform::make_identity(0U, 0U, Variables{{"SUDO_UID", "1000"}, {"PKEXEC_UID", "1001"}})};
    CHECK(both.target_uid() == 1001U);
}

TEST_CASE(identity_of_root_alone_has_no_target) {
    CHECK(!house::platform::make_identity(0U, 0U, Variables{}).has_target());
    CHECK(!house::platform::make_identity(0U, 0U, Variables{{"SUDO_UID", "0"}}).has_target());
    CHECK(!house::platform::make_identity(0U, 0U, Variables{{"SUDO_UID", "12x"}}).has_target());
    CHECK(!house::platform::make_identity(0U, 0U, Variables{{"SUDO_UID", ""}}).has_target());
}
