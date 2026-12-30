#include "cli/exit_codes.hpp"

namespace house::cli {

ExitCode exit_code_for(const takt::Status status) noexcept {
    ExitCode code{ExitCode::kPartial};
    switch (status) {
        case takt::Status::kOk:
            code = ExitCode::kOk;
            break;
        // CommandLine's own errors: unknown command (kNotFound), malformed line or no command
        // (kInvalidArgument), too many arguments (kResourceLimit); commands report bad options the same way.
        case takt::Status::kInvalidArgument:
        case takt::Status::kNotFound:
        case takt::Status::kResourceLimit:
        case takt::Status::kOutOfRange:
        case takt::Status::kOverflow:
            code = ExitCode::kBadArguments;
            break;
        case takt::Status::kInterrupted:
            code = ExitCode::kCancelled;
            break;
        case takt::Status::kPermissionDenied:
        case takt::Status::kNotSupported:
        case takt::Status::kSystemError:
        case takt::Status::kDeadlineMissed:
        case takt::Status::kAlreadyRunning:
        case takt::Status::kNotRunning:
        case takt::Status::kAlreadyExists:
        case takt::Status::kTimeout:
        case takt::Status::kDisconnected:
        default:
            code = ExitCode::kPartial;
            break;
    }
    return code;
}

}  // namespace house::cli
