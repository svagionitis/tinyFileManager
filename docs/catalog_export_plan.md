# Detailed Implementation Plan: Catalog Export Templates

> Parent roadmap: [future_features.md](future_features.md) | Faceted filtering plan: [faceted_filtering_plan.md](faceted_filtering_plan.md)

## 1. Objective & Architectural Constraints

Enable exporting filtered **Movies, TV Shows, Music, or Files** catalogs to **CSV, HTML, Markdown, JSON, or custom templates** from both `tfm-gui` (with live preview) and `tfm-cli` (`tfm-cli export`), with strict context-aware output escaping and atomic disk writes.

### Non-Negotiable Invariants
- **Strict 3-Tier Separation:**
  - **Tier 1 (`libs/MediaCore`, zero Qt):** Pure C++17 `CatalogExporter` with row adapters (`fromMovies`, `fromShows`, `fromSongs`, `fromFiles`), built-in formatters (`Csv`, `Html`, `Markdown`, `Json`), and bounded linear template renderer.
  - **Tier 2 (`libs/FileManagerQt`):** `FileManagerController::previewExport()` and `exportCatalog()`.
  - **Tier 3 (`apps/gui-qt` & `apps/cli`):** Modal `CatalogExportDialog` with live preview; `tfm-cli export` subcommand.
- **Security & Injection Hardening:**
  - **Zero `std::regex`:** Template `${token}` substitution uses a bounded linear scan (`kMaxTemplateBytes = 64 KiB`).
  - **HTML XSS Prevention:** Escapes `&`, `<`, `>`, `"`, `'` to HTML entities in both built-in HTML tables and HTML-escaped custom templates.
  - **CSV Formula Injection Guard (OWASP):** Quotes RFC 4180 fields and neutralizes leading `=`, `+`, `-`, `@`, `\t`, `\r` with a leading `'` when `guardCsvFormula = true` (default).
  - **JSON RFC 8259 Escaping:** Escapes quotes, backslashes, and all control bytes `< 0x20` (`\u00XX`).
  - **Atomic Output:** `exportToFile()` persists via `IFileSystem::writeAtomic()`, preventing truncated exports.
- **Zero-Heap Fast Helpers (CERT ERR55-CPP):** `CatalogExporter::parseFormat()` and `CatalogExporter::needsCsvQuoting()` are `noexcept` with zero dynamic heap allocations (`ZeroHeapGuard` verified).

---

## 2. System Architecture

### ASCII Diagram: 3-Tier Catalog Export Pipeline

```
+-------------------------------------------------------------------------------+
|                       CATALOG EXPORT TEMPLATES                                |
|                                                                               |
|  [Tier 3: apps/gui-qt & apps/cli]                                             |
|    • MainWindow -> [Export Catalog...] -> CatalogExportDialog                 |
|      (Catalog selector, Format selector, Custom Row Template, Live Preview)   |
|    • tfm-cli export <dir> --kind movies|tvshows|music|files                   |
|                     --format csv|html|md|json [--template ...] [--out <file>] |
|         │                                                                     |
|         ▼                                                                     |
|  [Tier 2: libs/FileManagerQt — FileManagerController]                         |
|    • previewExport(kind, format, customTpl, maxRows) -> QString               |
|    • exportCatalog(kind, format, outPath, customTpl) -> writeAtomic()         |
|         │                                                                     |
|         ▼                                                                     |
|  [Tier 1: libs/MediaCore — CatalogExporter (Zero-Qt)]                         |
|    • Adapters: fromMovies() / fromShows() / fromSongs() / fromFiles()         |
|    • Escapers: escapeCsv() / escapeHtml() / escapeMarkdown() / escapeJson()   |
|    • Renderer: built-in CSV/HTML/Markdown/JSON + bounded ${token} templates   |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Export Rendering & Security Escaping Flow

```mermaid
flowchart TD
    SRC["Filtered Movies / TV Shows / Music / Files"] --> NORM["CatalogExporter::from*() -> vector<ExportRow>"]
    NORM --> FMT{"ExportFormat"}
    FMT -->|Csv| CSV["RFC 4180 + Formula Injection Guard"]
    FMT -->|Html| HTML["Responsive HTML Table + Entity Escaping"]
    FMT -->|Markdown| MD["GFM Table + Pipe/Newline Escaping"]
    FMT -->|Json| JSON["RFC 8259 JSON Array + Control-Char Escaping"]
    FMT -->|Custom| TPL["Bounded Linear ${token} Substitution (<= 64 KiB)"]
    CSV & HTML & MD & JSON & TPL --> OUT{"Destination"}
    OUT -->|Preview / stdout| STR["Return UTF-8 String"]
    OUT -->|File Path| ATOM["IFileSystem::writeAtomic()"]
