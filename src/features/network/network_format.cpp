#include "features/network/network_format.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "core/clock.hpp"
#include "core/columns.hpp"
#include "core/format.hpp"
#include "core/json_text.hpp"
#include "core/text.hpp"

namespace house::network {

using core::Columns;
using core::cut_lines;
using core::fill;
using core::sparkline;
using core::tr;

namespace {

constexpr std::size_t kPidsShown{3U};
constexpr std::int64_t kSecondsPerMinute{60};
constexpr std::int64_t kSecondsPerHour{3600};
constexpr std::int64_t kSecondsPerDay{86400};
constexpr std::int64_t kDaysShownInHours{2};
constexpr std::string_view kIndent{"  "};

[[nodiscard]] std::string joined(const std::vector<std::string>& parts, const std::string_view separator) {
    std::string text{};
    for (const std::string& part : parts) {
        text += text.empty() ? part : (std::string{separator} + part);
    }
    return text;
}

[[nodiscard]] std::string ports_text(const std::vector<std::uint16_t>& ports) {
    std::vector<std::string> parts{};
    parts.reserve(ports.size());
    for (const std::uint16_t port : ports) {
        parts.push_back(std::to_string(port));
    }
    return joined(parts, ", ");
}

/// "… and 12 more (--top=N shows more)" after a list cut at @p shown rows of @p total.
[[nodiscard]] std::string more_line(const std::size_t shown, const std::size_t total) {
    return (total > shown) ? (std::string{kIndent} +
                              fill(tr("... and {0} more (--top=N shows more)"), {std::to_string(total - shown)}) + "\n")
                           : std::string{};
}

[[nodiscard]] std::string direction_text(const Connection& connection) {
    if (connection.loopback) {
        return std::string{tr("this machine")};
    }
    return std::string{connection.inbound ? tr("in") : tr("out")};
}

[[nodiscard]] std::string usage_text(const Report& report, const std::size_t top) {
    std::string text{"\n" + std::string{tr("Interfaces")} + "\n"};
    if (!report.has_interfaces) {
        return text + std::string{kIndent} + std::string{tr("/proc/net/dev could not be read.")} + "\n";
    }
    const bool rates{std::any_of(report.interfaces.begin(), report.interfaces.end(),
                                 [](const InterfaceUsage& row) { return row.has_rates; })};
    Columns interfaces{{std::string{tr("Name")}, std::string{tr("State")}, std::string{tr("Receiving")},
                        std::string{tr("Sending")}, std::string{tr("Received")}, std::string{tr("Sent")},
                        std::string{tr("Errors")}, std::string{tr("Dropped")}}};
    for (const InterfaceUsage& row : report.interfaces) {
        interfaces.add({row.name, row.state.empty() ? std::string{"-"} : row.state,
                        row.has_rates ? rate_text(row.received_per_second) : std::string{"-"},
                        row.has_rates ? rate_text(row.sent_per_second) : std::string{"-"},
                        core::format_bytes(row.received_bytes), core::format_bytes(row.sent_bytes),
                        std::to_string(row.errors), std::to_string(row.dropped)});
    }
    text += interfaces.render();
    if (!rates) {
        text += std::string{kIndent} + std::string{tr("Received and sent: since each interface came up.")} + "\n";
    }

    text += "\n" + std::string{tr("Processes using the network")} + "\n";
    if (report.processes.empty()) {
        return text + std::string{kIndent} + std::string{tr("None could be seen.")} + "\n";
    }
    Columns processes{{std::string{tr("PID")}, std::string{tr("Program")}, std::string{tr("User")},
                       std::string{tr("Connections")}, std::string{tr("Listening")}, std::string{tr("Receiving")},
                       std::string{tr("Sending")}}};
    const std::size_t shown{std::min(report.processes.size(), top)};
    for (std::size_t index{0U}; index < shown; ++index) {
        const ProcessUsage& row{report.processes[index]};
        processes.add({std::to_string(row.pid), row.name, row.user, std::to_string(row.connections),
                       std::to_string(row.listening),
                       row.has_rates ? rate_text(row.received_per_second) : std::string{"-"},
                       row.has_rates ? rate_text(row.sent_per_second) : std::string{"-"}});
    }
    text += processes.render() + more_line(shown, report.processes.size());
    return text;
}

[[nodiscard]] std::string ports_section(const Report& report, const std::size_t top) {
    std::string text{"\n" + std::string{tr("Ports in use")} + "\n"};
    if (report.ports.empty()) {
        return text + std::string{kIndent} + std::string{tr("No program waits for connections.")} + "\n";
    }
    Columns ports{{std::string{tr("Port")}, std::string{tr("Protocol")}, std::string{tr("Address")},
                   std::string{tr("Program")}, std::string{tr("User")}, std::string{tr("Connections")}}};
    const std::size_t shown{std::min(report.ports.size(), top)};
    for (std::size_t index{0U}; index < shown; ++index) {
        const ListeningPort& row{report.ports[index]};
        std::string address{(row.local.address == "*") ? std::string{tr("every address")} : row.local.address};
        if (row.loopback) {
            address += " " + std::string{tr("(this machine only)")};
        }
        ports.add(
            {std::to_string(row.local.port), protocol_name(row.protocol), address, owners_text(row.owners), row.user,
             (row.protocol == platform::SocketProtocol::kTcp) ? std::to_string(row.connections) : std::string{"-"}});
    }
    text += ports.render() + more_line(shown, report.ports.size());
    return text;
}

[[nodiscard]] std::string connections_section(const Report& report, const std::size_t top) {
    const std::string heading{fill(tr("Connections ({0})"), {std::to_string(report.connections.size())})};
    std::string text{"\n" + heading + "\n"};
    if (report.connections.empty()) {
        text += std::string{kIndent} + std::string{tr("None.")} + "\n";
    } else {
        Columns connections{{std::string{tr("Protocol")}, std::string{tr("Local")}, std::string{tr("Remote")},
                             std::string{tr("State")}, std::string{tr("Direction")}, std::string{tr("Program")},
                             std::string{tr("User")}, std::string{tr("Moved")}, std::string{tr("Rate")}}};
        const std::size_t shown{std::min(report.connections.size(), top)};
        for (std::size_t index{0U}; index < shown; ++index) {
            const Connection& row{report.connections[index]};
            connections.add({protocol_name(row.protocol), endpoint_text(row.local), endpoint_text(row.remote),
                             state_name(row.state), direction_text(row), owners_text(row.owners), row.user,
                             row.has_bytes ? core::format_bytes(row.bytes) : std::string{"-"},
                             row.has_rate ? rate_text(row.bytes_per_second) : std::string{"-"}});
        }
        text += connections.render() + more_line(shown, report.connections.size());
    }
    return text;
}

[[nodiscard]] std::string who_section(const Report& report, const std::size_t top, const std::int64_t now) {
    std::string text{"\n" + std::string{tr("Connected to this machine")} + "\n"};
    if (report.peers.empty()) {
        text += std::string{kIndent} + std::string{tr("No other machine is connected to a port of this one.")} + "\n";
    } else {
        Columns peers{{std::string{tr("From")}, std::string{tr("Connections")}, std::string{tr("To ports")},
                       std::string{tr("Programs")}}};
        const std::size_t shown{std::min(report.peers.size(), top)};
        for (std::size_t index{0U}; index < shown; ++index) {
            const Peer& row{report.peers[index]};
            peers.add({row.address, std::to_string(row.connections), ports_text(row.ports),
                       row.programs.empty() ? std::string{"-"} : joined(row.programs, ", ")});
        }
        text += peers.render() + more_line(shown, report.peers.size());
    }

    text += "\n" + std::string{tr("Logged in")} + "\n";
    if (!report.has_logins) {
        return text + std::string{kIndent} +
               std::string{tr("Not known: this system keeps no login records (/run/utmp).")} + "\n";
    }
    if (report.logins.empty()) {
        return text + std::string{kIndent} + std::string{tr("Nobody.")} + "\n";
    }
    Columns logins{
        {std::string{tr("User")}, std::string{tr("Terminal")}, std::string{tr("From")}, std::string{tr("For")}}};
    const std::size_t shown{std::min(report.logins.size(), top)};
    for (std::size_t index{0U}; index < shown; ++index) {
        const Login& row{report.logins[index]};
        logins.add({row.user, row.line.empty() ? std::string{"-"} : row.line,
                    row.host.empty() ? std::string{tr("this machine")} : row.host,
                    duration_text(now - row.login_seconds)});
    }
    text += logins.render() + more_line(shown, report.logins.size());
    return text;
}

void write_endpoint(takt::JsonWriter& writer, const std::string_view name, const Endpoint& endpoint) {
    writer.key(name);
    writer.begin_object(takt::JsonLayout::kInline);
    writer.key("address");
    writer.string(endpoint.address);
    writer.key("port");
    writer.unsigned_number(endpoint.port);
    writer.end_object();
}

void write_owners(takt::JsonWriter& writer, const std::vector<Owner>& owners) {
    writer.key("processes");
    writer.begin_array(takt::JsonLayout::kInline);
    for (const Owner& owner : owners) {
        writer.begin_object(takt::JsonLayout::kInline);
        writer.key("pid");
        writer.signed_number(owner.pid);
        writer.key("name");
        writer.string(owner.name);
        writer.end_object();
    }
    writer.end_array();
}

void write_usage(takt::JsonWriter& writer, const Report& report, const std::size_t top) {
    writer.key("interfaces");
    writer.begin_array();
    for (const InterfaceUsage& row : report.interfaces) {
        writer.begin_object(takt::JsonLayout::kInline);
        writer.key("name");
        writer.string(row.name);
        writer.key("state");
        writer.string(row.state);
        writer.key("received_bytes");
        writer.unsigned_number(row.received_bytes);
        writer.key("sent_bytes");
        writer.unsigned_number(row.sent_bytes);
        writer.key("errors");
        writer.unsigned_number(row.errors);
        writer.key("dropped");
        writer.unsigned_number(row.dropped);
        if (row.has_rates) {
            writer.key("received_per_second");
            writer.unsigned_number(row.received_per_second);
            writer.key("sent_per_second");
            writer.unsigned_number(row.sent_per_second);
        }
        writer.end_object();
    }
    writer.end_array();
    writer.key("processes");
    writer.begin_array();
    const std::size_t shown{std::min(report.processes.size(), top)};
    for (std::size_t index{0U}; index < shown; ++index) {
        const ProcessUsage& row{report.processes[index]};
        writer.begin_object(takt::JsonLayout::kInline);
        writer.key("pid");
        writer.signed_number(row.pid);
        writer.key("name");
        writer.string(row.name);
        writer.key("uid");
        writer.unsigned_number(row.uid);
        writer.key("user");
        writer.string(row.user);
        writer.key("connections");
        writer.unsigned_number(row.connections);
        writer.key("listening");
        writer.unsigned_number(row.listening);
        if (row.has_rates) {
            writer.key("received_per_second");
            writer.unsigned_number(row.received_per_second);
            writer.key("sent_per_second");
            writer.unsigned_number(row.sent_per_second);
        }
        writer.end_object();
    }
    writer.end_array();
}

void write_ports(takt::JsonWriter& writer, const Report& report, const std::size_t top) {
    writer.key("ports");
    writer.begin_array();
    const std::size_t shown{std::min(report.ports.size(), top)};
    for (std::size_t index{0U}; index < shown; ++index) {
        const ListeningPort& row{report.ports[index]};
        writer.begin_object(takt::JsonLayout::kInline);
        writer.key("protocol");
        writer.string(protocol_name(row.protocol));
        write_endpoint(writer, "local", row.local);
        writer.key("loopback");
        writer.boolean(row.loopback);
        writer.key("uid");
        writer.unsigned_number(row.uid);
        writer.key("user");
        writer.string(row.user);
        write_owners(writer, row.owners);
        writer.key("connections");
        writer.unsigned_number(row.connections);
        writer.end_object();
    }
    writer.end_array();
}

void write_connections(takt::JsonWriter& writer, const Report& report, const std::size_t top) {
    writer.key("connections");
    writer.begin_array();
    const std::size_t shown{std::min(report.connections.size(), top)};
    for (std::size_t index{0U}; index < shown; ++index) {
        const Connection& row{report.connections[index]};
        writer.begin_object(takt::JsonLayout::kInline);
        writer.key("protocol");
        writer.string(protocol_name(row.protocol));
        write_endpoint(writer, "local", row.local);
        write_endpoint(writer, "remote", row.remote);
        writer.key("state");
        writer.string(state_name(row.state));
        writer.key("inbound");
        writer.boolean(row.inbound);
        writer.key("loopback");
        writer.boolean(row.loopback);
        writer.key("uid");
        writer.unsigned_number(row.uid);
        writer.key("user");
        writer.string(row.user);
        write_owners(writer, row.owners);
        if (row.has_bytes) {
            writer.key("bytes");
            writer.unsigned_number(row.bytes);
        }
        if (row.has_rate) {
            writer.key("bytes_per_second");
            writer.unsigned_number(row.bytes_per_second);
        }
        writer.end_object();
    }
    writer.end_array();
    writer.key("closing");
    writer.unsigned_number(report.time_wait);
}

void write_who(takt::JsonWriter& writer, const Report& report, const std::size_t top) {
    writer.key("peers");
    writer.begin_array();
    const std::size_t shown{std::min(report.peers.size(), top)};
    for (std::size_t index{0U}; index < shown; ++index) {
        const Peer& row{report.peers[index]};
        writer.begin_object(takt::JsonLayout::kInline);
        writer.key("address");
        writer.string(row.address);
        writer.key("connections");
        writer.unsigned_number(row.connections);
        writer.key("ports");
        writer.begin_array(takt::JsonLayout::kInline);
        for (const std::uint16_t port : row.ports) {
            writer.unsigned_number(port);
        }
        writer.end_array();
        writer.key("programs");
        writer.begin_array(takt::JsonLayout::kInline);
        for (const std::string& program : row.programs) {
            writer.string(program);
        }
        writer.end_array();
        writer.end_object();
    }
    writer.end_array();
    writer.key("logins_known");
    writer.boolean(report.has_logins);
    writer.key("logins");
    writer.begin_array();
    const std::size_t logins{std::min(report.logins.size(), top)};
    for (std::size_t index{0U}; index < logins; ++index) {
        const Login& row{report.logins[index]};
        writer.begin_object(takt::JsonLayout::kInline);
        writer.key("user");
        writer.string(row.user);
        writer.key("terminal");
        writer.string(row.line);
        writer.key("host");
        writer.string(row.host);
        writer.key("since");
        writer.string(core::format_utc(row.login_seconds));
        writer.end_object();
    }
    writer.end_array();
}

}  // namespace

std::string protocol_name(const platform::SocketProtocol protocol) {
    return (protocol == platform::SocketProtocol::kTcp) ? std::string{"tcp"} : std::string{"udp"};
}

std::string state_name(const std::uint8_t state) {
    // The kernel's names (include/net/tcp_states.h), as ss prints them.
    static constexpr std::array<std::string_view, 13U> kNames{
        "unknown", "established", "syn-sent", "syn-received", "fin-wait-1", "fin-wait-2",      "time-wait",
        "close",   "close-wait",  "last-ack", "listen",       "closing",    "new-syn-received"};
    return std::string{(state < kNames.size()) ? kNames[state] : kNames[0]};
}

std::string endpoint_text(const Endpoint& endpoint) {
    const std::string port{std::to_string(endpoint.port)};
    if (endpoint.address.find(':') != std::string::npos) {
        return "[" + endpoint.address + "]:" + port;
    }
    return endpoint.address + ":" + port;
}

std::string owners_text(const std::vector<Owner>& owners) {
    if (owners.empty()) {
        return std::string{"-"};
    }
    std::string pids{};
    const std::size_t shown{std::min(owners.size(), kPidsShown)};
    for (std::size_t index{0U}; index < shown; ++index) {
        pids += ((index == 0U) ? "" : ", ") + std::to_string(owners[index].pid);
    }
    if (owners.size() == 1U) {
        return fill(tr("{0} (pid {1})"), {owners.front().name, pids});
    }
    if (owners.size() > shown) {
        return fill(tr("{0} (pids {1} and {2} more)"),
                    {owners.front().name, pids, std::to_string(owners.size() - shown)});
    }
    return fill(tr("{0} (pids {1})"), {owners.front().name, pids});
}

std::string rate_text(const std::uint64_t bytes_per_second) {
    return fill(tr("{0}/s"), {core::format_bytes(bytes_per_second)});
}

std::string duration_text(const std::int64_t seconds) {
    const std::int64_t value{std::max<std::int64_t>(seconds, 0)};
    if (value < kSecondsPerHour) {
        return fill(tr("{0} min"), {std::to_string(value / kSecondsPerMinute)});
    }
    if (value < (kDaysShownInHours * kSecondsPerDay)) {
        return fill(tr("{0} h {1} min"), {std::to_string(value / kSecondsPerHour),
                                          std::to_string((value % kSecondsPerHour) / kSecondsPerMinute)});
    }
    return fill(tr("{0} days"), {std::to_string(value / kSecondsPerDay)});
}

std::vector<std::string> report_notes(const Report& report) {
    std::vector<std::string> notes{};
    if (report.hidden_sockets > 0U) {
        notes.push_back(fill(tr("The programs behind {0} sockets of other users are hidden: run it as root to see "
                                "them."),
                             {std::to_string(report.hidden_sockets)}));
    }
    if (!report.has_tcp) {
        notes.push_back(fill(tr("The kernel gave no TCP table (sock_diag: {0}): ports and connections are missing."),
                             {takt::to_string(report.tcp_status)}));
    }
    if (!report.has_udp) {
        notes.push_back(fill(tr("The kernel gave no UDP table (sock_diag: {0}): UDP ports are missing."),
                             {takt::to_string(report.udp_status)}));
    }
    if (report.time_wait > 0U) {
        notes.push_back(fill(tr("{0} TCP connections that are closing (time-wait) are not listed: --all lists them."),
                             {std::to_string(report.time_wait)}));
    }
    notes.emplace_back(
        tr("Only this machine's network namespace is shown: containers with their own network are "
           "not."));
    return notes;
}

std::string render_text(const Report& report, const Sections& sections, const std::size_t top, const std::int64_t now) {
    const Sections shown{sections.or_all()};
    std::string text{};
    if (report.seconds > 0.0) {
        text += fill(tr("The network, measured over {0} s."), {std::to_string(std::lround(report.seconds))}) + "\n";
    } else {
        text += std::string{tr("The network now.")} + "\n";
    }
    if (shown.usage) {
        text += usage_text(report, top);
    }
    if (shown.ports) {
        text += ports_section(report, top);
    }
    if (shown.connections) {
        text += connections_section(report, top);
    }
    if (shown.who) {
        text += who_section(report, top, now);
    }
    const std::vector<std::string> notes{report_notes(report)};
    if (!notes.empty()) {
        text += "\n";
    }
    for (const std::string& note : notes) {
        text += fill(tr("Note: {0}"), {note}) + "\n";
    }
    return text;
}

std::string render_json(const Report& report, const Sections& sections, const std::size_t top) {
    const Sections shown{sections.or_all()};
    return core::write_json(2U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("seconds");
        writer.number(report.seconds, 1U);
        writer.key("root");
        writer.boolean(report.root);
        if (shown.usage) {
            write_usage(writer, report, top);
        }
        if (shown.ports) {
            write_ports(writer, report, top);
        }
        if (shown.connections) {
            write_connections(writer, report, top);
        }
        if (shown.who) {
            write_who(writer, report, top);
        }
        writer.key("hidden_sockets");
        writer.unsigned_number(report.hidden_sockets);
        writer.key("notes");
        writer.begin_array();
        for (const std::string& note : report_notes(report)) {
            writer.string(note);
        }
        writer.end_array();
        writer.end_object();
    });
}

