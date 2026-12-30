/// @file finder.hpp
/// @brief Large, old and duplicate files in chosen folders (docs/FEATURES.md, 9, item 6). Reads only.
///
/// The folders are walked with the platform's tree walk (no link followed, no other file system entered). Hidden
/// files and folders are left out unless asked for. A file met twice (hard links, or folders inside each other)
/// counts once. Duplicates are files of the same size whose samples (start and end) hash alike and whose bytes are
/// then compared in full: a reported set is never a guess. In each set the oldest copy (by modification time) is the
/// one to keep. Only system calls of Linux 3.10.

#ifndef HOUSE_FEATURES_FINDER_FINDER_HPP
#define HOUSE_FEATURES_FINDER_FINDER_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "platform/environment.hpp"
#include "platform/fs_compare.hpp"

namespace house::finder {

inline constexpr std::uint64_t kMiB{1048576U};
inline constexpr std::uint64_t kDefaultLargeMiB{250U};
inline constexpr std::uint64_t kDefaultMinMiB{1U};
inline constexpr std::uint32_t kDefaultOldDays{730U};
inline constexpr std::size_t kDefaultTop{50U};
inline constexpr std::size_t kMaxTop{10000U};

struct FindOptions final {
    std::vector<std::string> folders;  ///< absolute and normalized
    bool large{true};
    bool old{true};
    bool duplicates{true};
    std::uint64_t large_bytes{kDefaultLargeMiB * kMiB};  ///< a large file has at least this size
    std::uint32_t old_days{kDefaultOldDays};             ///< an old file was not changed for this many days...
    std::uint64_t min_bytes{kDefaultMinMiB * kMiB};      ///< ...and has at least this size, as each duplicate
    std::int64_t now{0};                                 ///< seconds since the epoch (core::wall_now())
    std::size_t top{kDefaultTop};                        ///< entries kept per list
    bool hidden{false};                                  ///< also look at hidden files and folders
    std::uint32_t max_depth{48U};
    const std::atomic<bool>* cancel{nullptr};
};

struct FoundFile final {
    std::string path;
    std::uint64_t bytes{0U};  ///< space on disk
    std::int64_t mtime{0};
    std::uint64_t links{1U};  ///< hard links: deleting this name alone frees nothing when above 1
    platform::FileIdentity identity;
};

/// Files with the same contents: the copy to keep first, then the others by path.
struct DuplicateSet final {
    std::vector<FoundFile> copies;
    std::uint64_t reclaimable{0U};  ///< space on disk of all copies but the first
};

struct FindResult final {
    std::vector<std::string> folders;      ///< searched
    std::vector<std::string> missing;      ///< given but not folders
    std::uint64_t files{0U};               ///< regular files seen
    std::uint64_t bytes{0U};               ///< their space on disk
    std::vector<FoundFile> large;          ///< biggest first, at most `top`
    std::vector<FoundFile> old;            ///< biggest first, at most `top`
    std::vector<DuplicateSet> duplicates;  ///< most reclaimable first, at most `top`
    std::uint64_t large_total{0U};         ///< counts before the lists were cut to `top`
    std::uint64_t old_total{0U};
    std::uint64_t duplicate_total{0U};
    std::uint64_t reclaimable{0U};  ///< space on disk all duplicate sets found would free (not only the listed)
    std::uint64_t errors{0U};       ///< entries, folders or files that could not be read
    std::uint64_t skipped{0U};      ///< files left uncompared (too many alike to tell apart)
    bool cancelled{false};
};

/// @return the user folders of @p environment to search by default: Downloads, Documents, Pictures, Videos, Music
///         and Desktop (from user-dirs.dirs, else ~/<English name>), each once, the home itself never (user-dirs
///         points a folder there when it is turned off).
[[nodiscard]] std::vector<std::string> default_folders(const platform::UserEnvironment& environment);

/// @return the index of the copy to keep: the oldest by modification time, then the shortest path, then the first
///         by name. @p copies is not empty.
[[nodiscard]] std::size_t keeper_index(const std::vector<FoundFile>& copies);

/// Searches @p options.folders.
[[nodiscard]] FindResult find_files(const FindOptions& options);

}  // namespace house::finder

#endif  // HOUSE_FEATURES_FINDER_FINDER_HPP