```

---

## 3. Data Model & API Design

### 3.1 `libs/MediaCore/CatalogExporter.{h,cpp}`

```cpp
enum class ExportFormat : std::uint8_t {
    Csv = 0U,
    Html,
    Markdown,
    Json,
    CustomTemplate
};

enum class ExportCatalogKind : std::uint8_t {
    Movies = 0U,
    TvShows,
    Music,
    Files
};

struct ExportRow final {
    std::string title{};
    std::string year{};
    std::string secondary{}; ///< Director/Artist/Show status/Extension.
    std::string tertiary{};  ///< Album/Season-Episode counts/MediaFileKind.
    std::string genres{};
    std::string tags{};
    std::string rating{};
    std::string watched{};
    std::string duration{};
    std::uint64_t sizeBytes{0U};
    std::string path{};
    std::string badges{};
};

struct ExportTemplate final {
    std::string header{};
    std::string row{};
    std::string footer{};
    ExportFormat escapeFormat{ExportFormat::Markdown};
};

struct ExportOptions final {
    ExportFormat format{ExportFormat::Csv};
    ExportCatalogKind catalogKind{ExportCatalogKind::Movies};
    std::string documentTitle{"tinyFileManager Catalog"};
    ExportTemplate customTemplate{};
    bool guardCsvFormula{true};
};
```

Key methods on `CatalogExporter`:
- `[[nodiscard]] static bool parseFormat(std::string_view slug, ExportFormat& outFmt) noexcept;` (`csv`, `html`, `md`/`markdown`, `json`, `custom`).
- `[[nodiscard]] static bool needsCsvQuoting(std::string_view text, bool guardFormula = true) noexcept;` (zero-heap `ZeroHeapGuard` verified).
- `[[nodiscard]] static std::vector<ExportRow> fromMovies(const std::vector<Movie>& movies);`
- `[[nodiscard]] static std::vector<ExportRow> fromShows(const std::vector<TvShow>& shows);`
- `[[nodiscard]] static std::vector<ExportRow> fromSongs(const std::vector<Song>& songs);`
- `[[nodiscard]] static std::vector<ExportRow> fromFiles(const std::vector<tfm::file::ScannedEntry>& entries);`
- `[[nodiscard]] static bool render(const std::vector<ExportRow>& rows, const ExportOptions& opts, std::string& outText);`
- `[[nodiscard]] static tfm::file::FileError exportToFile(tfm::file::IFileSystem& fs, std::string_view outPath, const std::vector<ExportRow>& rows, const ExportOptions& opts);`

Supported template tokens:
`${title}`, `${year}`, `${secondary}`, `${tertiary}`, `${genres}`, `${tags}`, `${rating}`, `${watched}`, `${duration}`, `${size}`, `${path}`, `${badges}`, `${index}`, `${count}`, `${catalog}`.

### 3.2 Tier 2 (`libs/FileManagerQt`) & Tier 3 (`apps/gui-qt`, `apps/cli`)

- **`FileManagerController`:**
  - `[[nodiscard]] QString previewExport(tfm::media::ExportCatalogKind kind, tfm::media::ExportFormat format, const QString& customRowTpl = QString{}, int maxRows = 10) const;`
  - `[[nodiscard]] bool exportCatalog(tfm::media::ExportCatalogKind kind, tfm::media::ExportFormat format, const QString& outPath, const QString& customRowTpl = QString{});`
- **`CatalogExportDialog` (`apps/gui-qt/CatalogExportDialog.{h,cpp}`):**
  - Catalog combo (`Movies`, `TV Shows`, `Music`, `Files`), Format combo (`CSV`, `HTML`, `Markdown`, `JSON`, `Custom Template`), Custom Row Template `QLineEdit`, Output Path `QLineEdit`, live preview `QPlainTextEdit`, and `Export` button.
- **`MainWindow`:**
  - Add `Export Catalog...` toolbar action (`openExportDialog()`), pre-selecting the active page's catalog kind.
- **`tfm-cli export`:**
  - `tfm-cli export <dir> [--kind movies|tvshows|music|files] [--format csv|html|md|json|custom] [--template <rowTpl>] [--out <file>] [--missing ...] [--watched ...] [--res ...] [--probe]`.

---

## 4. Step-by-Step Implementation Plan

### Step 1: Tier 1 `MediaCore` — `CatalogExporter.{h,cpp}` & Edge-Case Unit Tests
- **Files:**
  - `libs/MediaCore/CatalogExporter.{h,cpp}` (registered in `libs/MediaCore/CMakeLists.txt`)
  - `tests/MediaCoreTests/TestCatalogExporter.cpp` (registered in `tests/MediaCoreTests/CMakeLists.txt`)
- **Verify:**
  - `ZeroHeapGuard` verifies 0 heap allocations in `parseFormat()` and `needsCsvQuoting()`.
  - Tests cover all 4 row adapters (`Movies`, `TvShows`, `Songs`, `Files`), all 4 built-in formats (`Csv`, `Html`, `Markdown`, `Json`), CSV formula injection (`=CMD()`, `+1`, `@SUM`), HTML XSS (`<script>&"'`), Markdown pipe/newline escaping, JSON control-character escaping, custom `${token}` templates, unknown tokens preserved/empty safely, oversized template (`> 64 KiB`) rejection, and atomic `exportToFile()`.

