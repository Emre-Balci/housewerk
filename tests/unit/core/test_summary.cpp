// A machine's summary: the JSON written by `housewerk summary --json` reads back the same, unknown fields are skipped,
// and what is not a summary (or a newer one) is refused.

#include <string>

#include "core/summary.hpp"
#include "test_framework.hpp"

using house::core::MachineSummary;

TEST_CASE(summary_json_round_trip) {
    MachineSummary summary{};
    summary.host = "web \"1\"";
    summary.version = "1.2.3";
    summary.light = true;
    summary.root = true;
    summary.time = 1800000000;
    summary.complete = false;
    summary.bytes = 5000U;
    summary.items = 2U;
    summary.unmeasured = 1U;
    summary.groups.push_back(house::core::SummaryGroup{"safe", 3000U, 1U});
    summary.groups.push_back(house::core::SummaryGroup{"system", 2000U, 1U});
    summary.file_systems.push_back(house::core::SummaryFileSystem{"/", 100U, 40U});
    summary.restart.services = 1U;
    summary.restart.user_services = 2U;
    summary.restart.sessions = 3U;
    summary.restart.programs = 4U;
    summary.restart.reboot = true;
    summary.restart.unreadable = 5U;
    for (const std::uint32_t indent : {0U, 2U}) {
        const house::Expected<MachineSummary> read{
            house::core::parse_summary(house::core::summary_json(summary, indent))};
        REQUIRE(read.has_value());
        const MachineSummary& back{read.value()};
        CHECK(back.host == summary.host);
        CHECK(back.version == "1.2.3");
        CHECK(back.light);
        CHECK(back.root);
        CHECK(back.time == 1800000000);
        CHECK(!back.complete);
        CHECK(back.bytes == 5000U);
        CHECK(back.items == 2U);
        CHECK(back.unmeasured == 1U);
        REQUIRE(back.groups.size() == 2U);
        CHECK(back.groups[1].group == "system");
        CHECK(back.groups[1].bytes == 2000U);
        REQUIRE(back.file_systems.size() == 1U);
        CHECK(back.file_systems[0].available == 40U);
        CHECK(back.restart.restarts() == 10U);
        CHECK(back.restart.reboot);
        CHECK(back.restart.unreadable == 5U);
    }
}

TEST_CASE(summary_reader_skips_new_fields_and_refuses_others) {
    const house::Expected<MachineSummary> extra{house::core::parse_summary(
        R"({"summary": 1, "host": "a", "later": {"x": [1, 2]}, "scan": {"bytes": 7, "new": true}})")};
    REQUIRE(extra.has_value());
    CHECK(extra.value().host == "a");
    CHECK(extra.value().bytes == 7U);
    CHECK(house::core::parse_summary(R"({"host": "a"})").status() == takt::Status::kInvalidArgument);
    CHECK(house::core::parse_summary(R"({"summary": 2})").status() == takt::Status::kNotSupported);
    CHECK(house::core::parse_summary(R"({"summary": 1} trailing)").status() == takt::Status::kInvalidArgument);
    CHECK(house::core::parse_summary("").status() == takt::Status::kInvalidArgument);
    CHECK(house::core::parse_summary(R"({"summary": "1"})").status() == takt::Status::kInvalidArgument);
}
