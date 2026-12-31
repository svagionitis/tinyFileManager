/// @file main.cpp
/// @brief Standalone zero-Qt Dear ImGui shell for tfm-scraper-gui (SDL2 + OpenGL3).
#include <cstddef>
#include <cstdint>

#include <array>
#include <chrono>
#include <cstring>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32) && !defined(SDL_MAIN_HANDLED)
#define SDL_MAIN_HANDLED
#endif
#include <SDL.h>
#include <SDL_opengl.h>
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#if defined(TFM_IMGUI_HAS_SDL2_BACKEND)
#include <imgui_impl_sdl2.h>
#else
#include <imgui_impl_sdl.h>
#endif

#include "ActorThumbCache.h"
#include "ArtworkDownloader.h"
#include "BatchRetryQueue.h"
#include "BatchRetryRunner.h"
#include "CapTabsModel.h"
#include "CapTabsView.h"
#include "DoctorView.h"
#include "HttpClientConfig.h"
#include "HttpLogBuffer.h"
#include "ImGuiTheme.h"
#include "IScraper.h"
#include "LocalFileSystem.h"
#include "MatchPinStore.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "NullHttpClient.h"
#include "OpenSubtitlesHash.h"
#include "PinsRetryView.h"
#include "PlatformPaths.h"
#include "ResponseCache.h"
#include "SchemaFormModel.h"
#include "SchemaWidgets.h"
#include "ScraperConfigStore.h"
#include "ScraperDoctor.h"
#include "ScraperRegistry.h"
#include "ScraperUiArgs.h"
#include "ScraperUiTypes.h"
#include "ScraperUiWorker.h"
#include "ScraperValueObjects.h"
#include "SqliteResponseCacheStore.h"
#include "SubtitleArchive.h"
#include "SubtitleDownloader.h"
#include "ThemeImagePolicy.h"
#include "TraktAuth.h"
#ifdef TFM_IMGUI_ENABLE_IMAGES
#include "TextureCache.h"
#endif
#ifdef TFM_HAS_STB_IMAGE
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#if defined(__has_include) && __has_include(<stb/stb_image.h>)
#include <stb/stb_image.h>
#else
#include <stb_image.h>
#endif
#ifdef TFM_HAS_STB_IMAGE_RESIZE
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#if defined(__has_include) && __has_include(<stb/stb_image_resize2.h>)
#include <stb/stb_image_resize2.h>
#else
#include <stb_image_resize2.h>
#endif
#endif
#endif

