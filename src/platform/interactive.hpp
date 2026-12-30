/// @file interactive.hpp
/// @brief Running a program that a person drives at the terminal (an editor), and looking at who owns a file.
///
/// Unlike run_program() (spawn.hpp), the program inherits stdin, stdout and stderr and its run is not bounded by a
/// deadline: the person at the keyboard decides when it ends, and nothing Housewerk does meanwhile depends on it. Uses
/// only system calls of Linux 3.10.

#ifndef HOUSE_PLATFORM_INTERACTIVE_HPP
#define HOUSE_PLATFORM_INTERACTIVE_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "platform/expected.hpp"

namespace house::platform {

/// Starts the program @p arguments (arguments[0] is its absolute path) with this process's stdin, stdout, stderr and
/// environment, from this process's current folder, and waits for it. Signals are set back to their defaults for it.
/// @return its exit status (128 + n when signal n ended it); kInvalidArgument for no arguments or a relative program;
///         kNotFound when it cannot be executed; kSystemError when the process cannot be created.
[[nodiscard]] Expected<int> run_interactive(const std::vector<std::string>& arguments);

/// @return the uid owning @p path, which must be a regular file (a link is not followed: kInvalidArgument for it and
///         for anything but a regular file); kNotFound when it is missing; kSystemError.
[[nodiscard]] Expected<std::uint32_t> file_owner(const std::string& path);

}  // namespace house::platform

#endif  // HOUSE_PLATFORM_INTERACTIVE_HPP