std::string render_watch_screen(const WatchSample& sample, const WatchHistory& history, const std::uint32_t interval,
                                const std::uint32_t width) {
    // The sparklines take what the line leaves: "In   1023.9 MiB/s  " and "  peak 1023.9 MiB/s" around them.
    constexpr std::size_t kAroundSparkline{40U};
    constexpr std::size_t kDefaultSparkline{60U};
    const std::size_t room{(width > kAroundSparkline) ? (width - kAroundSparkline) : kDefaultSparkline};
    const std::size_t blocks{std::min(room, kWatchHistory)};
    std::string text{fill(tr("The network, live: every {0} s, Ctrl+C ends. {1}"),
                          {std::to_string(interval), core::format_utc(sample.wall_seconds)})};
    text += "\n\n";
    Columns totals{{std::string{}, std::string{}, std::string{}, std::string{}}};
    totals.add({std::string{tr("In")}, rate_text(sample.received_per_second), sparkline(history.received(), blocks),
                fill(tr("peak {0}"), {rate_text(history.peak_received())})});
    totals.add({std::string{tr("Out")}, rate_text(sample.sent_per_second), sparkline(history.sent(), blocks),
                fill(tr("peak {0}"), {rate_text(history.peak_sent())})});
    // The header row of these columns is empty: drop its line.
    const std::string rendered{totals.render()};
    text += rendered.substr(rendered.find('\n') + 1U);
    text +=
        "  " +
        fill(tr("Connections to other machines: {0} ({1} in); ports in use: {2}"),
             {std::to_string(sample.connections), std::to_string(sample.inbound), std::to_string(sample.listening)}) +
        "\n";

    text += "\n" + std::string{tr("Interfaces")} + "\n";
    Columns interfaces{{std::string{tr("Name")}, std::string{tr("State")}, std::string{tr("Receiving")},
                        std::string{tr("Sending")}, std::string{tr("Errors")}, std::string{tr("Dropped")}}};
    for (const InterfaceUsage& row : sample.interfaces) {
        interfaces.add({row.name, row.state.empty() ? std::string{"-"} : row.state,
                        row.has_rates ? rate_text(row.received_per_second) : std::string{"-"},
                        row.has_rates ? rate_text(row.sent_per_second) : std::string{"-"}, std::to_string(row.errors),
                        std::to_string(row.dropped)});
    }
    text += interfaces.render();

    text += "\n" + std::string{tr("Busiest programs")} + "\n";
    if (sample.processes.empty()) {
        text += std::string{kIndent} + std::string{tr("None could be seen.")} + "\n";
    } else {
        Columns processes{{std::string{tr("PID")}, std::string{tr("Program")}, std::string{tr("User")},
                           std::string{tr("Connections")}, std::string{tr("Receiving")}, std::string{tr("Sending")}}};
        for (const ProcessUsage& row : sample.processes) {
            processes.add({std::to_string(row.pid), row.name, row.user, std::to_string(row.connections),
                           rate_text(row.received_per_second), rate_text(row.sent_per_second)});
        }
        text += processes.render();
    }
    if (sample.hidden_sockets > 0U) {
        text += "\n" +
                fill(tr("Note: the programs behind {0} sockets of other users are hidden: run it as root to see "
                        "them."),
                     {std::to_string(sample.hidden_sockets)}) +
                "\n";
    }
    return cut_lines(text, width);
}

