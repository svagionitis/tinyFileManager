/// @file main.cpp
/// @brief Thin entry point for tfm-tui (zero Qt, cross-platform VT100).
#include <cstddef>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "HttpClientConfig.h"
#include "LibraryWorkspace.h"
#include "LocalFileSystem.h"
#include "MediaEntities.h"
#include "NativeTerminal.h"
#include "PlatformPaths.h"
#include "ResponseCache.h"
#include "SqliteResponseCacheStore.h"
#include "TuiApp.h"
#include "TuiTypes.h"
#include "UtfSymbols.h"

int main(int argc, char* argv[]) {
    tfm::tui::TuiGlyphMode glyphMode{
        tfm::tui::NativeTerminal::supportsUtf8() ? tfm::tui::TuiGlyphMode::Utf8
                                                 : tfm::tui::TuiGlyphMode::Ascii};
    std::vector<std::string> cliDirs{};
    for (int i{1}; i < argc; ++i) {
        if ((argv[i] == nullptr) || (argv[i][0] == '\0')) {
            continue;
        }
        const std::string_view arg{argv[i]};
        if (arg == "--utf8") {
            glyphMode = tfm::tui::TuiGlyphMode::Utf8;
        } else if (arg == "--ascii") {
            glyphMode = tfm::tui::TuiGlyphMode::Ascii;
        } else {
            cliDirs.emplace_back(arg);
        }
    }

    tfm::file::LocalFileSystem fs{};
    tfm::media::LibraryWorkspace workspace{fs, tfm::file::PlatformPaths::configDir()};
    const tfm::media::WorkspaceDrainResult loaded{workspace.loadCatalog()};

    tfm::tui::TuiState initial{};
    initial.glyphMode = glyphMode;
    initial.statusText = loaded.statusText;

    for (const std::string& dir : cliDirs) {
        static_cast<void>(
            workspace.addSource(dir, tfm::media::DataSourceKind::GenericFiles));
    }
    if (!cliDirs.empty()) {
        const std::size_t submitted{workspace.scanAllSources()};
        if (submitted > 0U) {
            initial.statusText = "Scanning " + std::to_string(submitted) + " source(s)...";
        }
    }

    tfm::tui::NativeTerminal terminal{};
    std::unique_ptr<tfm::scraper::IHttpClient> http{
        tfm::scraper::makeHttpClient(tfm::scraper::HttpClientConfig{})};
    tfm::scraper::ResponseCache responseCache{};
    tfm::scraper::SqliteResponseCacheStore::Config cacheCfg{};
    cacheCfg.dbPath = tfm::file::PlatformPaths::configDir() + "/http_cache.sqlite";
    auto cacheStore{std::make_shared<tfm::scraper::SqliteResponseCacheStore>(cacheCfg)};
    if (cacheStore->open()) {
        responseCache.attachStore(cacheStore);
    }
    tfm::tui::TuiApp app{terminal, initial, &workspace};
    if (http) {
        app.setHttpClient(http.get());
    }
    app.setResponseCache(&responseCache);
    return app.run(0U);
}
