/// @file main.cpp
/// @brief Thin entry point for tfm-tui (zero Qt, cross-platform VT100).
#include <cstddef>

#include <string>

#include "LibraryWorkspace.h"
#include "LocalFileSystem.h"
#include "MediaEntities.h"
#include "NativeTerminal.h"
#include "PlatformPaths.h"
#include "TuiApp.h"
#include "TuiTypes.h"

int main(int argc, char* argv[]) {
    tfm::file::LocalFileSystem fs{};
    tfm::media::LibraryWorkspace workspace{fs, tfm::file::PlatformPaths::configDir()};
    const tfm::media::WorkspaceDrainResult loaded{workspace.loadCatalog()};

    tfm::tui::TuiState initial{};
    initial.statusText = loaded.statusText;

    for (int i{1}; i < argc; ++i) {
        if ((argv[i] != nullptr) && (argv[i][0] != '\0')) {
            static_cast<void>(
                workspace.addSource(argv[i], tfm::media::DataSourceKind::GenericFiles));
        }
    }
    if (argc > 1) {
        const std::size_t submitted{workspace.scanAllSources()};
        if (submitted > 0U) {
            initial.statusText = "Scanning " + std::to_string(submitted) + " source(s)...";
        }
    }

    tfm::tui::NativeTerminal terminal{};
    tfm::tui::TuiApp app{terminal, initial, &workspace};
    return app.run(0U);
}
