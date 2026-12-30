#include "cli/prompt.hpp"

#include <unistd.h>

#include <string>

#include "platform/output.hpp"

namespace house::cli {

namespace {

constexpr std::size_t kMaxAnswer{64U};
/// Reads interrupted by a signal that was not Ctrl+C (a terminal resize) are retried this often.
constexpr std::uint32_t kMaxRetries{100U};

[[nodiscard]] char lower(const char character) noexcept {
    return ((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a') : character;
}

}  // namespace

Answer parse_answer(std::string_view line) noexcept {
    while (!line.empty() && ((line.front() == ' ') || (line.front() == '\t'))) {
        line.remove_prefix(1U);
    }
    while (!line.empty() && ((line.back() == ' ') || (line.back() == '\t'))) {
        line.remove_suffix(1U);
    }
    std::string word{};
    for (const char character : line) {
        word += lower(character);
    }
    return ((word == "y") || (word == "yes")) ? Answer::kYes : Answer::kNo;
}

Answer ask(const std::string_view question, const CliContext& context, const takt::CommandOutput& out,
           std::string& line) {
    if (!context.terminal.input) {
        return Answer::kNoTerminal;
    }
    out.write(question);
    Answer answer{Answer::kNo};
    for (std::uint32_t attempt{0U}; attempt < kMaxRetries; ++attempt) {
        line.clear();
        const takt::Status status{platform::read_line(STDIN_FILENO, kMaxAnswer, line)};
        if (context.cancelled()) {
            answer = Answer::kCancelled;
            break;
        }
        if (status != takt::Status::kInterrupted) {
            answer = takt::is_ok(status) ? Answer::kYes : Answer::kNo;
            break;
        }
    }
    if (answer == Answer::kCancelled) {
        out.write("\n");
    }
    return answer;
}

Answer confirm(const std::string_view question, const CliContext& context, const takt::CommandOutput& out) {
    std::string line{};
    const Answer read{ask(std::string{question} + " [y/N] ", context, out, line)};
    return (read == Answer::kYes) ? parse_answer(line) : read;
}

}  // namespace house::cli
