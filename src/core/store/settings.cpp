#include "core/store/settings.hpp"

#include <sys/stat.h>

#include <cstddef>
#include <utility>

#include "core/json_text.hpp"
#include "core/store/atomic_file.hpp"
#include "takt/json/json_reader.hpp"
#include "takt/json/json_writer.hpp"
#include "takt/protocol/text.hpp"

namespace house::core {

namespace {

constexpr std::size_t kMaxListEntries{100000U};

[[nodiscard]] takt::Status read_settings_members(takt::JsonReader& reader, Settings& settings) {
    return takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (takt::equals(name, "schema")) {
            member = takt::read_unsigned32(reader, settings.schema);
        } else if (takt::equals(name, "checked")) {
            member = read_json_string_list(reader, settings.checked, kMaxListEntries);
        } else if (takt::equals(name, "unchecked")) {
            member = read_json_string_list(reader, settings.unchecked, kMaxListEntries);
        } else if (takt::equals(name, "project_folders")) {
            member = read_json_string_list(reader, settings.project_folders, kMaxListEntries);
        } else if (takt::equals(name, "default_min_age_days")) {
            member = takt::read_unsigned32(reader, settings.default_min_age_days);
        } else if (takt::equals(name, "show_absent")) {
            member = reader.read_bool(settings.show_absent);
        } else if (takt::equals(name, "theme")) {
            member = read_json_string(reader, settings.theme);
        } else if (takt::equals(name, "update_check")) {
            member = reader.read_bool(settings.update_check);
        } else if (takt::equals(name, "finder_items")) {
            member = reader.read_bool(settings.finder_items);
        } else if (takt::equals(name, "last_update_check")) {
            member = takt::read_signed(reader, settings.last_update_check);
        } else {
            // A key of a newer version or of the user's own: skipped, and not kept when the file is saved again.
            member = reader.skip_value();
        }
        return member;
    });
}

void write_string_list(takt::JsonWriter& writer, const std::string_view name, const std::vector<std::string>& items) {
    writer.key(name);
    writer.begin_array();
    for (const std::string& item : items) {
        writer.string(item);
    }
    writer.end_array();
}

}  // namespace

Expected<Settings> parse_settings(const std::string_view json) {
    Settings settings{};
    takt::JsonReader reader{takt::Span<const char>{json.data(), json.size()}};
    takt::Status status{read_settings_members(reader, settings)};
    if (takt::is_ok(status)) {
        status = reader.finish();
    }
    // A newer schema is reported whatever else was found in the file: its keys may mean something else.
    if (settings.schema > kSettingsSchema) {
        status = takt::Status::kNotSupported;
    }
    return takt::is_ok(status) ? Expected<Settings>::success(std::move(settings)) : Expected<Settings>::failure(status);
}

std::string serialize_settings(const Settings& settings) {
    return write_json(2U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(kSettingsSchema);
        write_string_list(writer, "checked", settings.checked);
        write_string_list(writer, "unchecked", settings.unchecked);
        write_string_list(writer, "project_folders", settings.project_folders);
        writer.key("default_min_age_days");
        writer.unsigned_number(settings.default_min_age_days);
        writer.key("show_absent");
        writer.boolean(settings.show_absent);
        writer.key("theme");
        writer.string(settings.theme);
        writer.key("update_check");
        writer.boolean(settings.update_check);
        writer.key("finder_items");
        writer.boolean(settings.finder_items);
        writer.key("last_update_check");
        writer.signed_number(settings.last_update_check);
        writer.end_object();
    });
}

Expected<Settings> load_settings(const std::string_view path) {
    const Expected<std::string> text{read_small_file(path, kMaxSettingsBytes)};
    Expected<Settings> result{Expected<Settings>::failure(takt::Status::kInvalidArgument)};
    if (text.has_value()) {
        result = parse_settings(text.value());
    } else if (text.status() == takt::Status::kNotFound) {
        result = Expected<Settings>::success(Settings{});
    } else {
        result = Expected<Settings>::failure(text.status());
    }
    return result;
}

takt::Status save_settings(const std::string_view path, const Settings& settings) {
    const std::string text{serialize_settings(settings)};
    return text.empty() ? takt::Status::kResourceLimit : write_file_atomically(path, text, S_IRUSR | S_IWUSR);
}

}  // namespace house::core
