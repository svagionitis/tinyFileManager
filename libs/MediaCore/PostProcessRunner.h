/// @file PostProcessRunner.h
/// @brief Zero-Qt cross-platform custom post-processing script runner and JSON store.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "FileTypes.h"
#include "IFileSystem.h"
#include "IMediaDecoder.h"
#include "MediaEntities.h"
#include "ProcessPipe.h"

namespace tfm::media {

/// @enum PostProcessMode
/// @brief Execution mode for a PostProcessAction.
enum class PostProcessMode : std::uint8_t {
    DirectCommand = 0U,  ///< Zero-shell direct argv spawn (default, safest).
    InlinePosixShell,    ///< `/bin/sh -c <script> -- <args...>` (args passed as $1, $2, ...).
    InlinePowerShell     ///< `pwsh` / `powershell -NoProfile -NonInteractive -Command <script> <args...>`.
};

/// @enum PostProcessTrigger
/// @brief Lifecycle trigger point for a PostProcessAction.
enum class PostProcessTrigger : std::uint8_t {
    Manual = 0U,
    AfterScrape,
    AfterRename,
    AfterNfoWrite
};

/// @enum PostProcessScope
/// @brief Media entity scope filter for a PostProcessAction.
enum class PostProcessScope : std::uint8_t {
    All = 0U,
    Movies,
    TvShows,
    Music
};

/// @struct PostProcessAction
/// @brief Persistent definition of one custom post-processing command or inline script.
struct PostProcessAction final {
    static constexpr std::size_t kMaxNameLen{64U};
    static constexpr std::size_t kMaxCommandLen{8192U};
    static constexpr std::size_t kMaxArgs{32U};
    static constexpr std::uint32_t kMinTimeoutMs{1000U};
    static constexpr std::uint32_t kMaxTimeoutMs{600000U};

    std::string name{};
    PostProcessMode mode{PostProcessMode::DirectCommand};
    PostProcessTrigger trigger{PostProcessTrigger::Manual};
    PostProcessScope scope{PostProcessScope::All};
    bool enabled{true};
    std::string command{};
    std::vector<std::string> args{};
    std::uint32_t timeoutMs{30000U};
};

/// @struct PostProcessContext
/// @brief Metadata and filesystem paths exposed as `${token}` variables to post-process args.
struct PostProcessContext final {
    PostProcessScope kind{PostProcessScope::Movies};
    std::string title{};
    std::string originalTitle{};
    std::string year{};
    std::string path{};
    std::string relPath{};
    std::string dir{};
    std::string filename{};
    std::string stem{};
    std::string ext{};
    std::string imdb{};
    std::string tmdb{};
    std::string tvdb{};
    std::string edition{};
    std::string source{};

    /// @brief Build a PostProcessContext from a Movie entity and library root.
    [[nodiscard]] static PostProcessContext fromMovie(std::string_view rootDir,
                                                      const Movie& movie);

    /// @brief Build a PostProcessContext from a TvShow entity and library root.
    [[nodiscard]] static PostProcessContext fromTvShow(std::string_view rootDir,
                                                       const TvShow& show);

    /// @brief Build a PostProcessContext from a Song entity and library root.
    [[nodiscard]] static PostProcessContext fromSong(std::string_view rootDir,
                                                     const Song& song);
};

/// @struct PostProcessResult
/// @brief Outcome of executing (or dry-running) a PostProcessAction.
struct PostProcessResult final {
    DecodeError status{DecodeError::Ok};
    std::vector<std::string> argv{};
    std::string output{};
    bool dryRun{false};
    std::string errorMessage{};
};

/// @class IProcessRunner
/// @brief Injectable subprocess execution seam (mocked offline in tests).
class IProcessRunner {
public:
    virtual ~IProcessRunner() = default;

    /// @brief Spawn argv with bounded timeout/output and cooperative cancellation.
    [[nodiscard]] virtual DecodeError run(const std::vector<std::string>& argv,
                                          const ProcessPipeOpts& opts,
                                          const tfm::file::CancelToken& cancel,
                                          std::vector<std::uint8_t>& outBytes) = 0;
};

/// @class SystemProcessRunner
/// @brief Production IProcessRunner delegating to cross-platform runProcessPipe().
class SystemProcessRunner final : public IProcessRunner {
public:
    [[nodiscard]] DecodeError run(const std::vector<std::string>& argv,
                                  const ProcessPipeOpts& opts,
                                  const tfm::file::CancelToken& cancel,
                                  std::vector<std::uint8_t>& outBytes) override;
};

/// @class PostProcessRunner
/// @brief Template renderer, argv builder, and bounded executor for custom post-processing scripts.
class PostProcessRunner final {
public:
    static constexpr std::size_t kMaxRenderedArgBytes{4096U};
    static constexpr std::size_t kMaxOutputBytes{1024U * 1024U};

