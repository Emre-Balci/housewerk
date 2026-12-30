/// @file text.hpp
/// @brief The strings table: every text a person reads goes through tr(), so it can be translated later.
///
/// tr() marks one text and returns its translation (today the text itself, because the table is empty; loading
/// translations is a later step). fill() puts values into a sentence, so a translator gets whole sentences and not
/// fragments. The extractor (cmake/ExtractTexts.cmake) collects every tr("...") literal into data/text/housewerk.pot.
///
/// What is not marked: machine-readable output (JSON keys, enum names and codes such as skip reasons and severities),
/// log lines for developers, the protocol of src/server, files written for programs, command and option names, and
/// the names and descriptions of catalog items (translated by item id later). A sentence for people that travels in
/// JSON next to such a code (a skip's detail, a measurement note) is marked: programs read the code, not the text.

#ifndef HOUSE_CORE_TEXT_HPP
#define HOUSE_CORE_TEXT_HPP

#include <initializer_list>
#include <string>
#include <string_view>

namespace house::core {

/// Marks a user-visible text and returns its translation.
/// @param english the text in English. It must be a string literal: the extractor finds tr("...") literals only.
/// @return the translation, or @p english when there is none. The view lives as long as the program and, like a
/// string literal, is followed by a NUL character, so `data()` can be handed to a C interface (ImGui).
[[nodiscard]] std::string_view tr(std::string_view english) noexcept;

/// Replaces `{0}`, `{1}`, ... in @p pattern by the values, at most nine. A placeholder may appear several times. A
/// placeholder without a value, and any other brace, stays as written, so a bad translation shows and never crashes.
/// Use it instead of joining fragments: fill(tr("Freed {0} from {1} items."), {size, count}).
[[nodiscard]] std::string fill(std::string_view pattern, std::initializer_list<std::string_view> values);

}  // namespace house::core

#endif  // HOUSE_CORE_TEXT_HPP
