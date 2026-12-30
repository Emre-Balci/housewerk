#include "cli/live_screen.hpp"

#include <algorithm>
#include <chrono>
#include <thread>

namespace house::cli {

namespace {

constexpr std::uint32_t kStepsPerSecond{10U};
constexpr std::chrono::milliseconds kStep{100};
/// Terminal control: home, erase to the end of the line or of the screen, hide and show the cursor.
constexpr std::string_view kHome{"\x1b[H"};
constexpr std::string_view kEraseLine{"\x1b[K"};
constexpr std::string_view kEraseBelow{"\x1b[J"};
constexpr std::string_view kEraseScreen{"\x1b[2J"};
constexpr std::string_view kHideCursor{"\x1b[?25l"};
constexpr std::string_view kShowCursor{"\x1b[?25h"};

}  // namespace

std::string live_screen_start() {
    return std::string{kHideCursor} + std::string{kEraseScreen};
}

std::string_view live_screen_end() noexcept {
    return kShowCursor;
}

std::string live_frame(const std::string_view screen) {
    std::string frame{kHome};
    std::size_t start{0U};
    for (std::size_t guard{0U}; (guard <= screen.size()) && (start < screen.size()); ++guard) {
        const std::size_t end{std::min(screen.find('\n', start), screen.size())};
        frame.append(screen.substr(start, end - start));
        frame += kEraseLine;
        frame += "\n";
        start = end + 1U;
    }
    frame += kEraseBelow;
    return frame;
}

void wait_live(const CliContext& context, const std::uint32_t seconds) {
    const std::uint32_t steps{seconds * kStepsPerSecond};
    for (std::uint32_t step{0U}; (step < steps) && !context.cancelled(); ++step) {
        std::this_thread::sleep_for(kStep);
    }
}

}  // namespace house::cli
