/// @file main.cpp
/// @brief Standalone zero-Qt Dear ImGui shell for tfm-scraper-gui (SDL2 + OpenGL3).
#include <cstddef>
#include <cstdint>

#include <array>
#include <chrono>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <SDL.h>
#include <SDL_opengl.h>
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl.h>

#include "DoctorView.h"
#include "HttpClientConfig.h"
#include "HttpLogBuffer.h"
#include "LocalFileSystem.h"
#include "NullHttpClient.h"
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
    tfm::scraper::ScraperConfigStore cfgStore{cfgDir};
    tfm::file::LocalFileSystem fs{};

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

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui_ImplSDL2_InitForOpenGL(window, glCtx);
    ImGui_ImplOpenGL3_Init("#version 130");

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
            pushLogLine(logs, std::move(res.summary));
            scrollLogsToBottom = true;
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
            if (cfgStore.save(fs, activeProv->configSchema(), cfg) == tfm::file::FileError::Ok) {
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
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    ::SDL_GL_DeleteContext(glCtx);
    ::SDL_DestroyWindow(window);
    ::SDL_Quit();
    return 0;
}
