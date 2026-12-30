// /proc/net/dev, an interface's operstate and the utmp file: parsers on made-up text and bytes, readers on a fixture
// tree.

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "platform/expected.hpp"
#include "platform/net_files.hpp"
#include "platform/system_roots.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

using house::Expected;
using house::platform::InterfaceCounters;
using house::platform::LoginRecord;
using house::platform::SystemRoots;
using takt::Status;

[[nodiscard]] bool make_folders(const std::string& path) {
    bool ok{true};
    for (std::size_t index{1U}; ok && (index <= path.size()); ++index) {
        if ((index == path.size()) || (path[index] == '/')) {
            const std::string part{path.substr(0U, index)};
            ok = (::mkdir(part.c_str(), 0700) == 0) || (::access(part.c_str(), F_OK) == 0);
        }
    }
    return ok;
}

[[nodiscard]] bool write_bytes(const std::string& path, const std::string_view bytes) {
    if (!make_folders(path.substr(0U, path.rfind('/')))) {
        return false;
    }
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    bool ok{stream != nullptr};
    if (ok) {
        ok = (std::fwrite(bytes.data(), 1U, bytes.size(), stream) == bytes.size());
        ok = (std::fclose(stream) == 0) && ok;
    }
    return ok;
}

constexpr std::string_view kNetDev{
    "Inter-|   Receive                                                |  Transmit\n"
    " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier "
    "compressed\n"
    "    lo:  123456     100    0    0    0     0          0         0   123456     100    0    0    0     0       0 "
    "         0\n"
    "  eth0: 9876543210 70000   3    4    0     0          0        12 1234567  50000    5    6    0     0       0 "
    "         0\n"
    "broken: 1 2 3\n"
    "nocolon 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16\n"};

/// One utmp record as glibc lays it out (bits/utmp.h).
[[nodiscard]] std::string utmp_record(const std::int16_t type, const std::int32_t pid, const std::string& line,
                                      const std::string& user, const std::string& host, const std::int32_t seconds) {
    std::string record(house::platform::kUtmpRecordBytes, '\0');
    std::memcpy(record.data(), &type, sizeof(type));
    std::memcpy(&record[4], &pid, sizeof(pid));
    std::memcpy(&record[8], line.data(), std::min<std::size_t>(line.size(), 32U));
    std::memcpy(&record[44], user.data(), std::min<std::size_t>(user.size(), 32U));
    std::memcpy(&record[76], host.data(), std::min<std::size_t>(host.size(), 256U));
    std::memcpy(&record[340], &seconds, sizeof(seconds));
    return record;
}

[[nodiscard]] std::vector<std::uint8_t> bytes_of(const std::string& text) {
    return {text.begin(), text.end()};
}

}  // namespace

TEST_CASE(net_dev_lines_give_each_interface_counters) {
    const std::vector<InterfaceCounters> interfaces{house::platform::parse_net_dev(kNetDev)};
    REQUIRE(interfaces.size() == 2U);
    CHECK(interfaces[0].name == "lo");
    CHECK(interfaces[0].received_bytes == 123456U);
    CHECK(interfaces[1].name == "eth0");
    CHECK(interfaces[1].received_bytes == 9876543210ULL);
    CHECK(interfaces[1].received_packets == 70000U);
    CHECK(interfaces[1].received_errors == 3U);
    CHECK(interfaces[1].received_dropped == 4U);
    CHECK(interfaces[1].sent_bytes == 1234567U);
    CHECK(interfaces[1].sent_packets == 50000U);
    CHECK(interfaces[1].sent_errors == 5U);
    CHECK(interfaces[1].sent_dropped == 6U);
    CHECK(house::platform::parse_net_dev("").empty());
}

