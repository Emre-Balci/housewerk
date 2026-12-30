#include "catalog/system_packages.hpp"

#include <algorithm>
#include <set>
#include <utility>

#include "catalog/packages.hpp"
#include "catalog/tagged_caches.hpp"
#include "core/model/item_builder.hpp"
#include "core/text.hpp"

namespace house::catalog {

using core::fill;
using core::tr;

namespace {

constexpr std::string_view kRemovalTimeout{"3600"};
constexpr std::uint64_t kKibibyte{1024U};
/// Names on one command line: more are left for a later clean.
constexpr std::size_t kMaxNamesPerCommand{500U};

[[nodiscard]] std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && ((text.front() == ' ') || (text.front() == '\t') || (text.front() == '\r'))) {
        text.remove_prefix(1U);
    }
    while (!text.empty() && ((text.back() == ' ') || (text.back() == '\t') || (text.back() == '\r'))) {
        text.remove_suffix(1U);
    }
    return text;
}

[[nodiscard]] std::vector<std::string_view> split(std::string_view text, const char separator) {
    std::vector<std::string_view> parts{};
    // Each pass takes one part and its separator.
    while (true) {
        const std::size_t end{text.find(separator)};
        parts.push_back(text.substr(0U, end));
        if (end == std::string_view::npos) {
            break;
        }
        text.remove_prefix(end + 1U);
    }
    return parts;
}

[[nodiscard]] std::uint64_t number_of(const std::string_view text) noexcept {
    std::uint64_t value{0U};
    constexpr std::size_t kMaxDigits{15U};
    for (std::size_t index{0U}; (index < text.size()) && (index < kMaxDigits); ++index) {
        if ((text[index] < '0') || (text[index] > '9')) {
            break;
        }
        value = (value * 10U) + static_cast<std::uint64_t>(text[index] - '0');
    }
    return value;
}

/// A package name usable on a command line and in an id: no blanks, no option, no wildcard.
[[nodiscard]] bool plain_name(const std::string& name) noexcept {
    return !name.empty() && (name.front() != '-') && (name.find_first_of(" \t*?[") == std::string::npos);
}

[[nodiscard]] std::string list_text(const std::vector<std::string>& names) {
    std::string text{};
    for (const std::string& name : names) {
        text += text.empty() ? "" : ", ";
        text += name;
    }
    return text;
}

/// An item removing @p names with @p command (the names appended), measured by package-size.
[[nodiscard]] core::Item removal_item(std::string id, std::string name, std::string description,
                                      const core::Group group, std::vector<std::string> command,
                                      const std::string& manager, const std::vector<std::string>& names,
                                      const bool checked) {
    std::vector<std::string> packages{};
    for (const std::string& package : names) {
        if (plain_name(package) && (packages.size() < kMaxNamesPerCommand)) {
            packages.push_back(package);
        }
    }
    for (const std::string& package : packages) {
        command.push_back(package);
    }
    return core::ItemBuilder{std::move(id), std::move(name), group}
        .description(std::move(description) + " Packages: " + list_text(packages) + ".")
        .tag("packages")
        .system_scope()
        .action("run")
        .action_list("command", std::move(command))
        .action_parameter("interruptible", "false")
        .action_parameter("timeout", std::string{kRemovalTimeout})
        .probe("package-size")
        .probe_parameter("manager", manager)
        .probe_list("packages", packages)
        .checked_by_default(checked)
        .take();
}

}  // namespace

std::vector<DpkgPackage> parse_dpkg_list(const std::string_view output) {
    std::vector<DpkgPackage> packages{};
    for (const std::string_view line : split(output, '\n')) {
        const std::vector<std::string_view> fields{split(line, '\t')};
        if (fields.size() < 5U) {
            continue;
        }
        DpkgPackage package{};
        package.status = std::string{trim(fields[0])};
        package.name = std::string{trim(fields[1])};
        package.bytes = number_of(trim(fields[2])) * kKibibyte;
        const std::string_view priority{trim(fields[4])};
        package.essential = (trim(fields[3]) == "yes") || (priority == "required") || (priority == "important");
        if (!package.name.empty()) {
            packages.push_back(std::move(package));
        }
    }
    return packages;
}

std::vector<std::string> parse_apt_removals(const std::string_view output) {
    std::vector<std::string> names{};
    for (const std::string_view line : split(output, '\n')) {
        if (line.substr(0U, 5U) == "Remv ") {
            const std::string_view rest{line.substr(5U)};
            names.emplace_back(rest.substr(0U, rest.find(' ')));
        }
    }
    return names;
}

