#include "features/memory/memory_format.hpp"

#include <algorithm>

#include "core/format.hpp"
#include "core/json_text.hpp"
#include "core/text.hpp"

namespace house::memory {

using core::fill;
using core::tr;

namespace {

constexpr std::uint32_t kHundred{100U};
constexpr std::uint64_t kRatioTenths{10U};

/// @p hundredths of a percent as "1.25 %".
[[nodiscard]] std::string percent_text(const std::uint32_t hundredths) {
    const std::uint32_t fraction{hundredths % kHundred};
    return fill(tr("{0} %"), {std::to_string(hundredths / kHundred) + "." + ((fraction < 10U) ? "0" : "") +
                              std::to_string(fraction)});
}

[[nodiscard]] std::string padded(std::string text, const std::size_t width) {
    if (text.size() < width) {
        text.insert(0U, width - text.size(), ' ');
    }
    return text;
}

void write_process(takt::JsonWriter& writer, const ProcessMemory& process) {
    writer.begin_object(takt::JsonLayout::kInline);
    writer.key("pid");
    writer.signed_number(process.pid);
    writer.key("uid");
    writer.unsigned_number(process.uid);
    writer.key("name");
    writer.string(process.name);
    writer.key("rss");
    writer.unsigned_number(process.rss);
    writer.key("anon");
    writer.unsigned_number(process.anon);
    writer.key("swap");
    writer.unsigned_number(process.swap);
    writer.key("pss");
    if (process.has_pss) {
        writer.unsigned_number(process.pss);
    } else {
        writer.null();
    }
    writer.end_object();
}

void write_info(takt::JsonWriter& writer, const platform::MemInfo& info) {
    writer.key("total");
    writer.unsigned_number(info.total);
    writer.key("available");
    writer.unsigned_number(available_bytes(info));
    writer.key("used");
    writer.unsigned_number(used_bytes(info));
    writer.key("free");
    writer.unsigned_number(info.free);
    writer.key("cached");
    writer.unsigned_number(info.cached + info.buffers);
    writer.key("dirty");
    writer.unsigned_number(info.dirty);
    writer.key("shared");
    writer.unsigned_number(info.shmem);
    writer.key("swap_total");
    writer.unsigned_number(info.swap_total);
    writer.key("swap_used");
    writer.unsigned_number((info.swap_total > info.swap_free) ? (info.swap_total - info.swap_free) : 0U);
    writer.key("committed");
    writer.unsigned_number(info.committed_as);
    writer.key("commit_limit");
    writer.unsigned_number(info.commit_limit);
}

[[nodiscard]] std::string process_table(const MemoryStatus& status) {
    std::string text{fill(tr("Biggest processes (of {0}):"), {std::to_string(status.processes)})};
    text += "\n";
    text += tr("    PID  RESIDENT      SWAP       PSS  NAME");
    text += "\n";
    for (const ProcessMemory& process : status.top) {
        text += padded(std::to_string(process.pid), 7U) + padded(core::format_bytes(process.rss), 10U) +
                padded(core::format_bytes(process.swap), 10U) +
                padded(process.has_pss ? core::format_bytes(process.pss) : std::string{"-"}, 10U) + "  " +
                process.name + "\n";
    }
    if (std::any_of(status.top.begin(), status.top.end(),
                    [](const ProcessMemory& process) noexcept { return !process.has_pss; })) {
        text += tr("PSS (shared pages divided among their users) is readable for your own processes only.");
        text += "\n";
    }
    return text;
}

}  // namespace

std::string summary_line(const platform::MemInfo& info) {
    return fill(tr("{0} in use of {1}, {2} available"),
                {core::format_bytes(used_bytes(info)), core::format_bytes(info.total),
                 core::format_bytes(available_bytes(info))});
}

std::string pressure_share(const platform::Pressure& pressure) {
    return fill(tr("{0} of the last 10 s"), {percent_text(pressure.some_avg10)});
}

std::string zram_line(const platform::ZramDevice& device) {
    std::string text{fill(tr("{0} stored in {1}"),
                          {core::format_bytes(device.original_bytes), core::format_bytes(device.compressed_bytes)})};
    if (device.compressed_bytes > 0U) {
        const std::uint64_t tenths{(device.original_bytes * kRatioTenths) / device.compressed_bytes};
        text +=
            fill(tr(" ({0}x)"), {std::to_string(tenths / kRatioTenths) + "." + std::to_string(tenths % kRatioTenths)});
    }
    return text;
}

std::string before_after_line(const FreeResult& result) {
    if (!result.has_before) {
        return std::string{tr("The available memory could not be read.")};
    }
    const std::string before{core::format_bytes(result.available_before)};
    const std::string after{core::format_bytes(result.available_after)};
    if (result.available_after >= result.available_before) {
        return fill(tr("Available memory: {0} before, {1} after (+{2})."),
                    {before, after, core::format_bytes(result.available_after - result.available_before)});
    }
    // Programs took memory meanwhile, or the drop's sync wrote out and refilled: say it as it is.
    return fill(tr("Available memory: {0} before, {1} after (-{2})."),
                {before, after, core::format_bytes(result.available_before - result.available_after)});
}

std::string render_status_text(const MemoryStatus& status) {
    std::string text{};
    if (!status.has_info) {
        return std::string{tr("/proc/meminfo could not be read.")} + "\n";
    }
    const platform::MemInfo& info{status.info};
    text += fill(tr("Memory: {0}."), {summary_line(info)}) + "\n";
    text += fill(tr("  Cache {0} (given back when programs need it), not yet written {1}, shared {2}."),
                 {core::format_bytes(info.cached + info.buffers), core::format_bytes(info.dirty),
                  core::format_bytes(info.shmem)}) +
            "\n";
    if (info.swap_total > 0U) {
        text += fill(tr("Swap: {0} in use of {1}."),
                     {core::format_bytes(info.swap_total - std::min(info.swap_free, info.swap_total)),
                      core::format_bytes(info.swap_total)}) +
                "\n";
    } else {
        text += std::string{tr("Swap: none.")} + "\n";
    }
    text += fill(tr("Promised to programs: {0} (the limit for strict accounting is {1})."),
                 {core::format_bytes(info.committed_as), core::format_bytes(info.commit_limit)}) +
            "\n";
    if (status.has_pressure) {
        text += fill(tr("Pressure: {0} (tasks waited for memory {1})."),
                     {pressure_word(status.pressure), pressure_share(status.pressure)}) +
                "\n";
    } else {
        text += std::string{tr("Pressure: not measured by this kernel (PSI is off or missing).")} + "\n";
    }
    for (const platform::ZramDevice& device : status.zram) {
        text += fill(tr("{0}: compressed swap in memory, {1}, using {2}."),
                     {device.name, zram_line(device), core::format_bytes(device.memory_used)}) +
                "\n";
    }
    if (status.zswap.present) {
        if (status.zswap.enabled && info.has_zswap) {
            text += fill(tr("zswap: on, {0} holding {1}."),
                         {core::format_bytes(info.zswap), core::format_bytes(info.zswapped)});
        } else {
            text += status.zswap.enabled ? tr("zswap: on.") : tr("zswap: off.");
        }
        text += "\n";
    }
    if (!status.top.empty()) {
        text += process_table(status);
    }
    return text;
}

std::string render_status_json(const MemoryStatus& status) {
    return core::write_json(2U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("memory");
        if (status.has_info) {
            writer.begin_object();
            write_info(writer, status.info);
            writer.end_object();
        } else {
            writer.null();
        }
        writer.key("pressure");
        if (status.has_pressure) {
            writer.begin_object(takt::JsonLayout::kInline);
            writer.key("level");
            writer.string(pressure_word(status.pressure));
            writer.key("some_avg10");
            writer.number(static_cast<double>(status.pressure.some_avg10) / kHundred, 2U);
            writer.key("some_avg60");
            writer.number(static_cast<double>(status.pressure.some_avg60) / kHundred, 2U);
            writer.key("full_avg10");
            writer.number(static_cast<double>(status.pressure.full_avg10) / kHundred, 2U);
            writer.end_object();
        } else {
            writer.null();
        }
        writer.key("zram");
        writer.begin_array();
        for (const platform::ZramDevice& device : status.zram) {
            writer.begin_object(takt::JsonLayout::kInline);
            writer.key("name");
            writer.string(device.name);
            writer.key("size");
            writer.unsigned_number(device.disk_size);
            writer.key("stored");
            writer.unsigned_number(device.original_bytes);
            writer.key("compressed");
            writer.unsigned_number(device.compressed_bytes);
            writer.key("memory_used");
            writer.unsigned_number(device.memory_used);
            writer.end_object();
        }
        writer.end_array();
        writer.key("zswap");
        writer.begin_object(takt::JsonLayout::kInline);
        writer.key("present");
        writer.boolean(status.zswap.present);
        writer.key("enabled");
        writer.boolean(status.zswap.enabled);
        writer.key("pool");
        writer.unsigned_number(status.info.zswap);
        writer.key("stored");
        writer.unsigned_number(status.info.zswapped);
        writer.end_object();
        writer.key("processes");
        writer.unsigned_number(status.processes);
        writer.key("top");
        writer.begin_array();
        for (const ProcessMemory& process : status.top) {
            write_process(writer, process);
        }
        writer.end_array();
        writer.end_object();
    });
}