    /// @brief Return canonical ASCII slug for PostProcessMode (zero-heap, noexcept).
    [[nodiscard]] static std::string_view modeSlug(PostProcessMode mode) noexcept;

    /// @brief Parse PostProcessMode from ASCII slug (zero-heap, noexcept).
    [[nodiscard]] static bool parseMode(std::string_view text, PostProcessMode& out) noexcept;

    /// @brief Return canonical ASCII slug for PostProcessTrigger (zero-heap, noexcept).
    [[nodiscard]] static std::string_view triggerSlug(PostProcessTrigger trigger) noexcept;

    /// @brief Parse PostProcessTrigger from ASCII slug (zero-heap, noexcept).
    [[nodiscard]] static bool parseTrigger(std::string_view text,
                                           PostProcessTrigger& out) noexcept;

    /// @brief Return canonical ASCII slug for PostProcessScope (zero-heap, noexcept).
    [[nodiscard]] static std::string_view scopeSlug(PostProcessScope scope) noexcept;

    /// @brief Parse PostProcessScope from ASCII slug (zero-heap, noexcept).
    [[nodiscard]] static bool parseScope(std::string_view text, PostProcessScope& out) noexcept;

    /// @brief Check whether action is enabled and matches trigger and entity scope (noexcept).
    [[nodiscard]] static bool matchesAction(const PostProcessAction& action,
                                            PostProcessTrigger trigger,
                                            PostProcessScope entityScope) noexcept;

    /// @brief Render one `${token}` argument template safely (zero regex, <= 4 KiB, rejects NUL).
    [[nodiscard]] static bool renderArg(std::string_view tmpl,
                                        const PostProcessContext& ctx,
                                        std::string& outArg,
                                        std::string& outError);

    /// @brief Build the literal argv vector for action and ctx without shell interpolation.
    [[nodiscard]] static bool buildArgv(const PostProcessAction& action,
                                        const PostProcessContext& ctx,
                                        std::vector<std::string>& outArgv,
                                        std::string& outError);

    /// @brief Execute (or dry-run) action against ctx via runner with timeout and output caps.
    [[nodiscard]] static PostProcessResult execute(IProcessRunner& runner,
                                                   const PostProcessAction& action,
                                                   const PostProcessContext& ctx,
                                                   const tfm::file::CancelToken& cancel,
                                                   bool dryRun = false);
};

/// @struct PostProcessStore
/// @brief Persistent list of PostProcessAction definitions (`<dataDir>/post_process.json`).
struct PostProcessStore final {
    static constexpr std::uint32_t kCurrentVersion{1U};
    static constexpr std::size_t kMaxConfigBytes{128U * 1024U};
    static constexpr std::size_t kMaxActions{32U};

    std::uint32_t version{kCurrentVersion};
    std::vector<PostProcessAction> actions{};

    /// @brief Find a saved PostProcessAction by name (case-insensitive ASCII).
    [[nodiscard]] const PostProcessAction* findAction(std::string_view name) const noexcept;

    /// @brief Insert or update an action by name (rejects empty name/command or cap overflow).
    [[nodiscard]] bool upsertAction(PostProcessAction action);

    /// @brief Remove a saved action by name.
    [[nodiscard]] bool removeAction(std::string_view name);

    /// @brief Serialize PostProcessStore to formatted UTF-8 JSON.
    [[nodiscard]] static std::string toJson(const PostProcessStore& store);

    /// @brief Parse PostProcessStore from UTF-8 JSON with strict bounds.
    [[nodiscard]] static bool fromJson(std::string_view jsonText, PostProcessStore& outStore);

    /// @brief Load `<dataDir>/post_process.json` (missing file -> Ok with empty list).
    [[nodiscard]] static tfm::file::FileError load(const tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   PostProcessStore& outStore);

    /// @brief Atomically save `<dataDir>/post_process.json`.
    [[nodiscard]] static tfm::file::FileError save(tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   const PostProcessStore& store);
};

} // namespace tfm::media
