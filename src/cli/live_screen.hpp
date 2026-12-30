/// @file live_screen.hpp
/// @brief What the commands' live views (`network --watch`, `processes --watch`) share on a terminal: drawing a frame
///        over the previous one without flicker, hiding the cursor meanwhile, and waiting in steps that Ctrl+C ends.

#ifndef HOUSE_CLI_LIVE_SCREEN_HPP
#define HOUSE_CLI_LIVE_SCREEN_HPP

#include <cstdint>
#include <string>
#include <string_view>

#include "cli/cli_context.hpp"

namespace house::cli {

/// Written before the first frame: the cursor hidden, the screen erased.
[[nodiscard]] std::string live_screen_start();
/// Written after the last frame: the cursor shown again.
[[nodiscard]] std::string_view live_screen_end() noexcept;

/// @return @p screen as a frame drawn from the top over the previous one: each line erased to its end, then
///         everything below the last line.
[[nodiscard]] std::string live_frame(std::string_view screen);

/// Waits @p seconds in steps of 100 ms, ending early when the run is cancelled (Ctrl+C, SIGTERM).
void wait_live(const CliContext& context, std::uint32_t seconds);

}  // namespace house::cli

#endif  // HOUSE_CLI_LIVE_SCREEN_HPP