std::string render_watch_line(const WatchSample& sample) {
    std::string line{fill(tr("{0}  in {1}  out {2}  connections {3}"),
                          {core::format_utc(sample.wall_seconds), rate_text(sample.received_per_second),
                           rate_text(sample.sent_per_second), std::to_string(sample.connections)})};
    if (!sample.processes.empty()) {
        const ProcessUsage& busiest{sample.processes.front()};
        line += "  " + fill(tr("busiest: {0} (pid {1}) in {2} out {3}"),
                            {busiest.name, std::to_string(busiest.pid), rate_text(busiest.received_per_second),
                             rate_text(busiest.sent_per_second)});
    }
    return line;
}

std::string render_watch_json(const WatchSample& sample) {
    std::string line{core::write_json(0U, [&sample](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("time");
        writer.string(core::format_utc(sample.wall_seconds));
        writer.key("seconds");
        writer.number(sample.seconds, 1U);
        writer.key("received_per_second");
        writer.unsigned_number(sample.received_per_second);
        writer.key("sent_per_second");
        writer.unsigned_number(sample.sent_per_second);
        writer.key("connections");
        writer.unsigned_number(sample.connections);
        writer.key("inbound");
        writer.unsigned_number(sample.inbound);
        writer.key("listening");
        writer.unsigned_number(sample.listening);
        writer.key("hidden_sockets");
        writer.unsigned_number(sample.hidden_sockets);
        writer.key("interfaces");
        writer.begin_array();
        for (const InterfaceUsage& row : sample.interfaces) {
            writer.begin_object();
            writer.key("name");
            writer.string(row.name);
            writer.key("received_per_second");
            writer.unsigned_number(row.received_per_second);
            writer.key("sent_per_second");
            writer.unsigned_number(row.sent_per_second);
            writer.end_object();
        }
        writer.end_array();
        writer.key("processes");
        writer.begin_array();
        for (const ProcessUsage& row : sample.processes) {
            writer.begin_object();
            writer.key("pid");
            writer.signed_number(row.pid);
            writer.key("name");
            writer.string(row.name);
            writer.key("user");
            writer.string(row.user);
            writer.key("connections");
            writer.unsigned_number(row.connections);
            writer.key("received_per_second");
            writer.unsigned_number(row.received_per_second);
            writer.key("sent_per_second");
            writer.unsigned_number(row.sent_per_second);
            writer.end_object();
        }
        writer.end_array();
        writer.end_object();
    })};
    // JSON Lines: one record per line, the line end is the caller's.
    if (!line.empty() && (line.back() == '\n')) {
        line.pop_back();
    }
    return line;
}

}  // namespace house::network