TEST_CASE(net_dev_and_operstate_are_read_from_a_fixture_tree) {
    const test::TempDirectory folder{};
    REQUIRE(write_bytes(folder.path() + "/proc/net/dev", kNetDev));
    REQUIRE(write_bytes(folder.path() + "/sys/class/net/eth0/operstate", "up\n"));
    const SystemRoots roots{folder.path()};
    const Expected<std::vector<InterfaceCounters>> interfaces{house::platform::read_net_dev(roots)};
    REQUIRE(interfaces.has_value());
    CHECK(interfaces.value().size() == 2U);
    CHECK(house::platform::read_operstate(roots, "eth0") == "up");
    CHECK(house::platform::read_operstate(roots, "wlan9").empty());
    CHECK(house::platform::read_operstate(roots, "../eth0").empty());
    CHECK(house::platform::read_operstate(roots, "..").empty());
    CHECK(house::platform::read_operstate(roots, "").empty());
    CHECK(house::platform::read_net_dev(SystemRoots{folder.path() + "/none"}).status() == Status::kNotFound);
}

TEST_CASE(utmp_keeps_logged_in_users_only) {
    std::string bytes{utmp_record(7, 4242, "pts/0", "alice", "203.0.113.9", 1700000000)};
    bytes += utmp_record(8, 4243, "pts/1", "bob", "", 1700000100);                 // DEAD_PROCESS
    bytes += utmp_record(2, 0, "~", "reboot", "6.8.0", 1690000000);                // BOOT_TIME
    bytes += utmp_record(7, 4244, "tty1", "", "", 1700000200);                     // no user
    bytes += utmp_record(7, 4245, "tty2", std::string(32U, 'c'), "", 1700000300);  // a full, unterminated name
    bytes += std::string(100U, 'x');                                               // a partial record
    const std::vector<std::uint8_t> raw{bytes_of(bytes)};
    const std::vector<LoginRecord> records{
        house::platform::parse_utmp(takt::Span<const std::uint8_t>{raw.data(), raw.size()})};
    REQUIRE(records.size() == 2U);
    CHECK(records[0].user == "alice");
    CHECK(records[0].line == "pts/0");
    CHECK(records[0].host == "203.0.113.9");
    CHECK(records[0].pid == 4242);
    CHECK(records[0].login_seconds == 1700000000);
    CHECK(records[1].user == std::string(32U, 'c'));
    CHECK(records[1].host.empty());
}

TEST_CASE(utmp_is_read_without_ended_sessions) {
    const test::TempDirectory folder{};
    const std::string bytes{utmp_record(7, 100, "pts/0", "alice", "192.0.2.1", 1700000000) +
                            utmp_record(7, 101, "pts/1", "gone", "192.0.2.2", 1700000000)};
    REQUIRE(write_bytes(folder.path() + "/run/utmp", bytes));
    REQUIRE(write_bytes(folder.path() + "/proc/100/stat",
                        "100 (sshd) S 1 100 100 0 -1 0 0 0 0 0 1 1 0 0 20 0 1 0 5000 1000000 100 0 0 0\n"));
    const Expected<std::vector<LoginRecord>> logins{house::platform::read_logins(SystemRoots{folder.path()})};
    REQUIRE(logins.has_value());
    REQUIRE(logins.value().size() == 1U);
    CHECK(logins.value()[0].user == "alice");

    // /var/run/utmp when /run/utmp is missing; none at all is kNotFound.
    const test::TempDirectory old{};
    REQUIRE(write_bytes(old.path() + "/var/run/utmp", bytes));
    CHECK(house::platform::read_logins(SystemRoots{old.path()}).has_value());
    const test::TempDirectory none{};
    CHECK(house::platform::read_logins(SystemRoots{none.path()}).status() == Status::kNotFound);
}

TEST_CASE(utmp_that_is_not_a_regular_file_is_refused) {
    const test::TempDirectory folder{};
    REQUIRE(make_folders(folder.path() + "/run"));
    REQUIRE(::mkfifo((folder.path() + "/run/utmp").c_str(), 0600) == 0);
    CHECK(house::platform::read_logins(SystemRoots{folder.path()}).status() == Status::kPermissionDenied);

    const test::TempDirectory linked{};
    REQUIRE(write_bytes(linked.path() + "/real", utmp_record(7, 1, "pts/0", "alice", "", 1)));
    REQUIRE(make_folders(linked.path() + "/run"));
    REQUIRE(::symlink((linked.path() + "/real").c_str(), (linked.path() + "/run/utmp").c_str()) == 0);
    CHECK(house::platform::read_logins(SystemRoots{linked.path()}).status() == Status::kPermissionDenied);
}
