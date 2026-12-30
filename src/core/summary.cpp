#include "core/summary.hpp"

#include <utility>

#include "core/json_text.hpp"
#include "takt/json/json_reader.hpp"
#include "takt/json/json_writer.hpp"

namespace house::core {

namespace {

void write_scan(takt::JsonWriter& writer, const MachineSummary& summary) {
    writer.key("scan");
    writer.begin_object();
    writer.key("complete");
    writer.boolean(summary.complete);
    writer.key("bytes");
    writer.unsigned_number(summary.bytes);
    writer.key("items");
    writer.unsigned_number(summary.items);
    writer.key("unmeasured");
    writer.unsigned_number(summary.unmeasured);
    writer.key("groups");
    writer.begin_array();
    for (const SummaryGroup& group : summary.groups) {
        writer.begin_object(takt::JsonLayout::kInline);
        writer.key("group");
        writer.string(group.group);
        writer.key("bytes");
        writer.unsigned_number(group.bytes);
        writer.key("items");
        writer.unsigned_number(group.items);
        writer.end_object();
    }
    writer.end_array();
    writer.end_object();
}

void write_file_systems(takt::JsonWriter& writer, const MachineSummary& summary) {
    writer.key("file_systems");
    writer.begin_array();
    for (const SummaryFileSystem& file_system : summary.file_systems) {
        writer.begin_object(takt::JsonLayout::kInline);
        writer.key("mount");
        writer.string(file_system.mount);
        writer.key("total");
        writer.unsigned_number(file_system.total);
        writer.key("available");
        writer.unsigned_number(file_system.available);
        writer.end_object();
    }
    writer.end_array();
}

void write_restart(takt::JsonWriter& writer, const SummaryRestart& restart) {
    writer.key("restart");
    writer.begin_object();
    writer.key("services");
    writer.unsigned_number(restart.services);
    writer.key("user_services");
    writer.unsigned_number(restart.user_services);
    writer.key("sessions");
    writer.unsigned_number(restart.sessions);
    writer.key("programs");
    writer.unsigned_number(restart.programs);
    writer.key("reboot");
    writer.boolean(restart.reboot);
    writer.key("unreadable");
    writer.unsigned_number(restart.unreadable);
    writer.end_object();
}

[[nodiscard]] takt::Status read_group(takt::JsonReader& reader, SummaryGroup& group) {
    return takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status status{takt::Status::kOk};
        if (json_name_is(name, "group")) {
            status = read_json_string(reader, group.group);
        } else if (json_name_is(name, "bytes")) {
            status = takt::read_unsigned(reader, group.bytes);
        } else if (json_name_is(name, "items")) {
            status = takt::read_unsigned(reader, group.items);
        } else {
            status = reader.skip_value();
        }
        return status;
    });
}

[[nodiscard]] takt::Status read_file_system(takt::JsonReader& reader, SummaryFileSystem& file_system) {
    return takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status status{takt::Status::kOk};
        if (json_name_is(name, "mount")) {
            status = read_json_string(reader, file_system.mount);
        } else if (json_name_is(name, "total")) {
            status = takt::read_unsigned(reader, file_system.total);
        } else if (json_name_is(name, "available")) {
            status = takt::read_unsigned(reader, file_system.available);
        } else {
            status = reader.skip_value();
        }
        return status;
    });
}

[[nodiscard]] takt::Status read_scan(takt::JsonReader& reader, MachineSummary& summary) {
    return takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status status{takt::Status::kOk};
        if (json_name_is(name, "complete")) {
            status = reader.read_bool(summary.complete);
        } else if (json_name_is(name, "bytes")) {
            status = takt::read_unsigned(reader, summary.bytes);
        } else if (json_name_is(name, "items")) {
            status = takt::read_unsigned(reader, summary.items);
        } else if (json_name_is(name, "unmeasured")) {
            status = takt::read_unsigned(reader, summary.unmeasured);
        } else if (json_name_is(name, "groups")) {
            status = takt::for_each_element(reader, [&](const std::size_t index) noexcept {
                SummaryGroup group{};
                const takt::Status element{(index < kMaxSummaryEntries) ? read_group(reader, group)
                                                                        : takt::Status::kResourceLimit};
                if (takt::is_ok(element)) {
                    summary.groups.push_back(std::move(group));
                }
                return element;
            });
        } else {
            status = reader.skip_value();
        }
        return status;
    });
}

