/// @file update.hpp
/// @brief The opt-in update check: versions, GitHub's answer, when a weekly check is due, and the texts.
///
/// Everything here is pure and runs without a network, so tests feed it fixed answers. The network itself is in
/// update_online.cpp, which only exists in a build with HOUSE_UPDATE_CHECK ON and takt::net; a build without it
/// has update_offline.cpp, where check_online() says that the package manager updates Housewerk. The check only tells
/// the user that a newer version exists and where its page is: it never downloads or installs anything, and it sends
/// nothing but one request with the version in the User-Agent.

#ifndef HOUSE_FEATURES_UPDATE_UPDATE_HPP
#define HOUSE_FEATURES_UPDATE_UPDATE_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "platform/expected.hpp"
#include "takt/core/status.hpp"

namespace house::update {

/// The one place that names where releases are looked up.
inline constexpr std::string_view kReleaseHost{"api.github.com"};
inline constexpr std::string_view kReleaseTarget{"/repos/Emre-Balci/housewerk/releases/latest"};
/// Shown when GitHub's answer has no usable page address.
inline constexpr std::string_view kReleasesPage{"https://github.com/Emre-Balci/housewerk/releases"};
/// The longest answer read; a longer one is refused rather than cut.
inline constexpr std::size_t kMaxBodyBytes{static_cast<std::size_t>(512U) * 1024U};
/// The whole request may take this long.
inline constexpr std::uint32_t kRequestTimeoutSeconds{10U};
/// The weekly check runs at most this often.
inline constexpr std::int64_t kCheckIntervalSeconds{static_cast<std::int64_t>(7) * 24 * 60 * 60};

/// A version "MAJOR.MINOR.PATCH", with a note whether it carried a pre-release suffix ("-rc1").
struct Version final {
    std::uint32_t major{0U};
    std::uint32_t minor{0U};
    std::uint32_t patch{0U};
    bool prerelease{false};
};

/// Reads "1.2.3", "v1.2.3", "1.2.3-rc1" or "1.2.3+build" (a suffix after '-' marks a pre-release; one after '+' is
/// ignored). @return kInvalidArgument for anything else (missing parts, signs, letters, more than 9 digits a part).
[[nodiscard]] Expected<Version> parse_version(std::string_view text);

/// @return true when @p latest is a release newer than @p current. A pre-release is never offered as the newest; a
///         current version that is a pre-release is older than the release with the same numbers.
[[nodiscard]] bool is_newer(const Version& latest, const Version& current);

/// What GitHub says about the latest release.
struct Release final {
    std::string tag;  ///< "tag_name", e.g. "v0.2.0"
    std::string url;  ///< "html_url", the page of the release
};

/// Reads the answer of the releases API: `tag_name` and `html_url`; other members are skipped.
/// @return kInvalidArgument for malformed JSON or a missing or not text `tag_name`.
[[nodiscard]] Expected<Release> parse_release(std::string_view json);

enum class Outcome : std::uint8_t {
    kUpToDate,  ///< the latest release is not newer than this one
    kNewer,     ///< a newer release exists
    kFailed,    ///< no answer could be had or used
    kNotBuilt,  ///< this program was built without the update check
};

struct CheckResult final {
    Outcome outcome{Outcome::kFailed};
    takt::Status status{takt::Status::kOk};  ///< what failed, for kFailed
    std::string current;                     ///< this program's version
    std::string latest;                      ///< the latest release's version, without a leading 'v'
    std::string url;                         ///< the page of the latest release
    std::string message;                     ///< one honest sentence for the user
};

/// Turns the transport's status, GitHub's HTTP status and body into a result. A 404 or 403 (a private repository, no
/// release yet, a rate limit) and every network error become a kFailed with a sentence saying what happened, never a
/// claim that Housewerk is up to date.
[[nodiscard]] CheckResult evaluate_answer(takt::Status transport, std::int32_t http_status, std::string_view body,
                                          std::string_view current);

/// @return true when the weekly check may run now: the user turned it on, this is not root, and a week has passed
///         since @p last (0 for never; a clock that went back counts as a week).
[[nodiscard]] bool check_is_due(bool enabled, bool running_as_root, std::int64_t last, std::int64_t now) noexcept;

/// @return the User-Agent of the request: "housewerk/" and the version, nothing about the user or the machine.
[[nodiscard]] std::string user_agent(std::string_view current);

/// @return true when this program can reach GitHub (built with HOUSE_UPDATE_CHECK and takt::net).
[[nodiscard]] bool network_built() noexcept;

/// Asks GitHub for the latest release and compares it with @p current. Blocking (up to the timeout): never on the
/// window's thread. In a build without the check: kNotBuilt, with the sentence that the package manager updates it.
[[nodiscard]] CheckResult check_online(std::string_view current);

/// @return the sentence of a build without the update check.
[[nodiscard]] std::string_view not_built_message() noexcept;

}  // namespace house::update

#endif  // HOUSE_FEATURES_UPDATE_UPDATE_HPP
