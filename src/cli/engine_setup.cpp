#include "cli/engine_setup.hpp"

#include <string>
#include <utility>
#include <vector>

#include "core/text.hpp"
#include "server/engine_setup.hpp"

namespace house::cli {

using core::fill;
using core::tr;

std::unique_ptr<core::Session> open_session(core::SessionOptions options, const CliContext& context) {
    options.light = context.light;
    std::vector<core::LoadIssue> issues{};
    std::string error{};
    std::unique_ptr<core::Session> session{server::open_engine(options, issues, error)};
    for (const core::LoadIssue& issue : issues) {
        context.error(
            fill(tr("note: built-in item {0} left out ({1}): {2}"), {issue.item_id, issue.source, issue.message}));
    }
    if (session == nullptr) {
        context.error(fill(tr("error: {0}"), {error}));
    }
    return session;
}

}  // namespace house::cli
