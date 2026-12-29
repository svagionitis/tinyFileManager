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

#include <SDL.h>
#include <SDL_opengl.h>
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl.h>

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
#include "ThemeImagePolicy.h"
#ifdef TFM_IMGUI_ENABLE_IMAGES
#include "TextureCache.h"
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
    tfm::scraper::ScraperConfigStore cfgStore{cfgDir};
    tfm::scraper::MatchPinStore pinStore{};
    tfm::scraper::BatchRetryQueue retryQueue{};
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
                        }
                        tfm::scraperui::WorkerTaskResult r{};
                        r.ok = (err == tfm::scraper::ScraperError::Ok);
                        r.summary = provId + ": meta fetch " + (r.ok ? "ok" : "failed");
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
                if (!tfm::scraperui::isSafeOutputDir(dir)) {
                    pushLogLine(logs, "Unsafe subtitle save directory");
                    continue;
                }
                const std::string targetPath{dir + "/subtitle.srt"};
                const auto ferr{fs.writeAtomic(targetPath, toBytes(capState.subPlainText))};
                pushLogLine(logs,
                            (ferr == tfm::file::FileError::Ok) ? ("Saved " + targetPath)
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
                    [qPath, maxAtt, tickNow, isOffline](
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
                            [isOffline](const tfm::scraper::RetryItem&,
                                        const tfm::file::CancelToken& tok)
                                -> tfm::scraper::RetryOutcome {
                                tfm::scraper::RetryOutcome out{};
                                if (tok.isCanceled()) {
                                    out.disposition = tfm::scraper::RetryDisposition::Canceled;
                                    return out;
                                }
                                out.disposition = tfm::scraper::RetryDisposition::RetryableFail;
                                out.error = isOffline ? tfm::scraper::ScraperError::InvalidConfig
                                                      : tfm::scraper::ScraperError::NotSupported;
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