[[nodiscard]] takt::Status read_restart(takt::JsonReader& reader, SummaryRestart& restart) {
    return takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status status{takt::Status::kOk};
        if (json_name_is(name, "services")) {
            status = takt::read_unsigned(reader, restart.services);
        } else if (json_name_is(name, "user_services")) {
            status = takt::read_unsigned(reader, restart.user_services);
        } else if (json_name_is(name, "sessions")) {
            status = takt::read_unsigned(reader, restart.sessions);
        } else if (json_name_is(name, "programs")) {
            status = takt::read_unsigned(reader, restart.programs);
        } else if (json_name_is(name, "reboot")) {
            status = reader.read_bool(restart.reboot);
        } else if (json_name_is(name, "unreadable")) {
            status = takt::read_unsigned(reader, restart.unreadable);
        } else {
            status = reader.skip_value();
        }
        return status;
    });
}

[[nodiscard]] takt::Status read_member(takt::JsonReader& reader, const takt::Span<const char> name,
                                       MachineSummary& summary, bool& has_schema) {
    takt::Status status{takt::Status::kOk};
    if (json_name_is(name, "summary")) {
        status = takt::read_unsigned32(reader, summary.schema);
        has_schema = takt::is_ok(status);
    } else if (json_name_is(name, "host")) {
        status = read_json_string(reader, summary.host);
    } else if (json_name_is(name, "version")) {
        status = read_json_string(reader, summary.version);
    } else if (json_name_is(name, "light")) {
        status = reader.read_bool(summary.light);
    } else if (json_name_is(name, "root")) {
        status = reader.read_bool(summary.root);
    } else if (json_name_is(name, "time")) {
        status = takt::read_signed(reader, summary.time);
    } else if (json_name_is(name, "scan")) {
        status = read_scan(reader, summary);
    } else if (json_name_is(name, "file_systems")) {
        status = takt::for_each_element(reader, [&](const std::size_t index) noexcept {
            SummaryFileSystem file_system{};
            const takt::Status element{(index < kMaxSummaryEntries) ? read_file_system(reader, file_system)
                                                                    : takt::Status::kResourceLimit};
            if (takt::is_ok(element)) {
                summary.file_systems.push_back(std::move(file_system));
            }
            return element;
        });
    } else if (json_name_is(name, "restart")) {
        status = read_restart(reader, summary.restart);
    } else {
        status = reader.skip_value();
    }
    return status;
}

}  // namespace

void write_summary(takt::JsonWriter& writer, const MachineSummary& summary) {
    writer.begin_object();
    writer.key("summary");
    writer.unsigned_number(summary.schema);
    writer.key("host");
    writer.string(summary.host);
    writer.key("version");
    writer.string(summary.version);
    writer.key("light");
    writer.boolean(summary.light);
    writer.key("root");
    writer.boolean(summary.root);
    writer.key("time");
    writer.signed_number(summary.time);
    write_scan(writer, summary);
    write_file_systems(writer, summary);
    write_restart(writer, summary.restart);
    writer.end_object();
}

std::string summary_json(const MachineSummary& summary, const std::uint32_t indent) {
    return write_json(indent, [&summary](takt::JsonWriter& writer) { write_summary(writer, summary); });
}

Expected<MachineSummary> parse_summary(const std::string_view json) {
    MachineSummary summary{};
    summary.schema = 0U;
    bool has_schema{false};
    takt::JsonReader reader{json_span(json)};
    takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        return read_member(reader, name, summary, has_schema);
    })};
    if (takt::is_ok(status)) {
        status = reader.finish();
    }
    if (!takt::is_ok(status) || !has_schema || (summary.schema == 0U)) {
        return Expected<MachineSummary>::failure(takt::Status::kInvalidArgument);
    }
    if (summary.schema > kSummarySchema) {
        return Expected<MachineSummary>::failure(takt::Status::kNotSupported);
    }
    return Expected<MachineSummary>::success(std::move(summary));
}

}  // namespace house::core
