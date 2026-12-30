// The container-df probe: Docker's sizes and `system df` lines, and the probe run against a fake engine (a script
// in the test's own temporary folder), since no real engine is needed to test what is read.

#include <sys/stat.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "catalog/containers.hpp"
#include "core/model/item_builder.hpp"
#include "platform/users.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using house::catalog::parse_engine_size;

namespace {

[[nodiscard]] bool write_script(const std::string& path, const std::string& text) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const bool written{(stream != nullptr) && (std::fputs(text.c_str(), stream) >= 0)};
    return (stream != nullptr) && (std::fclose(stream) == 0) && written && (::chmod(path.c_str(), 0700) == 0);
}

[[nodiscard]] house::core::Item engine_item(const std::string& engine) {
    return house::core::ItemBuilder{"containers.test", "Test", house::core::Group::kDeveloper}
        .action("run")
        .action_list("command", {"true"})
        .probe("container-df")
        .probe_parameter("engine", engine)
        .probe_list("kinds", {"Images", "Build Cache"})
        .system_scope()
        .take();
}

}  // namespace

TEST_CASE(engine_sizes_are_decimal_units) {
    std::uint64_t bytes{0U};
    CHECK(parse_engine_size("0B", bytes) == takt::Status::kOk);
    CHECK(bytes == 0U);
    CHECK(parse_engine_size("1.234GB", bytes) == takt::Status::kOk);
    CHECK(bytes == 1234000000U);
    CHECK(parse_engine_size("16.38kB (45%)", bytes) == takt::Status::kOk);
    CHECK(bytes == 16380U);
    CHECK(parse_engine_size("512 B", bytes) == takt::Status::kOk);
    CHECK(bytes == 512U);
    CHECK(parse_engine_size("2MB", bytes) == takt::Status::kOk);
    CHECK(bytes == 2000000U);
    CHECK(parse_engine_size("GB", bytes) == takt::Status::kInvalidArgument);
    CHECK(parse_engine_size("12 parsecs", bytes) == takt::Status::kInvalidArgument);
}

TEST_CASE(reclaimable_space_adds_up_the_chosen_kinds) {
    const std::string output{
        R"line({"Active":"2","Reclaimable":"1.5GB (60%)","Size":"2.5GB","TotalCount":"5","Type":"Images"})line"
        "\n"
        R"line({"Active":"1","Reclaimable":"10MB (100%)","Size":"10MB","TotalCount":"3","Type":"Containers"})line"
        "\n"
        R"line({"Active":"0","Reclaimable":"0B","Size":"0B","TotalCount":"0","Type":"Local Volumes"})line"
        "\n"
        R"line({"Active":"0","Reclaimable":"250MB","Size":"250MB","TotalCount":"12","Type":"Build Cache"})line"
        "\n"};
    std::uint64_t bytes{0U};
    REQUIRE(house::catalog::reclaimable_bytes(output, {"Images", "Build Cache"}, bytes) == takt::Status::kOk);
    CHECK(bytes == 1750000000U);
    CHECK(house::catalog::reclaimable_bytes("garbage\n", {"Images"}, bytes) == takt::Status::kInvalidArgument);
}

TEST_CASE(container_probe_asks_the_engine) {
    const test::TempDirectory folder{};
    const std::string engine{folder.path() + "/fake-docker"};
    REQUIRE(write_script(engine,
                         "#!/bin/sh\n"
                         "[ \"$1 $2 $3\" = \"system df --format\" ] || exit 3\n"
                         "echo '{\"Reclaimable\":\"1GB (50%)\",\"Type\":\"Images\"}'\n"
                         "echo '{\"Reclaimable\":\"200MB\",\"Type\":\"Build Cache\"}'\n"
                         "echo '{\"Reclaimable\":\"9GB\",\"Type\":\"Local Volumes\"}'\n"));
    const std::string down{folder.path() + "/fake-down"};
    REQUIRE(write_script(down, "#!/bin/sh\necho 'Cannot connect to the Docker daemon' >&2\nexit 1\n"));

    house::core::CatalogContext catalog{};
    catalog.identity = house::platform::current_identity();
    house::core::EngineContext context{};
    context.catalog = &catalog;
    const house::catalog::ContainerDfProbe probe{};

    const house::core::Item item{engine_item(engine)};
    CHECK(probe.validate(item) == takt::Status::kOk);
    const house::core::Measurement measured{probe.measure(item, context)};
    CHECK(measured.state == house::core::MeasureState::kMeasured);
    CHECK(measured.bytes == 1200000000U);  // volumes are not counted: they are never cleaned

    CHECK(probe.measure(engine_item(down), context).state == house::core::MeasureState::kUnavailable);
    CHECK(probe.measure(engine_item("no-such-engine-housewerk"), context).state == house::core::MeasureState::kAbsent);

    // Another account's item: the engine would report this process's storage, so it is not measured.
    house::core::Item theirs{engine_item(engine)};
    theirs.has_owner = true;
    theirs.owner.user = "someone";
    theirs.owner.uid = catalog.identity.effective_uid + 1U;
    CHECK(probe.measure(theirs, context).state == house::core::MeasureState::kUnavailable);

    house::core::Item bad{engine_item(engine)};
    bad.probe.parameters.set_list("kinds", {});
    CHECK(probe.validate(bad) == takt::Status::kInvalidArgument);
}
