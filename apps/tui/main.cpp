/// @file main.cpp
/// @brief Thin entry point for tfm-tui (zero Qt, cross-platform VT100).
#include <string>
#include <vector>

#include "CancelToken.h"
#include "DisplayFormat.h"
#include "FileScanner.h"
#include "LocalFileSystem.h"
#include "NativeTerminal.h"
#include "TuiApp.h"
#include "TuiTypes.h"

int main(int argc, char* argv[]) {
    const std::string rootDir{(argc > 1) ? std::string{argv[1]} : "."};

    tfm::tui::TuiState initial{};
    tfm::file::LocalFileSystem fs{};
    tfm::file::ScanOptions opts{};
    tfm::file::CancelToken cancel{};
    std::vector<tfm::file::ScannedEntry> scanned{};
    if (tfm::file::FileScanner::scan(fs, rootDir, opts, cancel, scanned) ==
        tfm::file::FileError::Ok) {
        for (const tfm::file::ScannedEntry& e : scanned) {
            tfm::tui::TuiItem item{};
            item.label = e.path.str();
            item.detail = "Size: " + tfm::file::formatFileSize(e.stat.sizeBytes) +
                          " | Modified: " + tfm::file::formatEpochMs(e.stat.mtimeMs);
            item.tab = tfm::tui::TuiTab::Files;
            initial.items.push_back(item);
        }
    }

    tfm::tui::NativeTerminal terminal{};
    tfm::tui::TuiApp app{terminal, initial};
    return app.run(0U);
}
