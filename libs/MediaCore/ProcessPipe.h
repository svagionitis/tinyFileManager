/// @file ProcessPipe.h
/// @brief Safe cross-platform subprocess stdout pipe runner (zero shell invocation).
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "IMediaDecoder.h"

namespace tfm::file {
class CancelToken;
} // namespace tfm::file

namespace tfm::media {

/// @struct ProcessPipeOpts
/// @brief Execution bounds for runProcessPipe().
struct ProcessPipeOpts final {
    std::uint32_t timeoutMs{30000U};                ///< Hard wall-clock timeout in milliseconds.
    std::size_t maxStdoutBytes{8U * 1024U * 1024U}; ///< Maximum stdout bytes accepted.
    bool stopOnCap{false};                          ///< If true, stop cleanly at cap and return Ok.
    bool mergeStderr{false};                        ///< If true, redirect child stderr into captured pipe.
};

/// @brief Check whether an executable exists directly or on the OS PATH.
/// @param[in] exeName Executable filename or explicit path.
/// @param[out] outPath Populated with the resolved executable path when found.
/// @return True if executable was located and is runnable; false otherwise.
[[nodiscard]] bool findExecutableInPath(std::string_view exeName, std::string& outPath);

/// @brief Spawn a child process with an explicit argv array and capture bounded stdout.
/// @details Never invokes a command shell; rejects NUL bytes in arguments; enforces
///          wall-clock timeout, cooperative CancelToken abort, and maxStdoutBytes.
/// @param[in] argv Executable path at argv[0] followed by literal arguments.
/// @param[in] opts Timeout and stdout byte cap options.
/// @param[in] cancel Cooperative cancellation token.
/// @param[out] outStdout Cleared and populated with captured stdout bytes.
/// @return DecodeError::Ok on success, or Timeout / Canceled / OutputLimitExceeded / IoError.
[[nodiscard]] DecodeError runProcessPipe(const std::vector<std::string>& argv,
                                         const ProcessPipeOpts& opts,
                                         const tfm::file::CancelToken& cancel,
                                         std::vector<std::uint8_t>& outStdout);

} // namespace tfm::media
