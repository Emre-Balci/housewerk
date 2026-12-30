// The distribution's package managers: parsing their answers, the provider and the size probe with fake managers
// (scripts in the test's own temporary folder, found through the search path).

#include <sys/stat.h>

#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "catalog/system_packages.hpp"
#include "core/model/item_builder.hpp"
#include "core/registry/registry.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

[[nodiscard]] bool write_script(const std::string& path, const std::string& body) {
    std::FILE* const stream{std::fopen(path.c_str(), "w")};
    const std::string text{"#!/bin/sh\n" + body};
    const bool written{(stream != nullptr) && (std::fputs(text.c_str(), stream) >= 0)};
    return (stream != nullptr) && (std::fclose(stream) == 0) && written && (::chmod(path.c_str(), 0700) == 0);
}

[[nodiscard]] std::vector<std::string> ids_of(const std::vector<house::core::Item>& items) {
    std::vector<std::string> ids{};
    ids.reserve(items.size());
    for (const house::core::Item& item : items) {
        ids.push_back(item.id);
    }
    return ids;
}

}  // namespace

TEST_CASE(package_manager_answers_are_parsed) {
    const std::vector<house::catalog::DpkgPackage> packages{house::catalog::parse_dpkg_list(
        "ii \tbash\t1800\tyes\trequired\nrc \toldtool\t300\tno\toptional\nii \tbig\t102400\tno\toptional\nbad\n")};
    REQUIRE(packages.size() == 3U);
    CHECK(packages[0].status == "ii");
    CHECK(packages[0].essential);
    CHECK(packages[1].status == "rc");
    CHECK(packages[2].bytes == (std::uint64_t{102400U} * 1024U));
    CHECK(!packages[2].essential);
    CHECK(house::catalog::parse_apt_removals("Remv libfoo1 [1.2-3]\nInst x\nRemv libbar [2]\n") ==
          (std::vector<std::string>{"libfoo1", "libbar"}));
    CHECK(house::catalog::parse_names(" a \n\nb\r\n") == (std::vector<std::string>{"a", "b"}));
    CHECK(house::catalog::parse_pacman_sizes("Name : x\nInstalled Size  : 1.50 MiB\nInstalled Size : 512.00 KiB\n") ==
          ((std::uint64_t{3U} << 19U) + (std::uint64_t{512U} << 10U)));
}

TEST_CASE(package_manager_provider_names_every_package_it_removes) {
    const test::TempDirectory folder{};
    const std::string& bin{folder.path()};
    REQUIRE(write_script(bin + "/dpkg-query",
                         "printf 'ii \\tbash\\t1800\\tyes\\trequired\\nrc \\toldtool\\t300\\tno\\toptional\\n"
                         "ii \\tbigapp\\t102400\\tno\\toptional\\nii \\tlinux-image-x\\t204800\\tno\\toptional\\n'\n"));
    REQUIRE(write_script(bin + "/apt-get", "echo 'Remv libfoo1 [1.2-3]'\n"));
    REQUIRE(write_script(bin + "/apt-mark", "printf 'bigapp\\nlinux-image-x\\n'\n"));
    REQUIRE(write_script(bin + "/uname", "echo 6.1.0-1\n"));
    REQUIRE(write_script(bin + "/dnf",
                         "case \"$*\" in *unneeded*) echo leftover;; *installonly*) "
                         "printf 'kernel-6.0.0-1\\nkernel-6.1.0-1\\n';; esac\n"));
    REQUIRE(write_script(bin + "/pacman", "echo orphan\n"));

    house::core::ProviderRegistry providers{};
    REQUIRE(providers.add(std::make_unique<house::catalog::SystemPackagesProvider>(bin)) == takt::Status::kOk);
    std::vector<house::core::LoadIssue> issues{};
    const std::vector<house::core::Item> items{
        house::core::provide_items(providers, house::core::CatalogContext{}, issues)};
    CHECK(ids_of(items) ==
          (std::vector<std::string>{"system.apt.autoremove", "system.dpkg.leftover-config", "packages.apt.bigapp",
                                    "system.dnf.autoremove", "system.dnf.old-kernels", "system.pacman.orphans"}));
    REQUIRE(items.size() == 6U);
    CHECK(*items[0].action.parameters.list("command") ==
          (std::vector<std::string>{"apt-get", "purge", "--assumeyes", "libfoo1"}));
    CHECK(*items[1].action.parameters.list("command") == (std::vector<std::string>{"dpkg", "--purge", "oldtool"}));
    CHECK(items[2].group == house::core::Group::kPackages);
    // The running kernel (6.1.0-1) is never among the old ones.
    CHECK(*items[4].action.parameters.list("command") ==
          (std::vector<std::string>{"dnf", "remove", "--assumeyes", "kernel-6.0.0-1"}));
    for (const house::core::Item& item : items) {
        CHECK(house::core::check_item_shape(item) == takt::Status::kOk);
        CHECK(!item.checked_by_default);
        CHECK(*item.action.parameters.text("interruptible") == "false");
    }
}

TEST_CASE(package_size_probe_asks_the_manager) {
    const test::TempDirectory folder{};
    REQUIRE(write_script(folder.path() + "/dpkg-query", "printf '1024\\n2048\\n'\n"));
    const house::catalog::PackageSizeProbe probe{folder.path()};
    house::core::Item item{house::core::ItemBuilder{"system.x", "X", house::core::Group::kSystem}
                               .action("run")
                               .action_list("command", {"true"})
                               .probe("package-size")
                               .probe_parameter("manager", "dpkg")
                               .probe_list("packages", {"a", "b"})
                               .take()};
    CHECK(probe.validate(item) == takt::Status::kOk);
    const house::core::Measurement measured{probe.measure(item, house::core::EngineContext{})};
    CHECK(measured.state == house::core::MeasureState::kMeasured);
    CHECK(measured.bytes == (std::uint64_t{3072U} * 1024U));
    item.probe.parameters.set("manager", "rpm");
    CHECK(probe.measure(item, house::core::EngineContext{}).state == house::core::MeasureState::kAbsent);
    item.probe.parameters.set("manager", "dpkg-config");
    const house::core::Measurement leftovers{probe.measure(item, house::core::EngineContext{})};
    CHECK(leftovers.bytes == 0U);
    CHECK(leftovers.files == 2U);
    item.probe.parameters.set("manager", "brew");
    CHECK(probe.validate(item) == takt::Status::kInvalidArgument);
}
