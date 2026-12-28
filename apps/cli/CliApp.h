/// @file CliApp.h
/// @brief Testable headless CLI application driver over injectable Tier 1 Core seams.
#pragma once

#include <iosfwd>
#include <string>
#include <vector>

#include "CliTypes.h"
#include "IFileSystem.h"
#include "IHttpClient.h"
#include "PostProcessRunner.h"

namespace tfm::file {
class CancelToken;
} // namespace tfm::file

namespace tfm::cli {

/// @class CliApp
/// @brief Executes parsed tfm-cli subcommands against an injectable IFileSystem and streams.
class CliApp final {
public:
    /// @brief Construct a CliApp bound to a filesystem seam and output streams.
    /// @param[in] fs Non-owning reference to IFileSystem (LocalFileSystem or MockFileSystem).
    /// @param[in] out Standard output stream.
    /// @param[in] err Standard error stream.
    CliApp(tfm::file::IFileSystem& fs, std::ostream& out, std::ostream& err);

    /// @brief Parse and execute CLI arguments (excluding program name).
    /// @param[in] args Command-line tokens.
    /// @return Deterministic CliExitCode.
    [[nodiscard]] CliExitCode run(const std::vector<std::string>& args);

    /// @brief Inject an optional non-owning IHttpClient for offline Trakt/network tests.
    void setHttpClient(tfm::scraper::IHttpClient* http) noexcept { httpClient_ = http; }

    /// @brief Inject an optional non-owning IProcessRunner for offline post-process tests.
    void setProcessRunner(tfm::media::IProcessRunner* runner) noexcept { processRunner_ = runner; }

    /// @brief Inject an optional cooperative CancelToken for deterministic `serve` shutdown.
    void setServeCancel(const tfm::file::CancelToken* cancel) noexcept { serveCancel_ = cancel; }

private:
    [[nodiscard]] CliExitCode runInit(const CliRequest& req);
    [[nodiscard]] CliExitCode runScan(const CliRequest& req);
    [[nodiscard]] CliExitCode runNfo(const CliRequest& req);
    [[nodiscard]] CliExitCode runRename(const CliRequest& req);
    [[nodiscard]] CliExitCode runSync(const CliRequest& req);
    [[nodiscard]] CliExitCode runDup(const CliRequest& req);
    [[nodiscard]] CliExitCode runUsage(const CliRequest& req);
    [[nodiscard]] CliExitCode runSubs(const CliRequest& req);
    [[nodiscard]] CliExitCode runDoctor(const CliRequest& req);
    [[nodiscard]] CliExitCode runProbe(const CliRequest& req);
    [[nodiscard]] CliExitCode runArtwork(const CliRequest& req);
    [[nodiscard]] CliExitCode runTrailer(const CliRequest& req);
    [[nodiscard]] CliExitCode runFilter(const CliRequest& req);
    [[nodiscard]] CliExitCode runBatch(const CliRequest& req);
    [[nodiscard]] CliExitCode runExport(const CliRequest& req);
    [[nodiscard]] CliExitCode runAspect(const CliRequest& req);
    [[nodiscard]] CliExitCode runStill(const CliRequest& req);
    [[nodiscard]] CliExitCode runWatch(const CliRequest& req);
    [[nodiscard]] CliExitCode runSources(const CliRequest& req);
    [[nodiscard]] CliExitCode runTrakt(const CliRequest& req);
    [[nodiscard]] CliExitCode runPostProcess(const CliRequest& req);
    [[nodiscard]] CliExitCode runKodi(const CliRequest& req);
    [[nodiscard]] CliExitCode runServer(const CliRequest& req);
    [[nodiscard]] CliExitCode runSets(const CliRequest& req);
    [[nodiscard]] CliExitCode runServe(const CliRequest& req);
    [[nodiscard]] CliExitCode runScraper(const CliRequest& req);

    tfm::file::IFileSystem& fs_;
    std::ostream& out_;
    std::ostream& err_;
    tfm::scraper::IHttpClient* httpClient_{nullptr};
    tfm::media::IProcessRunner* processRunner_{nullptr};
    const tfm::file::CancelToken* serveCancel_{nullptr};
};

} // namespace tfm::cli