### Step 2: Tier 2 `FileManagerQt` & Tier 3 `apps/gui-qt` (`CatalogExportDialog` + `MainWindow`)
- **Files:**
  - `libs/FileManagerQt/FileManagerController.{h,cpp}`
  - `apps/gui-qt/CatalogExportDialog.{h,cpp}` (registered in `apps/gui-qt/CMakeLists.txt`)
  - `apps/gui-qt/MainWindow.{h,cpp}`
- **Verify:**
  - Extend `tests/FileManagerQtTests/TestFileManagerQt.cpp` to verify `previewExport()`, `exportCatalog()` writing atomic CSV/HTML/Markdown/JSON files to `MockFileSystem`, and `CatalogExportDialog` offscreen live preview updates.

### Step 3: CLI `tfm-cli export` Integration
- **Files:**
  - `apps/cli/CliTypes.h`, `CliParser.cpp`, `CliApp.h`, `CliApp.cpp`
  - `tests/CliTuiTests/TestCliParser.cpp`, `TestCliApp.cpp`
- **Verify:**
  - `TestCliParser` validates `--format`, `--template`, `--out`, and rejects invalid format slugs.
  - `TestCliApp` exports filtered movies to CSV/Markdown/JSON both to stdout and atomically to `--out <file>`.

### Step 4: Full Verification & Compliance Gate
- **Checks:**
  - Clear `FileManagerQt.dir`, `GuiQtCore.dir`, and `TestFileManagerQt.dir` before rebuilding so MSBuild AutoMOC stays consistent.
  - Full `RelWithDebInfo` build (0 warnings under `/W4`).
  - Full CTest suite (100% pass, including `TestFileManagerQt`).
  - All 4 static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).
  - Mark **Catalog Export Templates** as *Done* in [future_features.md](future_features.md).

---

## 5. Risk & Edge-Case Matrix

| Edge Case | Mitigation | Test Coverage |
| :--- | :--- | :--- |
| Movie title starts with `=`, `+`, `-`, or `@` in CSV | Formula injection guard prefixes `'` inside quoted CSV field | `TestCatalogExporter` CSV injection test |
| Title/plot contains `<script>alert("x")</script>` in HTML | `escapeHtml()` encodes `&`, `<`, `>`, `"`, `'` | `TestCatalogExporter` HTML XSS test |
| Title contains `|` or `\n` in Markdown table | `escapeMarkdown()` escapes `|` -> `\|` and replaces `\r`/`\n` with space | `TestCatalogExporter` Markdown table test |
| Control bytes (`\x01`, `\t`, `\n`, `"`, `\`) in JSON | `escapeJson()` emits RFC 8259 escapes & `\u00XX` | `TestCatalogExporter` JSON escaping test |
| Adversarial oversized custom template (`> 64 KiB`) | `render()` enforces `kMaxTemplateBytes` and returns `false` | `TestCatalogExporter` oversized template test |
| Unclosed `${token` or unknown `${bogus}` in custom template | Bounded linear scanner emits literal text / empty safely without OOB | `TestCatalogExporter` malformed template test |
| Empty catalog exported | Valid headers/empty JSON array `[]` emitted cleanly | `TestCatalogExporter` empty rows test |