std::string render_free_text(const FreeResult& result) {
    std::string text{};
    for (const ActionResult& action : result.actions) {
        const std::string suffix{(action.message.empty() || (action.message.back() == '.')) ? "\n" : ".\n"};
        text += takt::is_ok(action.status) ? action.message : fill(tr("Not done: {0}"), {action.message});
        text += suffix;
    }
    text += before_after_line(result) + "\n";
    text += tr("Freed memory is used again as programs run and read files: that is what it is for.");
    text += "\n";
    return text;
}

std::string render_free_json(const FreeResult& result) {
    return core::write_json(2U, [&](takt::JsonWriter& writer) {
        writer.begin_object();
        writer.key("schema");
        writer.unsigned_number(1U);
        writer.key("available_before");
        if (result.has_before) {
            writer.unsigned_number(result.available_before);
        } else {
            writer.null();
        }
        writer.key("available_after");
        writer.unsigned_number(result.available_after);
        writer.key("actions");
        writer.begin_array();
        for (const ActionResult& action : result.actions) {
            writer.begin_object(takt::JsonLayout::kInline);
            writer.key("action");
            writer.string(action_name(action.action));
            writer.key("ok");
            writer.boolean(takt::is_ok(action.status));
            writer.key("message");
            writer.string(action.message);
            writer.end_object();
        }
        writer.end_array();
        writer.end_object();
    });
}

}  // namespace house::memory
