#include "server/json_parts.hpp"

#include <utility>

#include "core/json_text.hpp"

namespace house::server {

namespace {

constexpr std::size_t kMaxRoots{100000U};
constexpr std::size_t kMaxCommands{100U};
constexpr std::size_t kMaxArguments{1000U};

}  // namespace

takt::Status read_root(takt::JsonReader& reader, core::PlannedRoot& root) {
    std::string action{};
    takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (core::json_name_is(name, "path")) {
            member = core::read_json_string(reader, root.path);
        } else if (core::json_name_is(name, "action")) {
            member = core::read_json_string(reader, action);
        } else if (core::json_name_is(name, "device")) {
            member = takt::read_unsigned(reader, root.identity.device);
        } else if (core::json_name_is(name, "inode")) {
            member = takt::read_unsigned(reader, root.identity.inode);
        } else if (core::json_name_is(name, "folder")) {
            member = reader.read_bool(root.identity.folder);
        } else if (core::json_name_is(name, "change_ns")) {
            member = takt::read_signed(reader, root.identity.change_ns);
        } else if (core::json_name_is(name, "bytes")) {
            member = takt::read_unsigned(reader, root.bytes);
        } else if (core::json_name_is(name, "files")) {
            member = takt::read_unsigned(reader, root.files);
        } else {
            member = reader.skip_value();
        }
        return member;
    })};
    if (takt::is_ok(status)) {
        status = core::parse_root_action(action, root.action);
    }
    return status;
}

takt::Status read_command(takt::JsonReader& reader, core::PlannedCommand& command) {
    return takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (core::json_name_is(name, "arguments")) {
            member = core::read_json_string_list(reader, command.arguments, kMaxArguments);
        } else if (core::json_name_is(name, "description")) {
            member = core::read_json_string(reader, command.description);
        } else if (core::json_name_is(name, "interruptible")) {
            member = reader.read_bool(command.interruptible);
        } else if (core::json_name_is(name, "timeout_seconds")) {
            member = takt::read_unsigned32(reader, command.timeout_seconds);
        } else {
            member = reader.skip_value();
        }
        return member;
    });
}

takt::Status read_edit(takt::JsonReader& reader, core::PlannedEdit& edit) {
    return takt::for_each_member(reader, [&](const takt::Span<const char> field) noexcept {
        takt::Status value{takt::Status::kOk};
        if (core::json_name_is(field, "path")) {
            value = core::read_json_string(reader, edit.path);
        } else if (core::json_name_is(field, "key")) {
            value = core::read_json_string(reader, edit.key);
        } else if (core::json_name_is(field, "value")) {
            value = core::read_json_string(reader, edit.value);
        } else if (core::json_name_is(field, "description")) {
            value = core::read_json_string(reader, edit.description);
        } else {
            value = reader.skip_value();
        }
        return value;
    });
}

takt::Status read_edits(takt::JsonReader& reader, std::vector<core::PlannedEdit>& edits) {
    return takt::for_each_element(reader, [&](const std::size_t index) noexcept {
        core::PlannedEdit edit{};
        const takt::Status element{(index < kMaxCommands) ? read_edit(reader, edit) : takt::Status::kResourceLimit};
        if (takt::is_ok(element)) {
            edits.push_back(std::move(edit));
        }
        return element;
    });
}

takt::Status read_roots(takt::JsonReader& reader, std::vector<core::PlannedRoot>& roots) {
    return takt::for_each_element(reader, [&](const std::size_t index) noexcept {
        core::PlannedRoot root{};
        const takt::Status element{(index < kMaxRoots) ? read_root(reader, root) : takt::Status::kResourceLimit};
        if (takt::is_ok(element)) {
            roots.push_back(std::move(root));
        }
        return element;
    });
}

takt::Status read_commands(takt::JsonReader& reader, std::vector<core::PlannedCommand>& commands) {
    return takt::for_each_element(reader, [&](const std::size_t index) noexcept {
        core::PlannedCommand command{};
        const takt::Status element{(index < kMaxCommands) ? read_command(reader, command)
                                                          : takt::Status::kResourceLimit};
        if (takt::is_ok(element)) {
            commands.push_back(std::move(command));
        }
        return element;
    });
}

}  // namespace house::server
