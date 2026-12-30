/// @file memory_format.hpp
/// @brief The memory status and a free-up's result as text and as JSON, for `housewerk memory` and
///        `housewerk free-memory` (and the panel's sentences).

#ifndef HOUSE_FEATURES_MEMORY_MEMORY_FORMAT_HPP
#define HOUSE_FEATURES_MEMORY_MEMORY_FORMAT_HPP

#include <string>
#include <vector>

#include "features/memory/memory.hpp"

namespace house::memory {

/// "5.2 GiB in use of 15.5 GiB, 10.3 GiB available"
[[nodiscard]] std::string summary_line(const platform::MemInfo& info);
/// "0.25 % of the last 10 s" for PSI's some_avg10.
[[nodiscard]] std::string pressure_share(const platform::Pressure& pressure);
/// "1.2 GiB stored in 300 MiB (4.0x)"
[[nodiscard]] std::string zram_line(const platform::ZramDevice& device);
/// "Available memory: 9.8 GiB before, 10.4 GiB after (+612 MiB)."
[[nodiscard]] std::string before_after_line(const FreeResult& result);

[[nodiscard]] std::string render_status_text(const MemoryStatus& status);
[[nodiscard]] std::string render_status_json(const MemoryStatus& status);
[[nodiscard]] std::string render_free_text(const FreeResult& result);
[[nodiscard]] std::string render_free_json(const FreeResult& result);

}  // namespace house::memory

#endif  // HOUSE_FEATURES_MEMORY_MEMORY_FORMAT_HPP
