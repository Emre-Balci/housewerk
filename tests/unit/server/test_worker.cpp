// The worker's codec, and the worker cleaning a plan as this account, on files of the test's own temporary folder.

#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <string>
#include <utility>

#include "core/clock.hpp"
#include "core/model/item_builder.hpp"
#include "platform/fs_delete.hpp"
#include "server/codec.hpp"
#include "server/worker.hpp"
#include "takt/core/status.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::core::ItemResult;
using house::core::Outcome;
using house::core::PlannedRoot;
using house::core::RootAction;
using house::server::WorkerRequest;

namespace {

[[nodiscard]] bool make_file(const std::string& path) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const bool written{(stream != nullptr) && (std::fputs("content", stream) >= 0)};
    return (stream != nullptr) && (std::fclose(stream) == 0) && written;
}

[[nodiscard]] bool exists(const std::string& path) {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0;
}

[[nodiscard]] PlannedRoot planned(const std::string& path, const RootAction action) {
    PlannedRoot root{};
    root.path = path;
    root.action = action;
    const takt::Result<house::platform::PathIdentity> identity{house::platform::identify_path(path)};
    CHECK(identity.has_value());
    root.identity = identity.value_or(house::platform::PathIdentity{});
    return root;
}

[[nodiscard]] ItemResult serve(const WorkerRequest& request) {
    const std::string answer{house::server::serve_worker_request(house::server::encode_worker_request(request),
                                                                 house::core::SessionOptions{}, nullptr)};
    ItemResult result{};
    CHECK(house::server::decode_item_result(answer, result) == takt::Status::kOk);
    return result;
}

}  // namespace

TEST_CASE(worker_request_round_trip) {
    WorkerRequest request{};
    request.plan.item_id = "user.cache.thumbnails@ana";
    request.plan.min_age_seconds = 604800U;
    request.plan.estimated_bytes = 12345U;
    request.plan.keep_special = true;
    request.now_unix = 1765000000;
    PlannedRoot root{};
    root.path = "/home/ana/.cache/thumbnails";
    root.action = RootAction::kDeleteContents;
    root.identity.device = 2049U;
    root.identity.inode = 77U;
    root.identity.folder = true;
    root.identity.change_ns = -5;
    root.bytes = 4096U;
    root.files = 3U;
    request.plan.roots.push_back(root);
    house::core::PlannedCommand command{};
    command.arguments = {"/usr/bin/conda", "clean", "--all", "--yes", "quote \" and \\ slash"};
    command.description = "Conda";
    command.interruptible = false;
    command.timeout_seconds = 900U;
    request.plan.commands.push_back(command);
    request.plan.edits.push_back(house::core::PlannedEdit{"/home/ana/.config/Code/User/settings.json",
                                                          "C_Cpp.intelliSenseCacheSize", "1024", "Limit"});

    const std::string json{house::server::encode_worker_request(request)};
    CHECK(json.find('\n') == std::string::npos);
    WorkerRequest decoded{};
    REQUIRE(house::server::decode_worker_request(json, decoded) == takt::Status::kOk);
    CHECK(decoded.plan.item_id == request.plan.item_id);
    CHECK(decoded.now_unix == request.now_unix);
    CHECK(decoded.plan.min_age_seconds == 604800U);
    CHECK(decoded.plan.keep_special);
    REQUIRE(decoded.plan.roots.size() == 1U);
    CHECK(decoded.plan.roots[0].path == root.path);
    CHECK(decoded.plan.roots[0].action == RootAction::kDeleteContents);
    CHECK(decoded.plan.roots[0].identity.inode == 77U);
    CHECK(decoded.plan.roots[0].identity.folder);
    CHECK(decoded.plan.roots[0].identity.change_ns == -5);
    REQUIRE(decoded.plan.commands.size() == 1U);
    CHECK(decoded.plan.commands[0].arguments == command.arguments);
    CHECK(!decoded.plan.commands[0].interruptible);
    REQUIRE(decoded.plan.edits.size() == 1U);
    CHECK(decoded.plan.edits[0].key == "C_Cpp.intelliSenseCacheSize");
    CHECK(decoded.plan.edits[0].value == "1024");
    CHECK(decoded.plan.commands[0].timeout_seconds == 900U);

    CHECK(house::server::decode_worker_request("{}", decoded) == takt::Status::kInvalidArgument);
    CHECK(house::server::decode_worker_request(R"({"schema": 2})", decoded) == takt::Status::kNotSupported);
    CHECK(house::server::decode_worker_request(R"({"schema": 1, "roots": [{"path": "/x", "action": "shred"}]})",
                                               decoded) == takt::Status::kInvalidArgument);
}