std::vector<std::string> parse_names(const std::string_view output) {
    std::vector<std::string> names{};
    for (const std::string_view line : split(output, '\n')) {
        const std::string_view name{trim(line)};
        if (!name.empty()) {
            names.emplace_back(name);
        }
    }
    return names;
}

std::uint64_t parse_pacman_sizes(const std::string_view output) {
    std::uint64_t total{0U};
    for (const std::string_view line : split(output, '\n')) {
        if (line.substr(0U, 14U) != "Installed Size") {
            continue;
        }
        const std::size_t colon{line.find(':')};
        if (colon == std::string_view::npos) {
            continue;
        }
        const std::string_view value{trim(line.substr(colon + 1U))};
        // "1.50 MiB": whole and two decimals in binary units.
        const std::uint64_t whole{number_of(value)};
        const std::size_t dot{value.find('.')};
        const std::uint64_t hundredths{(dot == std::string_view::npos) ? 0U : number_of(value.substr(dot + 1U, 2U))};
        std::uint64_t factor{1U};
        if (value.find("KiB") != std::string_view::npos) {
            factor = kKibibyte;
        } else if (value.find("MiB") != std::string_view::npos) {
            factor = kKibibyte * kKibibyte;
        } else if (value.find("GiB") != std::string_view::npos) {
            factor = kKibibyte * kKibibyte * kKibibyte;
        } else {
            // Bytes.
        }
        total += (whole * factor) + ((hundredths * factor) / 100U);
    }
    return total;
}

void SystemPackagesProvider::provide(const core::CatalogContext& context, core::ItemSink& sink) const {
    static_cast<void>(context);
    provide_apt(sink);
    provide_dnf(sink);
    provide_pacman(sink);
}

void SystemPackagesProvider::provide_apt(core::ItemSink& sink) const {
    const std::string listed{ask_program({"dpkg-query", "-W",
                                          "-f=${db:Status-Abbrev}\t${Package}\t"
                                          "${Installed-Size}\t${Essential}\t${Priority}\n"},
                                         search_path_)};
    if (listed.empty()) {
        return;
    }
    const std::vector<DpkgPackage> packages{parse_dpkg_list(listed)};
    const std::vector<std::string> orphans{
        parse_apt_removals(ask_program({"apt-get", "--simulate", "autoremove"}, search_path_))};
    if (!orphans.empty()) {
        sink.add(removal_item("system.apt.autoremove", "Packages nothing needs any more",
                              "Packages installed only because others needed them, and that nothing installed needs "
                              "now (what `apt autoremove` would remove, old kernels included; the running kernel is "
                              "never one of them). Removed with their configuration.",
                              core::Group::kSystem, {"apt-get", "purge", "--assumeyes"}, "dpkg", orphans, false));
    }
    std::vector<std::string> leftovers{};
    for (const DpkgPackage& package : packages) {
        if (package.status == "rc") {
            leftovers.push_back(package.name);
        }
    }
    if (!leftovers.empty()) {
        sink.add(removal_item("system.dpkg.leftover-config", "Configuration of removed packages",
                              "Configuration files that removed packages left behind (state rc in dpkg). Changes "
                              "made to them are lost, which matters only if those programs are installed again.",
                              core::Group::kSystem, {"dpkg", "--purge"}, "dpkg-config", leftovers, false));
    }
    const std::vector<std::string> manual{parse_names(ask_program({"apt-mark", "showmanual"}, search_path_))};
    const std::set<std::string, std::less<>> chosen{manual.begin(), manual.end()};
    for (const DpkgPackage& package : packages) {
        const bool large{(package.status == "ii") && (package.bytes >= kLargePackageBytes) && !package.essential};
        const bool kernel{package.name.compare(0U, 6U, "linux-") == 0};
        if (!large || kernel || (chosen.find(package.name) == chosen.end())) {
            continue;
        }
        sink.add(removal_item("packages.apt." + id_part_of(package.name), "Package: " + package.name,
                              "A package you installed. Programs and packages that need it are removed with it "
                              "(the plan shows apt's own list when it runs); install it again to get it back.",
                              core::Group::kPackages, {"apt-get", "remove", "--assumeyes"}, "dpkg", {package.name},
                              false));
    }
}

