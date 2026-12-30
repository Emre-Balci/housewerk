#include "features/update/update.hpp"

#include <utility>

#include "core/json_text.hpp"
#include "core/text.hpp"
#include "takt/json/json_reader.hpp"
#include "takt/protocol/text.hpp"

namespace house::update {

using core::fill;
using core::tr;

namespace {

constexpr std::size_t kMaxDigits{9U};
constexpr std::int32_t kHttpOk{200};
constexpr std::int32_t kHttpForbidden{403};
constexpr std::int32_t kHttpNotFound{404};
constexpr std::int32_t kHttpTooManyRequests{429};

/// Reads digits from @p text at @p position up to the next '.', '-', '+' or the end.
[[nodiscard]] bool read_number(const std::string_view text, std::size_t& position, std::uint32_t& value) {
    value = 0U;
    std::size_t digits{0U};
    while ((position < text.size()) && (text[position] >= '0') && (text[position] <= '9') && (digits <= kMaxDigits)) {
        value = (value * 10U) + static_cast<std::uint32_t>(text[position] - '0');
        ++position;
        ++digits;
    }
    return (digits >= 1U) && (digits <= kMaxDigits);
}

/// @return true when @p text is a page address that is safe to show: https, printable ASCII without spaces.
[[nodiscard]] bool is_plain_https_url(const std::string_view text) {
    bool plain{text.substr(0U, 8U) == "https://" && (text.size() > 8U) && (text.size() <= 512U)};
    for (std::size_t index{0U}; plain && (index < text.size()); ++index) {
        plain = (text[index] > ' ') && (text[index] < '\x7F');
    }
    return plain;
}

[[nodiscard]] std::string http_failure_message(const std::int32_t http_status) {
    std::string text{};
    if (http_status == kHttpNotFound) {
        text =
            std::string{tr("GitHub has no published release to report (the repository may be private, or have no "
                           "release yet): the update check cannot say whether a newer version exists.")};
    } else if ((http_status == kHttpForbidden) || (http_status == kHttpTooManyRequests)) {
        text =
            std::string{tr("GitHub refused the request (a rate limit, or a private repository): the update check "
                           "cannot say whether a newer version exists. Try again later.")};
    } else {
        text = fill(tr("GitHub answered HTTP {0}: the update check cannot say whether a newer version exists."),
                    {std::to_string(http_status)});
    }
    return text;
}

[[nodiscard]] std::string transport_failure_message(const takt::Status transport) {
    std::string text{};
    if (transport == takt::Status::kTimeout) {
        text = fill(tr("GitHub did not answer within {0} seconds."), {std::to_string(kRequestTimeoutSeconds)});
    } else if (transport == takt::Status::kDisconnected) {
        text = std::string{tr("GitHub could not be reached (no network, or the connection broke).")};
    } else if (transport == takt::Status::kResourceLimit) {
        text = std::string{tr("GitHub's answer was larger than the limit this check reads, so it was not used.")};
    } else {
        text = std::string{tr("The connection to GitHub failed (a network or certificate problem).")};
    }
    return text + " " + std::string{tr("The update check cannot say whether a newer version exists.")};
}

[[nodiscard]] CheckResult failure(const takt::Status status, std::string_view current, std::string message) {
    CheckResult result{};
    result.outcome = Outcome::kFailed;
    result.status = status;
    result.current = std::string{current};
    result.message = std::move(message);
    return result;
}

}  // namespace

Expected<Version> parse_version(const std::string_view text) {
    std::size_t position{(!text.empty() && (text.front() == 'v')) ? 1U : 0U};
    Version version{};
    bool ok{read_number(text, position, version.major)};
    ok = ok && (position < text.size()) && (text[position] == '.');
    ++position;
    ok = ok && read_number(text, position, version.minor);
    ok = ok && (position < text.size()) && (text[position] == '.');
    ++position;
    ok = ok && read_number(text, position, version.patch);
    if (ok && (position < text.size())) {
        if (text[position] == '-') {
            version.prerelease = (position + 1U) < text.size();
            ok = version.prerelease;
        } else {
            ok = (text[position] == '+') && ((position + 1U) < text.size());
        }
    }
    return ok ? Expected<Version>::success(version) : Expected<Version>::failure(takt::Status::kInvalidArgument);
}

bool is_newer(const Version& latest, const Version& current) {
    bool newer{false};
    if (!latest.prerelease) {
        if (latest.major != current.major) {
            newer = latest.major > current.major;
        } else if (latest.minor != current.minor) {
            newer = latest.minor > current.minor;
        } else if (latest.patch != current.patch) {
            newer = latest.patch > current.patch;
        } else {
            newer = current.prerelease;
        }
    }
    return newer;
}

Expected<Release> parse_release(const std::string_view json) {
    Release release{};
    takt::JsonReader reader{core::json_span(json)};
    takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (core::json_name_is(name, "tag_name")) {
            member = core::read_json_string(reader, release.tag);
        } else if (core::json_name_is(name, "html_url")) {
            member = core::read_json_string(reader, release.url);
        } else {
            member = reader.skip_value();
        }
        return member;
    })};
    if (takt::is_ok(status)) {
        status = reader.finish();
    }
    if (takt::is_ok(status) && release.tag.empty()) {
        status = takt::Status::kInvalidArgument;
    }
    return takt::is_ok(status) ? Expected<Release>::success(std::move(release))
                               : Expected<Release>::failure(takt::Status::kInvalidArgument);
}

CheckResult evaluate_answer(const takt::Status transport, const std::int32_t http_status, const std::string_view body,
                            const std::string_view current) {
    if (!takt::is_ok(transport)) {
        return failure(transport, current, transport_failure_message(transport));
    }
    if (http_status != kHttpOk) {
        return failure(takt::Status::kNotFound, current, http_failure_message(http_status));
    }
    const Expected<Release> release{parse_release(body)};
    const Expected<Version> latest{release.has_value() ? parse_version(release.value().tag)
                                                       : Expected<Version>::failure(takt::Status::kInvalidArgument)};
    const Expected<Version> running{parse_version(current)};
    if (!latest.has_value() || !running.has_value()) {
        return failure(takt::Status::kInvalidArgument, current,
                       std::string{tr("GitHub's answer could not be understood, so the update check cannot say "
                                      "whether a newer version exists.")});
    }
    CheckResult result{};
    result.current = std::string{current};
    result.latest = release.value().tag.substr((release.value().tag.front() == 'v') ? 1U : 0U);
    result.url = is_plain_https_url(release.value().url) ? release.value().url : std::string{kReleasesPage};
    if (is_newer(latest.value(), running.value())) {
        result.outcome = Outcome::kNewer;
        result.message =
            fill(tr("Housewerk {0} is available (this is {1}): {2}"), {result.latest, result.current, result.url});
    } else {
        result.outcome = Outcome::kUpToDate;
        result.message =
            fill(tr("Housewerk {0} is up to date (the latest release is {1})."), {result.current, result.latest});
    }
    return result;
}

bool check_is_due(const bool enabled, const bool running_as_root, const std::int64_t last,
                  const std::int64_t now) noexcept {
    return enabled && !running_as_root && ((last <= 0) || (now < last) || ((now - last) >= kCheckIntervalSeconds));
}

std::string user_agent(const std::string_view current) {
    return "housewerk/" + std::string{current};
}

std::string_view not_built_message() noexcept {
    return tr("This Housewerk was built without the update check: your package manager updates it.");
}

}  // namespace house::update
