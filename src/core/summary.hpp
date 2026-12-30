/// @file summary.hpp
/// @brief A machine at a glance: what `housewerk summary --json` prints on each server and `housewerk fleet` reads back
///        (docs/FEATURES.md, 9, item 8): what the cleaner could free by group, the free space of each local file
///        system, and what needs a restart or a reboot.
///
/// The JSON is an interface between versions of Housewerk on different machines: "summary" is its schema number, new
/// fields may be added, and a reader skips the ones it does not know.

#ifndef HOUSE_CORE_SUMMARY_HPP
#define HOUSE_CORE_SUMMARY_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "platform/expected.hpp"
#include "takt/json/json_writer.hpp"

namespace house::core {

/// The schema written; a reader accepts this one and refuses newer ones.
inline constexpr std::uint32_t kSummarySchema{1U};
/// The most groups and file systems read back, against a runaway document.
inline constexpr std::size_t kMaxSummaryEntries{256U};

/// What the cleaner could free in one group.
struct SummaryGroup final {
    std::string group;  ///< group_name()
    std::uint64_t bytes{0U};
    std::uint64_t items{0U};
};

/// One local file system.
struct SummaryFileSystem final {
    std::string mount;
    std::uint64_t total{0U};
    std::uint64_t available{0U};  ///< for unprivileged users
};

/// What needs a restart (counts of check-restart's report).
struct SummaryRestart final {
    std::uint64_t services{0U};  ///< system services and systemd
    std::uint64_t user_services{0U};
    std::uint64_t sessions{0U};
    std::uint64_t programs{0U};  ///< programs and containers
    bool reboot{false};
    std::uint64_t unreadable{0U};  ///< processes that could not be read (without root)

    [[nodiscard]] std::uint64_t restarts() const noexcept {
        return services + user_services + sessions + programs;
    }
};

struct MachineSummary final {
    std::uint32_t schema{kSummarySchema};
    std::string host;
    std::string version;
    bool light{false};
    bool root{false};
    std::int64_t time{0};     ///< when it was made, seconds since the epoch
    bool complete{true};      ///< every item was measured in time
    std::uint64_t bytes{0U};  ///< the scan's total (items counted in the total)
    std::uint64_t items{0U};
    std::uint64_t unmeasured{0U};  ///< items that could not be measured
    std::vector<SummaryGroup> groups;
    std::vector<SummaryFileSystem> file_systems;
    SummaryRestart restart;
};

/// Writes @p summary as one JSON object to @p writer (inside a larger document: `housewerk fleet --json`).
void write_summary(takt::JsonWriter& writer, const MachineSummary& summary);

/// @return @p summary as one JSON document (indented by @p indent; 0 is one line).
[[nodiscard]] std::string summary_json(const MachineSummary& summary, std::uint32_t indent);

/// @return the summary in @p json; kInvalidArgument for text that is not one (or a newer schema: kNotSupported).
[[nodiscard]] Expected<MachineSummary> parse_summary(std::string_view json);

}  // namespace house::core

#endif  // HOUSE_CORE_SUMMARY_HPP