TEST_CASE(item_result_round_trip) {
    ItemResult result{};
    result.item_id = "a.b@ana";
    result.outcome = Outcome::kPartial;
    result.removed_bytes = 99U;
    result.files = 3U;
    result.errors = 1U;
    result.kept = 2U;
    result.message = "/x: some entries could not be removed";
    result.needs_restart = true;
    ItemResult decoded{};
    REQUIRE(house::server::decode_item_result(house::server::encode_item_result(result), decoded) == takt::Status::kOk);
    CHECK(decoded.item_id == result.item_id);
    CHECK(decoded.outcome == Outcome::kPartial);
    CHECK(decoded.removed_bytes == 99U);
    CHECK(decoded.errors == 1U);
    CHECK(decoded.message == result.message);
    CHECK(decoded.needs_restart);
    CHECK(house::server::decode_item_result(R"({"schema": 1, "outcome": "exploded"})", decoded) ==
          takt::Status::kInvalidArgument);
}

TEST_CASE(worker_cleans_a_plan_as_this_account) {
    if (::geteuid() == 0U) {
        return;  // a worker running as root refuses: tested below for the non-root case only
    }
    const test::TempDirectory folder{};
    const house::Expected<std::string> real{house::platform::real_path_of(folder.path() + "/x")};
    REQUIRE(real.has_value());
    const std::string base{real.value().substr(0U, real.value().size() - 2U)};
    REQUIRE(make_file(base + "/old.bin"));
    REQUIRE(make_file(base + "/keep.bin"));
    REQUIRE(make_file(base + "/replaced.bin"));

    WorkerRequest request{};
    request.plan.item_id = "t.worker";
    request.now_unix = house::core::wall_now();
    request.plan.roots.push_back(planned(base + "/old.bin", RootAction::kDelete));
    request.plan.roots.push_back(planned(base + "/replaced.bin", RootAction::kDelete));
    // Replaced after planning: the worker's walker must leave the new file.
    REQUIRE(::unlink((base + "/replaced.bin").c_str()) == 0);
    REQUIRE(make_file(base + "/replaced.bin"));

    const ItemResult result{serve(request)};
    CHECK(result.item_id == "t.worker");
    CHECK(result.outcome == Outcome::kPartial);
    CHECK(result.files == 1U);
    CHECK(!exists(base + "/old.bin"));
    CHECK(exists(base + "/replaced.bin"));
    CHECK(exists(base + "/keep.bin"));
}

TEST_CASE(worker_checks_every_root_with_its_own_guards) {
    if (::geteuid() == 0U) {
        return;
    }
    WorkerRequest request{};
    request.plan.item_id = "t.evil";
    request.now_unix = house::core::wall_now();
    PlannedRoot root{};
    root.path = "/etc/passwd";  // whatever identity the request claims, the guards refuse it first
    root.action = RootAction::kDelete;
    request.plan.roots.push_back(root);
    PlannedRoot relative{};
    relative.path = "relative/path";
    request.plan.roots.push_back(relative);
    const ItemResult result{serve(request)};
    CHECK(result.outcome == Outcome::kFailed);
    CHECK(result.errors == 2U);
    CHECK(exists("/etc/passwd"));
}

TEST_CASE(worker_refuses_a_bad_request_and_root_side_refuses_what_it_must_not_send) {
    const std::string answer{house::server::serve_worker_request("not json", house::core::SessionOptions{}, nullptr)};
    ItemResult result{};
    REQUIRE(house::server::decode_item_result(answer, result) == takt::Status::kOk);
    CHECK(result.outcome == Outcome::kFailed);

    house::server::WorkerRunner runner{"/nonexistent/housewerk"};
    const house::core::Item system{
        house::core::ItemBuilder{"system.x", "X", house::core::Group::kSystem}.action("delete").take()};
    const house::core::EngineContext context{};
    CHECK(runner.run(system, house::core::ItemPlan{}, context).outcome == Outcome::kFailed);

    if (::geteuid() != 0U) {
        // Without root the account cannot be taken: refused before anything runs.
        house::core::ItemOwner owner{};
        owner.user = "nobody";
        owner.uid = 65534U;
        owner.gid = 65534U;
        owner.home = "/nonexistent";
        const house::core::Item theirs{
            house::core::ItemBuilder{"user.x", "X", house::core::Group::kSafe}.action("delete").owned_by(owner).take()};
        const ItemResult refused{runner.run(theirs, house::core::ItemPlan{}, context)};
        CHECK(refused.outcome == Outcome::kFailed);
    }
}
