// What the kernel and login records say, with names that any user can choose (a program's name, a mount point).
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "platform/kernel_files.hpp"
#include "platform/mounts.hpp"
#include "platform/net_files.hpp"
#include "platform/proc.hpp"
#include "takt/containers/span.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text{(size > 0U) ? reinterpret_cast<const char*>(data) : "", size};
    namespace platform = house::platform;
    constexpr std::size_t kMaxFiles{16U};
    static_cast<void>(platform::parse_process_stat(text).has_value());
    static_cast<void>(platform::parse_process_status(text).has_value());
    static_cast<void>(platform::parse_process_io(text).has_value());
    static_cast<void>(platform::parse_meminfo(text).has_value());
    static_cast<void>(platform::parse_pressure(text).has_value());
    static_cast<void>(platform::parse_cgroup_path(text).has_value());
    static_cast<void>(platform::parse_unit_cgroup_path(text).has_value());
    static_cast<void>(platform::parse_deleted_mappings(text, kMaxFiles).size());
    static_cast<void>(platform::parse_cmdline(text).size());
    static_cast<void>(platform::parse_environ(text).size());
    static_cast<void>(platform::parse_exe_link(text).has_value());
    static_cast<void>(platform::parse_mountinfo(text).size());
    static_cast<void>(platform::parse_net_dev(text).size());
    static_cast<void>(platform::parse_flat_keyed(text).size());
    static_cast<void>(platform::parse_pss(text).has_value());
    static_cast<void>(platform::parse_utmp(takt::Span<const std::uint8_t>{data, size}).size());
    return 0;
}