void SystemPackagesProvider::provide_dnf(core::ItemSink& sink) const {
    const std::vector<std::string> unneeded{
        parse_names(ask_program({"dnf", "repoquery", "--unneeded", "--quiet", "--qf", "%{name}\n"}, search_path_))};
    if (!unneeded.empty()) {
        sink.add(removal_item("system.dnf.autoremove", "Packages nothing needs any more",
                              "Packages installed only because others needed them, and that nothing installed needs "
                              "now (what `dnf autoremove` would remove).",
                              core::Group::kSystem, {"dnf", "remove", "--assumeyes"}, "rpm", unneeded, false));
    }
    // Old kernels: every install-only package but the two newest, never one of the running kernel.
    const std::string running{parse_names(ask_program({"uname", "-r"}, search_path_)).empty()
                                  ? std::string{}
                                  : parse_names(ask_program({"uname", "-r"}, search_path_)).front()};
    std::vector<std::string> old_kernels{};
    for (const std::string& package :
         parse_names(ask_program({"dnf", "repoquery", "--installonly", "--latest-limit=-2", "--quiet", "--qf",
                                  "%{name}-%{version}-%{release}.%{arch}\n"},
                                 search_path_))) {
        if (running.empty() || (package.find(running) == std::string::npos)) {
            old_kernels.push_back(package);
        }
    }
    if (!old_kernels.empty() && !running.empty()) {
        sink.add(removal_item("system.dnf.old-kernels", "Old kernels",
                              "Kernels older than the two newest installed. The running kernel (" + running +
                                  ") is never removed; restart into the newest one first to remove older ones.",
                              core::Group::kSystem, {"dnf", "remove", "--assumeyes"}, "rpm", old_kernels, false));
    }
}

void SystemPackagesProvider::provide_pacman(core::ItemSink& sink) const {
    const std::vector<std::string> orphans{parse_names(ask_program({"pacman", "-Qdtq"}, search_path_))};
    if (!orphans.empty()) {
        sink.add(removal_item("system.pacman.orphans", "Packages nothing needs any more",
                              "Packages installed as dependencies that nothing installed needs now (`pacman -Qdt`), "
                              "removed with their configuration and their own unneeded dependencies.",
                              core::Group::kSystem, {"pacman", "-Rns", "--noconfirm"}, "pacman", orphans, false));
    }
}

takt::Status PackageSizeProbe::validate(const core::Item& item) const {
    const std::string* const manager{item.probe.parameters.text("manager")};
    const std::vector<std::string>* const packages{item.probe.parameters.list("packages")};
    const bool valid{
        (manager != nullptr) &&
        ((*manager == "dpkg") || (*manager == "dpkg-config") || (*manager == "rpm") || (*manager == "pacman")) &&
        (packages != nullptr) && !packages->empty() && (item.probe.parameters.all().size() == 2U)};
    return valid ? takt::Status::kOk : takt::Status::kInvalidArgument;
}

core::Measurement PackageSizeProbe::measure(const core::Item& item, const core::EngineContext& context) const {
    static_cast<void>(context);
    core::Measurement measurement{};
    const std::string* const manager{item.probe.parameters.text("manager")};
    const std::vector<std::string>* const packages{item.probe.parameters.list("packages")};
    if ((manager == nullptr) || (packages == nullptr)) {
        measurement.state = core::MeasureState::kFailed;
        return measurement;
    }
    if (*manager == "dpkg-config") {
        // Removed packages keep only their configuration files: their installed size says nothing about those, and
        // they are small. Counted, not sized.
        measurement.state = core::MeasureState::kMeasured;
        measurement.files = packages->size();
        measurement.note = fill(tr("{0} packages' configuration files (small)"), {std::to_string(packages->size())});
        return measurement;
    }
    std::vector<std::string> arguments{};
    if (*manager == "dpkg") {
        arguments = {"dpkg-query", "-W", "-f=${Installed-Size}\n"};
    } else if (*manager == "rpm") {
        arguments = {"rpm", "-q", "--qf", "%{SIZE}\n"};
    } else {
        arguments = {"pacman", "-Qi"};
    }
    for (const std::string& package : *packages) {
        arguments.push_back(package);
    }
    const std::string output{ask_program(arguments, search_path_)};
    if (output.empty()) {
        measurement.state = core::MeasureState::kAbsent;
        return measurement;
    }
    if (*manager == "pacman") {
        measurement.bytes = parse_pacman_sizes(output);
    } else {
        for (const std::string& line : parse_names(output)) {
            measurement.bytes += number_of(line) * ((*manager == "dpkg") ? kKibibyte : 1U);
        }
    }
    measurement.files = packages->size();
    measurement.state = core::MeasureState::kMeasured;
    measurement.note = fill(tr("installed size, as {0} reports it"), {*manager});
    return measurement;
}

}  // namespace house::catalog