namespace {

void copyToBuf(std::string_view src, char* dst, std::size_t cap) noexcept {
    if ((dst == nullptr) || (cap == 0U)) {
        return;
    }
    const std::size_t n{(src.size() < (cap - 1U)) ? src.size() : (cap - 1U)};
    if (n > 0U) {
        std::memcpy(dst, src.data(), n);
    }
    dst[n] = '\0';
}

void pushLogLine(std::vector<std::string>& logs, std::string line) {
    if (logs.size() >= tfm::scraperui::kMaxUiLogLines) {
        logs.erase(logs.begin());
    }
    logs.push_back(std::move(line));
}

std::int64_t nowUtcMs() noexcept {
    const auto now{std::chrono::system_clock::now().time_since_epoch()};
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

std::vector<std::uint8_t> toBytes(std::string_view s) {
    std::vector<std::uint8_t> out{};
    out.reserve(s.size());
    for (char ch : s) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

std::string sanitizeFileStem(std::string_view raw) {
    std::string out{};
    out.reserve(raw.size());
    for (char ch : raw) {
        const bool ok{((ch >= 'a') && (ch <= 'z')) || ((ch >= 'A') && (ch <= 'Z')) ||
                      ((ch >= '0') && (ch <= '9')) || (ch == '-') || (ch == '_')};
        out.push_back(ok ? ch : '_');
    }
    return out.empty() ? std::string{"trailer"} : out;
}

std::string formatMovieDetail(const tfm::media::Movie& m) {
    std::string s{"Movie: " + m.title};
    if (m.year.has_value()) {
        s += " (" + std::to_string(static_cast<unsigned int>(m.year->value())) + ")";
    }
    if (!m.plot.empty()) {
        s += "\n\n" + m.plot;
    }
    return s;
}

std::string formatTvDetail(const tfm::media::TvShow& t) {
    std::string s{"TV Show: " + t.title};
    if (!t.plot.empty()) {
        s += "\n\n" + t.plot;
    }
    return s;
}

void printHelp() {
    std::cout << "Usage: tfm-scraper-gui [--provider <slug>] [--single-provider] "
                 "[--data-dir <dir>] [--offline] [--help]\n";
}

} // namespace

int main(int argc, char* argv[]) {
    std::vector<std::string> rawArgs{};
    for (int i{1}; i < argc; ++i) {
        rawArgs.emplace_back(argv[i]);
    }

    tfm::scraperui::ScraperUiArgs uiArgs{};
    std::string parseErr{};
    if (!tfm::scraperui::parseScraperUiArgs(rawArgs, uiArgs, parseErr)) {
        std::cerr << "Error: " << parseErr << "\n";
        printHelp();
        return 1;
    }
    if (uiArgs.showHelp) {
        printHelp();
        return 0;
    }

    const std::string dataDir{uiArgs.dataDir.empty() ? tfm::file::PlatformPaths::configDir()
                                                     : uiArgs.dataDir};
    const std::string cfgDir{dataDir + "/scrapers"};
    const std::string pinsPath{dataDir + "/match_pins.json"};
    const std::string retryPath{dataDir + "/batch_retry.json"};
    const std::string traktAuthPath{dataDir + "/trakt_auth.json"};
    tfm::scraper::ScraperConfigStore cfgStore{cfgDir};
    tfm::scraper::MatchPinStore pinStore{};
    tfm::scraper::BatchRetryQueue retryQueue{};
    tfm::scraper::TraktDeviceCode traktDeviceCode{};
    tfm::file::LocalFileSystem fs{};
    (void)pinStore.load(fs, pinsPath);
    (void)retryQueue.load(fs, retryPath);

    auto httpLog{std::make_shared<tfm::scraperui::HttpLogBuffer>()};
    std::weak_ptr<tfm::scraperui::HttpLogBuffer> weakHttpLog{httpLog};

    std::unique_ptr<tfm::scraper::IHttpClient> http{};
    if (uiArgs.offline) {
        http = std::make_unique<tfm::scraper::NullHttpClient>();
    } else {
        tfm::scraper::HttpClientConfig httpCfg{};
        httpCfg.onLog = [weakHttpLog](const tfm::scraper::HttpLogEvent& ev) {
            if (auto locked{weakHttpLog.lock()}) {
                locked->pushEvent(ev);
            }
        };
        http = tfm::scraper::makeHttpClient(httpCfg);
        if (!http) {
            http = std::make_unique<tfm::scraper::NullHttpClient>();
        }
    }

    tfm::scraper::ResponseCache responseCache{};
    tfm::scraper::SqliteResponseCacheStore::Config cacheCfg{};
    cacheCfg.dbPath = dataDir + "/http_cache.sqlite";
    auto cacheStore{std::make_shared<tfm::scraper::SqliteResponseCacheStore>(cacheCfg)};
    if (cacheStore->open()) {
        responseCache.attachStore(cacheStore);
    }

    tfm::scraper::ScraperRegistry registry{};
    registry.registerBuiltins(*http, nullptr, &responseCache);
    const auto providers{registry.listAll()};
    if (providers.empty()) {
        std::cerr << "Error: No scraper providers registered\n";
        return 1;
    }

    std::size_t selectedIdx{0U};
    if (!uiArgs.providerId.empty()) {
        for (std::size_t i{0U}; i < providers.size(); ++i) {
            if (providers[i]->id().str() == uiArgs.providerId) {
                selectedIdx = i;
                break;
            }
        }
    }

    tfm::scraperui::SchemaFormModel form{};
    tfm::scraperui::SchemaWidgetState widgetState{};
    tfm::scraperui::CapTabsState capState{};
    tfm::scraperui::PinsRetryState pinsRetryState{};
    pinsRetryState.pinRows = pinStore.listEntries();
    pinsRetryState.retryRows = retryQueue.listAll();
    bool needRetryReload{false};
    std::array<char, 512U> apiKeyBuf{};
    std::array<char, 512U> baseUrlBuf{};
    std::array<char, 128U> filterBuf{};
    std::vector<std::string> logs{};

    auto loadProvider{[&](std::size_t idx) {
        const auto& p{providers[idx]};
        tfm::scraper::ScraperConfig cfg{};
        cfg.providerId = p->id().str();
        (void)cfgStore.load(fs, p->id().str(), p->configSchema(), cfg);
        form.load(p->id().str(), p->configSchema(), cfg, p->defaultBaseUrl());
        widgetState.syncFromModel(form);
        capState.resetForProvider();
        tfm::scraper::secureZero(apiKeyBuf.data(), apiKeyBuf.size());
        copyToBuf(form.apiKey(), apiKeyBuf.data(), apiKeyBuf.size());
        copyToBuf(form.effectiveBaseUrl(), baseUrlBuf.data(), baseUrlBuf.size());
    }};
    loadProvider(selectedIdx);

    if (::SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        std::cerr << "SDL_Init failed: " << ::SDL_GetError() << "\n";
        tfm::scraper::secureZero(apiKeyBuf.data(), apiKeyBuf.size());
        return 1;
    }

    (void)::SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    (void)::SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    (void)::SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    (void)::SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    (void)::SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    SDL_Window* window{::SDL_CreateWindow("tinyFileManager Scraper UI",
                                          SDL_WINDOWPOS_CENTERED,
                                          SDL_WINDOWPOS_CENTERED,
                                          1100,
                                          720,
                                          SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE |
                                              SDL_WINDOW_ALLOW_HIGHDPI)};
    if (window == nullptr) {
        std::cerr << "SDL_CreateWindow failed: " << ::SDL_GetError() << "\n";
        ::SDL_Quit();
        tfm::scraper::secureZero(apiKeyBuf.data(), apiKeyBuf.size());
        return 1;
    }

    SDL_GLContext glCtx{::SDL_GL_CreateContext(window)};
    (void)::SDL_GL_MakeCurrent(window, glCtx);
    (void)::SDL_GL_SetSwapInterval(1);

    float ddpi{96.0F};
    if (::SDL_GetDisplayDPI(::SDL_GetWindowDisplayIndex(window), &ddpi, nullptr, nullptr) != 0) {
        ddpi = 96.0F;
    }
    const float dpiScale{tfm::scraperui::computeDpiScale(ddpi)};
    tfm::scraperui::UiTheme activeTheme{tfm::scraperui::UiTheme::Dark};

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    (void)tfm::scraperui::loadUnicodeFont(ImGui::GetIO(), dpiScale);
    tfm::scraperui::applyTheme(activeTheme, dpiScale);
    ImGui_ImplSDL2_InitForOpenGL(window, glCtx);
    ImGui_ImplOpenGL3_Init("#version 130");
#ifdef TFM_IMGUI_ENABLE_IMAGES
    tfm::scraperui::TextureCache textureCache{tfm::scraperui::kMaxPreviewTextures};
#endif

    tfm::scraperui::ScraperUiWorker worker{};
    tfm::scraperui::DoctorState doctorState{};
    std::vector<tfm::scraperui::WorkerTaskResult> completed{};
    std::vector<std::string> drainedHttpLogs{};
    bool scrollLogsToBottom{false};
    bool running{true};

    auto submitProbe{[&](const std::shared_ptr<tfm::scraper::IScraperProvider>& targetProv,
                         tfm::scraper::ScraperConfig snapCfg) {
        const bool isOnline{!uiArgs.offline};
        (void)worker.submit(
            [targetProv, snapCfg = std::move(snapCfg), isOnline](
                std::uint64_t,
                const tfm::file::CancelToken&) -> tfm::scraperui::WorkerTaskResult {
                const auto diag{
                    tfm::scraper::ScraperDoctor::probeOne(*targetProv, snapCfg, isOnline)};
                const std::string msg{
                    diag.providerId + ": " +
                    std::string{tfm::scraper::healthLabel(diag.status)} +
                    " (" + std::to_string(diag.latencyMs) + " ms)"};
                tfm::scraperui::WorkerTaskResult out{};
                out.ok = (diag.status == tfm::scraper::ProviderHealth::Ok);
                out.summary = msg;
                out.diag = diag;
                return out;
            });
    }};

    while (running) {
        SDL_Event event{};
        while (::SDL_PollEvent(&event) != 0) {
            ImGui_ImplSDL2_ProcessEvent(&event);
            if (event.type == SDL_QUIT) {
                running = false;
            }
        }

        httpLog->drain(drainedHttpLogs);
        for (std::string& line : drainedHttpLogs) {
            pushLogLine(logs, std::move(line));
            scrollLogsToBottom = true;
        }

        worker.drainResults(completed);
        for (auto& res : completed) {
            if (res.diag.has_value()) {
                doctorState.upsert(*res.diag);
            }
            if (res.capResult.has_value()) {
#ifdef TFM_IMGUI_ENABLE_IMAGES
                if ((res.capResult->kind == tfm::scraperui::CapResultKind::ArtworkPreview) &&
                    !res.capResult->previewRgba.empty() &&
                    tfm::scraperui::matchesActiveProv(*res.capResult,
                                                      providers[selectedIdx]->id().str())) {
                    if (textureCache.uploadRgba(res.capResult->previewKey,
                                                res.capResult->previewWidth,
                                                res.capResult->previewHeight,
                                                res.capResult->previewRgba.data(),
                                                res.capResult->previewRgba.size())) {
                        const auto entry{textureCache.find(res.capResult->previewKey)};
                        capState.artPreviewKey = res.capResult->previewKey;
                        capState.artPreviewTexId = entry.textureId;
                        capState.artPreviewW = entry.width;
                        capState.artPreviewH = entry.height;
                    }
                }
#endif
                (void)capState.applyPayload(*res.capResult, providers[selectedIdx]->id().str());
            }
            if (res.summary.rfind("Retry tick:", 0U) == 0U) {
                needRetryReload = true;
            }
            pushLogLine(logs, std::move(res.summary));
            scrollLogsToBottom = true;
        }
        if (needRetryReload) {
            (void)retryQueue.load(fs, retryPath);
            pinsRetryState.retryRows = retryQueue.listAll();
            needRetryReload = false;
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        const ImGuiViewport* vp{ImGui::GetMainViewport()};
        ImGui::SetNextWindowPos(vp->Pos);
        ImGui::SetNextWindowSize(vp->Size);
        ImGui::Begin("ScraperRoot",
                     nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings);

        const auto& activeProv{providers[selectedIdx]};
        const std::string cacheSizeLabel{
            tfm::scraperui::formatByteSize(cacheStore->totalBytes())};
        ImGui::Text("Provider: %s%s (%s)  |  Mode: %s  |  Cache: %zu entries (%s)",
                    activeProv->id().str().c_str(),
                    form.isDirty() ? "*" : "",
                    std::string{activeProv->displayName()}.c_str(),
                    uiArgs.offline ? "Offline" : "Online",
                    cacheStore->entryCount(),
                    cacheSizeLabel.c_str());
        ImGui::SameLine();
        const bool cacheOpen{cacheStore->isOpen()};
        if (!cacheOpen) {
            ImGui::BeginDisabled(true);
        }
        if (ImGui::Button("Prune Expired")) {
            const std::size_t removed{cacheStore->pruneExpired(nowUtcMs())};
            pushLogLine(logs,
                        "Pruned " + std::to_string(removed) + " expired cache entries");
            scrollLogsToBottom = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear Cache")) {
            responseCache.clear();
            pushLogLine(logs, "Cleared HTTP cache");
            scrollLogsToBottom = true;
        }
        if (!cacheOpen) {
            ImGui::EndDisabled();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            worker.cancelAll();
        }
        ImGui::SameLine();
        const char* themeBtnLabel{
            (activeTheme == tfm::scraperui::UiTheme::Dark) ? "Light Theme" : "Dark Theme"};
        if (ImGui::Button(themeBtnLabel)) {
            activeTheme = (activeTheme == tfm::scraperui::UiTheme::Dark)
                              ? tfm::scraperui::UiTheme::Light
                              : tfm::scraperui::UiTheme::Dark;
            tfm::scraperui::applyTheme(activeTheme, dpiScale);
        }
        ImGui::Separator();

        if (!uiArgs.singleProvider) {
            ImGui::BeginChild("Providers", ImVec2{230.0F, -270.0F}, true);
            ImGui::InputText("Filter", filterBuf.data(), filterBuf.size());
            const std::string_view filt{filterBuf.data()};
            for (std::size_t i{0U}; i < providers.size(); ++i) {
                const std::string& slug{providers[i]->id().str()};
                if (!filt.empty() && (slug.find(filt) == std::string::npos)) {
                    continue;
                }
                if (ImGui::Selectable(slug.c_str(), i == selectedIdx)) {
                    if (form.isDirty() && (i != selectedIdx)) {
                        pushLogLine(logs,
                                    "Warning: discarded unsaved changes for " +
                                        providers[selectedIdx]->id().str());
                        scrollLogsToBottom = true;
                    }
                    selectedIdx = i;
                    loadProvider(i);
                }
            }
            ImGui::EndChild();
            ImGui::SameLine();
        }

        ImGui::BeginChild("Details", ImVec2{0.0F, -270.0F}, true);
        const tfm::scraper::ScraperCaps caps{activeProv->capabilities()};
        std::vector<tfm::scraperui::CapTabAction> tabActions{};
        std::vector<tfm::scraperui::PinsRetryAction> prActions{};
        if (ImGui::BeginTabBar("ProviderTabs")) {
            if (ImGui::BeginTabItem("Config")) {
                if (ImGui::InputText("API Key",
                                     apiKeyBuf.data(),
                                     apiKeyBuf.size(),
                                     ImGuiInputTextFlags_Password)) {
                    form.setApiKey(apiKeyBuf.data());
                }
                if (ImGui::InputText("Base URL", baseUrlBuf.data(), baseUrlBuf.size())) {
                    form.setBaseUrl(baseUrlBuf.data());
                }
                int timeoutVal{static_cast<int>(form.timeoutMs())};
                if (ImGui::InputInt("Timeout (ms)", &timeoutVal)) {
                    const std::uint32_t clamped{
                        (timeoutVal < 0) ? 0U : static_cast<std::uint32_t>(timeoutVal)};
                    form.setTimeoutMs(clamped);
                }
                bool allowPriv{form.allowPrivate()};
                if (ImGui::Checkbox("Allow Private / Local Base URL", &allowPriv)) {
                    form.setAllowPrivate(allowPriv);
                }
                if (allowPriv) {
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4{0.95F, 0.75F, 0.25F, 1.0F}, "SSRF guard relaxed");
                }
                if (ImGui::Button("Save Config")) {
                    const auto cfg{form.toConfig()};
                    if (cfgStore.save(fs, activeProv->configSchema(), cfg) ==
                        tfm::file::FileError::Ok) {
                        activeProv->configure(cfg);
                        form.markClean();
                        pushLogLine(logs, "Saved config for " + activeProv->id().str());
                    } else {
                        pushLogLine(logs, "Failed to save config for " + activeProv->id().str());
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button("Reset Defaults")) {
                    form.resetToDefaults();
                    widgetState.syncFromModel(form);
                    tfm::scraper::secureZero(apiKeyBuf.data(), apiKeyBuf.size());
                    copyToBuf(form.effectiveBaseUrl(), baseUrlBuf.data(), baseUrlBuf.size());
                }
                ImGui::Separator();
                tfm::scraperui::drawSchemaForm(form, widgetState);
                if (activeProv->id().str() == "trakt") {
                    ImGui::Spacing();
                    ImGui::Separator();
                    ImGui::TextUnformatted("Trakt OAuth Device Flow");
                    if (!traktDeviceCode.userCode.empty()) {
                        ImGui::Text("Code: %s  URL: %s",
                                    traktDeviceCode.userCode.c_str(),
                                    traktDeviceCode.verificationUrl.c_str());
                    }
                    if (ImGui::Button("Request Device Code")) {
                        tfm::scraper::TraktCredentials creds{};
                        tfm::scraper::TraktTokenSet tokens{};
                        (void)tfm::scraper::TraktAuthStore::load(fs, traktAuthPath, creds, tokens);
                        tfm::scraper::TraktAuthClient client{*http};
                        const auto st{client.requestDeviceCode(creds, traktDeviceCode)};
                        pushLogLine(logs,
                                    std::string{"Trakt device code: "} +
                                        std::string{tfm::scraper::TraktAuthClient::statusSlug(st)});
                    }
                    if (!traktDeviceCode.deviceCode.empty()) {
                        ImGui::SameLine();
                        if (ImGui::Button("Poll Token")) {
                            const std::string authPathCopy{traktAuthPath};
                            const std::string devCodeCopy{traktDeviceCode.deviceCode};
                            tfm::scraper::IHttpClient* httpPtr{http.get()};
                            (void)worker.submit(
                                [httpPtr, authPathCopy, devCodeCopy](
                                    std::uint64_t,
                                    const tfm::file::CancelToken&)
                                    -> tfm::scraperui::WorkerTaskResult {
                                    tfm::file::LocalFileSystem localFs{};
                                    tfm::scraper::TraktCredentials creds{};
                                    tfm::scraper::TraktTokenSet tokens{};
                                    (void)tfm::scraper::TraktAuthStore::load(
                                        localFs, authPathCopy, creds, tokens);
                                    tfm::scraper::TraktAuthClient client{*httpPtr};
                                    const auto st{
                                        client.pollDeviceToken(creds, devCodeCopy, tokens)};
                                    if (st == tfm::scraper::TraktAuthStatus::Ok) {
                                        (void)tfm::scraper::TraktAuthStore::save(
                                            localFs, authPathCopy, creds, tokens);
                                    }
                                    const std::string msg{
                                        std::string{"Trakt poll: "} +
                                        std::string{
                                            tfm::scraper::TraktAuthClient::statusSlug(st)} +
                                        ((st == tfm::scraper::TraktAuthStatus::Ok)
                                             ? (" (" +
                                                tfm::scraper::TraktTokenSet::redactToken(
                                                    tokens.accessToken) +
                                                ")")
                                             : "")};
                                    return {0U,
                                            st == tfm::scraper::TraktAuthStatus::Ok,
                                            false,
                                            msg};
                                });
                        }
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Clear Trakt Auth")) {
                        (void)tfm::scraper::TraktAuthStore::clear(fs, traktAuthPath);
                        traktDeviceCode = tfm::scraper::TraktDeviceCode{};
                        pushLogLine(logs, "Cleared Trakt OAuth store");
                    }
                }
                ImGui::EndTabItem();
            }
            if (caps.metadata && ImGui::BeginTabItem("Metadata")) {
                tfm::scraperui::drawMetadataTab(capState, tabActions);
                ImGui::EndTabItem();
            }
            if (caps.music && ImGui::BeginTabItem("Music")) {
                tfm::scraperui::drawMusicTab(capState, tabActions);
                ImGui::EndTabItem();
            }
            if (caps.artwork && ImGui::BeginTabItem("Artwork")) {
                tfm::scraperui::drawArtworkTab(capState, tabActions);
                ImGui::EndTabItem();
            }
            if (caps.subtitles && ImGui::BeginTabItem("Subtitles")) {
                tfm::scraperui::drawSubtitlesTab(capState, tabActions);
                ImGui::EndTabItem();
            }
            if (caps.trailers && ImGui::BeginTabItem("Trailers")) {
                tfm::scraperui::drawTrailersTab(capState, tabActions);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Pins & Retry")) {
                tfm::scraperui::drawPinsRetryTab(pinsRetryState, nowUtcMs(), prActions);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        for (const auto& act : tabActions) {
            const std::string provId{activeProv->id().str()};
            const auto targetProv{activeProv};
            if (act.kind == tfm::scraperui::CapActionKind::MetaSearch) {
                tfm::scraperui::MetaQueryInput qi{};
                qi.mediaKind = act.mediaKind;
                qi.title = capState.metaTitle.data();
                qi.year = capState.metaYear.data();
                qi.externalId = capState.metaExtId.data();
                qi.language = capState.metaLang.data();
                qi.certCountry = capState.metaCert.data();
                tfm::scraper::ScraperQuery q{};
                std::string qErr{};
                if (!tfm::scraperui::buildScraperQuery(qi, q, qErr)) {
                    pushLogLine(logs, "Metadata query error: " + qErr);
                    continue;
                }
                (void)worker.submit(
                    [targetProv, provId, q](std::uint64_t,
                                            const tfm::file::CancelToken&)
                        -> tfm::scraperui::WorkerTaskResult {
                        auto* meta{dynamic_cast<tfm::scraper::IMetadataScraper*>(targetProv.get())};
                        if (meta == nullptr) {
                            return {0U, false, false, provId + ": metadata unsupported"};
                        }
                        tfm::scraperui::CapTaskPayload p{};
                        p.kind = tfm::scraperui::CapResultKind::MetaSearch;
                        p.providerId = provId;
                        const auto err{meta->search(q, p.searchResults)};
                        tfm::scraperui::WorkerTaskResult r{};
                        r.ok = (err == tfm::scraper::ScraperError::Ok);
                        r.summary = provId + ": meta search -> " +
                                    std::to_string(p.searchResults.size()) + " results";
                        r.capResult = std::move(p);
                        return r;
                    });
            } else if (act.kind == tfm::scraperui::CapActionKind::MetaFetch) {
                if (act.extId.empty()) {
                    pushLogLine(logs, "Metadata fetch error: invalid external ID");
                    continue;
                }
                tfm::media::ExternalId ext{};
                ext.id = act.extId;
                ext.provider = tfm::media::ExternalProvider::Custom;
                const auto lang{
                    tfm::scraper::LanguageCode::create(capState.metaLang.data())
                        .value_or(tfm::scraper::LanguageCode::english())};
                tfm::scraper::ScrapeOptions opts{tfm::scraper::ScrapeOptions::withLanguage(lang)};
                opts.certificationCountry = capState.metaCert.data();
                const auto mk{act.mediaKind};
                (void)worker.submit(
                    [targetProv, provId, ext, opts, mk](std::uint64_t,
                                                        const tfm::file::CancelToken&)
                        -> tfm::scraperui::WorkerTaskResult {
                        auto* meta{dynamic_cast<tfm::scraper::IMetadataScraper*>(targetProv.get())};
                        if (meta == nullptr) {
                            return {0U, false, false, provId + ": metadata unsupported"};
                        }
                        tfm::scraperui::CapTaskPayload p{};
                        p.kind = tfm::scraperui::CapResultKind::MetaDetail;
                        p.providerId = provId;
                        tfm::scraper::ScraperError err{tfm::scraper::ScraperError::NotSupported};
                        if (mk == tfm::scraper::ScraperMediaKind::TvShow) {
                            tfm::media::TvShow show{};
                            err = meta->fetchTvShow(ext, opts, show);
                            p.detailText = formatTvDetail(show);
                        } else {
                            tfm::media::Movie movie{};
                            err = meta->fetchMovie(ext, opts, movie);
                            p.detailText = formatMovieDetail(movie);
                            if (err == tfm::scraper::ScraperError::Ok) {
                                p.fetchedMovie = movie;
                            }
                        }
                        tfm::scraperui::WorkerTaskResult r{};
                        r.ok = (err == tfm::scraper::ScraperError::Ok);
                        r.summary = provId + ": meta fetch " + (r.ok ? "ok" : "failed");
                        r.capResult = std::move(p);
                        return r;
                    });
            } else if (act.kind == tfm::scraperui::CapActionKind::MetaEpisodeGroups) {
                if (act.extId.empty()) {
                    pushLogLine(logs, "Episode groups error: enter an external ID");
                    continue;
                }
                tfm::media::ExternalId ext{};
                ext.id = act.extId;
                ext.provider = tfm::media::ExternalProvider::Custom;
                const auto lang{
                    tfm::scraper::LanguageCode::create(capState.metaLang.data())
                        .value_or(tfm::scraper::LanguageCode::english())};
                const auto opts{tfm::scraper::ScrapeOptions::withLanguage(lang)};
                (void)worker.submit(
                    [targetProv, provId, ext, opts](std::uint64_t,
                                                    const tfm::file::CancelToken&)
                        -> tfm::scraperui::WorkerTaskResult {
                        auto* meta{dynamic_cast<tfm::scraper::IMetadataScraper*>(targetProv.get())};
                        if (meta == nullptr) {
                            return {0U, false, false, provId + ": metadata unsupported"};
                        }
                        std::vector<tfm::media::EpisodeGroup> groups{};
                        const auto err{meta->fetchEpisodeGroups(ext, opts, groups)};
                        tfm::scraperui::CapTaskPayload p{};
                        p.kind = tfm::scraperui::CapResultKind::MetaDetail;
                        p.providerId = provId;
                        p.detailText = tfm::scraperui::formatEpisodeGroups(groups);
                        tfm::scraperui::WorkerTaskResult r{};
                        r.ok = (err == tfm::scraper::ScraperError::Ok);
                        r.summary = provId + ": episode groups -> " +
                                    std::to_string(groups.size());
                        r.capResult = std::move(p);
                        return r;
                    });
            } else if ((act.kind == tfm::scraperui::CapActionKind::MetaCacheActors) &&
                       capState.lastFetchedMovie.has_value()) {
                const std::string dir{capState.metaActorDir.data()};
                if (!tfm::scraperui::isSafeOutputDir(dir)) {
                    pushLogLine(logs, "Unsafe actors output directory");
                    continue;
                }
                tfm::media::Movie movieCopy{*capState.lastFetchedMovie};
                tfm::scraper::IHttpClient* httpPtr{http.get()};
                (void)worker.submit(
                    [httpPtr, dir, movieCopy = std::move(movieCopy)](
                        std::uint64_t,
                        const tfm::file::CancelToken& cancel)
                        -> tfm::scraperui::WorkerTaskResult {
                        tfm::file::LocalFileSystem localFs{};
                        tfm::scraper::ActorCacheOptions opts{};
                        tfm::media::Movie mutableMovie{movieCopy};
                        const auto rep{tfm::scraper::ActorThumbCache::cacheMovieActors(
                            *httpPtr, localFs, dir, mutableMovie, opts, cancel)};
                        return {0U,
                                !rep.canceled && (rep.failed == 0U),
                                rep.canceled,
                                tfm::scraperui::formatActorReport(rep)};
                    });
            } else if (act.kind == tfm::scraperui::CapActionKind::MetaMovieSet) {
                if (act.extId.empty()) {
                    pushLogLine(logs, "Movie set error: enter an external ID");
                    continue;
                }
                tfm::media::ExternalId ext{};
                ext.id = act.extId;
                ext.provider = tfm::media::ExternalProvider::Custom;
                const auto lang{
                    tfm::scraper::LanguageCode::create(capState.metaLang.data())
                        .value_or(tfm::scraper::LanguageCode::english())};
                const auto opts{tfm::scraper::ScrapeOptions::withLanguage(lang)};
                (void)worker.submit(
                    [targetProv, provId, ext, opts](std::uint64_t,
                                                    const tfm::file::CancelToken&)
                        -> tfm::scraperui::WorkerTaskResult {
                        auto* meta{dynamic_cast<tfm::scraper::IMetadataScraper*>(targetProv.get())};
                        if (meta == nullptr) {
                            return {0U, false, false, provId + ": metadata unsupported"};
                        }
                        tfm::scraper::MovieSetResult setRes{};
                        const auto err{meta->fetchMovieSet(ext, opts, setRes)};
                        tfm::scraperui::CapTaskPayload p{};
                        p.kind = tfm::scraperui::CapResultKind::MetaDetail;
                        p.providerId = provId;
                        p.detailText = tfm::scraperui::formatMovieSetResult(setRes);
                        tfm::scraperui::WorkerTaskResult r{};
                        r.ok = (err == tfm::scraper::ScraperError::Ok);
                        r.summary = provId + ": movie set " + (r.ok ? "ok" : "failed");
                        r.capResult = std::move(p);
                        return r;
                    });
            } else if (act.kind == tfm::scraperui::CapActionKind::MusicFetch) {
                if (act.extId.empty()) {
                    pushLogLine(logs, "Music fetch error: invalid external ID");
                    continue;
                }
                tfm::media::ExternalId ext{};
                ext.id = act.extId;
                ext.provider = tfm::media::ExternalProvider::Custom;
                const auto lang{
                    tfm::scraper::LanguageCode::create(capState.musicLang.data())
                        .value_or(tfm::scraper::LanguageCode::english())};
                const auto opts{tfm::scraper::ScrapeOptions::withLanguage(lang)};
                const auto mk{act.mediaKind};
                (void)worker.submit(
                    [targetProv, provId, ext, opts, mk](std::uint64_t,
                                                        const tfm::file::CancelToken&)
                        -> tfm::scraperui::WorkerTaskResult {
                        auto* mus{dynamic_cast<tfm::scraper::IMusicScraper*>(targetProv.get())};
                        if (mus == nullptr) {
                            return {0U, false, false, provId + ": music unsupported"};
                        }
                        tfm::scraperui::CapTaskPayload p{};
                        p.kind = tfm::scraperui::CapResultKind::MusicDetail;
                        p.providerId = provId;
                        tfm::scraper::ScraperError err{tfm::scraper::ScraperError::NotSupported};
                        if (mk == tfm::scraper::ScraperMediaKind::Album) {
                            tfm::media::Album album{};
                            err = mus->fetchAlbum(ext, opts, album);
                            p.detailText = tfm::scraperui::formatAlbumDetail(album);
                        } else if (mk == tfm::scraper::ScraperMediaKind::Song) {
                            tfm::media::Song song{};
                            err = mus->fetchSong(ext, opts, song);
                            p.detailText = tfm::scraperui::formatSongDetail(song);
                        } else {
                            tfm::media::Artist artist{};
                            err = mus->fetchArtist(ext, opts, artist);
                            p.detailText = tfm::scraperui::formatArtistDetail(artist);
                        }
                        tfm::scraperui::WorkerTaskResult r{};
                        r.ok = (err == tfm::scraper::ScraperError::Ok);
                        r.summary = provId + ": music fetch " + (r.ok ? "ok" : "failed");
                        r.capResult = std::move(p);
                        return r;
                    });
            } else if ((act.kind == tfm::scraperui::CapActionKind::MetaPin) ||
                       (act.kind == tfm::scraperui::CapActionKind::MetaReject)) {
                if (act.extId.empty()) {
                    continue;
                }
                tfm::media::ExternalId ext{};
                ext.id = act.extId;
                ext.provider = tfm::media::ExternalProvider::Custom;
                tfm::scraper::MatchPinKey pkey{};
                pkey.mediaKind = act.mediaKind;
                pkey.normalizedTitle = tfm::scraper::MatchPinStore::normalizeTitle(act.title);
                if (!act.year.empty()) {
                    pkey.year = tfm::media::ReleaseYear::create(
                        static_cast<std::uint16_t>(std::stoi(act.year)));
                }
                if (act.kind == tfm::scraperui::CapActionKind::MetaPin) {
                    (void)pinStore.pinMatch(pkey, provId, ext, nowUtcMs());
                } else {
                    (void)pinStore.rejectCandidate(pkey, provId, ext, nowUtcMs());
                }
                const bool saved{pinStore.save(fs, pinsPath)};
                pinsRetryState.pinRows = pinStore.listEntries();
                pushLogLine(logs,
                            std::string{(act.kind == tfm::scraperui::CapActionKind::MetaPin)
                                            ? "Pinned "
                                            : "Rejected "} +
                                act.extId + (saved ? "" : " (save failed)"));
            } else if (act.kind == tfm::scraperui::CapActionKind::MusicSearch) {
                tfm::scraperui::MetaQueryInput qi{};
                qi.mediaKind = act.mediaKind;
                qi.title = capState.musicQuery.data();
                qi.externalId = capState.musicExtId.data();
                qi.language = capState.musicLang.data();
                tfm::scraper::ScraperQuery q{};
                std::string qErr{};
                if (!tfm::scraperui::buildScraperQuery(qi, q, qErr)) {
                    pushLogLine(logs, "Music query error: " + qErr);
                    continue;
                }
                (void)worker.submit(
                    [targetProv, provId, q](std::uint64_t,
                                            const tfm::file::CancelToken&)
                        -> tfm::scraperui::WorkerTaskResult {
                        auto* mus{dynamic_cast<tfm::scraper::IMusicScraper*>(targetProv.get())};
                        if (mus == nullptr) {
                            return {0U, false, false, provId + ": music unsupported"};
                        }
                        tfm::scraperui::CapTaskPayload p{};
                        p.kind = tfm::scraperui::CapResultKind::MusicSearch;
                        p.providerId = provId;
                        const auto err{mus->searchMusic(q, p.searchResults)};
                        tfm::scraperui::WorkerTaskResult r{};
                        r.ok = (err == tfm::scraper::ScraperError::Ok);
                        r.summary = provId + ": music search -> " +
                                    std::to_string(p.searchResults.size()) + " results";
                        r.capResult = std::move(p);
                        return r;
                    });
            } else if (act.kind == tfm::scraperui::CapActionKind::ArtworkFetch) {
                if (act.extId.empty()) {
                    pushLogLine(logs, "Artwork fetch error: invalid external ID");
                    continue;
                }
                tfm::media::ExternalId ext{};
                ext.id = act.extId;
                ext.provider = tfm::media::ExternalProvider::Custom;
                const auto lang{
                    tfm::scraper::LanguageCode::create(capState.artLang.data())
                        .value_or(tfm::scraper::LanguageCode::english())};
                const auto opts{tfm::scraper::ScrapeOptions::withLanguage(lang)};
                const auto mk{act.mediaKind};
                (void)worker.submit(
                    [targetProv, provId, ext, mk, opts](std::uint64_t,
                                                        const tfm::file::CancelToken&)
                        -> tfm::scraperui::WorkerTaskResult {
                        auto* art{dynamic_cast<tfm::scraper::IArtworkScraper*>(targetProv.get())};
                        if (art == nullptr) {
                            return {0U, false, false, provId + ": artwork unsupported"};
                        }
                        tfm::scraperui::CapTaskPayload p{};
                        p.kind = tfm::scraperui::CapResultKind::ArtworkList;
                        p.providerId = provId;
                        const auto err{art->fetchArtworkCandidates(ext, mk, opts, p.artwork)};
                        tfm::scraperui::WorkerTaskResult r{};
                        r.ok = (err == tfm::scraper::ScraperError::Ok);
                        r.summary = provId + ": artwork -> " +
                                    std::to_string(p.artwork.size()) + " candidates";
                        r.capResult = std::move(p);
                        return r;
                    });
            } else if (act.kind == tfm::scraperui::CapActionKind::ArtworkSave) {
                const std::string dir{capState.artSaveDir.data()};
                if (!tfm::scraperui::isSafeOutputDir(dir)) {
                    pushLogLine(logs, "Unsafe artwork save directory");
                    continue;
                }
                tfm::scraper::ArtworkCandidate cand{};
                cand.url = act.url;
                for (const auto& c : capState.artResults) {
                    if (c.url == act.url) {
                        cand = c;
                        break;
                    }
                }
                const auto policy{tfm::scraperui::mapArtCollisionIdx(capState.artCollisionIdx)};
                const auto mk{act.mediaKind};
                tfm::scraper::IHttpClient* httpPtr{http.get()};
                (void)worker.submit(
                    [httpPtr, provId, dir, cand, mk, policy](
                        std::uint64_t,
                        const tfm::file::CancelToken&) -> tfm::scraperui::WorkerTaskResult {
                        tfm::file::LocalFileSystem localFs{};
                        tfm::scraper::ArtworkNamingConfig naming{};
                        std::string savedPath{};
                        const auto err{tfm::scraper::ArtworkDownloader::downloadArtwork(
                            *httpPtr, localFs, dir, "media", cand, mk, naming, policy, savedPath)};
                        const bool ok{err == tfm::scraper::ArtworkError::Ok};
                        return {0U, ok, false, ok ? ("Saved " + savedPath) : "Artwork save failed"};
                    });
#ifdef TFM_HAS_STB_IMAGE
            } else if (act.kind == tfm::scraperui::CapActionKind::ArtworkPreview) {
                const std::string previewUrl{act.url};
                tfm::scraper::IHttpClient* httpPtr{http.get()};
                (void)worker.submit(
                    [httpPtr, provId, previewUrl](
                        std::uint64_t,
                        const tfm::file::CancelToken&) -> tfm::scraperui::WorkerTaskResult {
                        if (!tfm::scraper::ArtworkDownloader::isSafeHttpUrl(previewUrl)) {
                            return {0U, false, false, "Blocked unsafe preview URL"};
                        }
                        tfm::scraper::HttpRequest req{};
                        req.url = previewUrl;
                        req.timeoutMs = 10000U;
                        tfm::scraper::HttpResponse resp{};
                        if (!httpPtr->get(req, resp) || (resp.statusCode != 200U)) {
                            return {0U, false, false, "Preview download failed"};
                        }
                        if (resp.body.empty() ||
                            (resp.body.size() > tfm::scraperui::kMaxImageBytes) ||
                            (tfm::scraperui::sniffImageMagic(resp.body) ==
                             tfm::scraperui::ImageMagic::Unknown)) {
                            return {0U, false, false, "Preview rejected by magic/size guard"};
                        }
                        int w{0};
                        int h{0};
                        int comp{0};
                        unsigned char* pixels{::stbi_load_from_memory(
                            reinterpret_cast<const unsigned char*>(resp.body.data()),
                            static_cast<int>(resp.body.size()),
                            &w,
                            &h,
                            &comp,
                            4)};
                        if (pixels == nullptr) {
                            return {0U, false, false, "Preview decode failed"};
                        }
                        const std::uint32_t uw{(w > 0) ? static_cast<std::uint32_t>(w) : 0U};
                        const std::uint32_t uh{(h > 0) ? static_cast<std::uint32_t>(h) : 0U};
                        const std::size_t nBytes{
                            static_cast<std::size_t>(uw) * static_cast<std::size_t>(uh) * 4U};
                        if (!tfm::scraperui::validateRgbaBuffer(uw, uh, nBytes)) {
                            ::stbi_image_free(pixels);
                            return {0U, false, false, "Preview dimensions exceeded cap"};
                        }
                        tfm::scraperui::CapTaskPayload p{};
                        p.kind = tfm::scraperui::CapResultKind::ArtworkPreview;
                        p.providerId = provId;
                        p.previewKey = previewUrl;
#ifdef TFM_HAS_STB_IMAGE_RESIZE
                        std::uint32_t dstW{uw};
                        std::uint32_t dstH{uh};
                        const bool fitOk{tfm::scraperui::fitPreviewBounds(
                            uw, uh, tfm::scraperui::kMaxPreviewDim, dstW, dstH)};
                        if (fitOk && ((dstW != uw) || (dstH != uh))) {
                            const std::size_t dstBytes{
                                static_cast<std::size_t>(dstW) *
                                static_cast<std::size_t>(dstH) * 4U};
                            p.previewRgba.resize(dstBytes);
                            unsigned char* const resized{::stbir_resize_uint8_srgb(
                                pixels,
                                static_cast<int>(uw),
                                static_cast<int>(uh),
                                static_cast<int>(uw * 4U),
                                p.previewRgba.data(),
                                static_cast<int>(dstW),
                                static_cast<int>(dstH),
                                static_cast<int>(dstW * 4U),
                                STBIR_RGBA)};
                            if (resized != nullptr) {
                                p.previewWidth = dstW;
                                p.previewHeight = dstH;
                            } else {
                                p.previewWidth = uw;
                                p.previewHeight = uh;
                                p.previewRgba.assign(pixels, pixels + nBytes);
                            }
                        } else {
                            p.previewWidth = uw;
                            p.previewHeight = uh;
                            p.previewRgba.assign(pixels, pixels + nBytes);
                        }
#else
                        p.previewWidth = uw;
                        p.previewHeight = uh;
                        p.previewRgba.assign(pixels, pixels + nBytes);
#endif
                        ::stbi_image_free(pixels);
                        tfm::scraperui::WorkerTaskResult r{};
                        r.ok = true;
                        r.summary = "Loaded artwork preview";
                        r.capResult = std::move(p);
                        return r;
                    });
#endif
            } else if (act.kind == tfm::scraperui::CapActionKind::SubComputeHash) {
                const std::string vpath{capState.subVideoPath.data()};
                (void)worker.submit(
                    [provId, vpath](std::uint64_t, const tfm::file::CancelToken&)
                        -> tfm::scraperui::WorkerTaskResult {
                        tfm::file::LocalFileSystem localFs{};
                        std::uint64_t rawHash{0U};
                        std::uint64_t rawSize{0U};
                        if (tfm::scraper::OpenSubtitlesHash::compute(
                                localFs, vpath, rawHash, rawSize) != tfm::file::FileError::Ok) {
                            return {0U, false, false, "Failed to compute movie hash"};
                        }
                        const std::string hexHash{tfm::scraper::OpenSubtitlesHash::toHex(rawHash)};
                        tfm::scraperui::CapTaskPayload p{};
                        p.kind = tfm::scraperui::CapResultKind::MovieHash;
                        p.providerId = provId;
                        p.computedHash = hexHash;
                        p.computedSize = rawSize;
                        tfm::scraperui::WorkerTaskResult r{};
                        r.ok = true;
                        r.summary = "Computed hash: " + hexHash;
                        r.capResult = std::move(p);
                        return r;
                    });
            } else if (act.kind == tfm::scraperui::CapActionKind::SubSearch) {
                tfm::scraperui::SubQueryInput sqi{};
                sqi.movieHash = capState.subHash.data();
                sqi.movieByteSize = capState.subByteSize;
                sqi.title = capState.subTitle.data();
                sqi.year = capState.subYear.data();
                sqi.season = capState.subSeason;
                sqi.episode = capState.subEpisode;
                sqi.languages = capState.subLangs.data();
                sqi.searchMode =
                    static_cast<tfm::scraper::SubtitleSearchMode>(capState.subSearchModeIdx);
                sqi.hiPolicy =
                    static_cast<tfm::scraper::HearingImpairedPolicy>(capState.subHiPolicyIdx);
                tfm::scraper::SubtitleQuery sq{};
                std::string qErr{};
                if (!tfm::scraperui::buildSubtitleQuery(sqi, sq, qErr)) {
                    pushLogLine(logs, "Subtitle query error: " + qErr);
                    continue;
                }
                (void)worker.submit(
                    [targetProv, provId, sq](std::uint64_t,
                                             const tfm::file::CancelToken&)
                        -> tfm::scraperui::WorkerTaskResult {
                        auto* sub{dynamic_cast<tfm::scraper::ISubtitleScraper*>(targetProv.get())};
                        if (sub == nullptr) {
                            return {0U, false, false, provId + ": subtitles unsupported"};
                        }
                        tfm::scraperui::CapTaskPayload p{};
                        p.kind = tfm::scraperui::CapResultKind::SubtitleList;
                        p.providerId = provId;
                        const auto err{sub->searchByQuery(sq, p.subtitles)};
                        tfm::scraperui::WorkerTaskResult r{};
                        r.ok = (err == tfm::scraper::ScraperError::Ok);
                        r.summary = provId + ": subtitles -> " +
                                    std::to_string(p.subtitles.size()) + " results";
                        r.capResult = std::move(p);
                        return r;
                    });
            } else if ((act.kind == tfm::scraperui::CapActionKind::SubDownload) &&
                       (act.index < capState.subResults.size())) {
                const auto cand{capState.subResults[act.index]};
                capState.subSelected = cand;
                (void)worker.submit(
                    [targetProv, provId, cand](std::uint64_t,
                                               const tfm::file::CancelToken&)
                        -> tfm::scraperui::WorkerTaskResult {
                        auto* sub{dynamic_cast<tfm::scraper::ISubtitleScraper*>(targetProv.get())};
                        if (sub == nullptr) {
                            return {0U, false, false, provId + ": subtitles unsupported"};
                        }
                        std::string raw{};
                        tfm::scraper::SubtitleQuotaInfo qi{};
                        const auto err{sub->downloadSubtitle(cand, raw, &qi)};
                        tfm::scraperui::CapTaskPayload p{};
                        p.kind = tfm::scraperui::CapResultKind::SubtitleArchive;
                        p.providerId = provId;
                        if (qi.remaining > 0U || !qi.resetTimeUtc.empty()) {
                            p.subtitleQuota = qi;
                        }
                        if (err == tfm::scraper::ScraperError::Ok) {
                            if (tfm::scraper::sniffArchiveKind(raw) ==
                                tfm::scraper::ArchiveKind::Zip) {
                                (void)tfm::scraper::listZipEntries(raw, p.archiveEntries);
                                p.archiveBytes = std::move(raw);
                            } else {
                                p.plainSubtitleText = std::move(raw);
                            }
                        }
                        tfm::scraperui::WorkerTaskResult r{};
                        r.ok = (err == tfm::scraper::ScraperError::Ok);
                        r.summary = provId + ": subtitle download " + (r.ok ? "ok" : "failed");
                        r.capResult = std::move(p);
                        return r;
                    });
            } else if ((act.kind == tfm::scraperui::CapActionKind::SubExtractArchive) &&
                       (act.index < capState.subArchiveEntries.size())) {
                std::string extracted{};
                if (tfm::scraper::extractZipEntry(capState.subArchiveBytes,
                                                  capState.subArchiveEntries[act.index],
                                                  4U * 1024U * 1024U,
                                                  extracted)) {
                    capState.subPlainText = std::move(extracted);
                    pushLogLine(logs, "Extracted archive entry");
                } else {
                    pushLogLine(logs, "Failed to extract archive entry");
                }
            } else if (act.kind == tfm::scraperui::CapActionKind::SubSavePlain) {
                const std::string dir{capState.subSaveDir.data()};
                const std::string videoPath{capState.subVideoPath.data()};
                const std::string ownerPath{!videoPath.empty() ? videoPath : (dir + "/subtitle.mkv")};
                if (!tfm::scraperui::isSafeOutputDir(videoPath.empty() ? dir : videoPath)) {
                    pushLogLine(logs, "Unsafe subtitle save path");
                    continue;
                }
                const tfm::scraper::SubtitleResult subMeta{
                    capState.subSelected.value_or(tfm::scraper::SubtitleResult{})};
                const auto coll{tfm::scraperui::mapSubCollisionIdx(capState.subCollisionIdx)};
                const auto hiPol{capState.subAppendHi
                                     ? tfm::scraper::HiSuffixPolicy::AppendHi
                                     : tfm::scraper::HiSuffixPolicy::OmitHi};
                const auto enc{tfm::scraperui::mapSubEncodingIdx(capState.subEncodingIdx)};
                std::string savedPath{};
                const auto ferr{tfm::scraper::SubtitleDownloader::saveSidecar(
                    fs,
                    ownerPath,
                    subMeta,
                    capState.subPlainText,
                    coll,
                    hiPol,
                    tfm::scraper::EncodingPolicy::NormalizeToUtf8,
                    enc,
                    savedPath)};
                pushLogLine(logs,
                            (ferr == tfm::file::FileError::Ok) ? ("Saved " + savedPath)
                                                               : "Failed to save subtitle");
            } else if (act.kind == tfm::scraperui::CapActionKind::TrailerFetch) {
                if (act.extId.empty()) {
                    pushLogLine(logs, "Trailer fetch error: invalid external ID");
                    continue;
                }
                tfm::media::ExternalId ext{};
                ext.id = act.extId;
                ext.provider = tfm::media::ExternalProvider::Custom;
                const auto lang{
                    tfm::scraper::LanguageCode::create(capState.trlLang.data())
                        .value_or(tfm::scraper::LanguageCode::english())};
                const auto opts{tfm::scraper::ScrapeOptions::withLanguage(lang)};
                const auto mk{act.mediaKind};
                (void)worker.submit(
                    [targetProv, provId, ext, mk, opts](std::uint64_t,
                                                        const tfm::file::CancelToken&)
                        -> tfm::scraperui::WorkerTaskResult {
                        auto* trl{dynamic_cast<tfm::scraper::ITrailerScraper*>(targetProv.get())};
                        if (trl == nullptr) {
                            return {0U, false, false, provId + ": trailers unsupported"};
                        }
                        tfm::scraperui::CapTaskPayload p{};
                        p.kind = tfm::scraperui::CapResultKind::TrailerList;
                        p.providerId = provId;
                        const auto err{trl->fetchTrailersForKind(ext, mk, opts, p.trailers)};
                        tfm::scraperui::WorkerTaskResult r{};
                        r.ok = (err == tfm::scraper::ScraperError::Ok);
                        r.summary = provId + ": trailers -> " +
                                    std::to_string(p.trailers.size()) + " results";
                        r.capResult = std::move(p);
                        return r;
                    });
            } else if (act.kind == tfm::scraperui::CapActionKind::TrailerSaveStrm) {
                const std::string dir{capState.trlSaveDir.data()};
                const std::string strm{tfm::scraperui::formatStrmContent(act.url)};
                if (!tfm::scraperui::isSafeOutputDir(dir) || strm.empty()) {
                    pushLogLine(logs, "Rejected unsafe .strm directory or URL");
                    continue;
                }
                const std::string path{dir + "/" + sanitizeFileStem(act.title) + "-trailer.strm"};
                const auto ferr{fs.writeAtomic(path, toBytes(strm))};
                pushLogLine(logs,
                            (ferr == tfm::file::FileError::Ok) ? ("Saved " + path)
                                                               : "Failed to save .strm");
            }
        }
        for (const auto& pa : prActions) {
            if (pa.kind == tfm::scraperui::PinsRetryActionKind::PinsRefresh) {
                (void)pinStore.load(fs, pinsPath);
                pinsRetryState.pinRows = pinStore.listEntries();
                pushLogLine(logs, "Reloaded match pins");
            } else if (pa.kind == tfm::scraperui::PinsRetryActionKind::PinUnpin) {
                if (pinStore.unpinKey(pa.key)) {
                    (void)pinStore.save(fs, pinsPath);
                    pinsRetryState.pinRows = pinStore.listEntries();
                    pushLogLine(logs, "Unpinned " + pa.key);
                }
            } else if (pa.kind == tfm::scraperui::PinsRetryActionKind::PinClearRej) {
                if (pinStore.clearRejKey(pa.key)) {
                    (void)pinStore.save(fs, pinsPath);
                    pinsRetryState.pinRows = pinStore.listEntries();
                    pushLogLine(logs, "Cleared rejections for " + pa.key);
                }
            } else if (pa.kind == tfm::scraperui::PinsRetryActionKind::RetryRefresh) {
                (void)retryQueue.load(fs, retryPath);
                pinsRetryState.retryRows = retryQueue.listAll();
                pushLogLine(logs, "Reloaded retry queue");
            } else if (pa.kind == tfm::scraperui::PinsRetryActionKind::RetryPrune) {
                const std::size_t pruned{
                    retryQueue.pruneExhausted(static_cast<std::uint32_t>(pinsRetryState.maxAttempts))};
                (void)retryQueue.save(fs, retryPath);
                pinsRetryState.retryRows = retryQueue.listAll();
                pushLogLine(logs, "Pruned " + std::to_string(pruned) + " exhausted retry items");
            } else if (pa.kind == tfm::scraperui::PinsRetryActionKind::RetryRemoveOne) {
                if (retryQueue.markSucceeded(pa.key)) {
                    (void)retryQueue.save(fs, retryPath);
                    pinsRetryState.retryRows = retryQueue.listAll();
                    pushLogLine(logs, "Dropped retry item " + pa.key);
                }
            } else if (pa.kind == tfm::scraperui::PinsRetryActionKind::RetryClearAll) {
                retryQueue.clear();
                (void)retryQueue.save(fs, retryPath);
                pinsRetryState.retryRows = retryQueue.listAll();
                pushLogLine(logs, "Cleared retry queue");
            } else if (pa.kind == tfm::scraperui::PinsRetryActionKind::RetryRunDue) {
                const std::string qPath{retryPath};
                const std::uint32_t maxAtt{
                    static_cast<std::uint32_t>(pinsRetryState.maxAttempts)};
                const std::int64_t tickNow{nowUtcMs()};
                const bool isOffline{uiArgs.offline};
                (void)worker.submit(
                    [&registry, qPath, maxAtt, tickNow, isOffline](
                        std::uint64_t,
                        const tfm::file::CancelToken& cancel) -> tfm::scraperui::WorkerTaskResult {
                        tfm::file::LocalFileSystem localFs{};
                        tfm::scraper::BatchRetryQueue localQ{};
                        (void)localQ.load(localFs, qPath);
                        tfm::scraper::RetryRunnerConfig rc{};
                        rc.queuePath = qPath;
                        rc.maxAttempts = maxAtt;
                        rc.autoSave = true;
                        tfm::scraper::BatchRetryRunner runner{
                            localFs,
                            localQ,
                            [&registry, isOffline](const tfm::scraper::RetryItem& item,
                                                   const tfm::file::CancelToken& tok)
                                -> tfm::scraper::RetryOutcome {
                                tfm::scraper::RetryOutcome out{};
                                if (tok.isCanceled()) {
                                    out.disposition = tfm::scraper::RetryDisposition::Canceled;
                                    return out;
                                }
                                if (isOffline) {
                                    out.disposition = tfm::scraper::RetryDisposition::RetryableFail;
                                    out.error = tfm::scraper::ScraperError::InvalidConfig;
                                    return out;
                                }
                                const auto prov{registry.findById(item.providerId)};
                                auto* meta{dynamic_cast<tfm::scraper::IMetadataScraper*>(prov.get())};
                                if (meta == nullptr) {
                                    out.disposition = tfm::scraper::RetryDisposition::PermanentFail;
                                    out.error = tfm::scraper::ScraperError::NotSupported;
                                    return out;
                                }
                                tfm::scraper::ScraperQuery q{};
                                q.mediaKind = item.mediaKind;
                                q.title = item.itemKey;
                                std::vector<tfm::scraper::SearchResult> found{};
                                const auto err{meta->search(q, found)};
                                out.error = err;
                                out.disposition = tfm::scraperui::mapRetryError(err);
                                return out;
                            },
                            rc};
                        const auto st{runner.runOnce(tickNow, cancel)};
                        const std::string msg{"Retry tick: attempted=" +
                                              std::to_string(st.attempted) +
                                              " ok=" + std::to_string(st.succeeded) +
                                              " rescheduled=" + std::to_string(st.rescheduled) +
                                              " pruned=" + std::to_string(st.pruned)};
                        return {0U, !st.canceled, st.canceled, msg};
                    });
            }
        }
        ImGui::EndChild();

        ImGui::BeginChild("DoctorPane", ImVec2{0.0F, 140.0F}, true);
        const tfm::scraperui::DoctorActions docAct{
            tfm::scraperui::drawDoctorPanel(doctorState, providers.size(), 92.0F)};
        if (docAct.checkActive) {
            submitProbe(activeProv, form.toConfig());
        }
        if (docAct.checkAll) {
            for (const auto& p : providers) {
                tfm::scraper::ScraperConfig cfg{};
                cfg.providerId = p->id().str();
                (void)cfgStore.load(fs, p->id().str(), p->configSchema(), cfg);
                submitProbe(p, std::move(cfg));
            }
        }
        if (docAct.cancelAll) {
            worker.cancelAll();
        }
        if (docAct.clearTable) {
            doctorState.clear();
        }
        ImGui::EndChild();

        ImGui::BeginChild("Logs", ImVec2{0.0F, 0.0F}, true);
        if (ImGui::Button("Clear Logs")) {
            logs.clear();
            httpLog->clear();
        }
        ImGui::Separator();
        for (const auto& line : logs) {
            ImGui::TextUnformatted(line.c_str());
        }
        if (scrollLogsToBottom) {
            ImGui::SetScrollHereY(1.0F);
            scrollLogsToBottom = false;
        }
        ImGui::EndChild();

        ImGui::End();
        ImGui::Render();
        ::glViewport(0,
                     0,
                     static_cast<int>(ImGui::GetIO().DisplaySize.x),
                     static_cast<int>(ImGui::GetIO().DisplaySize.y));
        ::glClearColor(0.11F, 0.12F, 0.14F, 1.0F);
        ::glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        ::SDL_GL_SwapWindow(window);
    }

    worker.stop();
    widgetState.clearSecrets();
    form.clearSecrets();
    tfm::scraper::secureZero(apiKeyBuf.data(), apiKeyBuf.size());
#ifdef TFM_IMGUI_ENABLE_IMAGES
    textureCache.clear();
#endif
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    ::SDL_GL_DeleteContext(glCtx);
    ::SDL_DestroyWindow(window);
    ::SDL_Quit();
    return 0;
}
