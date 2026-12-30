#include "features/restart/restart_format.hpp"

#include <vector>

#include "core/json_text.hpp"
#include "core/text.hpp"

namespace house::restart {

using core::fill;
using core::tr;

namespace {

/// Process ids listed in a sentence; the rest are counted.
constexpr std::size_t kPidsShown{10U};
/// Files listed in the text output; JSON lists every one kept.
constexpr std::size_t kFilesInText{3U};

[[nodiscard]] std::string joined(const std::vector<std::string>& parts, const std::string_view separator) {
    std::string text{};
    for (const std::string& part : parts) {
        if (!text.empty()) {
            text += separator;
        }
        text += part;
    }
    return text;
}

[[nodiscard]] bool is_service(const Kind kind) noexcept {
    return (kind == Kind::kSystemManager) || (kind == Kind::kSystemService);
}

[[nodiscard]] bool is_user_service(const Kind kind) noexcept {
    return (kind == Kind::kUserManager) || (kind == Kind::kUserService);
}

[[nodiscard]] bool is_program(const Kind kind) noexcept {
    return (kind == Kind::kContainer) || (kind == Kind::kProgram);
}

/// @return "1 service", "2 services"... in English, for the Nagios line.
[[nodiscard]] std::string english_count(const std::size_t count, const std::string_view one,
                                        const std::string_view many) {
    return std::to_string(count) + " " + std::string{(count == 1U) ? one : many};
}

void write_strings(takt::JsonWriter& writer, const std::vector<std::string>& values) {
    writer.begin_array(takt::JsonLayout::kInline);
    for (const std::string& value : values) {
        writer.string(value);
    }
    writer.end_array();
}

void write_restart(takt::JsonWriter& writer, const Restart& restart) {
    writer.begin_object();
    writer.key("kind");
    writer.string(kind_name(restart.kind));
    writer.key("unit");
    writer.string(restart.unit);
    writer.key("session");
    writer.string(restart.session);
    writer.key("uid");
    writer.unsigned_number(restart.uid);
    writer.key("user");
    writer.string(restart.user);
    writer.key("command");
    writer.string(restart.command);
    writer.key("caution");
    writer.boolean(restart.caution);
    writer.key("pids");
    writer.begin_array(takt::JsonLayout::kInline);
    for (const std::int32_t pid : restart.pids) {
        writer.signed_number(pid);
    }
    writer.end_array();
    writer.key("names");
    write_strings(writer, restart.names);
    writer.key("files");
    write_strings(writer, restart.files);
    writer.key("more_files");
    writer.unsigned_number(restart.more_files);
    writer.end_object();
}

void write_reboot(takt::JsonWriter& writer, const RebootCheck& reboot) {
    writer.begin_object();
    writer.key("needed");
    writer.boolean(reboot.needed());
    writer.key("container");
    writer.string(reboot.container);
    writer.key("kernel_checked");
    writer.boolean(reboot.kernel_checked);
    writer.key("running");
    writer.string(reboot.running);
    writer.key("newest");
    writer.string(reboot.newest);
    writer.key("newer_kernel");
    writer.boolean(reboot.newer_kernel);
    writer.key("running_removed");
    writer.boolean(reboot.running_removed);
    writer.key("flagged");
    writer.boolean(reboot.flagged);
    writer.key("flagged_by");
    write_strings(writer, reboot.flagged_by);
    writer.end_object();
}

/// One section of the text: a heading, then each restart of @p wanted kinds with what to do.
void add_section(std::string& text, const Report& report, bool (*const wanted)(Kind), const std::string_view heading) {
    bool first{true};
    for (const Restart& restart : report.restarts) {
        if (!wanted(restart.kind)) {
            continue;
        }
        if (first) {
            text += "\n";
            text += heading;
            text += "\n";
            first = false;
        }
        text += "  " + title_text(restart) + "\n";
        text += "    " + advice_text(restart) + "\n";
        text += "    " + processes_text(restart) + "\n";
        text += "    " + files_text(restart) + "\n";
    }
}

}  // namespace

std::string_view kind_name(const Kind kind) noexcept {
    std::string_view name{"program"};
    if (kind == Kind::kSystemManager) {
        name = "system-manager";
    } else if (kind == Kind::kSystemService) {
        name = "system-service";
    } else if (kind == Kind::kUserManager) {
        name = "user-manager";
    } else if (kind == Kind::kUserService) {
        name = "user-service";
    } else if (kind == Kind::kSession) {
        name = "session";
    } else if (kind == Kind::kContainer) {
        name = "container";
    } else {
        // A program.
    }
    return name;
}

std::string reboot_text(const RebootCheck& reboot) {
    std::vector<std::string> reasons{};
    if (reboot.running_removed) {
        reasons.push_back(reboot.newest.empty()
                              ? fill(tr("the running kernel {0} was removed by an upgrade."), {reboot.running})
                              : fill(tr("the running kernel {0} was removed by an upgrade; {1} is installed."),
                                     {reboot.running, reboot.newest}));
    } else if (reboot.newer_kernel) {
        reasons.push_back(fill(tr("kernel {0} is installed, {1} runs."), {reboot.newest, reboot.running}));
    } else {
        // The running kernel is the newest installed (or kernels were not compared).
    }
    if (reboot.flagged) {
        reasons.push_back(reboot.flagged_by.empty()
                              ? std::string{tr("the system asks for it (/run/reboot-required).")}
                              : fill(tr("the system asks for it (/run/reboot-required), for {0}."),
                                     {joined(reboot.flagged_by, ", ")}));
    }
    if (!reasons.empty()) {
        return fill(tr("Reboot needed: {0}"), {joined(reasons, " ")});
    }
    if (reboot.container == "wsl") {
        return std::string{tr("Reboot: not checked: under WSL the kernel comes from Windows (wsl --update).")};
    }
    if (!reboot.container.empty()) {
        return fill(tr("Reboot: not checked: this system runs in a container ({0}), on its host's kernel."),
                    {reboot.container});
    }
    if (!reboot.kernel_checked) {
        return std::string{
            tr("Reboot: no installed kernels were found to compare (no /usr/lib/modules); the system "
               "does not ask for a reboot either.")};
    }
    return fill(tr("No reboot needed: the running kernel {0} is the newest installed."), {reboot.running});
}

std::string advice_text(const Restart& restart) {
    std::string text{};
    if (restart.kind == Kind::kSystemManager) {
        text = fill(tr("Run: {0} (systemd starts its new version; services keep running)."), {restart.command});
    } else if (restart.kind == Kind::kSystemService) {
        text = fill(tr("Run: {0}"), {restart.command});
        if (restart.caution) {
            text += " ";
            text +=
                tr("Careful: restarting it can end sessions, the desktop or the network connection; a reboot "
                   "may be gentler.");
        }
    } else if ((restart.kind == Kind::kUserManager) || (restart.kind == Kind::kUserService)) {
        text = fill(tr("As {0}: {1}"), {restart.user, restart.command});
    } else if (restart.kind == Kind::kSession) {
        text = std::string{tr("Log out of this session and back in (for SSH: disconnect and connect again).")};
    } else if (restart.kind == Kind::kContainer) {
        text = std::string{tr("Restart the container.")};
    } else {
        text = std::string{tr("Restart the program.")};
    }
    return text;
}

std::string processes_text(const Restart& restart) {
    std::vector<std::string> pids{};
    for (std::size_t index{0U}; (index < restart.pids.size()) && (index < kPidsShown); ++index) {
        pids.push_back(std::to_string(restart.pids[index]));
    }
    std::string list{joined(pids, ", ")};
    if (restart.pids.size() > kPidsShown) {
        list = fill(tr("{0} and {1} more"), {list, std::to_string(restart.pids.size() - kPidsShown)});
    }
    return fill((restart.pids.size() == 1U) ? tr("Process {0} ({1}).") : tr("Processes {0} ({1})."),
                {list, joined(restart.names, ", ")});
}

std::string files_text(const Restart& restart) {
    std::vector<std::string> shown{};
    for (std::size_t index{0U}; (index < restart.files.size()) && (index < kFilesInText); ++index) {
        shown.push_back(restart.files[index]);
    }
    const std::size_t more{(restart.files.size() - shown.size()) + restart.more_files};
    const std::string list{joined(shown, ", ")};
    return (more == 0U) ? fill(tr("Runs removed or replaced code: {0}."), {list})
                        : fill(tr("Runs removed or replaced code: {0} and {1} more."), {list, std::to_string(more)});
}

std::string title_text(const Restart& restart) {
    std::string text{};
    if ((restart.kind == Kind::kSystemManager) || (restart.kind == Kind::kSystemService) ||
        (restart.kind == Kind::kContainer)) {
        text = restart.unit;
    } else if ((restart.kind == Kind::kUserManager) || (restart.kind == Kind::kUserService)) {
        text = fill(tr("{0} of {1}"), {restart.unit, restart.user});
    } else if (restart.kind == Kind::kSession) {
        text = fill(tr("session {0} of {1}"), {restart.session, restart.user});
    } else {
        text = fill(tr("{0} of {1}"), {joined(restart.names, ", "), restart.user});
    }
    return text;
}

std::string coverage_text(const Report& report) {
    if (report.root || (report.unreadable == 0U)) {
        return std::string{};
    }
    return fill((report.unreadable == 1U) ? tr("{0} process of another user could not be read: run as root (sudo) "
                                               "to see every service.")
                                          : tr("{0} processes of other users could not be read: run as root (sudo) "
                                               "to see every service."),
                {std::to_string(report.unreadable)});
}

std::string nothing_text(const Report& report) {
    return (report.root || (report.unreadable == 0U))
               ? std::string{tr("Nothing runs removed or replaced code: no service or program needs a restart.")}
               : std::string{tr("None of the processes that could be read runs removed or replaced code.")};
}

std::string render_text(const Report& report) {
    std::string text{reboot_text(report.reboot)};
    text += "\n";
    add_section(text, report, is_service, tr("Services to restart:"));
    add_section(text, report, is_user_service, tr("User services to restart:"));
    add_section(
        text, report, [](const Kind kind) { return kind == Kind::kSession; },
        tr("Sessions to log out of and back in:"));
    add_section(text, report, is_program, tr("Programs to restart:"));
    if (report.restarts.empty()) {
        text += "\n";
        text += nothing_text(report);
        text += "\n";
    }
    const std::string coverage{coverage_text(report)};
    if (!coverage.empty()) {
        text += "\n" + coverage + "\n";
    }
    if (!text.empty() && (text.back() == '\n')) {
        text.pop_back();
    }
    return text;
}

std::string render_json(const Report& report) {
    return core::write_json(2U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("root");
        writer.boolean(report.root);
        writer.key("processes");
        writer.unsigned_number(report.processes);
        writer.key("unreadable");
        writer.unsigned_number(report.unreadable);
        writer.key("reboot");
        write_reboot(writer, report.reboot);
        writer.key("restarts");
        writer.begin_array();
        for (const Restart& restart : report.restarts) {
            write_restart(writer, restart);
        }
        writer.end_array();
        writer.end_object();
    });
}

