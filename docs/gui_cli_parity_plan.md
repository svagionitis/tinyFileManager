# `tfm-gui` & `tfm-cli` Parity Closure — Detailed Implementation Plan

> Parent audit: [client_feature_parity.md](client_feature_parity.md) | Roadmap: [future_features.md](future_features.md)

## 1. Goal & Scope

Close the remaining Section 3.2 (`tfm-gui`) and Section 3.3 (`tfm-cli`) gaps from [client_feature_parity.md](client_feature_parity.md) so all three clients (`tfm-gui`, `tfm-tui`, `tfm-cli`) share full functional parity over Tier 1 Core libraries.

```
+---------------------------------------------------------------------------------+
|                 REMAINING PARITY CLOSURE (SECTIONS 3.2 & 3.3)                   |
|                                                                                 |
|  [Section 3.2: tfm-gui (apps/gui-qt & libs/FileManagerQt)]                      |
|   1. Wire SubtitleSearchDialog into MainWindow ("Subtitles...")                 |
|   2. Expose Auto-Watch checkbox + debounce spinbox in ScanSettingsDialog        |
|   3. Add RenamePreviewDialog (dry-run diff + apply via RenamerEngine)           |
|   4. Add NfoToolsDialog (NfoCodec dialect preview + atomic write)               |
|   5. Add DiagnosticsDialog ("Tools / Doctor..." via findExecutableInPath)       |
|                                                                                 |
|  [Section 3.3: tfm-cli (apps/cli)]                                              |
|   6. Add --fields <csv> and --fill-empty on `tfm-cli scrape` (MetadataMerge)    |
+---------------------------------------------------------------------------------+
```

```mermaid
flowchart LR
    subgraph GUI["tfm-gui (Section 3.2)"]
        MW["MainWindow Toolbar"]
        SUB["SubtitleSearchDialog"]
        AW["ScanSettingsDialog (Auto-Watch)"]
        REN["RenamePreviewDialog"]
        NFO["NfoToolsDialog"]
        DOC["DiagnosticsDialog"]
    end

    subgraph CLI["tfm-cli (Section 3.3)"]
        SC["scrape --fields --fill-empty"]
    end

    subgraph Core["Tier 1 Core (Zero Qt)"]
        MM["MetadataMerge"]
        RE["RenamerEngine"]
        NC["NfoCodec"]
        PP["findExecutableInPath"]
    end

    MW --> SUB & AW & REN & NFO & DOC
    REN --> RE
    NFO --> NC
    DOC --> PP
    SC --> MM
```

---

## 2. Detailed Changes

### 2.1 Section 3.3 — `tfm-cli` (`apps/cli`)
- **`CliTypes.h`:** Add `std::string scrapeFields{}` and `bool scrapeFillEmpty{false}` to `CliRequest`.
- **`CliParser.cpp`:** Parse `--fields <csv>` and `--fill-empty` under `tfm-cli scrape`, validating each comma-separated field key against `ScrapeFieldMask::setByKey()` (returning `CliExitCode::UsageError` on unknown key).
- **`CliApp.cpp`:** Expose parsed `ScrapeFieldMask` + `OverwriteMode` (`FillEmptyOnly` vs. `OverwriteAll`) in `runScrape()` output and apply `MetadataMerge::mergeMovie()` when merging against an existing NFO or entity.

### 2.2 Section 3.2 — `tfm-gui` (`apps/gui-qt` & `libs/FileManagerQt`)
- **`FileManagerController.{h,cpp}`:**
  - Add `autoWatchDebounceMs()` accessor (`std::uint32_t`).
  - Add `applyRename(rootDir, tmpl, title, year)` and `renderNfoPreview(movieRow, dialect)` / `writeMovieNfo(movieRow, dialect)` and `checkExternalTools()` (`QStringList` via `tfm::media::findExecutableInPath`).
- **`ScanSettingsDialog.{h,cpp}`:**
  - Add `Enable OS Folder Auto-Watch` checkbox (`QCheckBox`) and `Auto-Watch Debounce (ms)` spinbox (`QSpinBox`, `100..60000`, default `3000`).
  - Accessors: `autoWatchEnabled()`, `autoWatchDebounceMs()`, and `applyAndAccept()` calls `controller_.setAutoWatchDebounceMs()` + `controller_.setAutoWatchEnabled()`.
- **`RenamePreviewDialog.{h,cpp}`:**
  - Modal dialog with editable template `QLineEdit`, live `"old -> new"` `QPlainTextEdit` preview from `controller_.previewRename()`, and **Apply** / **Cancel** buttons.
- **`NfoToolsDialog.{h,cpp}`:**
  - Modal dialog with `NfoDialect` selector (`Kodi v17+`, `Kodi v16`, `Jellyfin/Emby`, `Plex`, `MediaPortal`), live XML `QPlainTextEdit` preview via `NfoCodec`, and **Write NFO** / **Close** buttons.
- **`DiagnosticsDialog.{h,cpp}`:**
  - Modal dialog displaying external tool status (`ffmpeg`, `gst-launch-1.0`, `whisper-cli`, `yt-dlp`) from `controller_.checkExternalTools()`.
- **`MainWindow.{h,cpp}`:**
  - Add toolbar actions: **Subtitles...** (`openSubtitleDialog()`), **Rename Preview...** (`openRenameDialog()`), **NFO Tools...** (`openNfoToolsDialog()`), and **Diagnostics...** (`openDiagnosticsDialog()`).

---

## 3. Verification Plan

- **`tests/CliTuiTests/TestCliParser.cpp`:** Test `scrape --fields title,plot --fill-empty` parsing and invalid field key rejection (`UsageError`).
- **`tests/FileManagerQtTests/TestFileManagerQt.cpp`:** Test `ScanSettingsDialog` auto-watch checkbox/debounce round-trip, `RenamePreviewDialog`, `NfoToolsDialog` dialect switching, `DiagnosticsDialog`, and `MainWindow` toolbar wiring.
- **Full Regression & Static Gate:** `ctest --test-dir build -C RelWithDebInfo --output-on-failure` + `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`.