NagiosReport nagios_report(const Report& report) {
    NagiosReport nagios{};
    if (!report.root) {
        nagios.state = NagiosState::kUnknown;
        nagios.line = "RESTART UNKNOWN - run as root: other users' processes, and so the services, cannot be read";
        return nagios;
    }
    const Counts counts{count(report)};
    std::vector<std::string> parts{};
    const RebootCheck& reboot{report.reboot};
    if (reboot.running_removed) {
        parts.push_back("reboot needed (running kernel " + reboot.running + " removed)");
    } else if (reboot.newer_kernel) {
        parts.push_back("reboot needed (kernel " + reboot.newest + " installed, " + reboot.running + " runs)");
    } else if (reboot.flagged) {
        parts.emplace_back("reboot needed (/run/reboot-required)");
    } else {
        // No reboot.
    }
    std::vector<std::string> what{};
    if (counts.services > 0U) {
        what.push_back(english_count(counts.services, "service", "services"));
    }
    if (counts.user_services > 0U) {
        what.push_back(english_count(counts.user_services, "user service", "user services"));
    }
    if (counts.sessions > 0U) {
        what.push_back(english_count(counts.sessions, "session", "sessions"));
    }
    if (counts.programs > 0U) {
        what.push_back(english_count(counts.programs, "program", "programs"));
    }
    if (!what.empty()) {
        parts.push_back(joined(what, ", ") + " to restart");
    }
    nagios.state = report.anything() ? NagiosState::kWarning : NagiosState::kOk;
    nagios.line = std::string{"RESTART "} + (report.anything() ? "WARNING - " : "OK - ") +
                  (parts.empty() ? std::string{"nothing to restart"} : joined(parts, "; ")) +
                  " | services=" + std::to_string(counts.services) +
                  ";;;0 user_services=" + std::to_string(counts.user_services) +
                  ";;;0 sessions=" + std::to_string(counts.sessions) +
                  ";;;0 programs=" + std::to_string(counts.programs) + ";;;0 reboot=" + (reboot.needed() ? "1" : "0") +
                  ";;;0;1";
    return nagios;
}

}  // namespace house::restart
